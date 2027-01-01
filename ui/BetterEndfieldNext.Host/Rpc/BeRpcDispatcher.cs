using System.Text.Json;
using BetterEndfieldNext.Core.Schema;
using BetterEndfieldNext.Core.Serialization;
using BetterEndfieldNext.Core.Models;
using BetterEndfieldNext.Core.Services;

namespace BetterEndfieldNext.Host.Rpc;

internal sealed class RpcSession
{
    public int OutlineSlot { get; set; }
    public SteamReplacementPlan? SteamReplacement { get; set; }
    public CombatHistoryService.History? History { get; set; }
    public string? HistoryCursor { get; set; }
    public int HistoryOffset { get; set; }
}

public sealed partial class BeRpcDispatcher
{
    internal Task ResourcesReady { get; init; } = Task.CompletedTask;
    private readonly GachaSessionClient _gachaSessions = new();
    private readonly GachaApiClient _gachaApi = new();
    private readonly GachaRecordStore _gachaStore;
    private (string? Uid, string? Channel, string? Region) _resumeAccount;
    private Dictionary<string, string> _resumePages = [];
    private readonly Action _requestShutdown;
    private readonly SemaphoreSlim _configurationGate = new(1, 1);
    private readonly SemaphoreSlim _voiceGate = new(1, 1);
    private readonly SemaphoreSlim _gachaGate = new(1, 1);

    public event Action<RpcNotification>? NotificationProduced;

    private readonly string _injectorPath;

    public BeRpcDispatcher(Action requestShutdown, string? installRoot = null)
    {
        _requestShutdown = requestShutdown;
        _gachaStore = Environment.GetEnvironmentVariable("BE_HUD_SETTINGS_ROOT") is { Length: > 0 }
            ? new GachaRecordStore(ConfigurationService.SettingsDirectory, ConfigurationService.SettingsDirectory)
            : new GachaRecordStore();
        _injectorPath = installRoot is null ? RuntimePathDiscoveryService.BundledInjectorPath
            : Path.Combine(Path.GetFullPath(installRoot), "loaders", "BetterEndfieldNext.Injector.exe");
    }

    internal async Task<RpcResponse> DispatchAsync(RpcRequest req, RpcSession session, CancellationToken ct)
    {
        try
        {
            if (req.Method is "actions.listPresets" or "actions.selectPreset" or "schema.getPage" or
                "resources.getStatus" or "assets.getIcon" or "combat.list" or "combat.listPage" or "combat.analyze" ||
                req.Method.StartsWith("voice.", StringComparison.Ordinal))
                await ResourcesReady.WaitAsync(ct);
            JsonElement result = req.Method switch
            {
                "system.ping" => JsonSerializer.SerializeToElement(new PingResultDto(true, Environment.ProcessId), BeJsonContext.Default.PingResultDto),
                "system.shutdown" => HandleShutdown(),
                "system.getCapabilities" => GetCapabilities(),
                "app.bootstrap" => await HandleBootstrapAsync(ct),
                "schema.getPage" => await HandleGetPageAsync(req.Params, session, ct),
                "config.get" => await GetConfigurationAsync(ct),
                "config.getDefaults" => JsonSerializer.SerializeToElement(
                    new ConfigurationSnapshotDto(new AppSettings { AutoUpdateResources = true }, ModConfiguration.CreateDefaults(), new DisplayConfiguration()),
                    BeJsonContext.Default.ConfigurationSnapshotDto),
                "config.patch" => await HandleConfigPatchAsync(req.Params, session, ct),
                "action.run" => await HandleActionAsync(req.Params, ct),
                "gacha.sync" => await HandleGachaSyncAsync(req.Params, ct),
                "gacha.getSummary" => await HandleGachaSummaryAsync(ct),
                "gacha.getRecords" => await GetGachaRecordsAsync(ct),
                "gacha.webSnapshot" => await GetGachaWebSnapshotAsync(ct),
                _ => await DispatchDesktopAsync(req, session, ct)
            };
            return new RpcResponse { Id = req.Id, Result = result };
        }
        catch (KeyNotFoundException ex)
        {
            return new RpcResponse { Id = req.Id, Error = new RpcError { Code = -32601, Message = ex.Message } };
        }
        catch (ArgumentException ex)
        {
            return new RpcResponse { Id = req.Id, Error = new RpcError { Code = -32602, Message = ex.Message } };
        }
        catch (Exception ex)
        {
            return new RpcResponse { Id = req.Id, Error = new RpcError
            {
                Code = -32000, Message = ex.Message,
                Data = ex is XInputNotReadyException ? JsonSerializer.SerializeToElement("xinput_not_ready") : null
            } };
        }
    }

    private JsonElement HandleShutdown()
    {
        _ = Task.Run(async () => { await Task.Delay(150); _requestShutdown(); });
        return JsonSerializer.SerializeToElement(new OkResultDto(true), BeJsonContext.Default.OkResultDto);
    }

    private static void ApplyLanguage(AppSettings app)
    {
        var localization = LocalizationService.Instance;
        if (SettingsFile.Unreadable(app) || localization.ConfiguredLanguage == app.Language) return;
        localization.ApplyLanguage(app.Language);
        PresetOptions.RefreshCharacterDisplayNames();
    }

    private async Task<JsonElement> HandleBootstrapAsync(CancellationToken ct)
    {
        await _configurationGate.WaitAsync(ct);
        AppSettings app;
        ModConfiguration mod;
        DisplayConfiguration display;
        try
        {
            app = await ConfigurationService.LoadAppSettingsAsync();
            ApplyLanguage(app);
            mod = await ReadModSnapshotAsync();
            display = await ConfigurationService.LoadDisplayConfigurationAsync();
        }
        finally { _configurationGate.Release(); }

        var dto = new AppBootstrapDto
        {
            GameExecutablePath = app.GameExecutablePath,
            GamePathValid = File.Exists(app.GameExecutablePath),
            LoaderMode = app.LoaderMode,
            Language = app.Language,
            AutoCheckUpdates = app.AutoCheckUpdates,
            AutoUpdateResources = app.AutoUpdateResources ?? app.AutoCheckUpdates,
            ActiveFeatures = BePageSchemaBuilder.BuildActiveFeatureCards(app, mod, display)
        };
        return JsonSerializer.SerializeToElement(dto, BeJsonContext.Default.AppBootstrapDto);
    }

    private async Task<ModConfiguration> ReadModSnapshotAsync()
    {
        try { return await ConfigurationService.LoadModConfigurationAsync(_injectorPath); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or System.Text.DecoderFallbackException)
        {
            System.Diagnostics.Trace.TraceWarning("原生配置暂不可用：{0}", error.Message);
            return ModConfiguration.CreateDefaults();
        }
    }

    private async Task<JsonElement> GetConfigurationAsync(CancellationToken ct)
    {
        await _configurationGate.WaitAsync(ct);
        try
        {
            var snapshot = new ConfigurationSnapshotDto(
                await ConfigurationService.LoadAppSettingsAsync(),
                await ReadModSnapshotAsync(),
                await ConfigurationService.LoadDisplayConfigurationAsync());
            return JsonSerializer.SerializeToElement(snapshot, BeJsonContext.Default.ConfigurationSnapshotDto);
        }
        finally
        {
            _configurationGate.Release();
        }
    }

    private async Task<JsonElement> GetGachaRecordsAsync(CancellationToken ct)
    {
        await _gachaGate.WaitAsync(ct);
        try
        {
            var snapshot = new GachaRecordsDto(await _gachaStore.LoadAsync(), await _gachaStore.LoadPoolInfosAsync());
            return JsonSerializer.SerializeToElement(snapshot, BeJsonContext.Default.GachaRecordsDto);
        }
        finally
        {
            _gachaGate.Release();
        }
    }

    /// <summary>
    /// WPF 本地寻访统计。旧导出文件可能缺少卡池信息，按 WinUI 的内置目录补全，不改写原始记录。
    /// </summary>
    // Metadata is enriched only on this transient copy, never written to the
    // raw user history. HUD and desktop snapshots use the same rules.
    private async Task<(List<GachaRecord>, Dictionary<string, GachaPoolInfo>)> ReadGachaForStatisticsAsync()
    {
        var records = await _gachaStore.LoadAsync();
        var poolInfos = GachaStaticPoolCatalog.Entries.ToDictionary(x => x.PoolId, StringComparer.Ordinal);
        foreach (var (id, cached) in await _gachaStore.LoadPoolInfosAsync())
        {
            if (!poolInfos.TryGetValue(id, out var known))
            {
                poolInfos[id] = cached;
                continue;
            }
            var category = string.IsNullOrWhiteSpace(cached.Category) || cached.Category == "其他"
                ? known.Category : cached.Category;
            poolInfos[id] = new GachaPoolInfo
            {
                PoolId = id,
                PoolType = string.IsNullOrWhiteSpace(cached.PoolType) ? known.PoolType : cached.PoolType,
                PoolName = string.IsNullOrWhiteSpace(cached.PoolName) ? known.PoolName : cached.PoolName,
                Category = category,
                CategoryId = string.IsNullOrWhiteSpace(cached.CategoryId) || cached.CategoryId == GachaCategoryKeys.Other
                    ? GachaCategoryKeys.FromLabel(category) : cached.CategoryId,
                UpIds = cached.UpIds is { Count: > 0 } ? cached.UpIds : known.UpIds,
                PityCarryGroup = cached.PityCarryGroup ?? known.PityCarryGroup
            };
        }
        foreach (var record in records)
        {
            poolInfos.TryGetValue(record.PoolId ?? "", out var info);
            if (string.IsNullOrWhiteSpace(record.PoolName) || record.PoolName == "未知卡池")
                record.PoolName = string.IsNullOrWhiteSpace(info?.PoolName) ? null : info.PoolName;
            if (string.IsNullOrWhiteSpace(record.PoolType))
                record.PoolType = GachaCategoryKeys.Resolve(info, record.PoolCategory) switch
                {
                    GachaCategoryKeys.Limited => GachaPoolRules.Special,
                    GachaCategoryKeys.Festival => GachaPoolRules.Joint,
                    GachaCategoryKeys.Standard => GachaPoolRules.Standard,
                    GachaCategoryKeys.Beginner => GachaPoolRules.Beginner,
                    GachaCategoryKeys.Weapon => "weapon",
                    _ => record.PoolType
                };
            if (string.IsNullOrWhiteSpace(record.PoolCategory))
                record.PoolCategory = record.PoolType switch
                {
                    GachaPoolRules.Special => "限定",
                    GachaPoolRules.Joint => "庆典",
                    GachaPoolRules.Standard => "常驻",
                    GachaPoolRules.Beginner => "新手",
                    "weapon" => "武器",
                    _ => "其他"
                };
        }
        return (records, poolInfos);
    }

    private async Task<JsonElement> GetGachaWebSnapshotAsync(CancellationToken ct)
    {
        await _gachaGate.WaitAsync(ct);
        try
        {
            var (records, poolInfos) = await ReadGachaForStatisticsAsync();
            var snapshot = GachaWebSnapshotBuilder.Build(records, poolInfos);
            return JsonSerializer.SerializeToElement(snapshot, new JsonSerializerOptions(JsonSerializerDefaults.Web)
            {
                DefaultIgnoreCondition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull
            });
        }
        finally
        {
            _gachaGate.Release();
        }
    }

    private async Task<JsonElement> HandleGetPageAsync(JsonElement? parameters, RpcSession session, CancellationToken ct)
    {
        string moduleId = parameters?.TryGetProperty("moduleId", out JsonElement el) == true
            ? el.GetString() ?? "settings"
            : "settings";

        AppSettings app = await ConfigurationService.LoadAppSettingsAsync();
        ModConfiguration mod = await ConfigurationService.LoadModConfigurationAsync(_injectorPath);
        DisplayConfiguration display = await ConfigurationService.LoadDisplayConfigurationAsync();

        HudPageSchema schema = BePageSchemaBuilder.BuildPage(moduleId, app, mod, display, session.OutlineSlot);
        if (schema.ModuleId == "gacha")
            await AddGachaPoolsAsync(schema, ct);
        if (schema.ModuleId == "camera")
            AddMmdWorks(schema, mod.FreeCameraExtras.MmdWork);
        return JsonSerializer.SerializeToElement(schema, BeJsonContext.Default.HudPageSchema);
    }

    private static void AddMmdWorks(HudPageSchema page, string selected)
    {
        HudSectionSchema section = page.Tabs.SelectMany(tab => tab.Sections)
            .Single(section => section.Fields.Any(field => field.ActionId == "mmd.openFolder"));
        var works = MmdLibraryService.List();
        section.Fields.Insert(0, new HudFieldSchema
        {
            Key = "mod.FreeCameraExtras.MmdWork",
            Label = "使用作品",
            Type = "dropdown",
            Value = JsonSerializer.SerializeToElement(selected),
            Options = [new() { Value = "", Label = "无" }, ..works.Select(work =>
                new HudOptionSchema { Value = work.Folder, Label = work.Name })]
        });
    }

    private async Task AddGachaPoolsAsync(HudPageSchema page, CancellationToken ct)
    {
        IReadOnlyList<GachaPoolStatistics> stats;
        await _gachaGate.WaitAsync(ct);
        try
        {
            var (records, pools) = await ReadGachaForStatisticsAsync();
            stats = GachaStatisticsCalculator.GroupByPool(records, pools);
        }
        finally { _gachaGate.Release(); }
        var icons = new Dictionary<string, string?>(StringComparer.OrdinalIgnoreCase);
        int imageBudget = 7 * 1024 * 1024;
        foreach (var pool in stats)
        {
            ct.ThrowIfCancellationRequested();
            var section = new HudSectionSchema
            {
                Id = $"gacha-pool-{page.Tabs[0].Sections.Count}",
                Title = pool.PoolName,
                Collapsible = true,
                CollapsedByDefault = true
            };
            section.Fields.AddRange([
                Readout("总寻访", pool.TotalPulls),
                Readout("计入保底", pool.PaidPulls),
                Readout("免费寻访", pool.FreePulls),
                Readout("当前垫抽", pool.CurrentPity),
                Readout("六星", pool.SixStarCount),
                Readout("UP", pool.UpCount),
                Readout("非 UP", pool.OffRateCount),
                Readout("UP 未知", pool.SixStarCount - pool.UpCount - pool.OffRateCount)
            ]);
            foreach (var star in pool.SixStars.Concat(pool.FreeSixStars))
            {
                string? image = null;
                if (star.ItemId is { Length: > 0 } id)
                {
                    if (!icons.TryGetValue(id, out image))
                        icons[id] = image = LoadGachaIcon(id);
                    if (image is not null && image.Length <= imageBudget)
                        imageBudget -= image.Length;
                    else
                        image = null;
                }
                section.Fields.Add(new HudFieldSchema
                {
                    Label = star.Name + (!star.IsUpKnown ? " · UP 未知" : star.IsUp ? " · UP" : "") + (star.IsFree ? " · 免费" : ""),
                    Type = "bar",
                    Value = JsonSerializer.SerializeToElement(star.Pity),
                    Max = Math.Max(star.Pity, GachaPoolRules.For(pool.PoolType).SixStarHardPity ?? 80),
                    ImageBase64 = image
                });
            }
            page.Tabs[0].Sections.Add(section);
        }
    }

    private static HudFieldSchema Readout(string label, int value) => new()
    {
        Label = label, Type = "readout", Value = JsonSerializer.SerializeToElement(value)
    };

    private static string? LoadGachaIcon(string id)
    {
        string asset = id is "chr_0002_endminm" or "chr_0003_endminf" ? "chr_9000_endmin" : id;
        string folder = asset.StartsWith("chr_", StringComparison.OrdinalIgnoreCase) ? "avatars" : "items";
        using Stream? stream = GameResourceStore.OpenCore($"icons/{folder}/{asset}.png");
        if (stream is null || stream.Length is <= 0 or > 256 * 1024) return null;
        byte[] data = new byte[(int)stream.Length];
        stream.ReadExactly(data);
        return Convert.ToBase64String(data);
    }

    private async Task<JsonElement> HandleConfigPatchAsync(JsonElement? parameters, RpcSession session, CancellationToken ct)
    {
        if (parameters is null) throw new ArgumentException("Missing params for config.patch");
        string key = parameters.Value.GetProperty("key").GetString() ?? "";
        JsonElement value = parameters.Value.GetProperty("value");
        if (key is "mod.VoiceRouterEnabled" or "mod.VoiceLanguageRules")
            return await PrepareVoicePatchAsync(key, value, ct);

        await _configurationGate.WaitAsync(ct);
        try
        {
            int slot = parameters.Value.TryGetProperty("slot", out JsonElement requestedSlot)
                ? requestedSlot.GetInt32() : session.OutlineSlot;
            if (slot is < 0 or > 3) throw new ArgumentException("无效的描边槽位。");
            for (int attempt = 0; ; attempt++)
            {
                try { return await ApplyConfigPatchAsync(key, value, session, slot); }
                catch (SettingsChangedException) when (attempt < 2) { }
            }
        }
        finally
        {
            _configurationGate.Release();
        }
    }

    private async Task<JsonElement> PrepareVoicePatchAsync(string key, JsonElement value, CancellationToken ct)
    {
        await ResourcesReady.WaitAsync(ct);
        await _voiceGate.WaitAsync(ct);
        try
        {
            var app = await ConfigurationService.LoadAppSettingsAsync();
            var draft = await ConfigurationService.LoadModConfigurationAsync(_injectorPath);
            var baseline = (draft.VoiceRouterEnabled, draft.VoiceLanguageRules, draft.UnrecognizedVoiceRules);
            ApplyKnownPatch(key, value, app, draft, new DisplayConfiguration(), 0);
            using var prepared = await VoiceCatalogService.PrepareAsync(app.GameExecutablePath, VoiceRequests(draft, baseline.VoiceLanguageRules).ToArray(), ct);

            await _configurationGate.WaitAsync(ct);
            try
            {
                var latest = await ConfigurationService.LoadAppSettingsAsync();
                var mod = await ConfigurationService.LoadModConfigurationAsync(_injectorPath);
                if (baseline != (mod.VoiceRouterEnabled, mod.VoiceLanguageRules, mod.UnrecognizedVoiceRules) ||
                    (prepared.FileNames.Count > 0 && !string.Equals(latest.GameExecutablePath, app.GameExecutablePath, StringComparison.OrdinalIgnoreCase)))
                    throw new IOException("配音设置或游戏路径已改变，请刷新后重试。");
                mod.VoiceRouterEnabled = draft.VoiceRouterEnabled;
                mod.LoadVoiceRules(draft.VoiceLanguageRules, draft.UnrecognizedVoiceRules);
                await VoiceCatalogService.CommitAsync(prepared, ct,
                    () => ConfigurationService.SaveModConfigurationAsync(_injectorPath, latest, mod));
                EmitConfigChanged(key);
                EmitModuleStateChanged(latest, mod, await ConfigurationService.LoadDisplayConfigurationAsync());
                if (key == "mod.VoiceLanguageRules" && value.ValueKind == JsonValueKind.Object)
                    return DesktopResult(new { ok = true, key, mod.VoiceLanguageRules, mod.UnrecognizedVoiceRules });
                return JsonSerializer.SerializeToElement(new OkResultDto(true, Key: key), BeJsonContext.Default.OkResultDto);
            }
            finally { _configurationGate.Release(); }
        }
        finally { _voiceGate.Release(); }
    }

    private async Task<JsonElement> ApplyConfigPatchAsync(string key, JsonElement value, RpcSession session, int outlineSlot)
    {
        const string loggingPrefix = "mod.Logging.";
        if (key.StartsWith(loggingPrefix, StringComparison.Ordinal))
        {
            if (value.ValueKind != JsonValueKind.String) throw new ArgumentException("无效的日志设置");
            await ConfigurationService.SaveLogSettingAsync(key[loggingPrefix.Length..], value.GetString()!);
            DiagnosticLogs.Reload();
            if (key == "mod.Logging.Clear") DiagnosticLogs.Flush();
            EmitConfigChanged(key);
            return JsonSerializer.SerializeToElement(new OkResultDto(true, Key: key), BeJsonContext.Default.OkResultDto);
        }
        if (key == "ui.OutlineActiveSlot")
        {
            if (!int.TryParse(value.GetString(), out int slot) || slot is < 0 or > 3)
                throw new ArgumentException("无效的描边槽位。");
            session.OutlineSlot = slot;
            return JsonSerializer.SerializeToElement(new OkResultDto(true, Key: key), BeJsonContext.Default.OkResultDto);
        }

        AppSettings app = await ConfigurationService.LoadAppSettingsAsync();
        string injectorPath = _injectorPath;
        bool writeMod = key.StartsWith("mod.", StringComparison.Ordinal);
        ModConfiguration mod = writeMod
            ? await ConfigurationService.LoadModConfigurationAsync(injectorPath)
            : await ReadModSnapshotAsync();
        DisplayConfiguration display = await ConfigurationService.LoadDisplayConfigurationAsync();

        bool saved = ApplyKnownPatch(key, value, app, mod, display, outlineSlot);
        if (!saved) throw new ArgumentException($"Unsupported config key: {key}");
        if (key == "app.LoaderMode" && !string.Equals(app.LoaderMode, "xinput", StringComparison.OrdinalIgnoreCase)
            && (await XInputDeploymentService.InspectAsync(app.GameExecutablePath, injectorPath)).LocksLoaderMode)
            throw new InvalidOperationException("请先卸载 XInput 自启动，再切换加载方式。");
        if (key is "mod.MobileUiEnabled" or "mod.HideUidEnabled" or "mod.HideHudEnabled")
            mod.UiEnhancementEnabled = mod.MobileUiEnabled || mod.HideUidEnabled || mod.HideHudEnabled;

        if (key is "mod.ModelReplacementEnabled" or "mod.OriginalTitleGender")
            mod.ValidateReplacement();
        bool loopEdit = key is "mod.UseCrossfade" or "mod.LoopRegion" or "mod.LoopStart" or "mod.LoopEnd" or "mod.CrossfadeDuration";
        if (loopEdit) mod.ValidateCrossfade();
        if (key is "mod.MediaScreen.Hotkey" or "mod.MediaScreen.PauseHotkey" or "mod.MediaScreen.ControlHotkey" or
            "mod.MediaScreen.Enabled" or "mod.MediaScreen.Source")
            mod.MediaScreen.ValidateBindings();
        // Validate the bounded native section on edits or activation. A
        // hand-authored overlong list must not prevent disabling the screen
        // or updating an unrelated module.
        if (key.StartsWith("mod.MediaScreen.", StringComparison.Ordinal) &&
            (mod.MediaScreen.Enabled || key is "mod.MediaScreen.SourcePath" or "mod.MediaScreen.ImagePaths" or "mod.MediaScreen.TargetObject"))
            mod.MediaScreen.ValidateCapacity();
        if ((key is "mod.MediaScreen.Enabled" or "mod.MediaScreen.Source") && mod.MediaScreen.Enabled)
        {
            mod.MediaScreen.SetResolution(mod.MediaScreen.Width, mod.MediaScreen.Height);
            if (mod.MediaScreen.Source == "slideshow") mod.MediaScreen.SetImages(mod.MediaScreen.ImagePaths);
        }

        if (writeMod)
            await ConfigurationService.SaveModConfigurationAsync(injectorPath, app, mod);
        string? warning = null;
        if (key.StartsWith("app.", StringComparison.Ordinal))
        {
            await ConfigurationService.SaveAppSettingsAsync(app, linkGacha: key == "app.GachaEnabled");
            if (key == "app.Language")
            {
                ApplyLanguage(app);
                try { await ConfigurationService.SaveLauncherLanguageAsync(app.Language); }
                catch (Exception error) when (error is IOException or UnauthorizedAccessException or System.Text.DecoderFallbackException)
                {
                    warning = "language_sync_pending";
                }
            }
        }
        if (key.StartsWith("display.", StringComparison.Ordinal))
            await ConfigurationService.SaveDisplayConfigurationAsync(display);

        EmitToast(warning is null ? "配置已保存" : "语言已保存，游戏内语言将在下次保存功能配置时同步。");
        EmitModuleStateChanged(app, mod, display);
        EmitConfigChanged(key);
        if (loopEdit)
            return DesktopResult(new { ok = true, key, mod.LoopStart, mod.LoopEnd, mod.CrossfadeDuration });
        return JsonSerializer.SerializeToElement(new OkResultDto(true, Key: key, Warning: warning), BeJsonContext.Default.OkResultDto);
    }

    // Called under _configurationGate. An installed proxy loads even if an older
    // configuration still says "none" or "injector".
    private async Task SyncXInputModeAsync(AppSettings app, XInputDeploymentStatus status)
    {
        if (!status.LocksLoaderMode || app.LoaderMode == "xinput") return;
        app.LoaderMode = "xinput";
        await ConfigurationService.SaveAppSettingsAsync(app);
        EmitConfigChanged("app.LoaderMode");
    }

    private void EmitConfigChanged(string key)
    {
        if (key.StartsWith("mod.MediaScreen.", StringComparison.Ordinal) && _mediaChanged.CurrentCount == 0)
            _mediaChanged.Release();
        NotificationProduced?.Invoke(new RpcNotification
        {
            Method = "event.configChanged",
            Params = JsonSerializer.SerializeToElement(new ConfigChangedEventDto(key), BeJsonContext.Default.ConfigChangedEventDto)
        });
    }

    private async Task<JsonElement> HandleActionAsync(JsonElement? parameters, CancellationToken ct)
    {
        await _configurationGate.WaitAsync(ct);
        try
        {
            return await RunActionAsync(parameters, ct);
        }
        finally
        {
            _configurationGate.Release();
        }
    }

    private async Task<JsonElement> RunActionAsync(JsonElement? parameters, CancellationToken ct)
    {
        string actionId = parameters?.TryGetProperty("actionId", out JsonElement el) == true
            ? el.GetString() ?? ""
            : "";

        AppSettings app = await ConfigurationService.LoadAppSettingsAsync();
        string injectorPath = _injectorPath;

        switch (actionId)
        {
            case "display.install":
                await OptiScalerDeploymentService.InstallAsync(app.GameExecutablePath, injectorPath);
                EmitToast("OptiScaler 已部署");
                break;
            case "display.apply":
                var display = await ConfigurationService.LoadDisplayConfigurationAsync();
                var notes = await OptiScalerConfigurationService.ApplyAsync(app.GameExecutablePath, injectorPath,
                    display, GpuDetectionService.Detect());
                bool applied = display.Enabled && display.Backend != UpscalerBackend.Disabled;
                EmitToast(string.Join(Environment.NewLine, notes));
                return DesktopResult(new { ok = true, actionId, applied, notes });
            case "paths.scan":
                var paths = await RuntimePathDiscoveryService.DiscoverAsync(
                    app.GameExecutablePath, app.OfficialLauncherPath, app.SteamIntegration.SteamExecutablePath);
                if (!string.IsNullOrWhiteSpace(paths.GameExecutablePath)) app.GameExecutablePath = paths.GameExecutablePath;
                if (!string.IsNullOrWhiteSpace(paths.OfficialLauncherPath)) app.OfficialLauncherPath = paths.OfficialLauncherPath;
                await ConfigurationService.SaveAppSettingsAsync(app);
                EmitConfigChanged("app.GameExecutablePath");
                EmitConfigChanged("app.OfficialLauncherPath");
                return DesktopResult(new { ok = true, actionId, paths });
            case "paths.removeGame":
            case "paths.removeLauncher":
            {
                bool game = actionId == "paths.removeGame";
                var history = game ? app.GameExecutableHistory : app.OfficialLauncherHistory;
                string selected = game ? app.GameExecutablePath : app.OfficialLauncherPath;
                string path = parameters?.GetProperty("path").GetString() ?? "";
                if (string.IsNullOrWhiteSpace(path)) break;
                // A second client may have rescanned since this picker was populated.
                var detected = await RuntimePathDiscoveryService.DiscoverAsync(
                    app.GameExecutablePath, app.OfficialLauncherPath, app.SteamIntegration.SteamExecutablePath);
                var automatic = game ? detected.DiscoveredGameExecutables : detected.DiscoveredOfficialLaunchers;
                if (automatic.Contains(path, StringComparer.OrdinalIgnoreCase)) break;
                history.RemoveAll(item => string.Equals(item, path, StringComparison.OrdinalIgnoreCase));
                if (string.Equals(selected, path, StringComparison.OrdinalIgnoreCase))
                {
                    if (game) app.GameExecutablePath = "";
                    else app.OfficialLauncherPath = "";
                }
                await ConfigurationService.SaveAppSettingsAsync(app);
                EmitConfigChanged(game ? "app.GameExecutablePath" : "app.OfficialLauncherPath");
                break;
            }
            case "gacha.export":
                EmitToast(await ExportGachaAsync(ct));
                break;
            case "mmd.openFolder":
                string library = MmdLibraryService.LibraryRoot;
                Directory.CreateDirectory(library);
                System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(library) { UseShellExecute = true });
                break;
            case "mods.openFolder":
            {
                // 外观包目录随安装根目录走（<installRoot>/models），拿不到安装根时退回设置目录下的旧位置。
                var packages = new BemPackageService();
                packages.UseInstallRoot(ConfigurationService.TryGetInstallRoot());
                Directory.CreateDirectory(packages.PackageDirectory);
                System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(packages.PackageDirectory) { UseShellExecute = true });
                break;
            }
            case "creator.openTerminal":
            {
                // 创作者工具已经改成纯 CLI，界面只负责把终端开到工具所在目录，剩下交给用户自己敲。
                string root = ConfigurationService.ResolveInstallRoot(injectorPath);
                string directory = Path.Combine(root, "tools", "BemConverter");
                if (!Directory.Exists(directory)) directory = root;
                if (!Directory.Exists(directory))
                    throw new DirectoryNotFoundException("找不到 BEM 工具目录，请确认安装完整。");
                System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("cmd.exe")
                {
                    Arguments = "/k",
                    WorkingDirectory = directory,
                    UseShellExecute = true
                });
                break;
            }
            case "display.uninstall":
                await OptiScalerDeploymentService.UninstallAsync(app.GameExecutablePath, injectorPath);
                EmitToast("OptiScaler 已卸载");
                break;
            case "xinput.install":
                var installed = await XInputDeploymentService.InstallAsync(app.GameExecutablePath, injectorPath);
                await SyncXInputModeAsync(app, installed);
                EmitToast("XInput 自启动已安装");
                break;
            case "xinput.uninstall":
                await XInputDeploymentService.UninstallAsync(app.GameExecutablePath, injectorPath);
                EmitToast("XInput 自启动已卸载");
                break;
            default:
                throw new KeyNotFoundException($"Unknown actionId: {actionId}");
        }
        return JsonSerializer.SerializeToElement(new OkResultDto(true, ActionId: actionId), BeJsonContext.Default.OkResultDto);
    }

    private static List<string> MergePaths(string previous, string selected, List<string> history) =>
        history.Prepend(previous).Prepend(selected).Where(path => !string.IsNullOrWhiteSpace(path))
            .Distinct(StringComparer.OrdinalIgnoreCase).ToList();

    private async Task<JsonElement> HandleGachaSyncAsync(JsonElement? parameters, CancellationToken ct)
    {
        await _gachaGate.WaitAsync(ct);
        try
        {
            bool repair = parameters?.TryGetProperty("repair", out var full) == true && full.GetBoolean();
            return await SyncGachaAsync(repair, ct);
        }
        finally
        {
            _gachaGate.Release();
        }
    }

    private async Task<JsonElement> SyncGachaAsync(bool repair, CancellationToken ct)
    {
        if (!(await ConfigurationService.LoadAppSettingsAsync()).GachaEnabled)
            throw new InvalidOperationException("请先启用寻访模块。");
        EmitProgress("gacha.sync", 10, "正在通过寻访命名管道获取会话令牌...");
        GachaSession? session = await _gachaSessions.TryGetSessionAsync(ct);
        if (session is null)
            throw new InvalidOperationException("未检测到游戏内寻访管道会话，请确认已启动游戏并打开过寻访记录页。");

        EmitProgress("gacha.sync", 45, "正在拉取卡池与寻访记录...");
        var existing = await _gachaStore.LoadAsync();
        var oldPools = await _gachaStore.LoadPoolInfosAsync();
        var account = (session.Uid, session.Channel, session.Region);
        var progress = new GachaApiClient.PageProgress
        {
            Resume = !repair && _resumeAccount == account ? _resumePages : []
        };
        var changes = await _gachaApi.FetchChangesAsync(session, repair ? [] : existing, progress,
            characters: true, weapons: true, ct);
        var merged = GachaRecordStore.Merge(existing, changes);
        var pools = await _gachaApi.FetchPoolInfosAsync(session, merged, oldPools, ct);
        ct.ThrowIfCancellationRequested();
        await _gachaStore.CommitAsync(existing, oldPools, merged, pools.Values);
        _resumeAccount = account;
        _resumePages = progress.Pending;
        int missingPools = _gachaApi.MissingPoolMetadata.Count;
        bool complete = _resumePages.Count == 0 && missingPools == 0;
        string message = _resumePages.Count > 0 ? $"已保存 {merged.Count} 条记录，仍有历史页待同步。再次同步可续取。"
            : missingPools > 0 ? $"已保存 {merged.Count} 条记录，{missingPools} 个卡池信息未更新。"
            : $"同步完成，共 {merged.Count} 条记录";
        EmitProgress("gacha.sync", 100, message);
        return DesktopResult(new { ok = true, totalCount = merged.Count, complete, message, missingPools, pending = _resumePages.Count });
    }

    private async Task<JsonElement> HandleGachaSummaryAsync(CancellationToken ct)
    {
        List<GachaRecord> records = await _gachaStore.LoadAsync();
        return JsonSerializer.SerializeToElement(new OkResultDto(true, TotalCount: records.Count), BeJsonContext.Default.OkResultDto);
    }

    private bool ApplyKnownPatch(
        string key, JsonElement value, AppSettings app, ModConfiguration mod, DisplayConfiguration display, int outlineSlot)
    {
        switch (key)
        {
            case "mod.FreeCameraExtras.CharacterOutlineHotkey": mod.FreeCameraExtras.CharacterOutlineHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.CharacterOutlineSlots[active].Enabled": mod.FreeCameraExtras.CharacterOutlineSlots[outlineSlot].Enabled = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.CharacterOutlineSlots[active].Color": mod.FreeCameraExtras.CharacterOutlineSlots[outlineSlot].Color = ParseColor(value); return true;
            case "mod.FreeCameraExtras.CharacterOutlineSlots[active].Width": mod.FreeCameraExtras.CharacterOutlineSlots[outlineSlot].Width = value.GetDouble(); return true;
            case "mod.FreeCameraExtras.CharacterOutlineSlots[active].Intensity": mod.FreeCameraExtras.CharacterOutlineSlots[outlineSlot].Intensity = value.GetDouble(); return true;
            case "mod.FreeCameraExtras.CharacterOutlineSlots[active].Opacity": mod.FreeCameraExtras.CharacterOutlineSlots[outlineSlot].Opacity = value.GetDouble(); return true;
            case "mod.FreeCameraToggleHotkey": mod.FreeCameraToggleHotkey = ParseHotkey(value); return true;
            case "mod.WorldPauseToggleHotkey": mod.WorldPauseToggleHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.MouseLook": mod.FreeCameraExtras.MouseLook = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.MouseInvertY": mod.FreeCameraExtras.MouseInvertY = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.MouseSensitivity": mod.FreeCameraExtras.MouseSensitivity = value.GetDouble(); return true;
            case "mod.FreeCameraExtras.Smoothing": mod.FreeCameraExtras.Smoothing = value.GetDouble(); return true;
            case "mod.FreeCameraExtras.MotionSpeed": mod.FreeCameraExtras.MotionSpeed = value.GetDouble(); return true;
            case "mod.FreeCameraExtras.OrbitSpeed": mod.FreeCameraExtras.OrbitSpeed = value.GetDouble(); return true;
            case "mod.FreeCameraExtras.KeyframeLoop": mod.FreeCameraExtras.KeyframeLoop = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.VmdCameraFile": mod.FreeCameraExtras.VmdCameraFile = value.GetString() ?? ""; return true;
            case "mod.FreeCameraExtras.VmdCameraScale": mod.FreeCameraExtras.VmdCameraScale = value.GetDouble(); return true;
            case "mod.FreeCameraExtras.VmdCameraFovBias": mod.FreeCameraExtras.VmdCameraFovBias = value.GetDouble(); return true;
            case "mod.FreeCameraExtras.VmdCameraLoop": mod.FreeCameraExtras.VmdCameraLoop = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.VmdBodyEnabled": mod.FreeCameraExtras.VmdBodyEnabled = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.VmdTerrainEnabled": mod.FreeCameraExtras.VmdTerrainEnabled = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.VmdFaceEnabled": mod.FreeCameraExtras.VmdFaceEnabled = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.MmdMusicEnabled": mod.FreeCameraExtras.MmdMusicEnabled = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.MmdOverlayEnabled": mod.FreeCameraExtras.MmdOverlayEnabled = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.VmdMotionLoop": mod.FreeCameraExtras.VmdMotionLoop = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.VmdPerActorAnchor":
                return mod.FreeCameraExtras.SetVmdPlacement(value.GetBoolean() ? "individual" : "formation");
            case "mod.FreeCameraExtras.VmdPlacement": return mod.FreeCameraExtras.SetVmdPlacement(value.GetString());
            case "mod.FreeCameraExtras.VmdSceneCast": mod.FreeCameraExtras.VmdSceneCast = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.VmdSquadFollow": mod.FreeCameraExtras.VmdSquadFollow = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.VmdMotionScale": mod.FreeCameraExtras.VmdMotionScale = value.GetDouble(); return true;
            case "mod.FreeCameraExtras.VmdMotionHotkey": mod.FreeCameraExtras.VmdMotionHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.VmdMotionPauseHotkey": mod.FreeCameraExtras.VmdMotionPauseHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.KeyframeSaveHotkey": mod.FreeCameraExtras.KeyframeSaveHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.KeyframeLoadHotkey": mod.FreeCameraExtras.KeyframeLoadHotkey = ParseHotkey(value); return true;
            case "display.Backend":
                if (!Enum.TryParse(value.GetString(), out UpscalerBackend backend) || !Enum.IsDefined(backend))
                    throw new ArgumentException("无效的超分后端。");
                display.Backend = backend;
                display.Enabled = backend != UpscalerBackend.Disabled;
                return true;
            case "mod.HideHudToggleHotkey": mod.HideHudToggleHotkey = ParseHotkey(value); return true;
            case "mod.ReplaceNarrativeVoice": mod.ReplaceNarrativeVoice = value.GetBoolean(); return true;
            case "mod.OmniMixBackendExe": mod.OmniMixBackendExe = value.GetString() ?? ""; return true;
            case "mod.ReplaceLoginMusic": mod.ReplaceLoginMusic = value.GetBoolean(); return true;
            case "mod.ReplaceMetaMusic": mod.ReplaceMetaMusic = value.GetBoolean(); return true;
            case "mod.ReplaceGameplayMusic": mod.ReplaceGameplayMusic = value.GetBoolean(); return true;
            case "mod.MusicTargetLatency": mod.MusicTargetLatency = value.GetDouble(); return true;
            case "mod.MusicPrebufferMilliseconds": mod.MusicPrebufferMilliseconds = value.GetDouble(); return true;
            case "mod.FallbackToNativeMusic": mod.FallbackToNativeMusic = value.GetBoolean(); return true;
            case "mod.ContinuousSpecialDashAglinaEnabled": mod.ContinuousSpecialDashAglinaEnabled = value.GetBoolean(); return true;
            case "mod.ContinuousSpecialDashLiinoEnabled": mod.ContinuousSpecialDashLiinoEnabled = value.GetBoolean(); return true;
            case "mod.LiinoCleanDashEnabled": mod.LiinoCleanDashEnabled = value.GetBoolean(); return true;
            case "mod.ContinuousSpecialDashJsspsiEnabled": mod.ContinuousSpecialDashJsspsiEnabled = value.GetBoolean(); return true;
            case "mod.JsspsiQualityEnabled": mod.JsspsiQualityEnabled = value.GetBoolean(); return true;
            case "mod.LogoThemeColor": mod.LogoThemeColor = "#" + ParseColor(value); return true;
            case "mod.Character":
                mod.OriginalTitleGender = -1;
                mod.Character = value.GetString() ?? "";
                return true;
            case "mod.OriginalTitleGender":
                int gender = value.GetInt32();
                if (gender is < -1 or > 2) throw new ArgumentException("开屏角色选项无效。");
                mod.OriginalTitleGender = gender;
                return true;
            case "mod.FinalAction": mod.FinalAction = value.GetString() ?? ""; return true;
            case "mod.StartYaw": mod.StartYaw = ModConfiguration.CheckNumber(value.GetDouble(), -360, 360); return true;
            case "mod.Scale": mod.Scale = ModConfiguration.CheckNumber(value.GetDouble(), 0.05, 10); return true;
            case "mod.SitLoopSpeed": mod.SitLoopSpeed = ModConfiguration.CheckNumber(value.GetDouble(), 0.00000001, 10); return true;
            case "mod.FinalSpeed": mod.FinalSpeed = ModConfiguration.CheckNumber(value.GetDouble(), 0.00000001, 10); return true;
            case "mod.FinalLoop": mod.FinalLoop = value.GetBoolean(); return true;
            case "mod.ForceLoop": mod.ForceLoop = value.GetBoolean(); return true;
            case "mod.UseCrossfade": mod.UseCrossfade = value.GetBoolean(); return true;
            case "mod.MediaScreen.Hotkey": mod.MediaScreen.Hotkey = ParseHotkey(value); return true;
            case "mod.MediaScreen.PauseHotkey": mod.MediaScreen.PauseHotkey = ParseHotkey(value); return true;
            case "mod.MediaScreen.ControlHotkey": mod.MediaScreen.ControlHotkey = ParseHotkey(value); return true;
            case "mod.CombatToggleHotkey": mod.CombatToggleHotkey = ParseHotkey(value); return true;
            case "mod.CombatOverlayHotkey": mod.CombatOverlayHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.MmdWork":
                string work = value.GetString() ?? "";
                if (work.Length > 0 && !MmdLibraryService.List().Any(item => item.Folder == work))
                    throw new ArgumentException("未找到 MMD 作品。");
                mod.FreeCameraExtras.MmdWork = work;
                return true;
            case "mod.FreeCameraExtras.MotionDuration": mod.FreeCameraExtras.MotionDuration = value.GetDouble(); return true;
            case "mod.FreeCameraExtras.MotionTargetHeight": mod.FreeCameraExtras.MotionTargetHeight = value.GetDouble(); return true;
            case "mod.FreeCameraExtras.KeyframeSegmentSeconds": mod.FreeCameraExtras.KeyframeSegmentSeconds = value.GetDouble(); return true;
            case "mod.FreeCameraExtras.MotionPreset": mod.FreeCameraExtras.MotionPreset = value.GetString() ?? ""; return true;
            case "mod.FreeCameraExtras.MmdOverlayVisible": mod.FreeCameraExtras.MmdOverlayVisible = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.MmdLoop": mod.FreeCameraExtras.MmdLoop = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.VmdClothMode": mod.FreeCameraExtras.VmdClothMode = value.GetString() ?? ""; return true;
            case "mod.FreeCameraExtras.MmdMusicGain": mod.FreeCameraExtras.MmdMusicGain = value.GetDouble(); return true;
            case "mod.FreeCameraExtras.MmdSeekSeconds": mod.FreeCameraExtras.MmdSeekSeconds = value.GetDouble(); return true;
            case "mod.FreeCameraExtras.VmdMotionStopHotkey": mod.FreeCameraExtras.VmdMotionStopHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.MmdPlayHotkey": mod.FreeCameraExtras.MmdPlayHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.MmdStopHotkey": mod.FreeCameraExtras.MmdStopHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.MmdCameraModeHotkey": mod.FreeCameraExtras.MmdCameraModeHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.MmdSeekBackHotkey": mod.FreeCameraExtras.MmdSeekBackHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.MmdSeekForwardHotkey": mod.FreeCameraExtras.MmdSeekForwardHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.MmdOverlayHotkey": mod.FreeCameraExtras.MmdOverlayHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.MotionHotkey": mod.FreeCameraExtras.MotionHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.RollLeftHotkey": mod.FreeCameraExtras.RollLeftHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.RollRightHotkey": mod.FreeCameraExtras.RollRightHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.FovWideHotkey": mod.FreeCameraExtras.FovWideHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.FovNarrowHotkey": mod.FreeCameraExtras.FovNarrowHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.ViewResetHotkey": mod.FreeCameraExtras.ViewResetHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.KeyframeAddHotkey": mod.FreeCameraExtras.KeyframeAddHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.KeyframePlayHotkey": mod.FreeCameraExtras.KeyframePlayHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.KeyframeClearHotkey": mod.FreeCameraExtras.KeyframeClearHotkey = ParseHotkey(value); return true;
            case "mod.FreeCameraExtras.VmdPlayHotkey": mod.FreeCameraExtras.VmdPlayHotkey = ParseHotkey(value); return true;
            case "mod.DisableDitherEnabled": mod.DisableDitherEnabled = value.GetBoolean(); return true;
            case "mod.FreeCameraEnabled": mod.FreeCameraEnabled = value.GetBoolean(); return true;
            case "mod.PauseGameInFreeCamera": mod.PauseGameInFreeCamera = value.GetBoolean(); return true;
            case "mod.FreeCameraMovementSpeed": mod.FreeCameraMovementSpeed = value.GetDouble(); return true;
            case "mod.FreeCameraFieldOfView": mod.FreeCameraFieldOfView = value.GetDouble(); return true;
            case "mod.FreeCameraExtras.CharacterOutlineEnabled": mod.FreeCameraExtras.CharacterOutlineEnabled = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.GlobalFovEnabled": mod.FreeCameraExtras.GlobalFovEnabled = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.GlobalFieldOfView": mod.FreeCameraExtras.GlobalFieldOfView = value.GetDouble(); return true;
            case "mod.FreeCameraExtras.FollowCharacter": mod.FreeCameraExtras.FollowCharacter = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.MmdEnabled": mod.FreeCameraExtras.MmdEnabled = value.GetBoolean(); return true;
            case "mod.MobileUiEnabled": mod.MobileUiEnabled = value.GetBoolean(); return true;
            case "mod.HideUidEnabled": mod.HideUidEnabled = value.GetBoolean(); return true;
            case "mod.HideHudEnabled": mod.HideHudEnabled = value.GetBoolean(); return true;
            case "mod.VoiceRouterEnabled": mod.VoiceRouterEnabled = value.GetBoolean(); return true;
            case "mod.MusicReplacementEnabled": mod.MusicReplacementEnabled = value.GetBoolean(); return true;
            case "mod.ModelReplacementEnabled": mod.ModelReplacementEnabled = value.GetBoolean(); return true;
            case "mod.LogoThemeEnabled": mod.LogoThemeEnabled = value.GetBoolean(); return true;
            case "display.Enabled": display.Enabled = value.GetBoolean(); return true;
            case "display.GpuSpoofing": display.GpuSpoofing = value.GetBoolean(); return true;
            case "display.Diagnostics": display.Diagnostics = value.GetBoolean(); return true;
            case "display.RenderBackend":
                if (!Enum.TryParse(value.GetString(), true, out RenderBackend renderBackend) || !Enum.IsDefined(renderBackend))
                    throw new ArgumentException("无效的渲染后端。");
                display.RenderBackend = renderBackend;
                return true;
            case "mod.TurnDuration": mod.TurnDuration = ModConfiguration.CheckNumber(value.GetDouble(), 0.1, 15); return true;
            case "mod.ForwardLeanSample": mod.ForwardLeanSample = ModConfiguration.CheckNumber(value.GetDouble(), 0, 5); return true;
            case "mod.SitSpecialSpeed": mod.SitSpecialSpeed = ModConfiguration.CheckNumber(value.GetDouble(), 0.00000001, 10); return true;
            case "mod.SitToWalkSpeed": mod.SitToWalkSpeed = ModConfiguration.CheckNumber(value.GetDouble(), 0.00000001, 10); return true;
            case "mod.FinalNativeLoop": mod.FinalNativeLoop = value.GetBoolean(); return true;
            case "mod.LoopRegion":
                mod.LoopStart = ModConfiguration.CheckNumber(RequiredParameter(value, "loopStart").GetDouble(), 0, 30);
                mod.LoopEnd = ModConfiguration.CheckNumber(RequiredParameter(value, "loopEnd").GetDouble(), 0.05, 60);
                mod.CrossfadeDuration = ModConfiguration.CheckNumber(RequiredParameter(value, "crossfadeDuration").GetDouble(), 0.01, 30);
                return true;
            case "mod.LoopStart": mod.LoopStart = ModConfiguration.CheckNumber(value.GetDouble(), 0, 30); return true;
            case "mod.LoopEnd": mod.LoopEnd = ModConfiguration.CheckNumber(value.GetDouble(), 0.05, 60); return true;
            case "mod.CrossfadeDuration": mod.CrossfadeDuration = ModConfiguration.CheckNumber(value.GetDouble(), 0.01, 30); return true;
            case "app.GameExecutablePath":
                string game = value.GetString() ?? "";
                app.GameExecutableHistory = MergePaths(app.GameExecutablePath, game, app.GameExecutableHistory);
                app.GameExecutablePath = game;
                return true;
            case "app.OfficialLauncherPath":
                string launcher = value.GetString() ?? "";
                app.OfficialLauncherHistory = MergePaths(app.OfficialLauncherPath, launcher, app.OfficialLauncherHistory);
                app.OfficialLauncherPath = launcher;
                return true;
            case "app.Language": app.Language = value.GetString() ?? "System"; return true;
            case "app.Theme": app.Theme = value.GetString() ?? "Default"; return true;
            case "app.DisclaimerAcceptedVersion": app.DisclaimerAcceptedVersion = value.GetString() ?? ""; return true;
            case "app.SteamIntegration.SteamExecutablePath": app.SteamIntegration.SteamExecutablePath = value.GetString() ?? ""; return true;
            case "app.SteamIntegration.LibraryPath": app.SteamIntegration.LibraryPath = value.GetString() ?? ""; return true;
            case "app.SteamIntegration.AutoUpdateMetadata": app.SteamIntegration.AutoUpdateMetadata = value.GetBoolean(); return true;
            case "app.SteamIntegration.LaunchAsAdministrator": app.SteamIntegration.LaunchAsAdministrator = value.GetBoolean(); return true;
            case "mod.VoiceLanguageRules":
                if (value.ValueKind == JsonValueKind.String)
                    mod.VoiceLanguageRules = ModConfiguration.NormalizeVoiceRules(value.GetString() ?? "");
                else if (value.ValueKind == JsonValueKind.Object && value.TryGetProperty("removeRaw", out var rawRule))
                    mod.RemoveUnrecognizedVoiceRule(rawRule.GetString() ?? "");
                else if (value.ValueKind == JsonValueKind.Object && value.TryGetProperty("speaker", out var speaker) &&
                    value.TryGetProperty("language", out var language))
                    mod.EditVoiceRule(speaker.GetString() ?? "", language.GetString());
                else throw new ArgumentException("配音规则格式错误。");
                return true;
            case "mod.UiEnhancementEnabled": mod.UiEnhancementEnabled = value.GetBoolean(); return true;
            case "mod.FreeCameraExtras.KeyframeFile": mod.FreeCameraExtras.KeyframeFile = value.GetString() ?? ""; return true;
            case "mod.FreeCameraExtras.VmdMotionFile": mod.FreeCameraExtras.VmdMotionFile = value.GetString() ?? ""; return true;
            case "mod.FreeCameraExtras.VmdEyesEnabled":
            case "mod.FreeCameraExtras.VmdMotionWeight":
                throw new ArgumentException("当前动作播放组件不支持该旧版配置。");
            case "app.LoaderMode":
                app.LoaderMode = (value.GetString() ?? app.LoaderMode).ToLowerInvariant() switch
                {
                    "injector" => "injector", "xinput" => "xinput", "none" => "none",
                    _ => throw new ArgumentException("不支持的加载方式。")
                };
                return true;
            case "app.BypassOfficialLauncher": app.BypassOfficialLauncher = value.GetBoolean(); return true;
            case "app.GameLaunchArguments": app.GameLaunchArguments = value.GetString() ?? ""; return true;
            case "app.GachaEnabled": app.GachaEnabled = value.GetBoolean(); mod.GachaEnabled = app.GachaEnabled; return true;
            case "app.AutoUpdateResources": app.AutoUpdateResources = value.GetBoolean(); return true;
            case "app.AutoCheckUpdates": app.AutoCheckUpdates = value.GetBoolean(); return true;
            case "mod.MediaScreen.Enabled": mod.MediaScreen.Enabled = value.GetBoolean(); return true;
            case "mod.MediaScreen.WallScreenEnabled": mod.MediaScreen.WallScreenEnabled = value.GetBoolean(); return true;
            case "mod.MediaScreen.DeskScreenEnabled": mod.MediaScreen.DeskScreenEnabled = value.GetBoolean(); return true;
            case "mod.MediaScreen.Source":
                string source = value.GetString()?.Trim().ToLowerInvariant() ?? "image";
                if (source is not ("image" or "slideshow" or "video" or "window"))
                    throw new ArgumentException("不支持的媒体来源。");
                mod.MediaScreen.Source = source;
                return true;
            case "mod.MediaScreen.SourcePath": mod.MediaScreen.SourcePath = value.GetString() ?? ""; return true;
            case "mod.MediaScreen.ImagePaths": mod.MediaScreen.SetImages(value.GetString() ?? ""); return true;
            case "mod.MediaScreen.DeskFitMode": mod.MediaScreen.DeskFitMode = value.GetString() ?? "fit"; return true;
            case "mod.MediaScreen.TargetObject": mod.MediaScreen.TargetObject = value.GetString() ?? "ReceptionRoomImagePoster"; return true;
            // 保存关联字段时只写一次配置，避免采集器读到新句柄与旧 PID 或过渡分辨率。
            case "mod.MediaScreen.Window":
                mod.MediaScreen.WindowHandle = value.GetProperty("handle").GetUInt64();
                mod.MediaScreen.WindowPid = value.GetProperty("pid").GetUInt32();
                return true;
            case "mod.MediaScreen.Resolution":
                mod.MediaScreen.SetResolution(value.GetProperty("width").GetInt32(), value.GetProperty("height").GetInt32());
                return true;
            case "mod.MediaScreen.Width": mod.MediaScreen.SetResolution(value.GetInt32(), mod.MediaScreen.Height); return true;
            case "mod.MediaScreen.Height": mod.MediaScreen.SetResolution(mod.MediaScreen.Width, value.GetInt32()); return true;
            case "mod.MediaScreen.WindowHandle": mod.MediaScreen.WindowHandle = value.GetUInt64(); return true;
            case "mod.MediaScreen.WindowPid": mod.MediaScreen.WindowPid = value.GetUInt32(); return true;
            case "mod.MediaScreen.AudioEnabled": mod.MediaScreen.AudioEnabled = value.GetBoolean(); return true;
            case "mod.MediaScreen.PauseWindowBgm": mod.MediaScreen.PauseWindowBgm = value.GetBoolean(); return true;
            case "mod.MediaScreen.Loop": mod.MediaScreen.Loop = value.GetBoolean(); return true;
            case "mod.MediaScreen.Gain":
                mod.MediaScreen.Gain = Math.Clamp(value.GetDouble(), 0, MediaScreenConfiguration.MaxGain);
                return true;
            case "mod.MediaScreen.SlideInterval":
                mod.MediaScreen.SlideInterval = Math.Clamp(value.GetDouble(), 1, MediaScreenConfiguration.MaxInterval);
                return true;
            case "mod.MediaScreen.Fps":
                mod.MediaScreen.Fps = (int)Math.Clamp(Math.Round(value.GetDouble()), 1, MediaScreenConfiguration.MaxFps);
                return true;
            case "mod.WeaponAppearance.Enabled": mod.WeaponAppearance.Enabled = value.GetBoolean(); return true;
            case "mod.WeaponAppearance.ReplaceWeapon": mod.WeaponAppearance.ReplaceWeapon = value.GetBoolean(); return true;
            case "mod.WeaponAppearance.WeaponMode": mod.WeaponAppearance.WeaponMode = WeaponAppearanceConfiguration.Mode(value.GetString()); return true;
            case "mod.WeaponAppearance.ReplaceCharacter": mod.WeaponAppearance.ReplaceCharacter = value.GetBoolean(); return true;
            case "mod.WeaponAppearance.CharacterMode": mod.WeaponAppearance.CharacterMode = WeaponAppearanceConfiguration.Mode(value.GetString(), character: true); return true;
            // EffectsMode 没有独立控件：由 ReplaceEffects 派生（开启 ink、关闭 default），
            // 与 WinUI3 的 WeaponAppearancePage 写回逻辑一致。
            case "mod.WeaponAppearance.ReplaceEffects":
                mod.WeaponAppearance.ReplaceEffects = value.GetBoolean();
                mod.WeaponAppearance.EffectsMode = value.GetBoolean() ? "ink" : "default";
                return true;
            case "mod.WeaponAppearance.EffectsMode": mod.WeaponAppearance.EffectsMode = WeaponAppearanceConfiguration.Mode(value.GetString()); return true;
            case "mod.CombatStatsEnabled": mod.CombatStatsEnabled = value.GetBoolean(); return true;
            case "mod.HideDamageNumbers": mod.HideDamageNumbers = value.GetBoolean(); return true;
            case "mod.CombatOverlayEnabled": mod.CombatOverlayEnabled = value.GetBoolean(); return true;
            case "mod.CombatOverlayVisible": mod.CombatOverlayVisible = value.GetBoolean(); return true;
            case "mod.CombatRdpsDisplay": mod.CombatRdpsDisplay = value.GetBoolean(); return true;
            case "mod.AutoDungeonSession": mod.AutoDungeonSession = value.GetBoolean(); return true;
            default: return false;
        }
    }

    private static string ParseHotkey(JsonElement value) =>
        HotkeyService.TryNormalize(value.GetString(), out string shortcut) ? shortcut
            : throw new ArgumentException("无效的快捷键。");

    private static string ParseColor(JsonElement value)
    {
        string color = (value.GetString() ?? "").TrimStart('#');
        if (color.Length != 6 || !color.All(Uri.IsHexDigit))
            throw new ArgumentException("颜色必须是六位 RGB 十六进制值。");
        return color.ToUpperInvariant();
    }

    private void EmitToast(string message) =>
        NotificationProduced?.Invoke(new RpcNotification
        {
            Method = "event.toast",
            Params = JsonSerializer.SerializeToElement(new ToastEventDto(message), BeJsonContext.Default.ToastEventDto)
        });

    private void EmitProgress(string taskId, int percent, string message) =>
        NotificationProduced?.Invoke(new RpcNotification
        {
            Method = "event.progress",
            Params = JsonSerializer.SerializeToElement(new ProgressEventDto(taskId, percent, message), BeJsonContext.Default.ProgressEventDto)
        });

    private void EmitModuleStateChanged(AppSettings app, ModConfiguration mod, DisplayConfiguration display) =>
        NotificationProduced?.Invoke(new RpcNotification
        {
            Method = "event.moduleStateChanged",
            Params = JsonSerializer.SerializeToElement(
                new ModuleStateChangedEventDto(BePageSchemaBuilder.BuildActiveFeatureCards(app, mod, display)),
                BeJsonContext.Default.ModuleStateChangedEventDto)
        });
}
