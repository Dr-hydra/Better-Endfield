using System.Text.Json;

namespace BetterEndfieldNext.UI.Services;

// Game data is deliberately outside the executable. A snapshot is immutable for
// the duration of a consumer; imported versions never overwrite an active tree.
// Upgrading or reinstalling the application package unconditionally resets core
// resources to the package-bundled baseline via the .bundled marker.
internal static class GameResourceStore
{
    internal sealed record Snapshot(string Root, string Version, JsonElement Manifest)
    {
        // A preview can read files lazily. Hold the manifest open until it is done.
        public FileStream Hold() => System.IO.File.OpenRead(Path.Combine(Root, "manifest.json"));

        public string File(string relative)
        {
            if (relative.Contains('\\') || relative.Contains(':') || relative.Split('/').Any(x => x is "" or "." or ".."))
                throw new InvalidDataException("Invalid resource path.");
            string path = Path.GetFullPath(Path.Combine(Root, relative));
            if (!path.StartsWith(Path.GetFullPath(Root) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("Resource path escapes its root.");
            // Reject reparse points, including parents: a manifest cannot bless a link.
            for (string? p = path; p is not null && p.Length >= Root.Length; p = Path.GetDirectoryName(p))
                if ((System.IO.File.GetAttributes(p) & FileAttributes.ReparsePoint) != 0)
                    throw new InvalidDataException("Resource links are not supported.");
            if (!Manifest.GetProperty("files").TryGetProperty(relative, out JsonElement size) ||
                new FileInfo(path).Length != size.GetInt64())
                throw new InvalidDataException("Resource file is missing or incomplete: " + relative);
            return path;
        }
    }

    internal static (string Version, string? Token)? ReadBundledMarker(string coreDirectory)
    {
        string path = Path.Combine(coreDirectory, ".bundled");
        if (!System.IO.File.Exists(path)) return null;
        string[] lines = System.IO.File.ReadAllLines(path);
        if (lines.Length == 0) throw new InvalidDataException("Empty bundled marker.");
        string version = lines[0].Trim();
        if (ParseVersion(version) is null) throw new InvalidDataException("Invalid bundled core version.");
        string? token = lines.Length > 1 ? lines[1].Trim() : null;
        if (string.IsNullOrEmpty(token)) token = null;
        return (version, token);
    }

    // Single-file publishing extracts managed assemblies into a temporary tree.
    // External resource packs belong beside the installed executable.
    internal static string ResolveRoot(string? processPath, string assemblyDirectory) =>
        Path.Combine(Path.GetDirectoryName(processPath) ?? assemblyDirectory, "resources");
    public static string Root =>
#if HUD_CORE
        Environment.GetEnvironmentVariable("BE_HUD_INSTALL_ROOT") is { Length: > 0 } root
            ? Path.Combine(Path.GetFullPath(root), "resources") :
#endif
        ResolveRoot(Environment.ProcessPath, AppContext.BaseDirectory);
    public static Snapshot? Resolve(string type, string? resourceRoot = null)
    {
        string baseRoot = resourceRoot ?? Root;
        string directory = Path.Combine(baseRoot, type, "windows");
        if (!Directory.Exists(directory)) return null;
        string? selected = null;
        string state = Path.Combine(baseRoot, "state.json");
        (string Version, string? Token)? bundled = null;
        if (type == "core")
        {
            try { bundled = ReadBundledMarker(directory); }
            catch (Exception ex) when (ex is IOException or InvalidDataException) { return null; }
        }
        if (System.IO.File.Exists(state))
        {
            try
            {
                using var doc = JsonDocument.Parse(System.IO.File.ReadAllText(state));
                var rootElement = doc.RootElement;
                if (bundled is { } marker)
                {
                    bool matched = marker.Token is not null
                        ? rootElement.TryGetProperty("bundled.token.windows", out var tok) && tok.GetString() == marker.Token
                        : rootElement.TryGetProperty("bundled.core.windows", out var ver) && ver.GetString() == marker.Version;
                    selected = matched && rootElement.TryGetProperty(type + ".windows", out var value)
                        ? value.GetString()
                        : marker.Version;
                }
                else if (rootElement.TryGetProperty(type + ".windows", out var value))
                {
                    selected = value.GetString();
                }
            }
            catch (Exception ex) when (ex is IOException or JsonException or InvalidOperationException)
            {
                if (bundled is { } marker) selected = marker.Version;
                else return null;
            }
        }
        else if (bundled is { } marker)
        {
            selected = marker.Version;
        }
        return Installed(type, baseRoot, selected).FirstOrDefault();
    }

    internal static IEnumerable<Snapshot> Installed(string type, string? resourceRoot = null, string? selected = null)
    {
        string directory = Path.Combine(resourceRoot ?? Root, type, "windows");
        if (!Directory.Exists(directory)) yield break;
        var candidates = Directory.GetDirectories(directory)
            .Select(p => (Path: p, Version: ParseVersion(Path.GetFileName(p))))
            .Where(x => x.Version is not null && (selected is null || Path.GetFileName(x.Path) == selected))
            .OrderByDescending(x => x.Version);
        foreach (var candidate in candidates)
        {
            Snapshot snapshot;
            try
            {
                using var doc = JsonDocument.Parse(System.IO.File.ReadAllText(Path.Combine(candidate.Path, "manifest.json")));
                var m = doc.RootElement;
                if (m.GetProperty("schemaVersion").GetInt32() != 1 || m.GetProperty("kind").GetString() != "betterendfield-resource-pack" ||
                    m.GetProperty("packageType").GetString() != type || m.GetProperty("platform").GetString() != "windows" ||
                    m.GetProperty("version").GetString() != Path.GetFileName(candidate.Path) || m.GetProperty("files").ValueKind != JsonValueKind.Object)
                    continue;
                snapshot = new Snapshot(candidate.Path, Path.GetFileName(candidate.Path), m.Clone());
            }
            catch (Exception ex) when (ex is IOException or JsonException or InvalidOperationException or KeyNotFoundException) { continue; }
            yield return snapshot;
        }
    }
    private static Version? ParseVersion(string value) => value.Split('.').Length == 4 &&
        Version.TryParse(value, out var version) && version.Revision >= 0 ? version : null;

    private static Lazy<Snapshot?> Core = new(() => Resolve("core"));
    internal static void RefreshCore() => Interlocked.Exchange(ref Core, new Lazy<Snapshot?>(() => Resolve("core")));
    public static Stream? OpenCore(string path)
    {
        try { return Core.Value is { } core ? System.IO.File.OpenRead(core.File(path)) : null; }
        catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException) { return null; }
    }
}
