using Microsoft.Win32.SafeHandles;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace BetterEndfieldNext.Core.Services;

/// <summary>One preview scene. The page requests opaque file names, never source paths.</summary>
public sealed class BemPreviewFiles
{
    private const long MaxSourceBytes = 256L * 1024 * 1024;
    private readonly string directory;
    private readonly Dictionary<string, Source> sources = new(StringComparer.Ordinal);
    private sealed record Source(string Root, string Relative, long Size);

    public BemPreviewFiles(string directory, string gameRoot, string localAssets, string? gameAssets = null)
    {
        this.directory = Path.GetFullPath(directory);
        try
        {
            using var index = OpenChecked(this.directory, "local-files.json");
            if (index is null) return;
            using var doc = JsonDocument.Parse(index);
            if (doc.RootElement.ValueKind != JsonValueKind.Object) return;
            var seen = new HashSet<string>(StringComparer.Ordinal);
            foreach (var item in doc.RootElement.EnumerateObject())
            {
                if (!MappedName(item.Name)) continue;
                if (!seen.Add(item.Name)) { sources.Remove(item.Name); continue; }
                var entry = item.Value;
                if (entry.ValueKind != JsonValueKind.Object ||
                    !entry.TryGetProperty("root", out var root) || root.ValueKind != JsonValueKind.String ||
                    !entry.TryGetProperty("path", out var path) || path.ValueKind != JsonValueKind.String ||
                    !entry.TryGetProperty("size", out var size) || size.ValueKind != JsonValueKind.Number ||
                    !size.TryGetInt64(out long length) || length is <= 0 or > MaxSourceBytes) continue;
                string folder = root.GetString() switch
                {
                    "gameRoot" => gameRoot, "localAssets" => localAssets,
                    "gameAssets" => gameAssets ?? "", _ => ""
                };
                string relative = path.GetString()!;
                if (!Path.IsPathFullyQualified(folder) ||
                    Path.GetExtension(relative).ToLowerInvariant() is not (".glb" or ".bin" or ".webp" or ".jpg" or ".jpeg" or ".png"))
                    continue;
                sources.Add(item.Name, new(folder, relative, length));
            }
        }
        catch (Exception error) when (error is JsonException or IOException or UnauthorizedAccessException)
        {
            // A damaged optional index must not hide the BEM's own meshes.
            sources.Clear();
        }
    }

    private static bool MappedName(string name) => Regex.IsMatch(name, @"\A(?:game|motion)-[0-9]+\.bin\z");

    public FileStream? Open(string name)
    {
        if (name == "scene.json" || Regex.IsMatch(name, @"\A[0-9]+\.bin\z")) return OpenChecked(directory, name);
        if (!MappedName(name)) return null;
        return sources.TryGetValue(name, out var file)
            ? OpenChecked(file.Root, file.Relative, file.Size)
            : OpenChecked(directory, name);
    }

    private static FileStream? OpenChecked(string root, string relative, long? expected = null)
    {
        // Check again on each request: the game can be updated while the window is open.
        try
        {
            if (relative.Contains('\\') || relative.Contains(':') || relative.StartsWith('/')) return null;
            string path = Path.GetFullPath(root);
            if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0) return null;
            foreach (string part in relative.Split('/'))
            {
                if (part is "" or "." or ".." || part.EndsWith('.') || part.EndsWith(' ') ||
                    part.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0) return null;
                path = Path.Combine(path, part);
                if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0) return null;
            }
            var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete,
                64 * 1024, FileOptions.SequentialScan);
            try
            {
                if ((expected is null || stream.Length == expected) &&
                    (!OperatingSystem.IsWindows() || MatchesOpenedPath(stream.SafeFileHandle, path))) return stream;
            }
            catch { stream.Dispose(); throw; }
            stream.Dispose();
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException) { }
        return null;
    }

    // Check the opened handle as well, in case a directory was swapped between validation and open.
    private static bool MatchesOpenedPath(SafeFileHandle handle, string path)
    {
        string expected = path.StartsWith(@"\\?\", StringComparison.Ordinal) ? path :
            path.StartsWith(@"\\", StringComparison.Ordinal) ? @"\\?\UNC\" + path[2..] : @"\\?\" + path;
        var actual = new StringBuilder(expected.Length + 1);
        uint length = GetFinalPathNameByHandleW(handle, actual, (uint)actual.Capacity, 0);
        return length == expected.Length && StringComparer.OrdinalIgnoreCase.Equals(actual.ToString(), expected);
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern uint GetFinalPathNameByHandleW(SafeFileHandle handle, StringBuilder path, uint capacity, uint flags);
}
