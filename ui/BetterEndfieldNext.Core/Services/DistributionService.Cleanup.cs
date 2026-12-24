using System.Text.Json;

namespace BetterEndfieldNext.Core.Services;

internal static partial class DistributionService
{
    // The classic client and the shared WPF Host can run side by side.
    private static FileStream LockResourceStore()
    {
        Directory.CreateDirectory(GameResourceStore.Root);
        return File.Open(Path.Combine(GameResourceStore.Root, ".update.lock"),
            FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
    }

    private static bool MaintenanceError(Exception error) => error is IOException or UnauthorizedAccessException
        or InvalidDataException or JsonException or InvalidOperationException or FormatException or OverflowException;

    private static bool IsLink(string path) => (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0;

    private static void ValidatePack(GameResourceStore.Snapshot snapshot, string type)
    {
        foreach (var item in snapshot.Manifest.GetProperty("files").EnumerateObject())
            snapshot.File(item.Name);
        VerifyRequiredFiles(snapshot, type);
    }

    private static void RetireBundle(System.Text.Json.Nodes.JsonObject state, (string Version, string? Token) marker)
    {
        string folder = Path.Combine(GameResourceStore.Root, "core", "windows");
        string path = Path.Combine(folder, ".bundled");
        if (IsLink(GameResourceStore.Root) || IsLink(Path.Combine(GameResourceStore.Root, "core")) ||
            IsLink(folder) || IsLink(path) || GameResourceStore.ReadBundledMarker(folder) != marker)
            throw new IOException("The bundled resource marker changed.");
        File.Delete(path);
        state.Remove("bundled.core.windows");
        state.Remove("bundled.token.windows");
        SaveState(state);
    }

    // A cleanup failure must not turn a committed update into a failed update.
    // Retry on the next startup, after readers of the old pack have exited.
    private static void PruneInactive(string type)
    {
        try
        {
            string root = GameResourceStore.Root;
            string folder = Path.Combine(root, type, "windows");
            if (!Directory.Exists(folder) || IsLink(root) || IsLink(Path.Combine(root, type)) || IsLink(folder)) return;
            var active = GameResourceStore.Resolve(type);
            if (active is null || IsLink(active.Root) || IsLink(Path.Combine(active.Root, "manifest.json"))) return;
            bool validated = false;
            foreach (var previous in GameResourceStore.Installed(type))
            {
                if (previous.Version == active.Version) continue;
                if (!validated)
                {
                    ValidatePack(active, type);
                    validated = true;
                }
                try
                {
                    if (IsLink(previous.Root) || IsLink(Path.Combine(previous.Root, "manifest.json"))) continue;
                    using var reserved = File.OpenHandle(Path.Combine(previous.Root, "manifest.json"),
                        FileMode.Open, FileAccess.Read, FileShare.Delete);
                    if (!CanRemovePack(previous, type)) continue;
                    if (GameResourceStore.Resolve(type)?.Version != active.Version) return;

                    // The native reader also uses .bundled as a fallback when state.json is missing.
                    // Do not leave it pointing to a directory we are about to remove.
                    if (type == "core" && GameResourceStore.ReadBundledMarker(folder) is { } marker
                        && marker.Version == previous.Version)
                    {
                        var state = State();
                        if (!MatchesBundle(state, marker) || state["core.windows"]?.GetValue<string>() != active.Version) return;
                        RetireBundle(state, marker);
                    }
                    RemovePack(previous, reserved);
                }
                catch (Exception ex) when (MaintenanceError(ex)) { System.Diagnostics.Trace.TraceWarning(ex.Message); }
            }
        }
        catch (Exception ex) when (MaintenanceError(ex)) { System.Diagnostics.Trace.TraceWarning(ex.Message); }
    }

    private static bool CanRemovePack(GameResourceStore.Snapshot pack, string type)
    {
        VerifyRequiredFiles(pack, type);
        var expected = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var folders = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var item in pack.Manifest.GetProperty("files").EnumerateObject())
        {
            string file = pack.File(item.Name);
            if (!expected.Add(file)) return false;
            for (string? dir = Path.GetDirectoryName(file); dir is not null && dir.Length > pack.Root.Length; dir = Path.GetDirectoryName(dir))
                folders.Add(dir);
        }
        var pending = new Stack<string>();
        pending.Push(pack.Root);
        while (pending.TryPop(out string? dir))
        {
            foreach (string entry in Directory.EnumerateFileSystemEntries(dir))
            {
                var attributes = File.GetAttributes(entry);
                if ((attributes & FileAttributes.ReparsePoint) != 0) return false;
                if ((attributes & FileAttributes.Directory) != 0)
                {
                    if (!folders.Contains(entry)) return false;
                    pending.Push(entry);
                    continue;
                }
                if ((attributes & FileAttributes.ReadOnly) != 0) return false;
                if (entry == Path.Combine(pack.Root, "manifest.json")) continue;
                if (!expected.Remove(entry)) return false;
                using var probe = File.OpenHandle(entry, FileMode.Open, FileAccess.Read, FileShare.None);
            }
        }
        return expected.Count == 0;
    }

    private static void RemovePack(GameResourceStore.Snapshot pack, Microsoft.Win32.SafeHandles.SafeFileHandle reserved)
    {
        var directories = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var item in pack.Manifest.GetProperty("files").EnumerateObject())
        {
            string path = pack.File(item.Name);
            File.Delete(path);
            for (string? dir = Path.GetDirectoryName(path); dir is not null && dir.Length > pack.Root.Length; dir = Path.GetDirectoryName(dir))
                directories.Add(dir);
        }
        foreach (string dir in directories.OrderByDescending(path => path.Length)) Directory.Delete(dir);
        reserved.Dispose();
        File.Delete(Path.Combine(pack.Root, "manifest.json"));
        Directory.Delete(pack.Root);
    }

    private static void CleanInterruptedDownloads()
    {
        string downloads = Path.Combine(GameResourceStore.Root, "downloads");
        if (!Directory.Exists(downloads) || IsLink(GameResourceStore.Root) || IsLink(downloads)) return;
        foreach (string path in Directory.EnumerateFiles(downloads, "*.part"))
        {
            string name = Path.GetFileNameWithoutExtension(path);
            if (!Guid.TryParseExact(name, "N", out _) && !Guid.TryParseExact(name, "D", out _)) continue;
            try
            {
                if (IsLink(path)) continue;
                using (File.OpenHandle(path, FileMode.Open, FileAccess.Read, FileShare.None)) { }
                File.Delete(path);
            }
            catch (Exception ex) when (MaintenanceError(ex)) { System.Diagnostics.Trace.TraceWarning(ex.Message); }
        }
    }
}
