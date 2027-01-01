using System.Globalization;
using System.Text;
using BetterEndfieldNext.Core.Services;

namespace BetterEndfieldNext.Core.Models;

internal sealed class ModConfiguration
{
    public LoggingConfiguration Logging { get; set; } = new();
    public MediaScreenConfiguration MediaScreen { get; set; } = new();
    public WeaponAppearanceConfiguration WeaponAppearance { get; set; } = new();
    public bool GachaEnabled { get; set; }
    public string Character { get; set; } = "chr_0013_aglina";

    public string FinalAction { get; set; } =
        "a_actor_aglina_dialog_state_shy2_walk_loop";

    public string ModelPath { get; set; } = string.Empty;

    public string ModelPathHash { get; set; } = string.Empty;

    public string ModelBundleHash { get; set; } = string.Empty;

    public string SitLoopPath { get; set; } = string.Empty;

    public string SitLoopPathHash { get; set; } = string.Empty;

    public string SitLoopLabel { get; set; } = string.Empty;

    public string SitSpecialPath { get; set; } = string.Empty;

    public string SitSpecialPathHash { get; set; } = string.Empty;

    public string SitSpecialLabel { get; set; } = string.Empty;

    public string SitToWalkPath { get; set; } = string.Empty;

    public string SitToWalkPathHash { get; set; } = string.Empty;

    public string SitToWalkLabel { get; set; } = string.Empty;

    public string FinalPath { get; set; } = string.Empty;

    public string FinalPathHash { get; set; } = string.Empty;

    public string FinalLabel { get; set; } = string.Empty;

    public bool FinalNativeLoop { get; set; }

    public double StartYaw { get; set; } = -120.0;

    public double TurnDuration { get; set; } = 3.0333335;

    public double Scale { get; set; } = 1.0;

    public double ForwardLeanSample { get; set; } = 1.0;

    public double SitLoopSpeed { get; set; } = 1.0;

    public double SitSpecialSpeed { get; set; } = 1.0;

    public double SitToWalkSpeed { get; set; } = 1.0;

    public double FinalSpeed { get; set; } = 1.0;

    public bool FinalLoop { get; set; } = true;

    public bool ForceLoop { get; set; }

    public bool UseCrossfade { get; set; }

    public double LoopStart { get; set; } = 0.968;

    public double LoopEnd { get; set; } = 2.3760002;

    public double CrossfadeDuration { get; set; } = 0.20;

    // -1 selects the saved custom preset. Unity uses 0/1/2 for unset/male/female.
    public int OriginalTitleGender { get; set; } = -1;

    public bool UsesOriginalTitle() => OriginalTitleGender is >= 0 and <= 2;

    public bool ModelReplacementEnabled { get; set; } = false;

    public bool LogoThemeEnabled { get; set; } = false;

    public string LogoThemeColor { get; set; } = "#FFC928";

    public bool VoiceRouterEnabled { get; set; } = false;

    public bool VoiceCustomReplacementsEnabled { get; set; } = false;

    public bool ReplaceNarrativeVoice { get; set; } = true;


    public string VoiceLanguageRules { get; set; } = string.Empty;
    public string UnrecognizedVoiceRules { get; private set; } = string.Empty;

    public bool MusicReplacementEnabled { get; set; } = false;

    public string OmniMixBackendExe { get; set; } = string.Empty;

    public string OmniMixClientId { get; set; } = string.Empty;

    public bool ReplaceLoginMusic { get; set; } = true;

    public bool ReplaceMetaMusic { get; set; } = true;

    public bool ReplaceGameplayMusic { get; set; } = true;

    public double MusicTargetLatency { get; set; } = 0.4;

    public double MusicPrebufferMilliseconds { get; set; } = 150.0;

    public bool FallbackToNativeMusic { get; set; } = true;


    public bool CombatStatsEnabled { get; set; } = false;

    public bool HideDamageNumbers { get; set; } = false;

    public bool CombatOverlayEnabled { get; set; } = true;

    public bool CombatOverlayVisible { get; set; } = true;

    public bool CombatRdpsDisplay { get; set; } = false;

    public string CombatToggleHotkey { get; set; } = "F11";

    public string CombatOverlayHotkey { get; set; } = "F12";

    public bool AutoDungeonSession { get; set; } = true;

    public bool UiEnhancementEnabled { get; set; } = false;

    public bool MobileUiEnabled { get; set; } = false;

    public bool HideUidEnabled { get; set; } = false;

    public bool HideHudEnabled { get; set; } = false;

    public string HideHudToggleHotkey { get; set; } = "0";

    public bool FreeCameraEnabled { get; set; } = false;

    // One switch per supported character. The native module keys its per-character
    // profiles on the same codenames, so adding a character only adds a name here.
    public bool ContinuousSpecialDashAglinaEnabled { get; set; } = false;

    public bool ContinuousSpecialDashLiinoEnabled { get; set; } = false;

    public bool ContinuousSpecialDashJsspsiEnabled { get; set; } = false;

    public bool LiinoCleanDashEnabled { get; set; } = false;

    // Optional Jsspsi loop quality: seam split with hard-cut rewinds plus an
    // accessory lap, from data compiled into the module. Default off.
    public bool JsspsiQualityEnabled { get; set; } = false;

    public bool ContinuousSpecialDashEnabled =>
        ContinuousSpecialDashAglinaEnabled || ContinuousSpecialDashLiinoEnabled || ContinuousSpecialDashJsspsiEnabled;

    public string ContinuousSpecialDashCharacters
    {
        get
        {
            var names = new List<string>(3);
            if (ContinuousSpecialDashAglinaEnabled) names.Add("aglina");
            if (ContinuousSpecialDashLiinoEnabled) names.Add("liino");
            if (ContinuousSpecialDashJsspsiEnabled) names.Add("jsspsi");
            return string.Join(',', names);
        }
    }

    public string ToActionsIniSection() =>
        "[betterendfieldnext.actions]" + Environment.NewLine +
        "schema_version=3" + Environment.NewLine +
        $"enabled={(ContinuousSpecialDashEnabled ? "true" : "false")}" + Environment.NewLine +
        $"characters={ContinuousSpecialDashCharacters}" + Environment.NewLine +
        $"liino_clean={(LiinoCleanDashEnabled ? "true" : "false")}" + Environment.NewLine +
        $"jsspsi_quality={(JsspsiQualityEnabled ? "true" : "false")}" + Environment.NewLine;

    public bool DisableDitherEnabled { get; set; } = false;

    public bool PauseGameInFreeCamera { get; set; } = false;

    public string FreeCameraToggleHotkey { get; set; } = "9";

    public string WorldPauseToggleHotkey { get; set; } = "8";

    public double FreeCameraMovementSpeed { get; set; } = 5.0;

    public double FreeCameraFieldOfView { get; set; } = 60.0;

    public FreeCameraExtras FreeCameraExtras { get; set; } = new();

    public bool RequiresInjection() =>
        (ModelReplacementEnabled && !UsesOriginalTitle()) || LogoThemeEnabled ||
        VoiceRouterEnabled || VoiceCustomReplacementsEnabled || MusicReplacementEnabled ||
        CombatStatsEnabled || HideDamageNumbers || GachaEnabled ||
        UiEnhancementEnabled || MobileUiEnabled || HideUidEnabled || HideHudEnabled ||
        FreeCameraEnabled || DisableDitherEnabled || PauseGameInFreeCamera || FreeCameraExtras.RequiresCameraModule ||
        ContinuousSpecialDashEnabled || MediaScreen.Enabled || WeaponAppearance.Enabled;

    public static ModConfiguration CreateDefaults() => new();

    private static string[] VoiceRows(string value) =>
        value.Split(['\r', '\n', ',', ';'], StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);

    private static bool TryVoiceRule(string rule, out string speaker, out string language)
    {
        int separator = rule.IndexOfAny([':', '=']);
        speaker = separator > 0 ? rule[..separator].Trim() : "";
        language = separator > 0 ? rule[(separator + 1)..].Trim().ToUpperInvariant() switch
        {
            "CHINESE" or "CN" or "ZH" => "Chinese",
            "ENGLISH" or "EN" => "English",
            "JAPANESE" or "JP" or "JA" => "Japanese",
            "KOREAN" or "KO" or "KR" => "Korean",
            "FOLLOWGLOBAL" or "GLOBAL" or "DEFAULT" => "FollowGlobal",
            _ => ""
        } : "";
        return speaker is not ("" or "." or "..") && speaker.IndexOfAny(['\0', '/', '\\']) < 0 && language.Length > 0;
    }

    // An unsupported line must not invalidate the entire native routing table.
    // Keep the original spelling so an updated editor can recover it later.
    internal void LoadVoiceRules(string rules, string unrecognized)
    {
        var active = new List<string>();
        var retained = new List<string>();
        foreach (var row in VoiceRows(rules).Concat(VoiceRows(unrecognized)))
            (TryVoiceRule(row, out _, out _) ? active : retained).Add(row);
        VoiceLanguageRules = string.Join(Environment.NewLine, active);
        UnrecognizedVoiceRules = string.Join(Environment.NewLine, retained);
    }

    // Edit the latest document under the voice preparation lock. Only the
    // chosen speaker's duplicates are coalesced, never the rest of the list.
    internal void EditVoiceRule(string speaker, string? language)
    {
        if (string.IsNullOrWhiteSpace(speaker) || speaker.IndexOfAny([':', '=', ',', ';', '\n', '\r']) >= 0 ||
            (language != null && language.IndexOfAny([',', ';', '\n', '\r']) >= 0) ||
            !TryVoiceRule($"{speaker}:{language ?? "FollowGlobal"}", out var id, out var canonical))
            throw new ArgumentException("配音规则格式错误。");
        var entries = VoiceRows(VoiceLanguageRules).ToList();
        entries.RemoveAll(row => TryVoiceRule(row, out var key, out _) &&
            id.Equals(key, StringComparison.OrdinalIgnoreCase));
        if (language != null) entries.Add($"{id}:{canonical}");
        VoiceLanguageRules = string.Join(Environment.NewLine, entries);
    }

    internal void RemoveUnrecognizedVoiceRule(string row)
    {
        var retained = VoiceRows(UnrecognizedVoiceRules).ToList();
        retained.Remove(row);
        UnrecognizedVoiceRules = string.Join(Environment.NewLine, retained);
    }

    // The native router uses a case-insensitive speaker identity. Repeated
    // entries keep their original position and the last requested language.
    internal static Dictionary<string, string> ParseVoiceRules(string value)
    {
        var result = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var rule in VoiceRows(value))
        {
            if (!TryVoiceRule(rule, out var speaker, out var language))
                throw new ArgumentException($"配音规则格式错误：{rule}");
            result[speaker] = language;
        }
        return result;
    }

    internal static string NormalizeVoiceRules(string value) =>
        string.Join(',', ParseVoiceRules(value).Select(pair => $"{pair.Key}:{pair.Value}"));

    internal void ValidateReplacement()
    {
        if (!ModelReplacementEnabled || UsesOriginalTitle()) return;
        static bool Valid(string path, string hash)
        {
            bool hex = hash.StartsWith("0x", StringComparison.OrdinalIgnoreCase);
            return !string.IsNullOrWhiteSpace(path) && ulong.TryParse(hex ? hash[2..] : hash,
                hex ? NumberStyles.HexNumber : NumberStyles.Integer, CultureInfo.InvariantCulture, out var parsed) && parsed > 0;
        }
        if (!Valid(ModelPath, ModelPathHash) || !Valid(SitLoopPath, SitLoopPathHash) ||
            !Valid(SitSpecialPath, SitSpecialPathHash) || !Valid(SitToWalkPath, SitToWalkPathHash) ||
            !Valid(FinalPath, FinalPathHash))
            throw new ArgumentException("开屏角色或动作资源不完整，请重新选择预设。");
        CheckNumber(Scale, 0.05, 10);
        ValidateCrossfade();
    }

    internal static double CheckNumber(double value, double min, double max)
    {
        // Match the precision written by ToIni before validating the interval.
        value = Math.Round(value, 8);
        if (!double.IsFinite(value) || value < min || value > max)
            throw new ArgumentException($"开屏数值须在 {min}–{max} 之间。");
        return value;
    }

    internal void ValidateCrossfade()
    {
        if (!UseCrossfade) return;
        LoopStart = CheckNumber(LoopStart, 0, 30);
        LoopEnd = CheckNumber(LoopEnd, 0.05, 60);
        // The native parser compares single-precision endpoints. In particular
        // a valid 0.10 to 0.15 interval must survive the round trip.
        if ((float)LoopEnd < (float)LoopStart + 0.05f)
            throw new ArgumentException("循环区间至少需要 0.05 秒。");
        CrossfadeDuration = CheckNumber(Math.Min(CrossfadeDuration, (LoopEnd - LoopStart) * 0.5), 0.01, 30);
    }

    public string ToIni(string? language = null)
    {
        static string Number(double value) =>
            value.ToString("0.########", CultureInfo.InvariantCulture);
        static string Boolean(bool value) => value ? "true" : "false";

        var text = new StringBuilder();
        text.AppendLine("; Better Endfield Next runtime configuration");
        text.AppendLine("; Visual and language changes are hot-reloaded; model changes apply on the next injection.");
        text.AppendLine();
        text.AppendLine("[Logging]");
        foreach (var (name, value) in Logging.ToValues()) text.AppendLine($"{name}={value}");
        text.AppendLine();
        text.AppendLine("[betterendfieldnext.model]");
        text.AppendLine("schema_version=5");
        bool customModel = ModelReplacementEnabled && !UsesOriginalTitle();
        text.AppendLine($"enabled={Boolean(customModel || LogoThemeEnabled)}");
        text.AppendLine($"model_replacement_enabled={Boolean(customModel)}");
        text.AppendLine($"original_title_enabled={Boolean(ModelReplacementEnabled && UsesOriginalTitle())}");
        text.AppendLine($"original_title_gender={OriginalTitleGender.ToString(CultureInfo.InvariantCulture)}");
        text.AppendLine($"logo_theme_enabled={Boolean(LogoThemeEnabled)}");
        text.AppendLine($"logo_theme_color={LogoThemeColor}");
        text.AppendLine($"character={Character}");
        text.AppendLine($"final_action={FinalAction}");
        text.AppendLine($"model_path={ModelPath}");
        if (!string.IsNullOrWhiteSpace(ModelPathHash)) text.AppendLine($"model_path_hash={ModelPathHash}");
        if (!string.IsNullOrWhiteSpace(ModelBundleHash)) text.AppendLine($"model_bundle_hash={ModelBundleHash}");
        text.AppendLine($"sit_loop_path={SitLoopPath}");
        if (!string.IsNullOrWhiteSpace(SitLoopPathHash)) text.AppendLine($"sit_loop_path_hash={SitLoopPathHash}");
        text.AppendLine($"sit_loop_label={SitLoopLabel}");
        text.AppendLine($"sit_special_path={SitSpecialPath}");
        if (!string.IsNullOrWhiteSpace(SitSpecialPathHash)) text.AppendLine($"sit_special_path_hash={SitSpecialPathHash}");
        text.AppendLine($"sit_special_label={SitSpecialLabel}");
        text.AppendLine($"sit_to_walk_path={SitToWalkPath}");
        if (!string.IsNullOrWhiteSpace(SitToWalkPathHash)) text.AppendLine($"sit_to_walk_path_hash={SitToWalkPathHash}");
        text.AppendLine($"sit_to_walk_label={SitToWalkLabel}");
        text.AppendLine($"final_path={FinalPath}");
        if (!string.IsNullOrWhiteSpace(FinalPathHash)) text.AppendLine($"final_path_hash={FinalPathHash}");
        text.AppendLine($"final_label={FinalLabel}");
        text.AppendLine($"final_native_loop={Boolean(FinalNativeLoop)}");
        text.AppendLine($"start_yaw={Number(StartYaw)}");
        text.AppendLine($"turn_duration={Number(TurnDuration)}");
        text.AppendLine($"scale={Number(Scale)}");
        text.AppendLine($"forward_lean_sample={Number(ForwardLeanSample)}");
        text.AppendLine($"sit_loop_speed={Number(SitLoopSpeed)}");
        text.AppendLine($"sit_special_speed={Number(SitSpecialSpeed)}");
        text.AppendLine($"sit_to_walk_speed={Number(SitToWalkSpeed)}");
        text.AppendLine($"final_speed={Number(FinalSpeed)}");
        text.AppendLine($"final_loop={Boolean(FinalLoop)}");
        text.AppendLine($"force_loop={Boolean(ForceLoop)}");
        text.AppendLine($"use_crossfade={Boolean(UseCrossfade)}");
        text.AppendLine($"loop_start={Number(LoopStart)}");
        text.AppendLine($"loop_end={Number(LoopEnd)}");
        text.AppendLine($"crossfade_duration={Number(CrossfadeDuration)}");
        text.AppendLine();
        text.AppendLine("[betterendfieldnext.voice]");
        text.AppendLine("; speakerChannel:Chinese|English|Japanese|Korean|FollowGlobal");
        text.AppendLine($"enabled={Boolean(VoiceRouterEnabled || VoiceCustomReplacementsEnabled)}");
        text.AppendLine($"voice_router_enabled={Boolean(VoiceRouterEnabled)}");
        text.AppendLine($"voice_custom_replacements={Boolean(VoiceCustomReplacementsEnabled)}");
        text.AppendLine($"replace_narrative_voice={Boolean(ReplaceNarrativeVoice)}");
        text.AppendLine($"voice_language_rules={string.Join(',', VoiceRows(VoiceLanguageRules))}");
        text.AppendLine($"unrecognized_voice_rules={string.Join(',', VoiceRows(UnrecognizedVoiceRules))}");
        text.AppendLine();
        text.AppendLine("[betterendfieldnext.music]");
        text.AppendLine("schema_version=1");
        // "enabled" loads the module; MMD music uses it without OmniMix.
        text.AppendLine($"enabled={Boolean(MusicReplacementEnabled || FreeCameraExtras.RequiresMusicModule || MediaScreen.RequiresMusicModule)}");
        text.AppendLine($"music_replacement_enabled={Boolean(MusicReplacementEnabled)}");
        text.AppendLine($"local_playback_enabled={Boolean(FreeCameraExtras.RequiresMusicModule || MediaScreen.RequiresAudio)}");
        text.AppendLine($"backend_exe={OmniMixBackendExe}");
        text.AppendLine($"client_id={OmniMixClientId}");
        text.AppendLine($"replace_login={Boolean(ReplaceLoginMusic)}");
        text.AppendLine($"replace_meta={Boolean(ReplaceMetaMusic)}");
        text.AppendLine($"replace_gameplay={Boolean(ReplaceGameplayMusic)}");
        text.AppendLine($"target_latency={Number(MusicTargetLatency)}");
        text.AppendLine($"prebuffer_ms={Number(MusicPrebufferMilliseconds)}");
        text.AppendLine($"fallback_to_native={Boolean(FallbackToNativeMusic)}");
        text.AppendLine();
        text.AppendLine("[betterendfieldnext.combat_stats]");
        text.AppendLine("schema_version=2");
        text.AppendLine($"enabled={Boolean(CombatStatsEnabled || HideDamageNumbers)}");
        text.AppendLine($"combat_stats_enabled={Boolean(CombatStatsEnabled)}");
        text.AppendLine($"hide_damage_numbers={Boolean(HideDamageNumbers)}");
        text.AppendLine($"overlay_enabled={Boolean(CombatOverlayEnabled)}");
        text.AppendLine($"overlay_visible={Boolean(CombatOverlayVisible)}");
        text.AppendLine($"rdps_display={Boolean(CombatRdpsDisplay)}");
        text.AppendLine($"hotkey_toggle={CombatToggleHotkey}");
        text.AppendLine($"overlay_hotkey={CombatOverlayHotkey}");
        text.AppendLine($"auto_dungeon_session={Boolean(AutoDungeonSession)}");
        text.AppendLine();
        text.AppendLine("[betterendfieldnext.ui]");
        text.AppendLine("schema_version=3");
        text.AppendLine($"enabled={Boolean(UiEnhancementEnabled || MobileUiEnabled || HideUidEnabled || HideHudEnabled)}");
        text.AppendLine($"mobile_ui_enabled={Boolean(MobileUiEnabled)}");
        text.AppendLine($"hide_uid_enabled={Boolean(HideUidEnabled)}");
        text.AppendLine($"hide_hud_enabled={Boolean(HideHudEnabled)}");
        text.AppendLine($"hide_hud_hotkey={HideHudToggleHotkey}");
        text.AppendLine();
        text.AppendLine("[betterendfieldnext.camera]");
        text.AppendLine("schema_version=4");
        text.AppendLine($"enabled={Boolean(FreeCameraEnabled || DisableDitherEnabled || PauseGameInFreeCamera || FreeCameraExtras.RequiresCameraModule)}");
        text.AppendLine($"free_camera_enabled={Boolean(FreeCameraEnabled)}");
        text.AppendLine($"disable_dither_enabled={Boolean(DisableDitherEnabled)}");
        text.AppendLine($"pause_enabled={Boolean(PauseGameInFreeCamera)}");
        text.AppendLine($"toggle_hotkey={FreeCameraToggleHotkey}");
        text.AppendLine($"pause_hotkey={WorldPauseToggleHotkey}");
        text.AppendLine($"movement_speed={Number(FreeCameraMovementSpeed)}");
        text.AppendLine($"field_of_view={Number(FreeCameraFieldOfView)}");
        text.Append(FreeCameraExtras.ToIniLines());
        text.AppendLine();
        text.AppendLine(ToActionsIniSection());
        text.AppendLine();
        text.AppendLine("[betterendfieldnext.gacha]");
        text.AppendLine($"enabled={Boolean(GachaEnabled)}");
        text.AppendLine();
        text.AppendLine("[Launcher]");
        text.AppendLine("Language=" + LocalizationService.ResolveLanguage(language).Replace('-', '_'));
        text.AppendLine();
        text.Append(MediaScreen.ToIni());
        text.Append(WeaponAppearance.ToIni());
        return text.ToString();
    }
}
