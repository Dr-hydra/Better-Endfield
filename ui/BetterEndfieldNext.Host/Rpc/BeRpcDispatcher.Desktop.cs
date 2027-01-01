using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Serialization;
using BetterEndfieldNext.Core.Serialization;
using BetterEndfieldNext.Core.Models;
using BetterEndfieldNext.Core.Services;

namespace BetterEndfieldNext.Host.Rpc;

public sealed partial class BeRpcDispatcher
{
    private static readonly JsonSerializerOptions DesktopJson = new(JsonSerializerDefaults.Web)
    {
        Converters =
        {
            new JsonStringEnumConverter<OptiScalerDeploymentState>(),
            new JsonStringEnumConverter<XInputDeploymentState>()
        }
    };
    private readonly SemaphoreSlim _libraryGate = new(1, 1);
    private readonly SemaphoreSlim _resourceGate = new(1, 1);
    private static readonly SemaphoreSlim NativePreviewExtractGate = new(1, 1);
    private readonly object _resourceUpdateLock = new();
    private CancellationTokenSource? _resourceUpdate;
    private static readonly HttpClient SteamHttp = new() { Timeout = TimeSpan.FromSeconds(20) };

    internal async Task RunMediaCaptureAsync(CancellationToken ct)
    {
        using var service = new MediaCaptureService();
        var file = new FileInfo(ConfigurationService.GetNativeConfigurationPath(_injectorPath));
        (DateTime Time, long Length)? stamp = null;
        MediaScreenConfiguration? screen = null;
        try
        {
            while (!ct.IsCancellationRequested)
            {
                try
                {
                    file.Refresh();
                    var next = (file.LastWriteTimeUtc, file.Exists ? file.Length : 0);
                    if (next != stamp || screen is null)
                    {
                        screen = (await ConfigurationService.LoadModConfigurationAsync(_injectorPath)).MediaScreen;
                        stamp = next;
                    }
                    service.Configure(screen);
                }
                catch (Exception error) when (error is IOException or UnauthorizedAccessException or System.Text.DecoderFallbackException)
                {
                    Trace.TraceWarning(error.Message);
                }
                if (await _mediaChanged.WaitAsync(TimeSpan.FromSeconds(10), ct)) stamp = null;
            }
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested) { }
    }

    private readonly SemaphoreSlim _mediaChanged = new(0, 1);

    private static JsonElement GetCapabilities() => DesktopResult(new
    {
        protocolVersion = 1,
        multipleClients = true,
        configurationSnapshot = true,
        explicitOutlineSlot = true,
        combatPaging = true,
        actionRun = new[] { "display.install", "display.apply", "display.uninstall", "paths.scan",
            "paths.removeGame", "paths.removeLauncher", "gacha.export", "mmd.openFolder", "mods.openFolder",
            "creator.openTerminal", "xinput.install", "xinput.uninstall" },
        desktopActions = new[] { "steam.launch", "steam.getStatus", "game.createShortcut", "gacha.sync",
            "mmd.import", "mmd.list", "model.listPackages", "omnimix.unregister" }
    });

    private async Task<JsonElement> DispatchDesktopAsync(RpcRequest request, RpcSession session, CancellationToken ct)
    {
        JsonElement? parameters = request.Params;
        switch (request.Method)
        {
            case "loader.sync":
            case "deployment.getStatus":
                await _configurationGate.WaitAsync(ct);
                try
                {
                    var app = await ConfigurationService.LoadAppSettingsAsync();
                    var xinput = await XInputDeploymentService.InspectAsync(app.GameExecutablePath, _injectorPath);
                    if (request.Method == "loader.sync")
                    {
                        await SyncXInputModeAsync(app, xinput);
                        return DesktopResult(new { app.LoaderMode, xinput });
                    }
                    return DesktopResult(new
                    {
                        xinput,
                        optiScaler = await OptiScalerDeploymentService.InspectAsync(app.GameExecutablePath, _injectorPath)
                    });
                }
                finally { _configurationGate.Release(); }
            case "game.getStatus":
                return DesktopResult(new { running = IsGameRunning() });
            case "game.launch":
                return await LaunchGameAsync(ct);
            case "game.createShortcut":
                var shortcut = await ConfigurationService.LoadAppSettingsAsync();
                return DesktopResult(new { path = ShortcutService.CreateGameShortcut(shortcut.LoaderMode, _injectorPath,
                    LauncherPath, shortcut.GameExecutablePath, shortcut.GameLaunchArguments,
                    shortcut.OfficialLauncherPath, shortcut.BypassOfficialLauncher) });
            case "actions.listPresets":
                return DesktopResult(PresetOptions.Characters);
            case "actions.selectPreset":
                return await SelectActionPresetAsync(parameters, ct);
            case "paths.discover":
                var paths = await ConfigurationService.LoadAppSettingsAsync();
                return DesktopResult(await RuntimePathDiscoveryService.DiscoverAsync(
                    paths.GameExecutablePath, paths.OfficialLauncherPath, paths.SteamIntegration.SteamExecutablePath));
            case "paths.info":
                //设置页「运行路径」分区要展示的只读信息：注入器、当前配置文件、日志，
                //以及官方启动器历史（WinUI3 用下拉 + 浏览添加 + 从列表移除）。
                var info = await ConfigurationService.LoadAppSettingsAsync();
                string configPath = ConfigurationService.GetNativeConfigurationPath(_injectorPath);
                return DesktopResult(new
                {
                    injectorPath = _injectorPath,
                    configurationPath = configPath,
                    configurationDirectory = Path.GetDirectoryName(configPath) ?? "",
                    mmdLibraryRoot = MmdLibraryService.LibraryRoot,
                    logPath = ConfigurationService.GetLogPath(_injectorPath),
                    officialLauncherPath = info.OfficialLauncherPath,
                    officialLauncherHistory = info.OfficialLauncherHistory
                });
            case "voice.listCharacters":
            {
                // 配音规则要按 speakerChannel 写，GUI 需要「角色 id → speaker 别名 → 显示名」对照。
                // PresetOptions / GameResourceStore 都是 internal，GUI 引不到，所以由 Host 投影出来。
                var characters = PresetOptions.CharacterNamesZh
                    .OrderBy(entry => entry.Key, StringComparer.OrdinalIgnoreCase)
                    .Select(entry => new
                    {
                        id = entry.Key,
                        speaker = VoiceSpeakerAlias(entry.Key),
                        displayName = PresetOptions.GetCharacterName(entry.Key)
                    })
                    .DistinctBy(entry => entry.speaker, StringComparer.OrdinalIgnoreCase)
                    .OrderBy(entry => entry.displayName, StringComparer.CurrentCulture)
                    .Append(new { id = "", speaker = "*", displayName = "其他角色（默认规则）" })
                    .ToArray();
                return DesktopResult(new { characters });
            }
            case "voice.listPacks":
            case "voice.importPack":
            case "voice.setPackEnabled":
            case "voice.movePack":
            case "voice.removePack":
                return await ManageVoicePacksAsync(request.Method, parameters, ct);
            case "voice.prepareCatalog":
                await _voiceGate.WaitAsync(ct);
                try
                {
                    var app = await ConfigurationService.LoadAppSettingsAsync();
                    var requests = RequiredParameter(parameters, "requests").Deserialize<VoiceCatalogRequest[]>(DesktopJson)
                        ?? throw new ArgumentException("缺少配音目录请求。");
                    using var catalog = await VoiceCatalogService.PrepareAsync(app.GameExecutablePath, requests, ct);
                    await _configurationGate.WaitAsync(ct);
                    try
                    {
                        if (!string.Equals(app.GameExecutablePath, (await ConfigurationService.LoadAppSettingsAsync()).GameExecutablePath,
                            StringComparison.OrdinalIgnoreCase)) throw new IOException("游戏路径已修改，请重试。");
                        await VoiceCatalogService.CommitAsync(catalog, ct);
                        return DesktopResult(catalog);
                    }
                    finally { _configurationGate.Release(); }
                }
                finally { _voiceGate.Release(); }
            case "updates.check":
                return DesktopResult(await UpdateService.CheckAsync(ct, OptionalFlag(parameters, "refresh")));
            case "resources.getStatus":
            {
                var core = GameResourceStore.Resolve("core");
                var local = DistributionService.LocalStatus(core);
                return DesktopResult(new
                {
                    root = GameResourceStore.Root,
                    coreVersion = core?.Version,
                    coreStatus = local.Status, coreSelected = local.Selected,
                    corePinned = DistributionService.IsPinned("core")
                });
            }
            case "resources.cancelUpdate":
                lock (_resourceUpdateLock)
                {
                    _resourceUpdate?.Cancel();
                    return DesktopResult(new { cancelled = _resourceUpdate is not null });
                }
            case "resources.check":
            case "resources.setPinned":
            case "resources.import":
            case "resources.update":
                return await RunResourceOperationAsync(request.Method, parameters, ct);
            case "omnimix.getStatus":
                return DesktopResult(await OmniMixRegistrationService.QueryAsync());
            case "omnimix.register":
            case "omnimix.unregister":
                await _configurationGate.WaitAsync(ct);
                try
                {
                    var registration = request.Method == "omnimix.register"
                        ? await OmniMixRegistrationService.RegisterAsync(RequiredText(parameters, "backendPath"))
                        : await OmniMixRegistrationService.UnregisterAsync();
                    EmitConfigChanged("mod.OmniMixBackendExe");
                    return DesktopResult(registration);
                }
                finally { _configurationGate.Release(); }
            case "steam.getStatus":
            case "steam.fetchMetadata":
            case "steam.importMetadata":
            case "steam.previewAcf":
            case "steam.previewReplacement":
            case "steam.confirmReplacement":
            case "steam.apply":
            case "steam.updateAcf":
            case "steam.launch":
            case "steam.syncAdministrator":
            case "steam.restoreAdministrator":
            case "steam.restore":
            case "steam.copyLaunchCommand":
                return await HandleSteamAsync(request.Method, parameters, session, ct);
            case "gacha.import":
                return await ImportGachaAsync(RequiredText(parameters, "path"), ct);
            case "gacha.export":
                return DesktopResult(new { path = await ExportGachaAsync(ct) });
            case "mmd.list":
                return JsonSerializer.SerializeToElement(MmdLibraryService.List(), BeJsonContext.Default.IReadOnlyListMmdWork);
            case "mmd.import":
            case "mmd.setAudioOffset":
            case "mmd.remove":
                return await UpdateMmdLibraryAsync(request.Method, parameters, ct);
            case "mediaScreen.listWindows":
            {
                // WinUI3 的 RefreshWindows：枚举可见且有标题的顶层窗口，排除自己进程。
                var windows = new List<object>();
                EnumWindows((handle, _) =>
                {
                    if (!IsWindowVisible(handle)) return true;
                    var title = new System.Text.StringBuilder(512);
                    GetWindowText(handle, title, title.Capacity);
                    GetWindowThreadProcessId(handle, out uint pid);
                    if (pid != (uint)Environment.ProcessId && title.Length > 0)
                    {
                        windows.Add(new
                        {
                            handle = unchecked((ulong)handle.ToInt64()),
                            pid,
                            title = title.ToString()
                        });
                    }
                    return true;
                }, 0);
                return DesktopResult(new { windows = windows.OrderBy(item => ((dynamic)item).title).ToArray() });
            }
            case "display.files":
            case "display.rename":
            case "display.setOptions":
                return await ManageDisplayAsync(request.Method, parameters, ct);
            case "display.detectGpu":            {
                // WinUI3 的 DisplayGpuTextBlock + BuildBackendOptions：后端下拉按 GPU 架构过滤，
                // N 卡只留 Disabled（客户端原生 DLSS 已是最优），未知架构给全部。
                var gpu = GpuDetectionService.Detect();
                return DesktopResult(new
                {
                    vendor = gpu.Vendor.ToString(),
                    architecture = gpu.Architecture.ToString(),
                    description = gpu.Description,
                    architectureLabel = DescribeGpuArchitecture(gpu.Architecture),
                    suggestedBackend = DisplayConfiguration.SuggestBackend(gpu).ToString()
                });
            }
            case "combat.list":
            case "combat.listPage":
            {
                string? cursor = OptionalText(parameters, "cursor");
                bool paged = request.Method == "combat.listPage";
                bool resume = paged && !string.IsNullOrEmpty(cursor);
                if (resume && (session.History is null || session.HistoryCursor != cursor))
                    throw new ArgumentException("战斗历史分页已失效，请重新读取。");
                var history = resume ? session.History! :
                    CombatHistoryService.Load(CombatDirectory, OptionalFlag(parameters, "useRdps"), ct);
                int offset = resume ? session.HistoryOffset : 0;
                int limit = paged && parameters?.TryGetProperty("limit", out var count) == true
                    ? Math.Clamp(count.GetInt32(), 1, 256) : paged ? 128 : history.Records.Count;
                var entries = history.Records.Skip(offset).Take(limit).Select(record => new CombatHistoryEntry(
                    record.FileName, record.Path, record.StartedAt, record.DurationSeconds,
                    record.TotalDamage, record.Dps, record.UsesRdps, record.DungeonDisplayName,
                    record.Squad.Select(member => member.CharId).ToArray(),
                    record.Characters.Select(character => new CombatRankingEntry(
                        character.Id, character.DisplayName, character.Damage, character.Hits,
                        character.CriticalHits, character.DamageByCategory)).ToArray())
                    { Completeness = record.Completeness, HasRdpsData = record.HasRdpsData }).ToArray();
                if (!paged) return DesktopResult(entries);
                bool more = offset + entries.Length < history.Records.Count;
                session.History = more ? history : null;
                session.HistoryCursor = more ? Guid.NewGuid().ToString("N") : null;
                session.HistoryOffset = offset + entries.Length;
                return DesktopResult(new { entries, cursor = session.HistoryCursor, history.Unreadable, history.Invalid, history.Unsupported });
            }
            case "combat.readChunk":
            {
                string path = GetCombatRecordPath(parameters);
                await using var file = File.OpenRead(path);
                long position = parameters?.TryGetProperty("offset", out var field) == true ? field.GetInt64() : 0;
                if (position < 0 || position > file.Length) throw new ArgumentException("无效的战报文件偏移。");
                string version = $"{file.Length}-{File.GetLastWriteTimeUtc(path).Ticks}";
                if (position != 0 && OptionalText(parameters, "version") != version)
                    throw new ArgumentException("战报文件发生变化，请重新读取。");
                file.Position = position;
                byte[] chunk = new byte[Math.Min(file.Length - position, 1024 * 1024)];
                await file.ReadExactlyAsync(chunk, ct);
                return DesktopResult(new { chunk, nextOffset = file.Position, length = file.Length, version });
            }
            case "combat.get":
                string record = GetCombatRecordPath(parameters);
                using (var document = JsonDocument.Parse(await File.ReadAllTextAsync(record, ct)))
                    return document.RootElement.Clone();
            case "combat.analyze":
                return DesktopResult(CombatHistoryService.Parse(GetCombatRecordPath(parameters), OptionalFlag(parameters, "useRdps")));
            case "assets.getIcon":
                string asset = RequiredText(parameters, "id");
                if (asset.Any(character => !char.IsAsciiLetterOrDigit(character) && character != '_' && character != '-'))
                    throw new ArgumentException("无效的图标编号。");
                return DesktopResult(new { pngBase64 = LoadGachaIcon(asset) });
            case "combat.remove":
                File.Delete(GetCombatRecordPath(parameters));
                return DesktopResult(new { ok = true });
            case "combat.openFolder":
                // WinUI3 的 OpenCombatRecordsFolderButton：建目录后交给 shell 打开。
                Directory.CreateDirectory(CombatDirectory);
                return DesktopResult(new { path = CombatDirectory });
            case "model.listPackages":
            case "model.authorState":
            case "model.authorApply":
            case "model.setFavorite":
            case "model.editGroup":
            case "model.setCover":
            case "model.setPackagesEnabled":
            case "model.importPackage":
            case "model.setPackageEnabled":
            case "model.setAppearance":
            case "model.setOptions":
            case "model.resetParameters":
            case "model.setParameter":
            case "model.setDriverHotkey":
            case "model.setSetting":
            case "model.backfillBaselines":
            case "model.removePackage":
            case "model.disableAll":
                return await ManageModelPackagesAsync(request.Method, parameters, ct);
            case "model.previewPackage":
                return await PreviewPackageAsync(parameters, ct);
            case "model.savePreview":
                return await SavePreviewAsync(parameters, ct);
            case "model.inspectPackage":
            case "model.convertPackage":
            case "model.packProject":
            case "model.unpackPackage":
            case "model.bundlePackages":
                return await RunModelToolAsync(request.Method, parameters, ct);
            default:
                throw new KeyNotFoundException($"Unknown RPC method: {request.Method}");
        }
    }

    private async Task<JsonElement> RunResourceOperationAsync(string method, JsonElement? parameters, CancellationToken ct)
    {
        string? type = OptionalText(parameters, "packageType");
        if (type is not (null or "core")) throw new ArgumentException("Unknown resource type.");
        if (!await _resourceGate.WaitAsync(0, ct)) throw new InvalidOperationException("A resource update is already running.");
        using var operation = CancellationTokenSource.CreateLinkedTokenSource(ct);
        lock (_resourceUpdateLock) _resourceUpdate = operation;
        try
        {
            var token = operation.Token;
            if (method == "resources.check")
            {
                var index = await DistributionService.IndexAsync(token, refresh: true)
                    ?? throw new IOException("Resource release is not available yet.");
                string? latest = DistributionService.SelectLatestCandidate(index)?.GetProperty("version").GetString();
                return DesktopResult(new { core = latest });
            }
            if (method == "resources.setPinned")
            {
                if (type is null) throw new ArgumentException("Missing resource type.");
                await Task.Run(() => DistributionService.SetPinnedAsync(type, RequiredText(parameters, "version"),
                    OptionalFlag(parameters, "pinned"), token), token);
                return DesktopResult(new { ok = true });
            }
            if (method == "resources.import")
            {
                var imported = await Task.Run(() => DistributionService.ImportAsync(RequiredText(parameters, "path"), token,
                    OptionalFlag(parameters, "repair")), token);
                NotificationProduced?.Invoke(new RpcNotification { Method = "event.resourcesChanged" });
                return DesktopResult(new { result = imported });
            }
            var results = await DistributionService.UpdatePackagesAsync(type,
                OptionalFlag(parameters, "resumeAutomatic"), token, (packageType, received, total) =>
                    NotificationProduced?.Invoke(new RpcNotification
                    {
                        Method = "event.resourceProgress",
                        Params = DesktopResult(new { packageType, received, total })
                    }));
            if (results.Any(item => item.Status == "updated"))
                NotificationProduced?.Invoke(new RpcNotification { Method = "event.resourcesChanged" });
            return DesktopResult(new { result = DistributionService.Describe(results), packages = results });
        }
        catch (OperationCanceledException) when (operation.IsCancellationRequested)
        {
            return DesktopResult(new { cancelled = true });
        }
        finally
        {
            lock (_resourceUpdateLock) _resourceUpdate = null;
            _resourceGate.Release();
        }
    }

    private async Task<JsonElement> RunModelToolAsync(string method, JsonElement? parameters, CancellationToken ct)
    {
        string command = method switch
        {
            "model.inspectPackage" => "inspect",
            "model.convertPackage" => "convert",
            "model.packProject" => "pack",
            "model.unpackPackage" => "unpack",
            "model.bundlePackages" => "bundle",
            _ => throw new KeyNotFoundException(method)
        };
        var arguments = new List<string> { command };
        if (command == "bundle")
        {
            var paths = RequiredParameter(parameters, "paths").Deserialize<string[]>(DesktopJson);
            if (paths is not { Length: > 0 }) throw new ArgumentException("至少需要一个外观包。");
            arguments.AddRange(paths.Select(path => Path.GetFullPath(path)));
        }
        else
        {
            arguments.Add(Path.GetFullPath(RequiredText(parameters, "path")));
        }
        if (command != "inspect")
            arguments.AddRange(["-o", Path.GetFullPath(RequiredText(parameters, "outputPath"))]);
        if (command == "convert" && parameters?.TryGetProperty("recipePath", out var _) == true)
            arguments.AddRange(["--recipe", Path.GetFullPath(RequiredText(parameters, "recipePath"))]);

        string report = await BemToolService.RunAsync(ConfigurationService.ResolveInstallRoot(_injectorPath), arguments, ct);
        return DesktopResult(new { report });
    }

    private sealed class XInputNotReadyException(InvalidOperationException cause) : InvalidOperationException(cause.Message, cause);

    private async Task CheckLoaderAsync(AppSettings app)
    {
        if (app.LoaderMode.Equals("none", StringComparison.OrdinalIgnoreCase) &&
            (await ReadModSnapshotAsync()).RequiresInjection())
        {
            EmitToast("本次按“不注入”启动，已开启的游戏内增强功能不会生效。");
            NotificationProduced?.Invoke(new RpcNotification { Method = "event.launchWarning" });
        }
        XInputDeploymentState? observed = null;
        try
        {
            await GameLaunchService.EnsureLoaderReadyAsync(app.LoaderMode, app.GameExecutablePath, async () =>
            {
                observed = (await XInputDeploymentService.InspectAsync(app.GameExecutablePath, _injectorPath)).State;
                return observed == XInputDeploymentState.Installed;
            });
        }
        catch (InvalidOperationException error) when (observed is XInputDeploymentState.NotInstalled or XInputDeploymentState.UpdateAvailable)
        {
            throw new XInputNotReadyException(error);
        }
    }

    private async Task<JsonElement> LaunchGameAsync(CancellationToken ct)
    {
        await _configurationGate.WaitAsync(ct);
        try
        {
            if (IsGameRunning()) throw new InvalidOperationException("游戏已经在运行。");
            var app = await ConfigurationService.LoadAppSettingsAsync();
            await CheckLoaderAsync(app);
            var startInfo = GameLaunchService.CreateStartInfo(app.LoaderMode, _injectorPath, LauncherPath,
                app.GameExecutablePath, app.GameLaunchArguments, app.OfficialLauncherPath,
                bypassOfficialLauncher: app.BypassOfficialLauncher);
            using var process = Process.Start(startInfo) ?? throw new InvalidOperationException("无法启动游戏。");
            return DesktopResult(new { pid = process.Id });
        }
        finally { _configurationGate.Release(); }
    }

    private string LauncherPath => Path.Combine(Path.GetDirectoryName(_injectorPath)!,
        Path.GetFileName(RuntimePathDiscoveryService.BundledLauncherPath));

    private static bool IsGameRunning()
    {
        var processes = Process.GetProcessesByName("Endfield");
        foreach (var process in processes) process.Dispose();
        return processes.Length != 0;
    }

    private async Task<JsonElement> SelectActionPresetAsync(JsonElement? parameters, CancellationToken ct)
    {
        string characterId = RequiredText(parameters, "characterId");
        string actionId = RequiredText(parameters, "actionId");
        var character = PresetOptions.Characters.FirstOrDefault(item => item.Id == characterId)
            ?? throw new ArgumentException("角色动作预设不存在。");
        var action = character.Actions.FirstOrDefault(item => item.Id == actionId)
            ?? throw new ArgumentException("动作不存在。");
        await _configurationGate.WaitAsync(ct);
        try
        {
            var app = await ConfigurationService.LoadAppSettingsAsync();
            var mod = await ConfigurationService.LoadModConfigurationAsync(_injectorPath);
            mod.OriginalTitleGender = -1;
            mod.Character = character.Id;
            mod.FinalAction = action.Id;
            mod.ModelPath = character.Model.Path;
            mod.ModelPathHash = character.Model.PathHash;
            mod.ModelBundleHash = character.Model.BundleHash;
            mod.SitLoopPath = character.SitLoop.Path;
            mod.SitLoopPathHash = character.SitLoop.PathHash;
            mod.SitLoopLabel = character.SitLoop.DisplayName;
            mod.SitSpecialPath = character.SitSpecial.Path;
            mod.SitSpecialPathHash = character.SitSpecial.PathHash;
            mod.SitSpecialLabel = character.SitSpecial.DisplayName;
            mod.SitToWalkPath = character.SitToWalk.Path;
            mod.SitToWalkPathHash = character.SitToWalk.PathHash;
            mod.SitToWalkLabel = character.SitToWalk.DisplayName;
            mod.FinalPath = action.Path;
            mod.FinalPathHash = action.PathHash;
            mod.FinalLabel = action.Id;
            mod.FinalNativeLoop = action.NativeLoop;
            if (parameters?.TryGetProperty("enableReplacement", out var enable) == true && enable.GetBoolean())
                mod.ModelReplacementEnabled = true;
            if (parameters?.TryGetProperty("resetLoop", out var reset) == true && reset.GetBoolean())
            {
                mod.FinalLoop = action.NativeLoop;
                mod.ForceLoop = false;
                mod.UseCrossfade = false;
            }
            mod.ValidateReplacement();
            await ConfigurationService.SaveModConfigurationAsync(_injectorPath, app, mod);
            EmitConfigChanged("mod.Character");
            EmitModuleStateChanged(app, mod, await ConfigurationService.LoadDisplayConfigurationAsync());
            return DesktopResult(new { characterId, actionId, mod.LoopStart, mod.LoopEnd, mod.CrossfadeDuration });
        }
        finally { _configurationGate.Release(); }
    }

    private readonly SemaphoreSlim _steamMetadataGate = new(1, 1);

    private async Task<JsonElement> HandleSteamMetadataAsync(string method, JsonElement? parameters, CancellationToken ct)
    {
        await _steamMetadataGate.WaitAsync(ct);
        try
        {
            var before = await ConfigurationService.LoadAppSettingsAsync();
            string directory = Path.Combine(ConfigurationService.SettingsDirectory, "steam");
            var service = new SteamIntegrationService(directory, SteamHttp, SteamEnvironment.IsRunning, IsGameRunning,
                ConfigurationService.TryGetInstallRoot());
            string? cache = service.ReadCache()?.Metadata.Identity();
            SteamMetadata metadata;
            if (method == "steam.fetchMetadata")
            {
                try { metadata = await service.FetchLatestAsync(ct, cache: false); }
                catch (OperationCanceledException) when (!ct.IsCancellationRequested)
                {
                    throw new SteamIntegrationException("metadata_timeout");
                }
            }
            else
            {
                string path = RequiredText(parameters, "path");
                if (new FileInfo(path).Length > 4 * 1024 * 1024) throw new SteamIntegrationException("invalid_metadata");
                metadata = SteamMetadata.Parse(await File.ReadAllTextAsync(path, ct));
            }
            metadata.Validate();
            await _configurationGate.WaitAsync(ct);
            try
            {
                var current = await ConfigurationService.LoadAppSettingsAsync();
                if (current.SteamIntegration.SteamExecutablePath != before.SteamIntegration.SteamExecutablePath ||
                    current.SteamIntegration.AutoUpdateMetadata != before.SteamIntegration.AutoUpdateMetadata ||
                    service.ReadCache()?.Metadata.Identity() != cache)
                    throw new SteamIntegrationException("metadata_changed");
                await service.CacheAsync(metadata, ct);
                return DesktopResult(metadata);
            }
            finally { _configurationGate.Release(); }
        }
        finally { _steamMetadataGate.Release(); }
    }

    private async Task<JsonElement> HandleSteamAsync(string method, JsonElement? parameters, RpcSession session, CancellationToken ct)
    {
        if (method is "steam.fetchMetadata" or "steam.importMetadata")
            return await HandleSteamMetadataAsync(method, parameters, ct);
        await _configurationGate.WaitAsync(ct);
        try
        {
            var app = await ConfigurationService.LoadAppSettingsAsync();
            string steamPath = string.IsNullOrWhiteSpace(app.SteamIntegration.SteamExecutablePath)
                ? SteamEnvironment.DiscoverExecutable() : app.SteamIntegration.SteamExecutablePath;
            string stateDirectory = Path.Combine(ConfigurationService.SettingsDirectory, "steam");
            var service = new SteamIntegrationService(stateDirectory, SteamHttp, SteamEnvironment.IsRunning, IsGameRunning,
                ConfigurationService.TryGetInstallRoot());
            var options = new SteamLaunchOptionsService(stateDirectory, SteamEnvironment.IsRunning, SteamEnvironment.ActiveAccountId);
            var compatibility = new SteamCompatibilityService(Path.Combine(stateDirectory, "administrator.json"),
                new SteamRegistryCompatibilityStore());

            SteamMetadata Metadata() => service.ReadCache()?.Metadata ?? service.ReadReceipt()?.Metadata
                ?? throw new SteamIntegrationException("metadata_pending");
            string LaunchCommand() => SteamIntegrationService.GenerateLaunchCommand(
                GameLaunchService.SelectHelperPath(app.LoaderMode, _injectorPath, LauncherPath),
                app.GameExecutablePath, app.GameLaunchArguments);

            switch (method)
            {
                case "steam.getStatus":
                    SteamInstallReceipt? receipt = null;
                    bool invalidReceipt = false;
                    try { receipt = service.ReadReceipt(); }
                    catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException or SteamIntegrationException or ArgumentException)
                    {
                        invalidReceipt = true;
                    }
                    var cache = service.ReadCache(out bool invalidCache);
                    var libraries = SteamEnvironment.DiscoverLibraries(steamPath, strict: false, out bool incompleteLibraries);
                    return DesktopResult(new
                    {
                        steamPath,
                        running = SteamEnvironment.IsRunning(),
                        libraries, invalidCache, invalidReceipt, incompleteLibraries,
                        app.SteamIntegration.LibraryPath,
                        app.SteamIntegration.LaunchAsAdministrator,
                        app.SteamIntegration.AutoUpdateMetadata,
                        receipt, cache,
                        updatePending = receipt != null && (receipt.Pending ||
                            cache != null && receipt.Metadata.Identity() != cache.Metadata.Identity())
                    });
                case "steam.copyLaunchCommand":
                    //备用手段：把当前加载方式拼出的启动命令给用户，让他在 Steam 游戏属性里手动粘贴。
                    return DesktopResult(new { command = LaunchCommand() });
                case "steam.previewAcf":
                    return DesktopResult(new { acf = SteamIntegrationService.GenerateAcf(Metadata()) });
                case "steam.previewReplacement":
                    session.SteamReplacement = null;
                    session.SteamReplacement = service.PrepareReplacement(RequiredText(parameters, "libraryPath"),
                        app.GameExecutablePath, Metadata(), SteamEnvironment.DiscoverLibraries(steamPath));
                    return DesktopResult(session.SteamReplacement);
                case "steam.confirmReplacement":
                    var plan = session.SteamReplacement ?? throw new ArgumentException("请先预览 Steam 替换内容。");
                    session.SteamReplacement = null;
                    if (!string.Equals(app.GameExecutablePath, plan.GamePath, StringComparison.OrdinalIgnoreCase))
                        throw new ArgumentException("游戏路径已更改，请重新预览 Steam 替换内容。");
                    string replacementCommand = LaunchCommand();
                    options.ValidateCanConfigure(steamPath, replacementCommand);
                    await service.ReplaceAsync(plan, ct, configureOptions: true);
                    options.EnsureConfigured(steamPath, replacementCommand);
                    service.CompleteLaunchOptions(plan.Library);
                    app.SteamIntegration.LibraryPath = plan.Library;
                    await ConfigurationService.SaveAppSettingsAsync(app);
                    EmitConfigChanged("app.SteamIntegration.LibraryPath");
                    break;
                case "steam.updateAcf":
                    // Background maintenance is confined to the managed library. No account or launch option changes.
                    var installed = service.ReadReceipt();
                    if (installed is null || !app.SteamIntegration.AutoUpdateMetadata) break;
                    var latest = Metadata();
                    if (!installed.Pending && latest.Identity() == installed.Metadata.Identity()) break;
                    await service.ApplyAsync(installed.LibraryPath, app.GameExecutablePath, latest,
                        SteamEnvironment.DiscoverLibraries(steamPath), ct);
                    break;
                case "steam.apply":
                    string library = RequiredText(parameters, "libraryPath");
                    string command = LaunchCommand();
                    options.ValidateCanConfigure(steamPath, command);
                    await service.ApplyAsync(library, app.GameExecutablePath, Metadata(),
                        SteamEnvironment.DiscoverLibraries(steamPath), ct, configureOptions: true);
                    options.EnsureConfigured(steamPath, command);
                    service.CompleteLaunchOptions(library);
                    app.SteamIntegration.LibraryPath = library;
                    await ConfigurationService.SaveAppSettingsAsync(app);
                    EmitConfigChanged("app.SteamIntegration.LibraryPath");
                    break;
                case "steam.launch":
                    if (IsGameRunning()) throw new InvalidOperationException("游戏已经在运行。");
                    if (service.ReadReceipt() is not { Pending: false } installedReceipt)
                        throw new InvalidOperationException("请先完成 Steam 配置。");
                    await CheckLoaderAsync(app);
                    options.EnsureConfigured(steamPath, LaunchCommand());
                    if (installedReceipt.LaunchOptionsPending) service.CompleteLaunchOptions(installedReceipt.LibraryPath);
                    SteamEnvironment.Launch(steamPath, app.SteamIntegration.LaunchAsAdministrator, game: true);
                    break;
                case "steam.syncAdministrator":
                    bool enabled = RequiredParameter(parameters, "enabled").GetBoolean();
                    compatibility.Apply(steamPath, enabled);
                    return DesktopResult(new { ok = true, machineAdministrator = !enabled && SteamRegistryCompatibilityStore.MachineAdministrator(steamPath) });
                case "steam.restoreAdministrator":
                    compatibility.Restore();
                    break;
                case "steam.restore":
                    options.Restore();
                    await service.RestoreAsync(ct);
                    break;
            }
            return DesktopResult(new { ok = true });
        }
        finally { _configurationGate.Release(); }
    }

    private async Task<JsonElement> ImportGachaAsync(string path, CancellationToken ct)
    {
        await _gachaGate.WaitAsync(ct);
        try
        {
            var imported = await _gachaStore.ImportAsync(path);
            int totalCount = await _gachaStore.MergeImportAsync(imported);
            return DesktopResult(new { totalCount });
        }
        finally { _gachaGate.Release(); }
    }

    private async Task<string> ExportGachaAsync(CancellationToken ct)
    {
        await _gachaGate.WaitAsync(ct);
        try
        {
            return await _gachaStore.ExportAsync(await _gachaStore.LoadAsync(),
                (await _gachaStore.LoadPoolInfosAsync()).Values);
        }
        finally { _gachaGate.Release(); }
    }

    private async Task<JsonElement> UpdateMmdLibraryAsync(string method, JsonElement? parameters, CancellationToken ct)
    {
        await _libraryGate.WaitAsync(ct);
        try
        {
            if (method == "mmd.import")
            {
                string OptionalText(string key) => parameters?.TryGetProperty(key, out var field) == true
                    ? field.GetString() ?? "" : "";
                string[] OptionalPaths(string key) => parameters?.TryGetProperty(key, out var field) == true
                    ? field.Deserialize<string[]>(DesktopJson) ?? [] : [];
                double offset = parameters?.TryGetProperty("audioOffset", out var field) == true ? field.GetDouble() : 0;
                var imported = await MmdLibraryService.ImportAsync(new MmdImportRequest(
                    OptionalText("name"), OptionalText("motionPath"), OptionalText("cameraPath"),
                    OptionalText("facePath"), OptionalText("musicPath"), offset,
                    OptionalPaths("extraMotionPaths"), OptionalPaths("extraFacePaths")));
                await UpdateDefaultWorkAsync("", imported.Folder);
                return DesktopResult(imported);
            }

            string folder = RequiredText(parameters, "folder");
            var work = MmdLibraryService.List().FirstOrDefault(item => item.Folder.Equals(folder, StringComparison.OrdinalIgnoreCase))
                ?? throw new ArgumentException("MMD 作品不存在。");
            if (method == "mmd.setAudioOffset")
                await MmdLibraryService.UpdateOffsetAsync(work, RequiredParameter(parameters, "audioOffset").GetDouble());
            else
            {
                await MmdLibraryService.DeleteAsync(work, () => UpdateDefaultWorkAsync(work.Folder, ""));
            }
            return DesktopResult(new { ok = true });
        }
        finally { _libraryGate.Release(); }
    }

    private async Task UpdateDefaultWorkAsync(string expected, string replacement)
    {
        await _configurationGate.WaitAsync();
        try
        {
            if (!await ConfigurationService.SetDefaultMmdWorkAsync(expected, replacement)) return;
            EmitConfigChanged("mod.FreeCameraExtras.MmdWork");
        }
        finally { _configurationGate.Release(); }
    }

    private async Task<JsonElement> ManageModelPackagesAsync(string method, JsonElement? parameters, CancellationToken ct)
    {
        await _libraryGate.WaitAsync(ct);
        try
        {
            var service = new BemPackageService();
            string? installRoot = ConfigurationService.TryGetInstallRoot();
            service.UseInstallRoot(installRoot);
            service.Load();
            switch (method)
            {
                case "model.authorState":
                case "model.authorApply":
                    return await AuthorPanelAsync(service, method, parameters);
                case "model.listPackages":
                    if (installRoot != null)
                        await service.EnsurePanelAssetsAsync(installRoot, ct);
                    var collection = ModelCollection.Load(service);
                    return DesktopResult(new
                    {
                        // BemPackage is internal to the linked UI services, so the GUI can only read JSON.
                        // effectiveOptions / availableParameters are server-side logic (AvailableWhen
                        // conditions are evaluated against the current selection); without them a
                        // headless client cannot tell which option groups and sliders apply right now.
                        packages = service.Packages.Select(package => new
                        {
                            package.Id,
                            package.Name,
                            package.Author,
                            package.Version,
                            package.Revision,
                            package.Character,
                            package.TargetKind,
                            package.TargetKey,
                            targetName = package.TargetKind == "weapon" ? PresetOptions.WeaponNames.GetValueOrDefault(package.Character) : null,
                            assetDirectory = BemPackageService.PanelDirectory(package.File),
                            authorStamp = AuthorStamp(package),
                            favorite = collection.Favorites.Contains(package.Id),
                            conflicts = service.Packages.Where(p => p != package && p.ConflictsWith(package)).Select(p => p.Id),
                            package.FormatMinor,
                            package.Size,
                            package.Enabled,
                            package.IsComposable,
                            package.DefaultAppearance,
                            package.SelectedAppearance,
                            package.Appearances,
                            package.OptionGroups,
                            package.Parameters,
                            package.Drivers,
                            package.SelectedOptions,
                            package.SelectedParameters,
                            package.DriverHotkeys,
                            package.GameBaseline,
                            package.SupportsCurrentPlatform,
                            effectiveOptions = package.EffectiveOptions(),
                            availableParameters = package.Parameters
                                .Where(parameter => package.ParameterAvailable(parameter))
                                .Select(parameter => parameter.Id)
                                .ToArray()
                        }).ToArray(),
                        groups = collection.Groups.Select(g => new { name = g.Key, ids = g.Value }),
                        notices = service.Notices,
                        directory = service.PackageDirectory,
                        settings = new
                        {
                            service.StandaloneLod, service.SkipValidation, service.ForceApply, service.HotSwitch, service.CloneSupport,
                            service.ReleaseRetiredResources, service.FastLoading, service.ModelOverlayEnabled,
                            service.ModelOverlayVisible, service.ModelOverlayHotkey
                        }
                    });
                case "model.importPackage":
                    var path = RequiredText(parameters, "path");
                    var root = installRoot ?? ConfigurationService.ResolveInstallRoot(_injectorPath);
                    if (Path.GetExtension(path).Equals(".zip", StringComparison.OrdinalIgnoreCase))
                    {
                        using var bundle = await service.PrepareBundleAsync(path, root, ct);
                        var issues = new List<string>(bundle.Issues);
                        int count = 0;
                        foreach (var package in bundle.Packages)
                        {
                            ct.ThrowIfCancellationRequested();
                            try
                            {
                                await service.ImportAsync(package.File, root, ct);
                                count++;
                                issues.AddRange(service.Notices);
                            }
                            catch (Exception error) when (error is not OperationCanceledException)
                            {
                                issues.Add($"{package.Name}：{error.Message}");
                            }
                        }
                        return DesktopResult(new { ok = count > 0, count, issues });
                    }
                    await service.ImportAsync(path, root, ct);
                    return DesktopResult(new { ok = true, count = 1, issues = service.Notices });
                case "model.editGroup":
                    ModelCollection.Load(service).EditGroup(service, parameters);
                    break;
                case "model.setPackagesEnabled":
                    await service.SetSelectionEnabledAsync(ModelIds(parameters, "ids"),
                        RequiredParameter(parameters, "enabled").GetBoolean(), ModelIds(parameters, "replace"));
                    break;
                case "model.disableAll":
                    await service.DisableAllAsync();
                    break;
                case "model.setSetting":
                    var setting = RequiredText(parameters, "key");
                    var value = RequiredParameter(parameters, "value");
                    switch (setting)
                    {
                        case "standaloneLod": service.StandaloneLod = value.GetBoolean(); break;
                        case "forceApply": service.ForceApply = value.GetBoolean(); break;
                        case "skipValidation": service.SkipValidation = value.GetBoolean(); break;
                        case "hotSwitch": service.HotSwitch = value.GetBoolean(); break;
                        case "cloneSupport": service.CloneSupport = value.GetBoolean(); break;
                        case "releaseRetiredResources": service.ReleaseRetiredResources = value.GetBoolean(); break;
                        case "fastLoading": service.FastLoading = value.GetBoolean(); break;
                        case "modelOverlayEnabled": service.ModelOverlayEnabled = value.GetBoolean(); break;
                        case "modelOverlayVisible": service.ModelOverlayVisible = value.GetBoolean(); break;
                        case "modelOverlayHotkey": service.ModelOverlayHotkey = ParseHotkey(value); break;
                        default: throw new ArgumentException("不支持的外观配置。");
                    }
                    await service.SaveAsync();
                    break;
                case "model.backfillBaselines":
                    return DesktopResult(await service.BackfillGameBaselinesAsync(
                        installRoot ?? ConfigurationService.ResolveInstallRoot(_injectorPath), ct));
                default:
                    await UpdateModelPackageAsync(service, method, parameters);
                    break;
            }
            return DesktopResult(new { ok = true });
        }
        finally { _libraryGate.Release(); }
    }

    private static async Task UpdateModelPackageAsync(BemPackageService service, string method, JsonElement? parameters)
    {
        string id = RequiredText(parameters, "id");
        var package = service.Packages.SingleOrDefault(item => item.Id == id)
            ?? throw new ArgumentException("外观包不存在。");
        switch (method)
        {
            case "model.setFavorite":
                var collection = ModelCollection.Load(service);
                if (RequiredParameter(parameters, "favorite").GetBoolean()) collection.Favorites.Add(id);
                else collection.Favorites.Remove(id);
                collection.Save(service);
                return;
            case "model.setCover":
                var cover = RequiredParameter(parameters, "image").GetString();
                BemPackageService.SetCover(package, string.IsNullOrEmpty(cover) ? null : Convert.FromBase64String(cover));
                return;
            case "model.setPackageEnabled":
                await service.SetEnabledAsync(package, RequiredParameter(parameters, "enabled").GetBoolean());
                return;
            case "model.removePackage":
                await service.RemoveAsync(package);
                return;
            case "model.setAppearance":
                string appearance = RequiredText(parameters, "appearanceId");
                if (package.IsComposable || !package.Appearances.Any(item => item.Id == appearance))
                    throw new ArgumentException("外观不存在。");
                package.SelectedAppearance = appearance;
                break;
            case "model.setOptions":
                var choices = RequiredParameter(parameters, "choices").Deserialize<Dictionary<string, string>>(DesktopJson)
                    ?? throw new ArgumentException("缺少外观选项。");
                if (!package.IsComposable || choices.Any(pair => !package.OptionGroups.Any(group =>
                    group.Id == pair.Key && group.Choices.Any(choice => choice.Id == pair.Value))))
                    throw new ArgumentException("外观选项不存在。");
                foreach (var choice in choices) package.SelectedOptions[choice.Key] = choice.Value;
                if (!package.OptionsValid()) throw new ArgumentException("外观选项组合无效。");
                break;
            case "model.resetParameters":
                foreach (var slider in package.Parameters.Where(package.ParameterAvailable))
                    package.SelectedParameters[slider.Id] = slider.Default;
                break;
            case "model.setParameter":
                string parameterId = RequiredText(parameters, "parameterId");
                uint tick = RequiredParameter(parameters, "value").GetUInt32();
                var parameter = package.Parameters.SingleOrDefault(item => item.Id == parameterId);
                if (parameter is null || !package.ParameterAvailable(parameter) || !parameter.Accepts(tick))
                    throw new ArgumentException("外观参数无效。");
                package.SelectedParameters[parameterId] = tick;
                break;
            case "model.setDriverHotkey":
                string driverId = RequiredText(parameters, "driverId");
                if (!package.Drivers.Any(item => item.Id == driverId)) throw new ArgumentException("外观驱动不存在。");
                string hotkey = ParseHotkey(RequiredParameter(parameters, "hotkey"));
                if (package.DriverHotkeyClash(driverId, hotkey) is not null)
                    throw new ArgumentException("快捷键已被其他外观驱动使用。");
                package.DriverHotkeys[driverId] = hotkey == "NONE" ? "" : hotkey;
                break;
        }
        await service.SaveAsync();
    }

    // Keep the UTF-8 command line compact even when paths contain non-ASCII characters.
    private static readonly JsonSerializerOptions PreviewJson = new()
    {
        Encoder = System.Text.Encodings.Web.JavaScriptEncoder.UnsafeRelaxedJsonEscaping
    };

    /// <summary>
    /// 跑一次 <c>BetterEndfieldNext.BemPreview.exe preview</c>，把场景数据写进调用方给的目录。
    /// 预览页面自己通过虚拟主机映射读这些文件，所以目录必须落在客户端能访问的地方。
    /// </summary>
    private async Task<JsonElement> PreviewPackageAsync(JsonElement? parameters, CancellationToken ct)
    {
        string installRoot = ConfigurationService.ResolveInstallRoot(_injectorPath);
        string outputDirectory = Path.GetFullPath(RequiredText(parameters, "outputDirectory"));
        string resource = OptionalText(parameters, "resource") ?? ""; // Empty selects the default resource.
        var service = new BemPackageService();
        service.UseInstallRoot(installRoot);
        service.Load();
        string packageId = RequiredText(parameters, "packageId");
        var package = service.Packages.SingleOrDefault(item => item.Id == packageId)
            ?? throw new ArgumentException("外观包不存在。");

        string selection = OptionalText(parameters, "options")
            ?? (package.IsComposable ? package.EncodedOptions() : package.SelectedAppearance);
        string parameterValues = OptionalText(parameters, "parameters") ?? package.RememberedParameters();

        // Only device capabilities come from the page. Paths stay between the WPF host and the native tool.
        using var gpu = JsonDocument.Parse(RequiredText(parameters, "gpu"));
        var caps = gpu.RootElement;
        var app = await ConfigurationService.LoadAppSettingsAsync();
        string gamePath = (app.GameExecutablePath ?? "").Trim().Trim('"');
        string gameRoot = RuntimePathDiscoveryService.IsGameExecutable(gamePath)
            ? Path.GetDirectoryName(Path.GetFullPath(gamePath)) ?? "" : "";
        string gameAssets = await ProvideGameModelAsync(
            package.TargetKind == "character" ? package.Character : "", gamePath, gameRoot, installRoot, ct);
        string capabilities = JsonSerializer.Serialize(new
        {
            bc7 = OptionalFlag(caps, "bc7"),
            astc = OptionalFlag(caps, "astc"),
            maxTextureSize = caps.TryGetProperty("maxTextureSize", out var size) && size.TryGetUInt32(out uint pixels) ? pixels : 0,
            desktop = true,
            textureCache = OptionalText(parameters, "textureCache") ?? "",
            gameAssets
        }, PreviewJson);

        var startInfo = new ProcessStartInfo(ResolvePreviewExecutable(installRoot))
        {
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            StandardOutputEncoding = System.Text.Encoding.UTF8,
            StandardErrorEncoding = System.Text.Encoding.UTF8
        };
        foreach (string value in new[]
                 {
                     "preview", "--package", package.File, "--output-dir", outputDirectory,
                     "--options", selection, "--parameters", parameterValues,
                     "--resource", resource, "--gpu", capabilities
                 })
        {
            startInfo.ArgumentList.Add(value);
        }

        ct.ThrowIfCancellationRequested();
        using var process = Process.Start(startInfo) ?? throw new InvalidOperationException("无法启动预览工具。");
        var stdout = process.StandardOutput.ReadToEndAsync(ct);
        var stderr = process.StandardError.ReadToEndAsync(ct);
        try
        {
            await process.WaitForExitAsync(ct);
        }
        catch (OperationCanceledException)
        {
            if (!process.HasExited)
            {
                try { process.Kill(entireProcessTree: true); }
                catch (InvalidOperationException) { }
            }
            await process.WaitForExitAsync(CancellationToken.None);
            throw;
        }
        string output = await stdout;
        string errors = await stderr;

        using var report = JsonDocument.Parse(string.IsNullOrWhiteSpace(output) ? "{}" : output);
        bool success = process.ExitCode == 0 &&
                       report.RootElement.TryGetProperty("success", out var ok) && ok.GetBoolean();
        if (!success)
        {
            string error = report.RootElement.TryGetProperty("error", out var failure) &&
                           failure.GetString() is { Length: > 0 } message
                ? message
                : (string.IsNullOrWhiteSpace(errors) ? "预览工具执行失败。" : errors);
            throw new InvalidDataException(error);
        }

        string scene = Path.Combine(outputDirectory, "scene.json");
        if (!File.Exists(scene)) throw new InvalidDataException("预览工具没有产出场景描述。");
        using var sceneDocument = JsonDocument.Parse(await File.ReadAllTextAsync(scene, ct));
        return DesktopResult(new
        {
            selection = sceneDocument.RootElement.TryGetProperty("selection", out var sceneSelection)
                ? sceneSelection.GetString() ?? "" : "",
            parameters = sceneDocument.RootElement.TryGetProperty("parameters", out var sceneParameters)
                ? sceneParameters.GetString() ?? "" : "",
            packagePath = package.File,
            gameAssets
        });
    }

    private static string ResolveNativePreviewExtractor(string installRoot)
    {
        string? fromEnvironment = Environment.GetEnvironmentVariable("BE_NATIVE_PREVIEW");
        foreach (string candidate in new[]
                 {
                     fromEnvironment ?? "",
                     Path.Combine(installRoot, "tools", "BemPreview", "NativePreview", "BetterEndfield.NativePreview.exe"),
                     Path.Combine(AppContext.BaseDirectory, "tools", "BemPreview", "NativePreview", "BetterEndfield.NativePreview.exe"),
                     Path.Combine(AppContext.BaseDirectory, "tools", "CustomModel", "NativePreview", "bin", "Release", "net10.0-windows", "BetterEndfield.NativePreview.exe")
                 })
        {
            if (!string.IsNullOrWhiteSpace(candidate) && File.Exists(candidate)) return candidate;
        }
        return "";
    }

    /// <summary>
    /// Exports a self-contained glTF for the target character's UI prefab. The
    /// source is the configured Windows game, or an Android device reached by
    /// ADB when no PC installation is available. Returns the private cache root
    /// for the extracted GLB, or an empty string for a BEM-only scene.
    /// </summary>
    private async Task<string> ProvideGameModelAsync(string character, string gamePath, string gameRoot,
                                                     string installRoot, CancellationToken ct)
    {
        if (!System.Text.RegularExpressions.Regex.IsMatch(character, @"\Achr_[0-9]{4}_[a-z0-9_]+\z")) return "";
        string extractor = ResolveNativePreviewExtractor(installRoot);
        if (extractor.Length == 0) return "";

        bool windows = !string.IsNullOrWhiteSpace(gameRoot) &&
                       Directory.Exists(Path.Combine(gameRoot, "Endfield_Data"));
        string adb = Environment.GetEnvironmentVariable("BE_PREVIEW_ADB") ?? "";
        string androidPackage = Environment.GetEnvironmentVariable("BE_PREVIEW_PACKAGE") ?? "com.hypergryph.endfield";
        string androidSerial = Environment.GetEnvironmentVariable("BE_PREVIEW_SERIAL") ?? "";
        bool android = !windows && (Environment.GetEnvironmentVariable("BE_PREVIEW_ANDROID") == "1" || adb.Length > 0 ||
            File.Exists(Path.Combine(installRoot, "tools", "android-toolchain", "sdk", "platform-tools", "adb.exe")));
        if (!windows && !android) return "";
        if (android)
        {
            if (adb.Length == 0)
            {
                foreach (string candidate in new[]
                         {
                             Path.Combine(installRoot, "tools", "android-toolchain", "sdk", "platform-tools", "adb.exe"),
                             Path.Combine(AppContext.BaseDirectory, "tools", "android-toolchain", "sdk", "platform-tools", "adb.exe")
                         })
                    if (File.Exists(candidate)) { adb = candidate; break; }
            }
            if (adb.Length == 0 || !File.Exists(adb)) return "";
        }

        string stamp = "android-" + androidPackage;
        if (windows)
        {
            var exe = new FileInfo(gamePath);
            string identity = gameRoot.ToLowerInvariant() + "|" + (exe.Exists ? exe.Length + "|" + exe.LastWriteTimeUtc.Ticks : "");
            byte[] hash = System.Security.Cryptography.SHA256.HashData(System.Text.Encoding.UTF8.GetBytes(identity));
            stamp = "windows-" + Convert.ToHexString(hash.AsSpan(0, 6)).ToLowerInvariant();
        }
        string cacheRoot = Path.Combine(ConfigurationService.SettingsDirectory, "NativePreview", "Models");
        string root = Path.Combine(cacheRoot, stamp + "-" + character);
        string modelFile = Path.Combine(root, "models", character + ".glb");
        if (File.Exists(modelFile) && new FileInfo(modelFile).Length > 24) return root;

        await NativePreviewExtractGate.WaitAsync(ct);
        try
        {
            if (File.Exists(modelFile) && new FileInfo(modelFile).Length > 24) return root;
            Directory.CreateDirectory(Path.GetDirectoryName(modelFile)!);
            string temporary = modelFile + ".tmp-" + Guid.NewGuid().ToString("N");
            var startInfo = new ProcessStartInfo(extractor)
            {
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                StandardOutputEncoding = System.Text.Encoding.UTF8,
                StandardErrorEncoding = System.Text.Encoding.UTF8
            };
            foreach (string value in new[] { "--export-glb", character, "--output-glb", temporary })
                startInfo.ArgumentList.Add(value);
            if (windows)
            {
                startInfo.ArgumentList.Add("--game"); startInfo.ArgumentList.Add(gameRoot);
            }
            else
            {
                foreach (string value in new[] { "--android", "--adb", adb, "--package", androidPackage })
                    startInfo.ArgumentList.Add(value);
                if (androidSerial.Length > 0) { startInfo.ArgumentList.Add("--serial"); startInfo.ArgumentList.Add(androidSerial); }
                if (Environment.GetEnvironmentVariable("BE_PREVIEW_ADB_ROOT") == "1") startInfo.ArgumentList.Add("--adb-root");
            }
            try
            {
                using var process = Process.Start(startInfo) ?? throw new InvalidOperationException("Cannot start native preview extractor.");
                var stdout = process.StandardOutput.ReadToEndAsync(ct);
                var stderr = process.StandardError.ReadToEndAsync(ct);
                await process.WaitForExitAsync(ct);
                string output = await stdout;
                string errors = await stderr;
                if (process.ExitCode == 0 && File.Exists(temporary) && new FileInfo(temporary).Length > 24)
                {
                    File.Move(temporary, modelFile, true);
                    return root;
                }
                Trace.TraceWarning("Native preview extraction failed: " + (string.IsNullOrWhiteSpace(errors) ? output : errors));
            }
            catch (OperationCanceledException)
            {
                throw;
            }
            catch (Exception error) when (error is IOException or InvalidOperationException or UnauthorizedAccessException
                or System.ComponentModel.Win32Exception)
            {
                Trace.TraceWarning("Native preview extraction failed: " + error.Message);
            }
            finally
            {
                try { if (File.Exists(temporary)) File.Delete(temporary); } catch (IOException) { }
            }
        }
        finally
        {
            NativePreviewExtractGate.Release();
        }
        return "";
    }

    private static string ResolvePreviewExecutable(string installRoot)
    {
        foreach (string root in new[] { installRoot, AppContext.BaseDirectory, Path.GetDirectoryName(Environment.ProcessPath) ?? "" }
                 .Distinct(StringComparer.OrdinalIgnoreCase))
        {
            if (string.IsNullOrWhiteSpace(root)) continue;
            string file = Path.Combine(root, "tools", "BemPreview", "BetterEndfieldNext.BemPreview.exe");
            if (File.Exists(file)) return file;
        }
        throw new FileNotFoundException("缺少模型预览工具（tools/BemPreview/BetterEndfieldNext.BemPreview.exe），请使用完整 PC 构建。");
    }

    private async Task<JsonElement> SavePreviewAsync(JsonElement? parameters, CancellationToken ct)
    {
        await _libraryGate.WaitAsync(ct);
        try
        {
            var service = new BemPackageService();
            service.UseInstallRoot(ConfigurationService.ResolveInstallRoot(_injectorPath));
            service.Load();
            string id = RequiredText(parameters, "packageId");
            var package = service.Packages.SingleOrDefault(item => item.Id == id)
                ?? throw new ArgumentException("外观包不存在。");
            string selection = RequiredParameter(parameters, "selection").GetString() ?? "";
            string ticks = RequiredParameter(parameters, "parameters").GetString() ?? "";
            if (OptionalText(parameters, "path") is string path &&
                (path != package.File || RequiredParameter(parameters, "lastWrite").GetInt64() != File.GetLastWriteTimeUtc(path).Ticks))
                throw new IOException("源包已更新，请重新打开预览。");
            var draft = BemPackageService.ReadMetadata(package.File, service.SkipValidation);
            if (package.IsComposable) draft.RestoreOptions(selection);
            else if (!package.Appearances.Any(item => item.Id == selection))
                throw new ArgumentException("外观不存在。");
            if (draft.RestoreParameters(ticks)) throw new ArgumentException("外观参数无效。");
            await service.SavePreviewAsync(package, selection, ticks);
            return DesktopResult(new { ok = true });
        }
        finally { _libraryGate.Release(); }
    }

    private static string CombatDirectory => Path.Combine(ConfigurationService.SettingsDirectory, "combat-sessions");

    private static string GetCombatRecordPath(JsonElement? parameters)
    {
        string id = RequiredText(parameters, "id");
        if (id.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 ||
            !id.StartsWith("combat-", StringComparison.OrdinalIgnoreCase) ||
            !id.EndsWith(".json", StringComparison.OrdinalIgnoreCase))
            throw new ArgumentException("无效的战斗记录编号。");
        string path = Path.Combine(CombatDirectory, id);
        if (!File.Exists(path) || (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
            throw new ArgumentException("战斗记录不存在或指向外部文件。");
        return path;
    }

    private static JsonElement RequiredParameter(JsonElement? parameters, string key) =>
        parameters is { ValueKind: JsonValueKind.Object } value && value.TryGetProperty(key, out var field)
            ? field : throw new ArgumentException($"Missing RPC parameter: {key}");

    private static bool OptionalFlag(JsonElement? parameters, string key) =>
        parameters is { ValueKind: JsonValueKind.Object } value &&
        value.TryGetProperty(key, out var field) && field.GetBoolean();

    private static string RequiredText(JsonElement? parameters, string key) =>
        RequiredParameter(parameters, key) is { ValueKind: JsonValueKind.String } field &&
        field.GetString() is { Length: > 0 } value ? value : throw new ArgumentException($"Invalid RPC parameter: {key}");

    private static string? OptionalText(JsonElement? parameters, string key) =>
        parameters is { ValueKind: JsonValueKind.Object } value && value.TryGetProperty(key, out var field) &&
        field.ValueKind == JsonValueKind.String ? field.GetString() : null;

    private static JsonElement DesktopResult<T>(T result) => JsonSerializer.SerializeToElement(result, DesktopJson);

    /// <summary>与 WinUI3 的 <c>DescribeArchitecture</c> 一致。</summary>
    private static string DescribeGpuArchitecture(GpuArchitecture architecture) => architecture switch
    {
        GpuArchitecture.AmdRdna4 => "RDNA4",
        GpuArchitecture.AmdRdna3 => "RDNA3",
        GpuArchitecture.AmdRdna2 => "RDNA2",
        GpuArchitecture.AmdRdna1 => "RDNA1",
        GpuArchitecture.AmdPreRdna => "RDNA 之前",
        GpuArchitecture.IntelArc => "Intel Arc",
        GpuArchitecture.Nvidia => "NVIDIA",
        _ => "未知"
    };

    private delegate bool EnumWindowsCallback(nint handle, nint state);

    [DllImport("user32.dll")]
    private static extern bool EnumWindows(EnumWindowsCallback callback, nint state);

    [DllImport("user32.dll")]
    private static extern bool IsWindowVisible(nint handle);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int GetWindowText(nint handle, System.Text.StringBuilder text, int count);

    [DllImport("user32.dll")]
    private static extern uint GetWindowThreadProcessId(nint handle, out uint process);

    private async Task<JsonElement> ManageVoicePacksAsync(string method, JsonElement? parameters, CancellationToken ct)
    {
        await _voiceGate.WaitAsync(ct);
        try
        {
            bool cleanupPending = false;
            if (method != "voice.listPacks")
            {
                (AppSettings App, ModConfiguration Mod)? saved = null;
                using var lease = VoicePublication.Acquire(ConfigurationService.SettingsDirectory, ".voice-packs.lock");
                async Task SaveAsync(bool enabled)
                {
                    await _configurationGate.WaitAsync(ct);
                    try
                    {
                        var app = await ConfigurationService.LoadAppSettingsAsync();
                        var mod = await ConfigurationService.LoadModConfigurationAsync(_injectorPath);
                        if (enabled != mod.VoiceCustomReplacementsEnabled)
                        {
                            mod.VoiceCustomReplacementsEnabled = enabled;
                            await ConfigurationService.SaveModConfigurationAsync(_injectorPath, app, mod);
                        }
                        saved = (app, mod);
                    }
                    finally { _configurationGate.Release(); }
                }
                switch (method)
                {
                    case "voice.importPack":
                        cleanupPending = await VoiceReplacementPackageService.ImportAsync(RequiredText(parameters, "path"), ct, SaveAsync);
                        break;
                    case "voice.removePack":
                        cleanupPending = await VoiceReplacementPackageService.RemoveAsync(RequiredText(parameters, "id"), ct, SaveAsync);
                        break;
                    case "voice.setPackEnabled":
                        await VoiceReplacementPackageService.ChangeAsync(RequiredText(parameters, "id"),
                            RequiredParameter(parameters, "enabled").GetBoolean(), 0, ct, SaveAsync);
                        break;
                    case "voice.movePack":
                        await VoiceReplacementPackageService.ChangeAsync(RequiredText(parameters, "id"),
                            null, RequiredParameter(parameters, "shift").GetInt32(), ct, SaveAsync);
                        break;
                }
                // A notification failure after INI publication must never roll
                // back the pack and catalog independently from the saved flag.
                if (saved is { } state)
                {
                    EmitConfigChanged("mod.VoiceCustomReplacementsEnabled");
                    EmitModuleStateChanged(state.App, state.Mod, await ConfigurationService.LoadDisplayConfigurationAsync());
                }
            }
            return DesktopResult(new { packs = VoiceReplacementPackageService.List(), cleanupPending });
        }
        finally { _voiceGate.Release(); }
    }

    private static IEnumerable<VoiceCatalogRequest> VoiceRequests(ModConfiguration mod, string previousRules)
    {
        if (!mod.VoiceRouterEnabled) yield break;
        var previous = ModConfiguration.ParseVoiceRules(previousRules);
        foreach (var (speaker, language) in ModConfiguration.ParseVoiceRules(mod.VoiceLanguageRules))
        {
            if (language.Equals("FollowGlobal", StringComparison.OrdinalIgnoreCase)) continue;
            string? id = speaker == "*" ? null : PresetOptions.CharacterNamesZh.Keys
                .Order(StringComparer.OrdinalIgnoreCase)
                .FirstOrDefault(key => key.Equals(speaker, StringComparison.OrdinalIgnoreCase) ||
                    VoiceSpeakerAlias(key).Equals(speaker, StringComparison.OrdinalIgnoreCase));
            if (id == null && speaker != "*")
            {
                // Old or newer catalogs may name speakers missing from this build.
                if (previous.TryGetValue(speaker, out var saved) && saved == language) continue;
                throw new ArgumentException($"角色“{speaker}”不在当前语音映射清单中。");
            }
            yield return new VoiceCatalogRequest(speaker, id, language);
        }
    }

    private static string VoiceSpeakerAlias(string characterId)
    {
        if (characterId.StartsWith("chr_", StringComparison.OrdinalIgnoreCase))
        {
            int separator = characterId.IndexOf('_', 4);
            if (separator >= 0 && separator + 1 < characterId.Length)
            {
                return characterId[(separator + 1)..];
            }
        }
        return characterId;
    }
}
