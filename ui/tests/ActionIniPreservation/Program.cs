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
        string result = ActionIniPreservation.PreserveNativeSettings(existing, replacement);
        Check(result.Contains(key + "=saved" + newline)); Check(!result.Contains("wrong"));
        Check(result.Contains("enabled=false"));
        Check(ActionIniPreservation.PreserveNativeSettings(existing, result) == result);
        Check(ActionIniPreservation.PreserveNativeSettings("[other]\n" + key + "=wrong", replacement) == replacement);
    }
    Check(ActionIniPreservation.PreserveNativeSettings(existing, section + key + "=explicit" + newline).Contains(key + "=explicit"));
}
string all = "[betterendfieldnext.actions]\n" + string.Join('\n', keys.Select((key, i) => key + "=" + i)) + "\n";
string saved = ActionIniPreservation.PreserveNativeSettings(all, "[betterendfieldnext.actions]\nenabled=true\n");
foreach (var pair in keys.Select((key, i) => key + "=" + i)) Check(saved.Contains(pair + "\n"));
// Nothing to preserve: the launcher's own section is written unchanged.
string plain = "[betterendfieldnext.actions]\nenabled=true\n";
Check(ActionIniPreservation.PreserveNativeSettings("[betterendfieldnext.actions]\nenabled=false\n", plain) == plain);
foreach (bool enabled in new[] { true, false })
{
    var config = new ModConfiguration { JsspsiQualityEnabled = enabled };
    string old = new ModConfiguration { JsspsiQualityEnabled = !enabled }.ToIni();
    string actual = ActionIniPreservation.PreserveNativeSettings(old, config.ToIni());
    Check(actual.Split('\n').Where(line => line.StartsWith("jsspsi_quality="))
        .Select(line => line.TrimEnd()).SequenceEqual(new[] { "jsspsi_quality=" + (enabled ? "true" : "false") }));
}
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
