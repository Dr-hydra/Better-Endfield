using System.Text;

namespace BetterEndfieldNext.Core.Services;

internal static class ProfileIni
{
    // ToIni describes launcher-owned values only. A native module or a newer
    // launcher may also have written settings to any of these sections.
    internal static string Merge(string existing, string generated)
    {
        if (string.IsNullOrWhiteSpace(existing)) return generated;
        var sections = new Dictionary<string, Dictionary<string, string>>(StringComparer.OrdinalIgnoreCase);
        Dictionary<string, string>? current = null;
        using var reader = new StringReader(generated);
        while (reader.ReadLine() is { } source)
        {
            string line = source.Trim();
            if (line.StartsWith('[') && line.EndsWith(']'))
                sections[line[1..^1]] = current = new(StringComparer.OrdinalIgnoreCase);
            else if (current is not null && line.IndexOf('=') is int equals && equals > 0 &&
                !line.StartsWith(';') && !line.StartsWith('#'))
                current[line[..equals].Trim()] = line[(equals + 1)..].Trim();
        }
        return Apply(existing, sections, fullProfile: true);
    }

    internal static string PatchSection(string text, string section, Dictionary<string, string> changes) =>
        Apply(text, new(StringComparer.OrdinalIgnoreCase) { [section] = new(changes, StringComparer.OrdinalIgnoreCase) },
            fullProfile: false);

    // Omitted optional paths must not keep stale identifiers. These legacy
    // diagnostics and camera settings have already been migrated or retired.
    private static bool RemoveOnSave(string section, string key) =>
        (section.ToLowerInvariant(), key.ToLowerInvariant()) switch
        {
            ("betterendfieldnext.model", "model_path_hash" or "model_bundle_hash" or "sit_loop_path_hash"
                or "sit_special_path_hash" or "sit_to_walk_path_hash" or "final_path_hash") => true,
            ("betterendfieldnext.camera", "vmd_outline" or "vmd_outline_width" or "vmd_eyes_enabled" or "vmd_motion_weight") => true,
            ("betterendfieldnext.music", "diagnostics") or ("betterendfieldnext.voice", "voice_diagnostics")
                or ("betterendfieldnext.actions", "verbose") => true,
            _ => false
        };

    private static string Apply(string text, Dictionary<string, Dictionary<string, string>> sections, bool fullProfile)
    {
        var output = new StringBuilder(text.Length);
        string section = "";
        var visited = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        Dictionary<string, string>? values = null;
        var written = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        int insert = 0;
        void Flush()
        {
            if (values is null || !visited.Add(section)) return;
            // Keep trailing comments next to the section they introduce.
            var missing = new StringBuilder();
            foreach (var (key, value) in values)
                if (!written.Contains(key)) missing.AppendLine($"{key}={value}");
            if (missing.Length != 0) output.Insert(insert, missing.ToString());
        }

        using var reader = new StringReader(text);
        while (reader.ReadLine() is { } source)
        {
            string line = source.Trim();
            if (line.StartsWith('[') && line.EndsWith(']'))
            {
                Flush();
                section = line[1..^1];
                sections.TryGetValue(section, out values);
                written.Clear();
            }
            else if (values is not null && line.IndexOf('=') is int equals && equals > 0)
            {
                string key = line[..equals].Trim();
                if (values.TryGetValue(key, out var replacement))
                {
                    if (!visited.Contains(section) && written.Add(key))
                    {
                        output.AppendLine($"{key}={replacement}");
                        insert = output.Length;
                    }
                    continue;
                }
                if (fullProfile && RemoveOnSave(section, key)) continue;
            }
            output.AppendLine(source);
            if (line.Length > 0 && line[0] is not (';' or '#')) insert = output.Length;
        }
        Flush();
        foreach (var (name, changes) in sections)
        {
            if (visited.Contains(name)) continue;
            if (output.Length > 0) output.AppendLine();
            output.AppendLine($"[{name}]");
            foreach (var (key, value) in changes) output.AppendLine($"{key}={value}");
        }
        return output.ToString();
    }
}
