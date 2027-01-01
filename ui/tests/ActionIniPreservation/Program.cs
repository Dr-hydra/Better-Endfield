using BetterEndfieldNext.Core.Models;
using BetterEndfieldNext.Core.Services;
static void Check(bool value) { if (!value) throw new Exception("Action INI preservation regression"); }
string[] keys = ["external_loop", "stack_sampling"];
foreach (string newline in new[] { "\n", "\r\n" }) foreach (string key in keys)
{
    string existing = $"[other]{newline}{key}=wrong{newline}[betterendfieldnext.actions]{newline}{key}=saved{newline}";
    string section = new ModConfiguration().ToActionsIniSection().ReplaceLineEndings(newline);
    foreach (string replacement in new[] { section, new ModConfiguration().ToIni().ReplaceLineEndings(newline) })
    {
        string result = ProfileIni.Merge(existing, replacement);
        Check(result.Split('\n').Count(line => line.TrimEnd() == key + "=saved") == 1);
        Check(result.StartsWith("[other]" + Environment.NewLine + key + "=wrong" + Environment.NewLine));
        Check(result.Contains("enabled=false"));
        Check(ProfileIni.Merge(result, replacement) == result);
        Check(!ProfileIni.Merge("[other]\n" + key + "=wrong", replacement).Split("[betterendfieldnext.actions]")[1].Contains("wrong"));
    }
    Check(ProfileIni.Merge(existing, section + key + "=explicit" + newline).Contains(key + "=explicit"));
}
string all = "[betterendfieldnext.actions]\n" + string.Join('\n', keys.Select((key, i) => key + "=" + i)) + "\n";
string saved = ProfileIni.Merge(all, "[betterendfieldnext.actions]\nenabled=true\n");
foreach (var pair in keys.Select((key, i) => key + "=" + i)) Check(saved.ReplaceLineEndings("\n").Contains(pair + "\n"));
// Nothing to preserve: the launcher's own section is written unchanged.
string plain = "[betterendfieldnext.actions]\nenabled=true\n";
Check(ProfileIni.Merge("[betterendfieldnext.actions]\nenabled=false\n", plain) == plain.ReplaceLineEndings());
foreach (bool enabled in new[] { true, false })
{
    var config = new ModConfiguration { JsspsiQualityEnabled = enabled };
    string old = new ModConfiguration { JsspsiQualityEnabled = !enabled }.ToIni();
    string actual = ProfileIni.Merge(old, config.ToIni());
    Check(actual.Split('\n').Where(line => line.StartsWith("jsspsi_quality="))
        .Select(line => line.TrimEnd()).SequenceEqual(new[] { "jsspsi_quality=" + (enabled ? "true" : "false") }));
}
const string extra = "; comment\n[extension]\nx=v=1\n[betterendfieldnext.ui]\nmouse_to_touch_enabled=false\n" +
    "enabled=true\n[BETTERENDFIELDNEXT.UI]\nenabled=true\n# keep this\n[betterendfieldnext.model]\nmodel_path_hash=stale\n" +
    "[betterendfieldnext.camera]\nvmd_outline=true\n[Host]\nhook_diagnostics=true\n";
var merged = ProfileIni.Merge(extra, new ModConfiguration().ToIni());
Check(merged.StartsWith("; comment" + Environment.NewLine + "[extension]"));
Check(merged.Contains("x=v=1") && merged.Contains("# keep this") && merged.Contains("mouse_to_touch_enabled=false"));
Check(merged.Contains("hook_diagnostics=true") && !merged.Contains("model_path_hash=") && !merged.Contains("vmd_outline="));
Check(!merged.Split("[betterendfieldnext.ui]")[1].Split("[betterendfieldnext.model]")[0].Contains("enabled=true"));
Check(ProfileIni.Merge(merged, new ModConfiguration().ToIni()) == merged);
Check(ProfileIni.PatchSection(extra, "Logging", new() { ["level"] = "warn" }).Contains("model_path_hash=stale"));
var legacy = ProfileIni.Merge("[betterendfieldnext.ui]\nHIDE_UID_ENABLED=false\nui_enhancement_enabled=false\n" +
    "[betterendfieldnext.model]\nmodel_replacement_enabled=false\nmodel_enabled=true\n",
    new ModConfiguration { HideUidEnabled = true, LogoThemeEnabled = true }.ToIni());
Check(legacy.Contains("hide_uid_enabled=true") && !legacy.Contains("HIDE_UID_ENABLED") &&
    !legacy.Contains("ui_enhancement_enabled=") && !legacy.Contains("\nmodel_enabled="));
var mixed = ProfileIni.Merge("outside=first\n[ betterendfieldnext.ui ] ; note\nbroken\nHIDE_UID_ENABLED=false\n" +
    "[invalid\nhide_uid_enabled=false\n[foreign]\nkey=retain\n", new ModConfiguration { HideUidEnabled = true }.ToIni());
Check(mixed.StartsWith("; outside=first") && mixed.Contains("[ betterendfieldnext.ui ] ; note") &&
    mixed.Contains("; broken") && mixed.Contains("; [invalid") && mixed.Contains("; hide_uid_enabled=false") &&
    mixed.Contains("hide_uid_enabled=true") && mixed.Contains("key=retain"));
Check(ProfileIni.Merge(mixed, new ModConfiguration { HideUidEnabled = true }.ToIni()) == mixed);
var migrated = LoggingConfiguration.FromIni(new(), music: true, voice: true, actions: true);
Check(migrated.Level == "info" && migrated.Modules["actions"] == "trace" &&
    migrated.Modules["music"] == "debug" && migrated.Modules["voice"] == "debug");
migrated.Set("Level","off");
migrated.Set("Modules.music","inherit");
var roundTrip = LoggingConfiguration.FromIni(migrated.ToValues(), true, true, true);
Check(roundTrip.Level == "off" && !roundTrip.Modules.ContainsKey("music"));
var profile = new ModConfiguration { Logging = roundTrip }.ToIni();
Check(profile.Contains("[Logging]") && profile.Contains("module.actions=trace") &&
    !profile.Contains("diagnostics=") && !profile.Contains("verbose="));
Console.WriteLine("Actions INI preserved native settings, migrated logging and honored explicit jsspsi_quality.");
