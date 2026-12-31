using System.Globalization;
using System.Text;
using System.Text.Json;
using BetterEndfieldNext.Core.Models;

namespace BetterEndfieldNext.Core.Services;

internal static class ConfigurationService
{
    public const string NativeConfigurationFileName = "BetterEndfieldNext.ini";
    public const string LogFileName = "BetterEndfieldNext.log";

    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        WriteIndented = true
    };

    public static string SettingsDirectory { get; } =
        Environment.GetEnvironmentVariable("BE_HUD_SETTINGS_ROOT") is { Length: > 0 } settingsRoot
            ? Path.GetFullPath(settingsRoot) :
        Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
        "BetterEndfieldNext");

    public static string SettingsPath { get; } =
        Path.Combine(SettingsDirectory, "ui-settings.json");

    public static AppSettings LoadAppSettings() =>
        LoadAppSettingsAsync().GetAwaiter().GetResult();

    public static async Task<AppSettings> LoadAppSettingsAsync()
    {
        AppSettings app = await ReadJsonAsync<AppSettings>(SettingsPath).ConfigureAwait(false);
        // Older clients sometimes serialized empty optional fields as JSON
        // null. Keep all other values, including an explicit loading mode.
        app.GameExecutablePath ??= "";
        app.OfficialLauncherPath ??= "";
        app.GameExecutableHistory ??= [];
        app.OfficialLauncherHistory ??= [];
        app.LoaderMode ??= AppSettings.DefaultLoaderMode;
        app.GameLaunchArguments ??= "";
        app.Theme ??= "Default";
        app.Language ??= "System";
        app.DisclaimerAcceptedVersion ??= "";
        app.SteamIntegration ??= new();
        app.SteamIntegration.LibraryPath ??= "";
        app.SteamIntegration.SteamExecutablePath ??= "";
        app.AutoUpdateResources ??= app.AutoCheckUpdates;
        return app;
    }

    public static string DisplaySettingsPath { get; } =
        Path.Combine(SettingsDirectory, "display-settings.json");

    public static Task<DisplayConfiguration> LoadDisplayConfigurationAsync() =>
        ReadJsonAsync<DisplayConfiguration>(DisplaySettingsPath);

    private static async Task<T> ReadJsonAsync<T>(string path) where T : class, new()
    {
        try
        {
            string? text = await SettingsFile.ReadAsync(path).ConfigureAwait(false);
            T document = text is null ? new T() :
                JsonSerializer.Deserialize<T>(text, JsonOptions) ?? throw new JsonException();
            return SettingsFile.Remember(document, text);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or DecoderFallbackException)
        {
            return SettingsFile.Remember(new T(), null, ex);
        }
    }

    public static async Task SaveAppSettingsAsync(AppSettings settings, bool linkGacha = false)
    {
        var edit = JsonEdit(settings, SettingsPath);
        if (linkGacha)
        {
            string path = GetNativeConfigurationPath("");
            string? original = await SettingsFile.ReadAsync(path);
            string updated = PatchSection(original ?? "", "betterendfieldnext.gacha",
                new() { ["enabled"] = settings.GachaEnabled ? "true" : "false" });
            await SettingsFile.CommitAsync(edit, new(path, original, updated, Encoding.Unicode));
        }
        else await SettingsFile.CommitAsync(edit);
        SettingsFile.Remember(settings, edit.Updated);
    }

    public static async Task SaveDisplayConfigurationAsync(DisplayConfiguration configuration)
    {
        var edit = JsonEdit(configuration, DisplaySettingsPath);
        await SettingsFile.CommitAsync(edit);
        SettingsFile.Remember(configuration, edit.Updated);
    }

    private static SettingsFile.Edit JsonEdit<T>(T document, string path) where T : class =>
        new(path, SettingsFile.Original(document, path), JsonSerializer.Serialize(document, JsonOptions));

    public static async Task SaveModConfigurationAsync(string injectorPath, AppSettings app, ModConfiguration configuration)
    {
        string path = GetNativeConfigurationPath(injectorPath);
        string? original = SettingsFile.Original(configuration, path);
        string existing = original ?? "";
        string? root = TryResolveInstallRootFromInjector(injectorPath) ?? TryGetInstallRoot();
        string output = configuration.ToIni(app.Language);
        if (SettingsFile.Unreadable(app) && ReadIniSection(existing, "Launcher").TryGetValue("Language", out string? language))
            output = PatchSection(output, "Launcher", new() { ["Language"] = language });
        if (root is not null)
        {
            output += Environment.NewLine +
                "[Host]" + Environment.NewLine +
                "modules_root=" + Path.Combine(root, "modules") + Environment.NewLine +
                "[Loader]" + Environment.NewLine +
                "install_root=" + root + Environment.NewLine +
                "load_host=true" + Environment.NewLine;
        }
        else
        {
            // An incomplete installation must not invalidate ordinary settings
            // or discard the previously configured runtime location.
            foreach (string name in new[] { "Host", "Loader" })
            {
                var section = ReadIniSection(existing, name);
                if (section.Count != 0) output = PatchSection(output, name, section);
            }
        }
        // Explicit sampling settings remain independent of output verbosity.
        foreach (var (section, key) in new[] { ("Host", "hook_diagnostics"), ("betterendfieldnext.combat_stats", "diagnostics") })
            if (ReadIniSection(existing, section).TryGetValue(key, out var value))
                output = PatchSection(output, section, new() { [key] = value });
        output = ActionIniPreservation.PreserveNativeSettings(existing, output);
        await SettingsFile.CommitAsync(new SettingsFile.Edit(path, original, output, Encoding.Unicode));
        SettingsFile.Remember(configuration, output);
    }

    internal static LoggingConfiguration ReadLogging(string text)
    {
        var values = ReadIniSection(text, "Logging");
        bool Previous(string module, string key) => values.Count == 0 &&
            Boolean(ReadIniSection(text, "betterendfieldnext." + module), key, false);
        return LoggingConfiguration.FromIni(values, Previous("music", "diagnostics"),
            Previous("voice", "voice_diagnostics"), Previous("actions", "verbose"));
    }

    // A level change must never rewrite or reinitialize a running feature.
    public static Task SaveLogSettingAsync(string key, string value) => UpdateProfileAsync(text =>
    {
        var logging = ReadLogging(text);
        logging.Set(key, value);
        var changes = logging.ToValues();
        if (value == "inherit") changes["module." + key[8..]] = value;
        return PatchSection(text, "Logging", changes);
    });

    public static Task SaveLauncherLanguageAsync(string preference) =>
        UpdateProfileAsync(text => PatchSection(text, "Launcher",
            new() { ["Language"] = LocalizationService.ResolveLanguage(preference).Replace('-', '_') }));

    public static async Task<bool> SetDefaultMmdWorkAsync(string expected, string replacement)
    {
        const string section = "betterendfieldnext.camera";
        return await UpdateProfileAsync(text =>
        {
            string current = Text(ReadIniSection(text, section), "mmd_work", "");
            return string.Equals(current, expected, StringComparison.OrdinalIgnoreCase)
                ? PatchSection(text, section, new() { ["mmd_work"] = replacement }) : null;
        });
    }

    internal static async Task<string> UpdateOmniMixAsync(string backend, Func<string> createClientId)
    {
        const string section = "betterendfieldnext.music";
        string clientId = "";
        await UpdateProfileAsync(text =>
        {
            var music = ReadIniSection(text, section);
            var changes = new Dictionary<string, string> { ["backend_exe"] = backend };
            if (backend.Length > 0)
                clientId = music.TryGetValue("client_id", out string? saved) && !string.IsNullOrWhiteSpace(saved)
                    ? saved : createClientId();
            else
            {
                bool mmd = FreeCameraExtras.FromValues(ReadIniSection(text, "betterendfieldnext.camera")).RequiresMusicModule;
                var media = MediaScreenConfiguration.FromValues(ReadIniSection(text, "betterendfieldnext.media_screen"));
                changes["music_replacement_enabled"] = "false";
                changes["enabled"] = mmd || media.RequiresMusicModule ? "true" : "false";
                changes["local_playback_enabled"] = mmd || media.RequiresAudio ? "true" : "false";
            }
            changes["client_id"] = clientId;
            return PatchSection(text, section, changes);
        });
        return clientId;
    }

    private static async Task<bool> UpdateProfileAsync(Func<string, string?> update)
    {
        string path = GetNativeConfigurationPath("");
        for (int attempt = 0; ; attempt++)
        {
            string? original = await SettingsFile.ReadAsync(path);
            string? updated = update(original ?? "");
            if (updated is null) return false;
            try
            {
                await SettingsFile.CommitAsync(new SettingsFile.Edit(path, original, updated, Encoding.Unicode));
                return true;
            }
            catch (SettingsChangedException) when (attempt < 2) { }
        }
    }

    /// <summary>
    /// 定位安装根目录，不校验加载方式。供不属于任何加载方式的功能使用，例如显示
    /// 增强的组件部署——它只需要读取安装目录下的负载，与 Host 的加载路径无关。
    /// </summary>
    internal static string ResolveInstallRoot(string injectorPath)
    {
        string? installRoot = TryResolveInstallRootFromInjector(injectorPath);
        if (string.IsNullOrWhiteSpace(installRoot))
        {
            installRoot = TryResolveInstallRoot(LauncherDirectory);
        }
        if (string.IsNullOrWhiteSpace(installRoot) ||
            !File.Exists(Path.Combine(installRoot, "runtime", "BetterEndfieldNext.Host.dll")) ||
            !Directory.Exists(Path.Combine(installRoot, "modules")))
        {
            throw new InvalidOperationException(
                "注入器旁未找到 Better Endfield Next runtime 和 modules 目录。");
        }
        return installRoot;
    }

    private static string? TryResolveInstallRootFromInjector(string injectorPath)
    {
        if (string.IsNullOrWhiteSpace(injectorPath))
        {
            return null;
        }

        string fullInjectorPath;
        try
        {
            fullInjectorPath = Path.GetFullPath(injectorPath.Trim());
        }
        catch (Exception exception) when (
            exception is ArgumentException or NotSupportedException or IOException)
        {
            return null;
        }

        string? loaderDirectory = Path.GetDirectoryName(fullInjectorPath);
        string? installRoot = loaderDirectory is null ? null :
            TryResolveInstallRoot(loaderDirectory);
        return installRoot;
    }

    /// <summary>
    /// 从管理器所在目录定位安装根目录（包含 runtime、modules 和 loaders）。找不到时返回 null。
    /// </summary>
    internal static string? TryGetInstallRoot()
    {
        if (Environment.GetEnvironmentVariable("BE_HUD_INSTALL_ROOT") is { Length: > 0 } root)
            return TryResolveInstallRoot(Path.GetFullPath(root));
        return TryResolveInstallRoot(LauncherDirectory);
    }

    // IncludeAllContentForSelfExtract makes AppContext.BaseDirectory the temporary
    // bundle extraction directory; the install lives beside the launcher EXE.
    private static string LauncherDirectory =>
        Path.GetDirectoryName(Environment.ProcessPath) ?? AppContext.BaseDirectory;

    private static string? TryResolveInstallRoot(string startDirectory)
    {
        string current;
        try
        {
            current = Path.GetFullPath(startDirectory);
        }
        catch (Exception exception) when (
            exception is ArgumentException or NotSupportedException)
        {
            return null;
        }

        for (int level = 0; level < 3; level++)
        {
            if (File.Exists(Path.Combine(current, "runtime", "BetterEndfieldNext.Host.dll")) &&
                Directory.Exists(Path.Combine(current, "modules")) &&
                File.Exists(Path.Combine(
                    current,
                    "loaders",
                    "BetterEndfieldNext.Injector.exe")))
            {
                return current;
            }

            DirectoryInfo? parent = Directory.GetParent(current);
            if (parent is null)
            {
                break;
            }
            current = parent.FullName;
        }

        return null;
    }

    public static async Task<ModConfiguration> LoadModConfigurationAsync(string mapperPath)
    {
        string path = GetNativeConfigurationPath(mapperPath);
        string? original = await SettingsFile.ReadAsync(path);
        var configuration = SettingsFile.Remember(ModConfiguration.CreateDefaults(), original);
        if (original is null) return configuration;
        configuration.Logging = ReadLogging(original);
        string[] lines = original.ReplaceLineEndings("\n").Split('\n');
        var values = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        bool inSection = false;
        bool inActionsSection = false;
        var actionValues = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        bool inGachaSection = false;
        var gachaValues = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (string sourceLine in lines)
        {
            string line = sourceLine.Trim();
            if (line.Length == 0 || line.StartsWith(';') || line.StartsWith('#'))
            {
                continue;
            }

            if (line.StartsWith('[') && line.EndsWith(']'))
            {
                string section = line[1..^1];
                inActionsSection = section.Equals("betterendfieldnext.actions", StringComparison.OrdinalIgnoreCase);
                inGachaSection = section.Equals("betterendfieldnext.gacha", StringComparison.OrdinalIgnoreCase);
                inSection = section.Equals("betterendfieldnext.model",
                    StringComparison.OrdinalIgnoreCase) ||
                    section.Equals("betterendfieldnext.voice",
                        StringComparison.OrdinalIgnoreCase) ||
                    section.Equals("betterendfieldnext.music",
                        StringComparison.OrdinalIgnoreCase) ||
                    section.Equals("betterendfieldnext.combat_stats",
                        StringComparison.OrdinalIgnoreCase) ||
                    section.Equals("betterendfieldnext.ui",
                        StringComparison.OrdinalIgnoreCase) ||
                    section.Equals("betterendfieldnext.camera",
                        StringComparison.OrdinalIgnoreCase) ||
                    section.Equals("betterendfieldnext.gacha",
                        StringComparison.OrdinalIgnoreCase);
                continue;
            }

            if (inActionsSection)
            {
                int actionSeparator = line.IndexOf('=');
                if (actionSeparator > 0)
                    actionValues[line[..actionSeparator].Trim()] = line[(actionSeparator + 1)..].Trim();
                continue;
            }

            if (inGachaSection)
            {
                int gachaSeparator = line.IndexOf('=');
                if (gachaSeparator > 0)
                    gachaValues[line[..gachaSeparator].Trim()] = line[(gachaSeparator + 1)..].Trim();
                continue;
            }
            if (!inSection)
            {
                continue;
            }

            int separator = line.IndexOf('=');
            if (separator > 0)
            {
                string key = line[..separator].Trim();
                string value = line[(separator + 1)..].Trim();
                values[key] = value;
            }
        }

        string actionSchema = Text(actionValues, "schema_version", "1");
        bool actionsUsable = actionSchema is "1" or "2" or "3";
        bool actionsEnabled = actionsUsable && Boolean(actionValues, "enabled", false);
        // Schema 1 and 2 had a single switch covering every supported character.
        string characters = Text(actionValues, "characters", string.Empty);
        bool listPresent = actionSchema == "3" && actionValues.ContainsKey("characters");
        configuration.ContinuousSpecialDashAglinaEnabled =
            actionsEnabled && (!listPresent || HasCharacter(characters, "aglina"));
        configuration.ContinuousSpecialDashLiinoEnabled =
            actionsEnabled && (!listPresent || HasCharacter(characters, "liino"));
        configuration.ContinuousSpecialDashJsspsiEnabled =
            actionsEnabled && listPresent && HasCharacter(characters, "jsspsi");
        // Missing preferences default off; preserve explicitly saved choices.
        configuration.LiinoCleanDashEnabled = Boolean(actionValues, "liino_clean", false);
        configuration.JsspsiQualityEnabled = Boolean(actionValues, "jsspsi_quality", false);
        configuration.Character = Text(values, "character", configuration.Character);
        configuration.FinalAction = Text(values, "final_action", configuration.FinalAction);
        configuration.ModelPath = Text(values, "model_path", configuration.ModelPath);
        configuration.ModelPathHash = Text(values, "model_path_hash", configuration.ModelPathHash);
        configuration.ModelBundleHash = Text(values, "model_bundle_hash", configuration.ModelBundleHash);
        configuration.SitLoopPath = Text(values, "sit_loop_path", configuration.SitLoopPath);
        configuration.SitLoopPathHash = Text(values, "sit_loop_path_hash", configuration.SitLoopPathHash);
        configuration.SitLoopLabel = Text(values, "sit_loop_label", configuration.SitLoopLabel);
        configuration.SitSpecialPath = Text(values, "sit_special_path", configuration.SitSpecialPath);
        configuration.SitSpecialPathHash = Text(values, "sit_special_path_hash", configuration.SitSpecialPathHash);
        configuration.SitSpecialLabel = Text(values, "sit_special_label", configuration.SitSpecialLabel);
        configuration.SitToWalkPath = Text(values, "sit_to_walk_path", configuration.SitToWalkPath);
        configuration.SitToWalkPathHash = Text(values, "sit_to_walk_path_hash", configuration.SitToWalkPathHash);
        configuration.SitToWalkLabel = Text(values, "sit_to_walk_label", configuration.SitToWalkLabel);
        configuration.FinalPath = Text(values, "final_path", configuration.FinalPath);
        configuration.FinalPathHash = Text(values, "final_path_hash", configuration.FinalPathHash);
        configuration.FinalLabel = Text(values, "final_label", configuration.FinalLabel);
        configuration.FinalNativeLoop = Boolean(values, "final_native_loop", configuration.FinalNativeLoop);
        configuration.StartYaw = Number(values, "start_yaw", configuration.StartYaw);
        configuration.TurnDuration = Number(values, "turn_duration", configuration.TurnDuration);
        configuration.Scale = Number(values, "scale", configuration.Scale);
        configuration.ForwardLeanSample = Number(
            values,
            "forward_lean_sample",
            configuration.ForwardLeanSample);
        configuration.SitLoopSpeed = Number(
            values,
            "sit_loop_speed",
            configuration.SitLoopSpeed);
        configuration.SitSpecialSpeed = Number(
            values,
            "sit_special_speed",
            configuration.SitSpecialSpeed);
        configuration.SitToWalkSpeed = Number(
            values,
            "sit_to_walk_speed",
            configuration.SitToWalkSpeed);
        configuration.FinalSpeed = Number(values, "final_speed", configuration.FinalSpeed);
        configuration.FinalLoop = Boolean(values, "final_loop", configuration.FinalLoop);
        configuration.ForceLoop = Boolean(values, "force_loop", configuration.ForceLoop);
        configuration.UseCrossfade = Boolean(
            values,
            "use_crossfade",
            configuration.UseCrossfade);
        configuration.LoopStart = Number(values, "loop_start", configuration.LoopStart);
        configuration.LoopEnd = Number(values, "loop_end", configuration.LoopEnd);
        configuration.CrossfadeDuration = Number(
            values,
            "crossfade_duration",
            configuration.CrossfadeDuration);
        configuration.OriginalTitleGender = Text(values, "original_title_gender", "") switch
        {
            "0" => 0,
            "1" => 1,
            "2" => 2,
            _ => -1
        };
        configuration.ModelReplacementEnabled = Boolean(
            values,
            configuration.UsesOriginalTitle() ? "original_title_enabled" : "model_replacement_enabled",
            configuration.ModelReplacementEnabled);
        configuration.LogoThemeEnabled = Boolean(
            values,
            "logo_theme_enabled",
            configuration.LogoThemeEnabled);
        configuration.LogoThemeColor = Text(
            values,
            "logo_theme_color",
            configuration.LogoThemeColor);
        configuration.VoiceRouterEnabled = Boolean(
            values,
            "voice_router_enabled",
            configuration.VoiceRouterEnabled);
        configuration.VoiceCustomReplacementsEnabled = Boolean(
            values,
            "voice_custom_replacements",
            configuration.VoiceCustomReplacementsEnabled);
        configuration.ReplaceNarrativeVoice = Boolean(
            values,
            "replace_narrative_voice",
            configuration.ReplaceNarrativeVoice);
        configuration.VoiceLanguageRules = VoiceRulesForEditor(
            Text(values, "voice_language_rules", configuration.VoiceLanguageRules));
        configuration.MusicReplacementEnabled = Boolean(
            values,
            "music_replacement_enabled",
            configuration.MusicReplacementEnabled);
        configuration.OmniMixBackendExe = Text(
            values, "backend_exe", configuration.OmniMixBackendExe);
        configuration.OmniMixClientId = Text(
            values, "client_id", configuration.OmniMixClientId);
        configuration.ReplaceLoginMusic = Boolean(
            values, "replace_login", configuration.ReplaceLoginMusic);
        configuration.ReplaceMetaMusic = Boolean(
            values, "replace_meta", configuration.ReplaceMetaMusic);
        configuration.ReplaceGameplayMusic = Boolean(
            values, "replace_gameplay", configuration.ReplaceGameplayMusic);
        configuration.MusicTargetLatency = Number(
            values, "target_latency", configuration.MusicTargetLatency);
        configuration.MusicPrebufferMilliseconds = Number(
            values, "prebuffer_ms", configuration.MusicPrebufferMilliseconds);
        configuration.FallbackToNativeMusic = Boolean(
            values, "fallback_to_native", configuration.FallbackToNativeMusic);
        // Generic keys such as "enabled" and "diagnostics" occur in several sections.
        string contents = original;
        configuration.CombatStatsEnabled = Boolean(
            values, "combat_stats_enabled", configuration.CombatStatsEnabled);
        configuration.HideDamageNumbers = Boolean(
            values, "hide_damage_numbers", configuration.HideDamageNumbers);
        configuration.CombatOverlayEnabled = Boolean(
            values, "overlay_enabled", configuration.CombatOverlayEnabled);
        configuration.CombatOverlayVisible = Boolean(
            values, "overlay_visible", configuration.CombatOverlayVisible);
        configuration.CombatRdpsDisplay = Boolean(
            values, "rdps_display", configuration.CombatRdpsDisplay);
        string legacyCombatHotkey = Text(
            values, "hotkey_start", configuration.CombatToggleHotkey);
        configuration.CombatToggleHotkey = Text(
            values, "hotkey_toggle", legacyCombatHotkey);
        configuration.CombatOverlayHotkey = Text(
            values, "overlay_hotkey", configuration.CombatOverlayHotkey);
        configuration.AutoDungeonSession = Boolean(
            values, "auto_dungeon_session", configuration.AutoDungeonSession);
        configuration.UiEnhancementEnabled = Boolean(
            values, "ui_enhancement_enabled",
            Boolean(ReadIniSection(contents, "betterendfieldnext.ui"), "enabled", configuration.UiEnhancementEnabled));
        configuration.MobileUiEnabled = Boolean(
            values, "mobile_ui_enabled", configuration.MobileUiEnabled);
        configuration.HideUidEnabled = Boolean(
            values, "hide_uid_enabled", configuration.HideUidEnabled);
        configuration.HideHudEnabled = Boolean(
            values, "hide_hud_enabled", configuration.HideHudEnabled);
        configuration.HideHudToggleHotkey = Text(
            values, "hide_hud_hotkey", configuration.HideHudToggleHotkey);
        configuration.FreeCameraEnabled = Boolean(
            values, "free_camera_enabled", configuration.FreeCameraEnabled);
        configuration.DisableDitherEnabled = Boolean(
            values, "disable_dither_enabled", configuration.DisableDitherEnabled);
        configuration.PauseGameInFreeCamera = Boolean(
            values, "pause_enabled",
            Boolean(values, "pause_game_enabled", configuration.PauseGameInFreeCamera));
        configuration.FreeCameraToggleHotkey = Text(
            values, "toggle_hotkey", configuration.FreeCameraToggleHotkey);
        configuration.WorldPauseToggleHotkey = Text(
            values, "pause_hotkey", configuration.WorldPauseToggleHotkey);
        configuration.FreeCameraMovementSpeed = Number(
            values, "movement_speed", configuration.FreeCameraMovementSpeed);
        configuration.FreeCameraFieldOfView = Number(
            values, "field_of_view", configuration.FreeCameraFieldOfView);
        configuration.FreeCameraExtras = FreeCameraExtras.FromValues(ReadIniSection(contents, "betterendfieldnext.camera"));
        configuration.GachaEnabled = Boolean(gachaValues, "enabled", configuration.GachaEnabled);
        configuration.MediaScreen = MediaScreenConfiguration.FromValues(ReadIniSection(
            contents, "betterendfieldnext.media_screen"));
        configuration.WeaponAppearance = WeaponAppearanceConfiguration.FromValues(ReadIniSection(
            contents, "betterendfieldnext.weapon_appearance"));
        return configuration;
    }

    internal static Dictionary<string, string> ReadIniSection(string contents, string sectionName)
    {
        var values = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        bool inSection = false;
        foreach (string sourceLine in contents.Replace("\r\n", "\n").Split('\n'))
        {
            string line = sourceLine.Trim();
            if (line.Length == 0 || line.StartsWith(';') || line.StartsWith('#')) continue;
            if (line.StartsWith('[') && line.EndsWith(']'))
            {
                inSection = line.Equals($"[{sectionName}]", StringComparison.OrdinalIgnoreCase);
                continue;
            }
            int equals = line.IndexOf('=');
            if (inSection && equals > 0)
                values[line[..equals].Trim()] = line[(equals + 1)..].Trim();
        }
        return values;
    }

    // Change only owned keys. Keep comments, unknown keys, and unrelated sections.
    private static string PatchSection(string text, string section, Dictionary<string, string> changes)
    {
        var pending = new Dictionary<string, string>(changes, StringComparer.OrdinalIgnoreCase);
        string header = $"[{section}]";
        var output = new StringBuilder();
        bool active = false, found = false;
        void Flush()
        {
            foreach (var (key, value) in pending) output.AppendLine($"{key}={value}");
            pending.Clear();
        }

        using var reader = new StringReader(text);
        while (reader.ReadLine() is { } source)
        {
            string line = source.Trim();
            if (line.StartsWith('[') && line.EndsWith(']'))
            {
                if (active) Flush();
                active = line.Equals(header, StringComparison.OrdinalIgnoreCase);
                found |= active;
            }
            if (active && line.IndexOf('=') is int separator && separator > 0)
            {
                string key = line[..separator].Trim();
                if (pending.Remove(key, out var replacement))
                {
                    output.AppendLine($"{key}={replacement}");
                    continue;
                }
                if (changes.Keys.Contains(key, StringComparer.OrdinalIgnoreCase)) continue;
            }
            output.AppendLine(source);
        }
        if (!found) output.AppendLine(header);
        Flush();
        return output.ToString();
    }

    public static string GetNativeConfigurationPath(string _) =>
        Path.Combine(SettingsDirectory, NativeConfigurationFileName);

    public static string GetLogPath(string _)
    {
        string logDirectory = Path.Combine(SettingsDirectory, "logs");
        Directory.CreateDirectory(logDirectory);
        return Path.Combine(logDirectory, LogFileName);
    }

    private static string Text(
        IReadOnlyDictionary<string, string> values,
        string key,
        string fallback) =>
        values.TryGetValue(key, out string? value) && !string.IsNullOrWhiteSpace(value)
            ? value
            : fallback;

    // The native module reads the same comma separated codename list.
    private static bool HasCharacter(string list, string codename)
    {
        foreach (string entry in list.Split(','))
            if (entry.Trim().Equals(codename, StringComparison.OrdinalIgnoreCase)) return true;
        return false;
    }

    private static double Number(
        IReadOnlyDictionary<string, string> values,
        string key,
        double fallback) =>
        values.TryGetValue(key, out string? value) &&
        double.TryParse(value, NumberStyles.Float, CultureInfo.InvariantCulture, out double number)
            && double.IsFinite(number) ? number : fallback;

    private static bool Boolean(
        IReadOnlyDictionary<string, string> values,
        string key,
        bool fallback) =>
        values.TryGetValue(key, out string? value)
            ? value.Equals("true", StringComparison.OrdinalIgnoreCase) ||
                value.Equals("1", StringComparison.OrdinalIgnoreCase) ||
                value.Equals("yes", StringComparison.OrdinalIgnoreCase) ||
                value.Equals("on", StringComparison.OrdinalIgnoreCase)
             : fallback;

    private static string VoiceRulesForEditor(string value) => string.Join(
        Environment.NewLine,
        value.Split(
            [',', ';'],
            StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries));
}
