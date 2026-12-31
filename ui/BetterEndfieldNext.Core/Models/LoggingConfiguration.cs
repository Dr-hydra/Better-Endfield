using System.Globalization;

namespace BetterEndfieldNext.Core.Models;

internal sealed class LoggingConfiguration
{
    private static readonly string[] Levels = ["off", "error", "warn", "info", "debug", "trace"];
    private static readonly string[] Sources = ["manager", "host", "hooks", "actions", "camera", "combat_stats",
        "custom_model", "gacha", "media_screen", "model", "music", "ui", "voice", "weapon_appearance"];

    public string Level { get; private set; } = "info";
    public Dictionary<string, string> Modules { get; } = new(StringComparer.OrdinalIgnoreCase);
    public long ClearBefore { get; private set; }

    public static LoggingConfiguration FromIni(Dictionary<string, string> values, bool music, bool voice, bool actions)
    {
        var result = new LoggingConfiguration();
        if (values.Count == 0) {
            // Previous builds opt in only for these modules. The generated
            // diagnostics=true entries in other sections were unconditional.
            if (music) result.Modules["music"] = "debug";
            if (voice) result.Modules["voice"] = "debug";
            if (actions) result.Modules["actions"] = "trace";
            return result;
        }
        foreach (var (name, value) in values)
        {
            string key = name.ToLowerInvariant(), level = value.ToLowerInvariant();
            if (key == "clear_before" && long.TryParse(value, NumberStyles.None, CultureInfo.InvariantCulture, out var time))
                result.ClearBefore = time;
            if (!Levels.Contains(level)) continue;
            if (key == "level") result.Level = level;
            else if (key.StartsWith("module.", StringComparison.Ordinal) && Sources.Contains(key[7..]))
                result.Modules[key[7..]] = level;
        }
        return result;
    }

    public void Set(string key, string value)
    {
        if (key == "Clear" && value == "clear") {
            ClearBefore = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
            return;
        }
        if (key == "Level" && Levels.Contains(value)) { Level = value; return; }
        if (key.StartsWith("Modules.", StringComparison.Ordinal) && Sources.Contains(key[8..]))
        {
            if (value == "inherit") { Modules.Remove(key[8..]); return; }
            if (Levels.Contains(value)) { Modules[key[8..]] = value; return; }
        }
        throw new ArgumentException("无效的日志模块或级别");
    }

    public Dictionary<string, string> ToValues()
    {
        var result = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase) { ["level"] = Level };
        foreach (var module in Sources)
            if (Modules.TryGetValue(module, out var value)) result["module." + module] = value;
        if (ClearBefore > 0) result["clear_before"] = ClearBefore.ToString(CultureInfo.InvariantCulture);
        return result;
    }
}
