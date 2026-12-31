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
    private readonly Source? model;
    private sealed record Source(string Root, string Relative, long Size);
    private sealed record ModelVersion(Source Source, ulong Volume, Guid FileId, DateTime Modified);
    private readonly ModelVersion? version;

    public BemPreviewFiles(string directory, string gameAssets)
    {
        this.directory = Path.GetFullPath(directory);
        if (!Path.IsPathFullyQualified(gameAssets)) return;
        try
        {
            using var index = OpenChecked(this.directory, "local-files.json");
            if (index is null) return;
            using var doc = JsonDocument.Parse(index);
            if (doc.RootElement.ValueKind != JsonValueKind.Object) return;
            var entries = doc.RootElement.EnumerateObject();
            if (!entries.MoveNext() || !entries.Current.NameEquals("game-0.bin")) return;
            var entry = entries.Current.Value;
            if (entries.MoveNext() || entry.ValueKind != JsonValueKind.Object ||
                !entry.TryGetProperty("root", out var root) || root.ValueKind != JsonValueKind.String || !root.ValueEquals("gameAssets") ||
                !entry.TryGetProperty("path", out var path) || path.ValueKind != JsonValueKind.String ||
                !entry.TryGetProperty("size", out var size) || size.ValueKind != JsonValueKind.Number ||
                !size.TryGetInt64(out long length) || length is <= 0 or > MaxSourceBytes) return;
            string relative = path.GetString()!;
            if (!Regex.IsMatch(relative, @"\Amodels/chr_[0-9]{4}_[a-z0-9_]+\.glb\z")) return;
            model = new(gameAssets, relative, length);
            // The same cache path can be atomically replaced. Inspect the verified
            // handle, without reading any GLB content or exposing its identity.
            if (!OperatingSystem.IsWindows()) return;
            using var file = Open("game-0.bin");
            if (file is not null && GetFileInformationByHandleEx(file.SafeFileHandle, FileIdInfo,
                    out var identity, (uint)Marshal.SizeOf<FileIdentity>()) && identity.Id != Guid.Empty)
                version = new(model, identity.Volume, identity.Id, File.GetLastWriteTimeUtc(file.SafeFileHandle));
        }
        catch (Exception error) when (error is JsonException or IOException or UnauthorizedAccessException)
        {
            // A damaged optional index must not hide the BEM's own meshes.
        }
    }

    public bool CanReuseModel(BemPreviewFiles? previous) => version is not null && version == previous?.version;

    public FileStream? Open(string name)
    {
        if (name == "scene.json" || Regex.IsMatch(name, @"\A[0-9]+\.bin\z")) return OpenChecked(directory, name);
        return name == "game-0.bin" && model is not null
            ? OpenChecked(model.Root, model.Relative, model.Size)
            : null;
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

    private const int FileIdInfo = 18;
    [StructLayout(LayoutKind.Sequential)]
    private struct FileIdentity
    {
        public ulong Volume;
        public Guid Id;
    }
    [DllImport("kernel32.dll", ExactSpelling = true)]
    private static extern bool GetFileInformationByHandleEx(SafeFileHandle handle, int infoClass,
        out FileIdentity identity, uint size);
}
