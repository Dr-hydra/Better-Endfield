using System.IO.Compression;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace BetterEndfieldNext.Core.Services;

internal static partial class DistributionService
{
    internal const string IndexUrl = "https://github.com/Dr-hydra/Better-Endfield/releases/download/game-resources/distribution-index.json";
    private const string DownloadRoot = "https://github.com/Dr-hydra/Better-Endfield/releases/download/game-resources/";
    private static readonly HttpClient Client = new() { Timeout = TimeSpan.FromMinutes(30) };
    private static readonly SemaphoreSlim Gate = new(1, 1);
    private static readonly SemaphoreSlim IndexGate = new(1, 1);
    private static JsonElement? _cached;
    private static DateTime _cachedAt;

    public static async Task<JsonElement?> IndexAsync(CancellationToken token, bool refresh = false)
    {
        var requested = DateTime.UtcNow;
        await IndexGate.WaitAsync(token);
        try
        {
            if (_cached is { } cached && (_cachedAt >= requested || !refresh && requested - _cachedAt < TimeSpan.FromMinutes(2)))
                return cached;
            return await FetchIndexAsync(token);
        }
        finally { IndexGate.Release(); }
    }

    private static async Task<JsonElement?> FetchIndexAsync(CancellationToken token)
    {
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
        timeout.CancelAfter(TimeSpan.FromSeconds(15));
        using var request = new HttpRequestMessage(HttpMethod.Get, IndexUrl);
        request.Headers.UserAgent.ParseAdd("BetterEndfieldNext/" + UpdateService.CurrentVersion);
        using var response = await Client.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, timeout.Token);
        if (response.StatusCode == System.Net.HttpStatusCode.NotFound) return null;
        response.EnsureSuccessStatusCode();
        await using var stream = await response.Content.ReadAsStreamAsync(timeout.Token);
        using var bytes = new MemoryStream();
        byte[] buffer = new byte[65536]; int count;
        while ((count = await stream.ReadAsync(buffer, timeout.Token)) > 0)
        {
            if (bytes.Length + count > 8 * 1024 * 1024) throw new InvalidDataException("Distribution index is too large.");
            bytes.Write(buffer, 0, count);
        }
        using var document = JsonDocument.Parse(bytes.ToArray());
        var index = document.RootElement;
        try
        {
            if (index.GetProperty("schemaVersion").GetInt32() != 1 || index.GetProperty("kind").GetString() != "betterendfield-distribution-index" ||
                index.GetProperty("resources").ValueKind != JsonValueKind.Array)
                throw new JsonException("Unsupported distribution index.");
        }
        catch (Exception error) when (error is KeyNotFoundException or InvalidOperationException or FormatException)
        { throw new JsonException("Invalid distribution metadata.", error); }
        _cached = index.Clone(); _cachedAt = DateTime.UtcNow;
        return _cached;
    }

    private static JsonObject State()
    {
        string statePath = Path.Combine(GameResourceStore.Root, "state.json");
        if (!File.Exists(statePath)) return new();
        try { return JsonNode.Parse(File.ReadAllText(statePath)) as JsonObject ?? new(); }
        catch (JsonException) { return new(); }
    }

    private static void SaveState(JsonObject state)
    {
        Directory.CreateDirectory(GameResourceStore.Root);
        string temp = Path.Combine(GameResourceStore.Root, Guid.NewGuid() + ".state.tmp");
        try
        {
            string path = Path.Combine(GameResourceStore.Root, "state.json");
            File.WriteAllText(temp, state.ToJsonString());
            string? backup = null;
            if (File.Exists(path))
            {
                bool malformed;
                try { malformed = JsonNode.Parse(File.ReadAllText(path)) is not JsonObject; }
                catch (JsonException) { malformed = true; }
                if (malformed) backup = path + "." + Guid.NewGuid().ToString("N") + ".bak";
                File.Replace(temp, path, backup);
            }
            else File.Move(temp, path);
        }
        finally { if (File.Exists(temp)) File.Delete(temp); }
    }

    private static string? StateText(JsonObject state, string name) =>
        state[name] is JsonValue value && value.TryGetValue<string>(out var text) ? text : null;

    private static bool MatchesBundle(JsonObject state, (string Version, string? Token) marker) =>
        marker.Token is not null
            ? StateText(state, "bundled.token.windows") == marker.Token
            : StateText(state, "bundled.core.windows") == marker.Version;

    private static void SyncBundledCoreState()
    {
        (string Version, string? Token)? bundled;
        try { bundled = GameResourceStore.ReadBundledMarker(Path.Combine(GameResourceStore.Root, "core", "windows")); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException) { return; }
        if (bundled is not { } marker) return;
        var state = State();
        if (MatchesBundle(state, marker)) return;
        try
        {
            var installed = GameResourceStore.Installed("core", selected: marker.Version).FirstOrDefault()
                ?? throw new InvalidDataException("Bundled core resources are missing.");
            ValidatePack(installed);
        }
        catch (Exception ex) when (MaintenanceError(ex))
        {
            // Do not let an incomplete software upgrade override the previous selection.
            if (StateText(state, "core.windows") is not { } previous || previous == marker.Version) throw;
            var fallback = GameResourceStore.Installed("core", selected: previous).FirstOrDefault();
            if (fallback is null) throw;
            ValidatePack(fallback);
            RetireBundle(state, marker);
            GameResourceStore.RefreshCore();
            return;
        }
        state["core.windows"] = marker.Version;
        state["auto.core.windows"] = true;
        state["bundled.core.windows"] = marker.Version;
        if (marker.Token is not null) state["bundled.token.windows"] = marker.Token;
        else state.Remove("bundled.token.windows");
        SaveState(state);
        GameResourceStore.RefreshCore();
    }

    public static async Task SyncBundledCoreAsync(CancellationToken token, Action? selectionReady = null)
    {
        await Gate.WaitAsync(token);
        try
        {
            if (!Directory.Exists(GameResourceStore.Root)) return;
            using var writer = LockResourceStore();
            SyncBundledCoreState();
            selectionReady?.Invoke();
            token.ThrowIfCancellationRequested();
            PruneInactive("core");
            CleanInterruptedDownloads();
        }
        finally { Gate.Release(); }
    }

    private static void Activate(string type, string version, bool automatic)
    {
        var state = State();
        state[type + ".windows"] = version;
        state["auto." + type + ".windows"] = automatic;
        if (type == "core")
        {
            try
            {
                if (GameResourceStore.ReadBundledMarker(Path.Combine(GameResourceStore.Root, "core", "windows")) is { } marker)
                {
                    state["bundled.core.windows"] = marker.Version;
                    if (marker.Token is not null) state["bundled.token.windows"] = marker.Token;
                }
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException) { }
        }
        SaveState(state);
    }

    internal static bool IsPinned(string type)
    {
        JsonObject state;
        try { state = State(); }
        catch (Exception ex) when (MaintenanceError(ex)) { return false; }
        if (string.IsNullOrWhiteSpace(StateText(state, type + ".windows")) ||
            state["auto." + type + ".windows"] is JsonValue value && value.TryGetValue<bool>(out var automatic) && automatic) return false;
        try
        {
            if (type == "core" && GameResourceStore.ReadBundledMarker(Path.Combine(GameResourceStore.Root, "core", "windows")) is { } marker)
                return MatchesBundle(state, marker);
        }
        catch (Exception ex) when (MaintenanceError(ex)) { /* broken marker cannot clear an explicit pin */ }
        return true;
    }

    internal static (string? Selected, string Status) LocalStatus(GameResourceStore.Snapshot? active)
    {
        string? selected = null;
        try
        {
            string folder = Path.Combine(GameResourceStore.Root, "core", "windows");
            var marker = GameResourceStore.ReadBundledMarker(folder);
            if (active is not null) return (active.Version, "available");

            var state = State();
            selected = marker is { } bundled && !MatchesBundle(state, bundled)
                ? bundled.Version : StateText(state, "core.windows") ?? marker?.Version;
            if (selected is null)
            {
                // A failed read of an existing selection or manifest is distinct
                // from a fresh profile with no downloadable resources yet.
                bool existing = File.Exists(Path.Combine(GameResourceStore.Root, "state.json")) ||
                    Directory.Exists(folder) && Directory.EnumerateDirectories(folder)
                        .Any(path => Version.TryParse(Path.GetFileName(path), out var version) && version.Revision >= 0);
                return (null, existing ? "damaged" : "missing");
            }
            if (Version.TryParse(selected, out var number) && number.Revision >= 0)
            {
                string versionFolder = Path.Combine(folder, selected);
                string manifest = Path.Combine(versionFolder, "manifest.json");
                if (File.Exists(manifest) && !IsLink(versionFolder) && !IsLink(manifest))
                {
                    using var document = JsonDocument.Parse(File.ReadAllText(manifest));
                    var root = document.RootElement;
                    if (root.TryGetProperty("schemaVersion", out var schema) && schema.TryGetInt32(out int revision) && revision > 1)
                        return (selected, "incompatible");
                }
            }
            return (selected, "damaged");
        }
        catch (Exception ex) when (MaintenanceError(ex))
        {
            return (active?.Version ?? selected, active is null ? "damaged" : "recovered");
        }
    }

    internal static async Task SetPinnedAsync(string type, string version, bool pinned, CancellationToken token)
    {
        await Gate.WaitAsync(token);
        try
        {
            using var writer = LockResourceStore();
            SyncBundledCoreState();
            if (type != "core" || GameResourceStore.Resolve(type)?.Version != version)
                throw new InvalidDataException("Resource version has changed.");
            token.ThrowIfCancellationRequested();
            Activate(type, version, !pinned);
        }
        finally { Gate.Release(); }
    }

    private static void VerifyRequiredFiles(GameResourceStore.Snapshot snapshot)
    {
        snapshot.File("model/character-presets.json");
        snapshot.File("model/character-names.json");
        snapshot.File("voice/voice-catalog-index.json");
    }

    private static string SafePath(string root, string name)
    {
        if (string.IsNullOrEmpty(name) || name.Contains('\\') || name.Contains(':') || name.Split('/').Any(x => x is "" or "." or ".."))
            throw new InvalidDataException("Invalid resource path.");
        string path = Path.GetFullPath(Path.Combine(root, name));
        if (!path.StartsWith(Path.GetFullPath(root) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("Resource path escapes staging.");
        return path;
    }

    // Caller holds Gate; installed directories are immutable, and state changes last.
    private static async Task<string> InstallCoreAsync(string archive, bool automatic, JsonElement? expected, CancellationToken token, bool repair = false)
    {
        string root = GameResourceStore.Root;
        string staging = Path.Combine(root, "staging", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(staging);
        try
        {
            using var zip = ZipFile.OpenRead(archive);
            var descriptor = zip.GetEntry("manifest.json") ?? throw new InvalidDataException("Missing resource manifest.");
            using var stream = descriptor.Open();
            using var document = await JsonDocument.ParseAsync(stream, cancellationToken: token);
            var manifest = document.RootElement;
            string type = manifest.GetProperty("packageType").GetString()!;
            string version = manifest.GetProperty("version").GetString()!;
            if (manifest.GetProperty("schemaVersion").GetInt32() != 1 || manifest.GetProperty("kind").GetString() != "betterendfield-resource-pack" ||
                manifest.GetProperty("platform").GetString() != "windows" || type != "core" ||
                version.Split('.').Length != 4 || !Version.TryParse(version, out var number) || number.Revision < 0 ||
                manifest.GetProperty("gameVersion").GetString() != string.Join('.', version.Split('.').Take(3)))
                throw new InvalidDataException("Wrong platform or unsupported resource manifest.");
            if (expected is { } target && new[] { "packageType", "platform", "version", "gameVersion" }.Any(key => target.GetProperty(key).GetString() != manifest.GetProperty(key).GetString()))
                throw new InvalidDataException("Downloaded resource identity does not match the index.");
            var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var entry in zip.Entries)
            {
                token.ThrowIfCancellationRequested();
                if (entry.FullName.EndsWith('/')) continue;
                if (!names.Add(entry.FullName) || names.Count > 200000 || ((entry.ExternalAttributes >> 16) & 0xF000) == 0xA000)
                    throw new InvalidDataException("Duplicate or unsupported resource entry.");
                string destination = SafePath(staging, entry.FullName);
                Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
                await using var input = entry.Open(); await using var output = File.Create(destination);
                await input.CopyToAsync(output, token);
                if (output.Length != entry.Length) throw new InvalidDataException("Truncated resource entry.");
            }
            var files = manifest.GetProperty("files");
            var snapshot = new GameResourceStore.Snapshot(staging, version, manifest);
            foreach (var file in files.EnumerateObject()) { token.ThrowIfCancellationRequested(); snapshot.File(file.Name); }
            if (files.EnumerateObject().Count() + 1 != names.Count) throw new InvalidDataException("Resource inventory mismatch.");
            VerifyRequiredFiles(snapshot);
            string installed = Path.Combine(root, type, "windows", version);
            string? backup = null;
            if (Directory.Exists(installed) && repair)
            {
                // Repair is explicit. An intact version remains immutable, and
                // unowned files or directory links prevent taking over a tree.
                if (GameResourceStore.Installed(type, selected: version).Any())
                    throw new InvalidDataException("The installed resource version is complete.");
                CheckExistingInventory(installed, names, allowMissing: true);
                backup = Path.Combine(Path.GetDirectoryName(installed)!, $".repair-{version}-{Guid.NewGuid():N}");
                token.ThrowIfCancellationRequested();
                Directory.Move(installed, backup);
                try { Directory.Move(staging, installed); }
                catch { Directory.Move(backup, installed); throw; }
            }
            else if (Directory.Exists(installed))
            {
                CheckExistingInventory(installed, names, allowMissing: false);
                foreach (string name in names)
                {
                    token.ThrowIfCancellationRequested();
                    string path = SafePath(installed, name);
                    // Reparse points are rejected even when importing an already installed version.
                    for (string? p = path; p is not null && p.Length >= installed.Length; p = Path.GetDirectoryName(p))
                        if ((File.GetAttributes(p) & FileAttributes.ReparsePoint) != 0) throw new InvalidDataException("Resource links are unsupported.");
                    await using var left = File.OpenRead(SafePath(staging, name)); await using var right = File.OpenRead(path);
                    if (left.Length != right.Length) throw new InvalidDataException("Existing version differs; increment its revision.");
                    byte[] a = new byte[65536], b = new byte[65536]; int n;
                    while ((n = await left.ReadAsync(a, token)) != 0) { await right.ReadExactlyAsync(b.AsMemory(0,n), token); if (!a.AsSpan(0,n).SequenceEqual(b.AsSpan(0,n))) throw new InvalidDataException("Existing version differs; increment its revision."); }
                }
            }
            else { token.ThrowIfCancellationRequested(); Directory.CreateDirectory(Path.GetDirectoryName(installed)!); Directory.Move(staging, installed); }
            try { Activate(type, version, automatic); }
            catch
            {
                if (backup is not null)
                {
                    Directory.Move(installed, staging);
                    Directory.Move(backup, installed);
                }
                throw;
            }
            GameResourceStore.RefreshCore();
            PruneInactive(type);
            return type + " " + version;
        }
        finally { if (Directory.Exists(staging)) Directory.Delete(staging, true); }
    }

    private static void CheckExistingInventory(string directory, HashSet<string> expected, bool allowMissing)
    {
        if (IsLink(directory)) throw new InvalidDataException("Resource links are unsupported.");
        int count = 0;
        var pending = new Stack<string>();
        pending.Push(directory);
        while (pending.TryPop(out string? current))
        {
            foreach (string entry in Directory.EnumerateFileSystemEntries(current))
            {
                if (IsLink(entry)) throw new InvalidDataException("Resource links are unsupported.");
                string relative = Path.GetRelativePath(directory, entry).Replace(Path.DirectorySeparatorChar, '/');
                if (Directory.Exists(entry))
                {
                    if (!expected.Any(path => path.StartsWith(relative + "/", StringComparison.OrdinalIgnoreCase)))
                        throw new InvalidDataException("Unmanaged folder in resource version.");
                    pending.Push(entry);
                }
                else
                {
                    if (!expected.Contains(relative)) throw new InvalidDataException("Unmanaged file in resource version.");
                    count++;
                }
            }
        }
        if (!allowMissing && count != expected.Count) throw new InvalidDataException("Existing resource version differs.");
    }

    public static async Task<string> ImportAsync(string archive, CancellationToken token, bool repair = false)
    {
        await Gate.WaitAsync(token);
        try
        {
            using var writer = LockResourceStore();
            if (!repair) SyncBundledCoreState();
            return await InstallCoreAsync(archive, false, null, token, repair);
        }
        finally { Gate.Release(); }
    }

    internal static JsonElement? SelectLatestCandidate(JsonElement index)
    {
        if (index.ValueKind != JsonValueKind.Object || !index.TryGetProperty("resources", out var resources) ||
            resources.ValueKind != JsonValueKind.Array) return null;
        JsonElement? latest = null;
        Version? version = null;
        foreach (var item in resources.EnumerateArray())
        {
            try
            {
                if (item.GetProperty("packageType").GetString() != "core" ||
                    item.GetProperty("platform").GetString() != "windows" ||
                    item.GetProperty("resourceApi").GetInt32() != 1 ||
                    !Version.TryParse(item.GetProperty("version").GetString(), out var candidate) ||
                    candidate.Revision < 0 || candidate <= version) continue;
                // A version number alone cannot be downloaded. Reject malformed
                // descriptors here so an older valid candidate can still win.
                var asset = item.GetProperty("asset").GetString();
                if (string.IsNullOrWhiteSpace(asset) || Path.GetFileName(asset) != asset ||
                    item.GetProperty("url").GetString() != DownloadRoot + asset ||
                    item.GetProperty("bytes").GetInt64() <= 0 ||
                    item.GetProperty("gameVersion").GetString() != candidate.ToString(3)) continue;
                latest = item;
                version = candidate;
            }
            catch (Exception ex) when (ex is InvalidOperationException or FormatException or KeyNotFoundException)
            {
                System.Diagnostics.Trace.TraceWarning("Skipping invalid resource candidate: {0}", ex.Message);
            }
        }
        return latest;
    }

    internal static bool IsUpToDate(GameResourceStore.Snapshot? current, string latestVersion) =>
        current is not null && Version.TryParse(current.Version, out var cur) &&
        Version.TryParse(latestVersion, out var target) && cur >= target;

    internal sealed record ResourceResult(string PackageType, string Status, string? Version, string? LatestVersion);

    internal static string Describe(IEnumerable<ResourceResult> results) =>
        string.Join("; ", results.Select(item => item.PackageType + " " + (item.Status switch
        {
            "pinned" => "(pinned)",
            "unavailable" => "(no compatible release)",
            _ => item.Version
        })));

    internal static async Task<List<ResourceResult>> UpdatePackagesAsync(
        string? packageType, bool resumeAutomatic, CancellationToken token,
        Action<string, long, long>? progress = null)
    {
        await Gate.WaitAsync(token);
        try
        {
            using var writer = LockResourceStore();
            SyncBundledCoreState();
            const string type = "core";
            if (packageType is not (null or type)) throw new ArgumentException("Unknown resource type.");
            var current = GameResourceStore.Resolve(type);
            if (resumeAutomatic && current is not null) Activate(type, current.Version, true);
            bool pinned = IsPinned(type) && !resumeAutomatic;
            if (pinned && packageType is null) return [new(type, "pinned", current?.Version, null)];
            var index = await IndexAsync(token) ?? throw new IOException("Resource release is not available yet.");
            if (SelectLatestCandidate(index) is not { } candidate)
                return [new(type, "unavailable", current?.Version, null)];
            string version = candidate.GetProperty("version").GetString()!;
            if (IsUpToDate(current, version))
            {
                PruneInactive(type);
                return [new(type, "current", current!.Version, version)];
            }
            string asset = candidate.GetProperty("asset").GetString()!, url = candidate.GetProperty("url").GetString()!;
            if (Path.GetFileName(asset) != asset || url != DownloadRoot + asset) throw new InvalidDataException("Untrusted resource URL.");
            long expectedBytes = candidate.GetProperty("bytes").GetInt64();
            if (expectedBytes <= 0) throw new InvalidDataException("Invalid resource archive size.");
            string downloads = Path.Combine(GameResourceStore.Root, "downloads"); Directory.CreateDirectory(downloads);
            string temporary = Path.Combine(downloads, Guid.NewGuid() + ".part");
            try
            {
                progress?.Invoke(type, 0, expectedBytes);
                using var response = await Client.GetAsync(url, HttpCompletionOption.ResponseHeadersRead, token);
                response.EnsureSuccessStatusCode();
                await using (var input = await response.Content.ReadAsStreamAsync(token))
                await using (var output = File.Create(temporary))
                {
                    byte[] buffer = new byte[65536];
                    long total = 0, lastReport = Environment.TickCount64;
                    int n;
                    while ((n = await input.ReadAsync(buffer, token)) != 0)
                    {
                        total += n;
                        if (total > expectedBytes) throw new InvalidDataException("Resource size exceeds index.");
                        await output.WriteAsync(buffer.AsMemory(0, n), token);
                        if (total == expectedBytes || Environment.TickCount64 - lastReport >= 200)
                        {
                            progress?.Invoke(type, total, expectedBytes);
                            lastReport = Environment.TickCount64;
                        }
                    }
                    if (total != expectedBytes) throw new InvalidDataException("Incomplete resource download.");
                }
                await InstallCoreAsync(temporary, !pinned, candidate, token);
                return [new(type, "updated", version, version)];
            }
            finally { if (File.Exists(temporary)) File.Delete(temporary); }
        }
        finally { Gate.Release(); }
    }
}
