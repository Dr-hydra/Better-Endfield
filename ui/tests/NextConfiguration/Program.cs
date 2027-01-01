using BetterEndfieldNext.Core.Models;

static class Program
{
    static int checks;
    static void Require(bool value, string message)
    {
        if (!value) throw new InvalidOperationException(message);
        checks++;
    }
    static string Camera(ModConfiguration configuration)
    {
        string ini = configuration.ToIni();
        int start = ini.IndexOf("[betterendfieldnext.camera]", StringComparison.Ordinal);
        int end = ini.IndexOf("[betterendfieldnext.actions]", start, StringComparison.Ordinal);
        return ini[start..end].Replace("\r\n", "\n", StringComparison.Ordinal);
    }
    static void Main()
    {
        foreach (var key in new[] { "、", "\\", "OEM_5", "BACKSLASH" })
            Require(BetterEndfieldNext.Core.Services.HotkeyService.TryNormalize(key, out var normalizedKey) && normalizedKey=="BACKSLASH", "Outline key alias was rejected.");
        Require(BetterEndfieldNext.Core.Services.HotkeyService.TryNormalize("CTRL+、", out var chord) && chord=="CTRL+BACKSLASH", "Outline hotkey modifiers were lost.");
        var outline = FreeCameraExtras.FromValues(new Dictionary<string, string> {
            ["vmd_outline"]="true", ["vmd_outline_width"]="7.5", ["vmd_eyes_enabled"]="true", ["vmd_motion_weight"]="0.5",
            ["character_outline_enabled"]="true", ["character_outline_hotkey"]="CTRL+BACKSLASH",
            ["character_outline_slot2_enabled"]="false", ["character_outline_slot3_color"]="#12A0ff",
            ["character_outline_slot3_width"]="0.12", ["character_outline_slot4_width"]="NaN",
            ["character_outline_slot4_intensity"]="999", ["character_outline_slot4_opacity"]="-1"
        });
        Require(outline.RequiresCameraModule && outline.CharacterOutlineHotkey=="CTRL+BACKSLASH", "Outline alone must enable Camera and retain its independent hotkey.");
        Require(!outline.CharacterOutlineSlots[1].Enabled && outline.CharacterOutlineSlots[2].Color=="12A0FF", "Per-slot switches and colors were lost.");
        Require(outline.CharacterOutlineSlots[2].Width==0.12 && outline.CharacterOutlineSlots[3].Width==0.06 &&
            outline.CharacterOutlineSlots[3].Intensity==100 && outline.CharacterOutlineSlots[3].Opacity==0, "Outline numeric validation failed.");
        string outlineIni=outline.ToIniLines();
        Require(outlineIni.Contains("character_outline_slot3_color=12A0FF") && outlineIni.Contains("character_outline_slot2_enabled=false") &&
            !outlineIni.Contains("vmd_outline=") && !outlineIni.Contains("vmd_outline_width=") &&
            !outlineIni.Contains("vmd_eyes_enabled=") && !outlineIni.Contains("vmd_motion_weight=") &&
            outline.VmdOutline && outline.VmdOutlineWidth == 7.5 && outline.CharacterOutlineSlots[0].Width == 0.06, "Independent outline serialization or retired setting removal failed.");
        var dance = FreeCameraExtras.FromValues(new Dictionary<string, string> {
            ["vmd_squad_follow"]="true", ["vmd_per_actor_anchor"]="true"
        });
        Require(dance.VmdPlacement == "individual" && dance.VmdSquadFollow && !dance.VmdSceneCast, "Original squad positioning changed.");
        dance.VmdSceneCast = true;
        Require(dance.SetVmdPlacement("moving") && !dance.SetVmdPlacement("unknown") && dance.VmdPlacement == "moving",
            "A positioning selection must update atomically.");
        var roundTrip = FreeCameraExtras.FromValues(dance.ToIniLines().Split('\n', StringSplitOptions.RemoveEmptyEntries)
            .Select(line => line.Trim().Split('=', 2)).ToDictionary(parts => parts[0], parts => parts[1]));
        Require(roundTrip.VmdAllowMovement && !roundTrip.VmdPerActorAnchor && roundTrip.VmdSceneCast && roundTrip.VmdSquadFollow,
            "Movement and dancer selections did not round trip.");
        Require(roundTrip.SetVmdPlacement("formation") && !roundTrip.VmdAllowMovement && !roundTrip.VmdPerActorAnchor,
            "Returning to choreography left a position override enabled.");
        var configuration = new ModConfiguration();
        Require(Camera(configuration).Contains("\nenabled=false\n", StringComparison.Ordinal), "All disabled camera controls must leave the module disabled.");
        configuration.PauseGameInFreeCamera = true;
        string pause = Camera(configuration);
        Require(pause.Contains("\nenabled=true\n", StringComparison.Ordinal) && pause.Contains("\npause_enabled=true\n", StringComparison.Ordinal), "Freeze alone must load and enable the camera module.");
        Require(pause.Contains("\nfree_camera_enabled=false\n", StringComparison.Ordinal), "Standalone freeze must not enable free camera.");
        Require(!pause.Contains("first_person", StringComparison.Ordinal), "Next must not publish retired settings.");
        configuration.PauseGameInFreeCamera = false;
        configuration.FreeCameraExtras.MmdEnabled = true;
        Require(Camera(configuration).Contains("\nenabled=true\n", StringComparison.Ordinal), "MMD alone must still enable its camera runtime.");
        configuration.FreeCameraExtras.MmdEnabled = false;
        configuration.FreeCameraExtras.CharacterOutlineEnabled=true;
        Require(Camera(configuration).Contains("\nenabled=true\n", StringComparison.Ordinal), "Outline-only configuration did not enable the native module.");
        configuration.FreeCameraExtras.CharacterOutlineEnabled=false;
        configuration.MusicReplacementEnabled = false;
        configuration.MediaScreen.Enabled = true;
        var screenDefaults = MediaScreenConfiguration.FromValues(new Dictionary<string, string>());
        Require(screenDefaults.WallScreenEnabled && screenDefaults.DeskScreenEnabled && screenDefaults.DeskFitMode == "fit",
            "Existing media configurations must retain both screen targets and default to aspect-preserving fit.");
        var screenTargets = MediaScreenConfiguration.FromValues(new Dictionary<string, string> {
            ["enabled"] = "true", ["source"] = "video", ["wall_screen_enabled"] = "false", ["desk_screen_enabled"] = "true", ["desk_fit_mode"] = "crop"
        });
        Require(!screenTargets.WallScreenEnabled && screenTargets.DeskScreenEnabled && screenTargets.DeskFitMode == "crop" &&
            screenTargets.ToIni().Contains("wall_screen_enabled=false") && screenTargets.ToIni().Contains("desk_fit_mode=crop"),
            "Independent screen targets and fit mode must round trip.");
        screenTargets.DeskScreenEnabled = false;
        Require(!screenTargets.RequiresAudio && !screenTargets.RequiresMusicModule,"Disabled display targets must not request media audio or BGM control.");
        Require(configuration.MediaScreen.Hotkey == "-", "Media screen default must use the main-keyboard minus key.");
        Require(configuration.MediaScreen.PauseHotkey == "CTRL+-" && configuration.MediaScreen.ControlHotkey == "ALT+-" &&
            configuration.MediaScreen.ToIni().Contains("pause_hotkey=CTRL+-") && configuration.MediaScreen.ToIni().Contains("control_hotkey=ALT+-"),
            "Video pause and window control must default to Ctrl+- and Alt+-.");
        configuration.MediaScreen.Source = "window";
        Require(configuration.MediaScreen.RequiresMusicModule && !configuration.MediaScreen.RequiresAudio &&
            configuration.ToIni().Contains("pause_window_bgm=true"), "Window BGM pause must load Music independently of local file playback.");
        configuration.MediaScreen.PauseWindowBgm = false;
        Require(!configuration.MediaScreen.RequiresMusicModule, "Window source with BGM pause off must not require Music.");
        configuration.MediaScreen.PauseWindowBgm = true;
        var customOutput = MediaScreenConfiguration.FromValues(new Dictionary<string, string> { ["width"] = "3840", ["height"] = "2160", ["fps"] = "120" });
        Require(customOutput.Width == 3840 && customOutput.Height == 2160 && customOutput.Fps == 120, "4K/120 configuration was clamped to old limits.");
        var migrated = MediaScreenConfiguration.FromValues(new Dictionary<string, string> { ["hotkey_vk"] = "119" });
        Require(migrated.Hotkey == "-", "Old prototype F8 default must migrate to minus.");
        var keys = MediaScreenConfiguration.FromValues(new Dictionary<string, string> { ["toggle_hotkey"] = "CTRL+-", ["pause_hotkey"] = "ALT+P" });
        Require(keys.Hotkey == "CTRL+-" && keys.PauseHotkey == "ALT+P" && keys.ToIni().Contains("toggle_hotkey=CTRL+-") &&
            keys.ToIni().Contains("pause_hotkey=ALT+P") && !keys.ToIni().Contains("hotkey_vk="), "Custom chords must round trip as text bindings.");
        configuration.MediaScreen.Source = "video";
        configuration.MediaScreen.SourcePath = "G:/素材/片段=a.mp4";
        configuration.MediaScreen.Gain = 1.25;
        string media = configuration.ToIni();
        string music = media[media.IndexOf("[betterendfieldnext.music]", StringComparison.Ordinal)..media.IndexOf("[betterendfieldnext.combat_stats]", StringComparison.Ordinal)];
        Require(music.Contains("enabled=true") && music.Contains("local_playback_enabled=true") && music.Contains("music_replacement_enabled=false"), "Video audio must load Music without enabling OmniMix replacement.");
        Require(media.Contains("source_path=G:/素材/片段=a.mp4") && media.Contains("gain=1.25"), "Media paths and decimal volume must round trip unchanged.");
        configuration.MediaScreen.AudioEnabled = false;
        Require(!configuration.MediaScreen.RequiresAudio, "Muted video must not require the Music module.");
        configuration.MediaScreen.AudioEnabled = true;
        configuration.MediaScreen.Source = "image";
        Require(!configuration.MediaScreen.RequiresAudio, "Images must not require the Music module.");
        configuration.MediaScreen.Source = "video";
        configuration.MediaScreen.Enabled = false;
        Require(!configuration.MediaScreen.RequiresAudio, "Disabled media must not require the Music module.");
        configuration.MediaScreen.SourcePath = "a.png\nenabled=true";
        bool rejected = false;
        try { configuration.MediaScreen.ToIni(); } catch (InvalidDataException) { rejected = true; }
        Require(rejected, "Media paths must not inject configuration lines.");
        var defaultAppearance = new WeaponAppearanceConfiguration();
        Require(!defaultAppearance.Enabled, "Weapon appearance must be disabled by default.");
        Require(defaultAppearance.ToIni().Contains("enabled=false"), "Weapon appearance default INI must serialize enabled=false.");
        var parsedAppearance = WeaponAppearanceConfiguration.FromValues(new Dictionary<string, string>());
        Require(!parsedAppearance.Enabled, "Weapon appearance fallback must be disabled.");
        var enabledAppearance = WeaponAppearanceConfiguration.FromValues(new Dictionary<string, string> { ["enabled"] = "true" });
        Require(enabledAppearance.Enabled && enabledAppearance.ToIni().Contains("enabled=true"), "Weapon appearance must allow explicit enable.");
        Require(BetterEndfieldNext.Core.Services.HotkeyService.TryNormalize("shift+ctrl+alt+ctrl+OEM_MINUS", out string canonical)
            && canonical == "CTRL+ALT+SHIFT+-", "Modifier aliases, ordering and deduplication failed.");
        Require(BetterEndfieldNext.Core.Services.HotkeyService.TryNormalize("CTRL+NUMPAD_MINUS", out string numpad)
            && numpad == "CTRL+SUBTRACT", "Numeric keypad must remain distinct from the main keyboard.");
        Require(ModConfiguration.NormalizeVoiceRules("*=JP,A=EN,a=global") == "*:Japanese,A:FollowGlobal", "Voice rule canonicalization diverged.");
        var voice = new ModConfiguration();
        voice.LoadVoiceRules("A=EN,a=DEFAULT,Other=JA,future=X,../bad=CN", "legacy,legacy");
        voice.EditVoiceRule("A", "KR");
        Require(voice.VoiceLanguageRules.ReplaceLineEndings(",") == "Other=JA,A:Korean" &&
            voice.UnrecognizedVoiceRules.ReplaceLineEndings(",") == "future=X,../bad=CN,legacy,legacy",
            "Single-speaker patch must retain unknown/invalid data without sending it to the game.");
        voice.RemoveUnrecognizedVoiceRule("future=X");
        voice.RemoveUnrecognizedVoiceRule("legacy");
        Require(voice.UnrecognizedVoiceRules.ReplaceLineEndings(",") == "../bad=CN,legacy" &&
            voice.ToIni().Contains("unrecognized_voice_rules=../bad=CN,legacy"), "Opaque rule removal was not selective.");
        var loop = new ModConfiguration { UseCrossfade = true, LoopStart = 0.10, LoopEnd = 0.15, CrossfadeDuration = 1 };
        loop.ValidateCrossfade();
        Require(loop.CrossfadeDuration == 0.025, "Small valid loop was rejected or clamped incorrectly.");
        var legacy = FreeCameraExtras.FromValues(new Dictionary<string, string> {
            ["hotkey_layout"] = "1", ["roll_left_hotkey"] = "NUMPAD4", ["roll_right_hotkey"] = "CTRL+NUMPAD0",
            ["keyframe_add_hotkey"] = "NONE", ["mmd_stop_hotkey"] = "NUMPAD5",
            ["fov_narrow_hotkey"] = "MENU+CONTROL+K", ["vmd_motion_hotkey"] = "NUMPADENTER"
        });
        Require(legacy.RollLeftHotkey == "NUMPAD7" && legacy.RollRightHotkey == "CTRL+NUMPAD0" &&
            legacy.KeyframeAddHotkey == "NONE" && legacy.MmdStopHotkey == "NUMPAD5" &&
            legacy.FovNarrowHotkey == "CTRL+ALT+K" && legacy.VmdMotionHotkey == "NUMPAD_ENTER",
            "Legacy migration must only replace bare layout-1 keypad slots.");
        var modes = WeaponAppearanceConfiguration.FromValues(new Dictionary<string, string> {
            ["enabled"] = "TRUE", ["weapon_mode"] = "", ["character_mode"] = "UNMASKED", ["effects_mode"] = "future"
        });
        Require(modes.Enabled && modes.WeaponMode == "default" && modes.CharacterMode == "unmask" && modes.EffectsMode == "default",
            "Explicit empty and unknown modes must retain stock visuals.");
        Require(parsedAppearance.WeaponMode == "ink" && WeaponAppearanceConfiguration.Mode("1") == "ink" &&
            WeaponAppearanceConfiguration.Mode("2") == "default", "Missing defaults and character-only aliases diverged.");
        var stock = new ModConfiguration { ModelReplacementEnabled = true, OriginalTitleGender = 0 };
        Require(!stock.RequiresInjection(), "Stock preference alone must not imply injection.");
        stock.HideDamageNumbers = true;
        Require(stock.RequiresInjection(), "The standalone damage-number preference must be included in the non-injection warning.");
        Console.WriteLine($"Next configuration passed {checks} assertions.");
    }
}
