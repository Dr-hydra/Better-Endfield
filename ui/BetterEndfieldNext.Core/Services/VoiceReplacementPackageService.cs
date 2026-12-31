using System.IO.Compression;
using System.Text;
using System.Text.Json;

namespace BetterEndfieldNext.Core.Services;

internal sealed record VoiceReplacementPack(string Id, string Name, string Version,
    bool Enabled, int EntryCount, int EffectiveCount, bool NeedsRecovery);

internal static class VoiceReplacementPackageService
{
    private const string PackageKind = "betterendfield-voice-pack";
    private const int HeaderSize = 36;
    private const int EntrySize = 24;
    private static readonly string[] Languages =
        ["Chinese", "English", "Japanese", "Korean"];
    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        PropertyNameCaseInsensitive = true
    };

    private sealed record PackageManifest(
        int SchemaVersion,
        string Kind,
        string Id,
        string Name,
        string Version,
        List<PackageEntry> Entries);

    private sealed record PackageEntry(
        string CharacterId,
        string VoiceId,
        string File,
        double DurationSeconds);

    private sealed record Replacement(
        string CharacterId,
        string VoiceId,
        string File,
        float DurationSeconds,
        ExternalVoice? External);

    private sealed record ExternalVoice(string Path, int AudioDialogKey, uint Codec, uint ExternalEventId);
    private sealed record CustomVoiceIndex(int SchemaVersion, string Kind,
        Dictionary<string, Dictionary<string, ExternalVoice>> Characters);

    private sealed record RouteKey(uint SourceLanguage, uint MediaId)
        : IComparable<RouteKey>
    {
        public int CompareTo(RouteKey? other)
        {
            if (other is null) return 1;
            int language = SourceLanguage.CompareTo(other.SourceLanguage);
            return language != 0 ? language : MediaId.CompareTo(other.MediaId);
        }
    }

    private sealed class CatalogIndex
    {
        public int SchemaVersion { get; set; }
        public string Kind { get; set; } = string.Empty;
        public List<CatalogSet> Catalogs { get; set; } = [];
        private readonly Lazy<CustomVoiceIndex?> externalLines = new(() =>
        {
            using Stream? stream = GameResourceStore.OpenCore("voice/custom-voices.json");
            if (stream is null) return null;
            var index = JsonSerializer.Deserialize<CustomVoiceIndex>(stream, JsonOptions);
            return index is { SchemaVersion: 1, Kind: "betterendfield-custom-voices", Characters: not null }
                ? index : throw new InvalidDataException("自定义语音索引无效。");
        });

        public ExternalVoice? FindExternal(PackageEntry entry)
        {
            if (!entry.VoiceId.StartsWith(entry.CharacterId + "_", StringComparison.OrdinalIgnoreCase)
                || externalLines.Value is not { } index) return null;
            var line = index.Characters.GetValueOrDefault(entry.CharacterId.ToLowerInvariant())
                ?.GetValueOrDefault(entry.VoiceId.ToLowerInvariant());
            return string.IsNullOrEmpty(line?.Path) ? null : line;
        }
    }

    private sealed class CatalogSet
    {
        public string CharacterId { get; set; } = string.Empty;
        public int Language { get; set; }
        public Dictionary<string, List<uint>> VoiceSources { get; set; } =
            new(StringComparer.OrdinalIgnoreCase);
        public List<uint> Routes { get; set; } = [];
    }

    private static string PackageRoot => Path.Combine(
        ConfigurationService.SettingsDirectory, "voice-packs");

    private static string CatalogPath => Path.Combine(
        ConfigurationService.SettingsDirectory, "catalog", "voice.custom.becat");

    private static string OrderPath => Path.Combine(
        ConfigurationService.SettingsDirectory, "voice-pack-order.json");

    private sealed record Preference(string Id, bool Enabled);
    private static string OrderBackupPath => OrderPath + ".last-good";
    private sealed record Installed(PackageManifest Manifest, bool Enabled, bool NeedsRecovery = false)
    {
        public string Id => Manifest.Id;
    }

    private static Preference[]? Preferences()
    {
        foreach (string path in new[] { OrderPath, OrderBackupPath })
        {
            try
            {
                if (!File.Exists(path)) continue;
                var entries = JsonSerializer.Deserialize<Preference[]>(File.ReadAllText(path), JsonOptions);
                if (entries is not null && entries.All(item => item is not null && IsSafeId(item.Id)) &&
                    entries.DistinctBy(item => item.Id, StringComparer.OrdinalIgnoreCase).Count() == entries.Length)
                    return entries;
            }
            catch (Exception ex) when (ex is IOException or JsonException or UnauthorizedAccessException)
            {
                System.Diagnostics.Trace.TraceWarning("语音包顺序不可用：{0}", Path.GetFileName(path));
            }
        }
        return null;
    }

    private static List<Installed> InstalledPacks()
    {
        if (!Directory.Exists(PackageRoot)) return [];
        var available = new Dictionary<string, PackageManifest>(StringComparer.OrdinalIgnoreCase);
        foreach (string directory in Directory.EnumerateDirectories(PackageRoot))
        {
            try
            {
                if ((File.GetAttributes(directory) & FileAttributes.ReparsePoint) != 0) continue;
                PackageManifest manifest = ReadManifest(directory);
                if (Path.GetFileName(directory).Equals(manifest.Id, StringComparison.OrdinalIgnoreCase)
                    && IsSafeId(manifest.Id) && manifest.Entries is { Count: > 0 } &&
                    manifest.Entries.All(entry => entry is not null))
                    available[manifest.Id] = manifest;
            }
            catch (Exception exception) when (exception is IOException or InvalidDataException
                or UnauthorizedAccessException or JsonException) { }
        }

        var packs = new List<Installed>();
        foreach (var pref in Preferences() ?? [])
        {
            if (!available.Remove(pref.Id, out var manifest)) continue;
            try
            {
                if (pref.Enabled) ValidateManifest(manifest, Path.Combine(PackageRoot, pref.Id));
                packs.Add(new Installed(manifest, pref.Enabled));
            }
            catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException)
            {
                packs.Add(new Installed(manifest, false, NeedsRecovery: true));
            }
        }
        // A missing order is ambiguous on both legacy and damaged installs.
        // List unclaimed folders without silently re-enabling disabled packs.
        foreach (var manifest in available.Values.OrderBy(m => m.Name, StringComparer.CurrentCultureIgnoreCase)
                     .ThenBy(m => m.Id, StringComparer.OrdinalIgnoreCase))
            packs.Add(new Installed(manifest, false, NeedsRecovery: true));
        return packs;
    }

    public static IReadOnlyList<VoiceReplacementPack> List()
    {
        var claimed = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        return InstalledPacks().Select(pack =>
        {
            PackageManifest m = pack.Manifest;
            int active = pack.Enabled ? m.Entries.Count(e => claimed.Add(e.CharacterId + "\0" + e.VoiceId)) : 0;
            return new VoiceReplacementPack(m.Id, m.Name, m.Version, pack.Enabled, m.Entries.Count, active, pack.NeedsRecovery);
        }).ToArray();
    }

    public static async Task ChangeAsync(string id, bool? enabled, int shift,
        CancellationToken cancellationToken, Func<bool, Task> onChanged)
    {
        var packs = InstalledPacks();
        int from = packs.FindIndex(p => p.Id.Equals(id, StringComparison.OrdinalIgnoreCase));
        if (from < 0) throw new ArgumentException("找不到已安装的语音包。");
        if (enabled is bool value)
        {
            if (packs[from].Enabled == value && !packs[from].NeedsRecovery) return;
            packs[from] = packs[from] with { Enabled = value, NeedsRecovery = false };
        }
        else
        {
            int to = Math.Clamp(from + Math.Sign(shift), 0, packs.Count - 1);
            if (from == to) return;
            (packs[from], packs[to]) = (packs[to], packs[from]);
        }
        await CommitAsync(packs, cancellationToken, onChanged);
    }

    // Return true when a directory from the previous installation remains
    // after a successful publication. A cleanup failure must never trigger rollback.
    public static async Task<bool> ImportAsync(
        string archivePath,
        CancellationToken cancellationToken,
        Func<bool, Task> onChanged)
    {
        Directory.CreateDirectory(PackageRoot);
        string staging = Path.Combine(
            PackageRoot, ".import-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(staging);
        try
        {
            await ExtractAsync(archivePath, staging, cancellationToken);
            PackageManifest manifest = ReadManifest(staging);
            ValidateManifest(manifest, staging);
            var packs = InstalledPacks();
            int position = packs.FindIndex(p => p.Id.Equals(manifest.Id, StringComparison.OrdinalIgnoreCase));
            if (position < 0) packs.Insert(0, new Installed(manifest, true));
            else
            {
                if (!packs[position].Enabled) ValidateEntriesAgainstIndex(manifest, LoadIndex());
                packs[position] = packs[position] with { Manifest = manifest };
            }
            string destination = Path.Combine(PackageRoot, manifest.Id);
            string previous = destination + ".previous-" + Guid.NewGuid().ToString("N");
            if (Directory.Exists(destination))
            {
                if ((File.GetAttributes(destination) & FileAttributes.ReparsePoint) != 0 ||
                    !string.Equals(ReadManifest(destination).Id, manifest.Id, StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException("语音包目标目录归属不明。");
                Directory.Move(destination, previous);
            }
            bool moved = false;
            try
            {
                Directory.Move(staging, destination);
                moved = true;
                await CommitAsync(packs, cancellationToken, onChanged);
            }
            catch
            {
                if (moved) Directory.Move(destination, staging);
                if (Directory.Exists(previous)) Directory.Move(previous, destination);
                throw;
            }
            return !VoicePublication.Clean(previous, directory: true);
        }
        finally
        {
            VoicePublication.Clean(staging, directory: true);
        }
    }

    public static async Task<bool> RemoveAsync(
        string id,
        CancellationToken cancellationToken,
        Func<bool, Task> onChanged)
    {
        var packs = InstalledPacks();
        if (!IsSafeId(id) || packs.RemoveAll(p => p.Id.Equals(id, StringComparison.OrdinalIgnoreCase)) == 0)
            throw new ArgumentException("找不到已安装的语音包。");
        string path = Path.Combine(PackageRoot, id);
        if (Directory.Exists(path))
        {
            cancellationToken.ThrowIfCancellationRequested();
            string removed = Path.Combine(PackageRoot, ".removed-" + Guid.NewGuid().ToString("N"));
            Directory.Move(path, removed);
            try
            {
                await CommitAsync(packs, cancellationToken, onChanged);
            }
            catch
            {
                Directory.Move(removed, path);
                throw;
            }
            return !await Task.Run(() => VoicePublication.Clean(removed, directory: true));
        }
        return false;
    }

    private static async Task CommitAsync(List<Installed> packs, CancellationToken ct, Func<bool, Task> onChanged)
    {
        var enabled = packs.Where(pack => pack.Enabled).ToList();
        Directory.CreateDirectory(Path.GetDirectoryName(CatalogPath)!);
        string token = "." + Guid.NewGuid().ToString("N");
        string catalog = CatalogPath + token;
        string order = OrderPath + token;
        string backup = OrderBackupPath + token;
        object generation = GameResourceStore.Generation;
        try
        {
            if (enabled.Count > 0) await PrepareAsync(enabled, catalog, ct);
            var state = packs.Select(p => new Preference(p.Id, p.Enabled)).ToArray();
            string json = JsonSerializer.Serialize(state);
            await File.WriteAllTextAsync(order, json, ct);
            await File.WriteAllTextAsync(backup, json, ct);
            ct.ThrowIfCancellationRequested();
            if (enabled.Count > 0 && !ReferenceEquals(generation, GameResourceStore.Generation))
                throw new IOException("资源已更新，请重新操作语音包。");
            await VoicePublication.PublishAsync([
                (CatalogPath, enabled.Count == 0 ? null : catalog),
                (OrderPath, order), (OrderBackupPath, backup)
            ], () => onChanged(enabled.Count > 0));
        }
        finally
        {
            VoicePublication.Clean(catalog);
            VoicePublication.Clean(order);
            VoicePublication.Clean(backup);
        }
    }

    private static async Task PrepareAsync(List<Installed> packs, string target, CancellationToken cancellationToken)
    {
        CatalogIndex index = LoadIndex();
        var replacements = new List<Replacement>();
        var claimed = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (Installed pack in packs)
        {
            cancellationToken.ThrowIfCancellationRequested();
            string directory = Path.Combine(PackageRoot, pack.Id);
            PackageManifest manifest = pack.Manifest;
            ValidateManifest(manifest, directory);
            ValidateEntriesAgainstIndex(manifest, index);
            foreach (PackageEntry entry in manifest.Entries)
            {
                // Only overlapping lines are shadowed. Keep every other entry in lower packs.
                if (!claimed.TryAdd(entry.VoiceId, entry.CharacterId))
                {
                    if (!claimed[entry.VoiceId].Equals(entry.CharacterId, StringComparison.OrdinalIgnoreCase))
                        throw new InvalidDataException($"语音时长标识对应多个角色：{entry.VoiceId}");
                    continue;
                }
                string audioPath = ResolvePackageFile(directory, entry.File);
                replacements.Add(new Replacement(
                    entry.CharacterId,
                    entry.VoiceId.ToLowerInvariant(),
                    audioPath,
                    (float)entry.DurationSeconds,
                    index.FindExternal(entry)));
            }
        }

        var routeOwners = new SortedDictionary<RouteKey, Replacement>();
        foreach (Replacement replacement in replacements)
        {
            if (replacement.External is not null) continue;
            foreach (RouteKey route in ResolveSourceMedia(index, replacement))
            {
                if (!routeOwners.TryAdd(route, replacement))
                {
                    Replacement owner = routeOwners[route];
                    throw new InvalidDataException(
                        $"语音条目映射到相同的游戏 Media ID：{owner.VoiceId} / {replacement.VoiceId}");
                }
            }
        }
        await WriteCatalogAsync(routeOwners, replacements, target, cancellationToken);
    }

    private static async Task ExtractAsync(
        string archivePath,
        string destination,
        CancellationToken cancellationToken)
    {
        const long maxExpandedBytes = 2L * 1024 * 1024 * 1024;
        long totalBytes = 0;
        using var archive = ZipFile.OpenRead(archivePath);
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (ZipArchiveEntry entry in archive.Entries)
        {
            cancellationToken.ThrowIfCancellationRequested();
            string relative = entry.FullName.Replace('\\', '/');
            bool isDirectory = relative.EndsWith("/", StringComparison.Ordinal);
            if (isDirectory) relative = relative[..^1];
            ValidateRelativePath(relative);
            if (!seen.Add(relative))
            {
                throw new InvalidDataException($"语音包包含重复路径：{relative}");
            }
            if (((entry.ExternalAttributes >> 16) & 0xF000) == 0xA000)
            {
                throw new InvalidDataException($"语音包不允许符号链接：{relative}");
            }
            string target = Path.GetFullPath(Path.Combine(
                destination,
                relative.Replace('/', Path.DirectorySeparatorChar)));
            string prefix = Path.GetFullPath(destination) + Path.DirectorySeparatorChar;
            if (!target.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidDataException("语音包路径越出包目录。");
            }
            if (isDirectory)
            {
                Directory.CreateDirectory(target);
                continue;
            }
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            await using Stream source = entry.Open();
            await using var output = new FileStream(
                target, FileMode.CreateNew, FileAccess.Write, FileShare.None,
                64 * 1024, FileOptions.Asynchronous | FileOptions.SequentialScan);
            byte[] buffer = new byte[64 * 1024];
            int count;
            while ((count = await source.ReadAsync(buffer, cancellationToken)) > 0)
            {
                totalBytes += count;
                if (totalBytes > maxExpandedBytes)
                {
                    throw new InvalidDataException("语音包展开后超过 2 GiB。");
                }
                await output.WriteAsync(buffer.AsMemory(0, count), cancellationToken);
            }
        }
    }

    private static void ValidateManifest(PackageManifest manifest, string directory)
    {
        if (manifest.SchemaVersion != 1 ||
            manifest.Kind != PackageKind ||
            !IsSafeId(manifest.Id) ||
            string.IsNullOrWhiteSpace(manifest.Name) ||
            string.IsNullOrWhiteSpace(manifest.Version) ||
            manifest.Entries is not { Count: > 0 })
        {
            throw new InvalidDataException("语音包清单头无效。");
        }
        var identities = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (PackageEntry entry in manifest.Entries)
        {
            if (entry is null || string.IsNullOrWhiteSpace(entry.CharacterId) ||
                string.IsNullOrWhiteSpace(entry.VoiceId) ||
                string.IsNullOrWhiteSpace(entry.File) ||
                !double.IsFinite(entry.DurationSeconds) ||
                entry.DurationSeconds <= 0 || entry.DurationSeconds > 3600 ||
                !identities.Add(entry.CharacterId + "\0" + entry.VoiceId))
            {
                throw new InvalidDataException(
                    $"语音包条目无效或重复：{entry?.VoiceId}");
            }
            if (!entry.File.StartsWith("audio/", StringComparison.Ordinal))
            {
                throw new InvalidDataException(
                    $"音频文件必须位于 audio/ 目录：{entry.File}");
            }
            _ = ResolvePackageFile(directory, entry.File);
        }
    }

    private static void ValidateEntriesAgainstIndex(
        PackageManifest manifest,
        CatalogIndex index)
    {
        foreach (PackageEntry entry in manifest.Entries)
        {
            if (index.FindExternal(entry) is not null) continue;
            if (!index.Catalogs.Any(catalog =>
                    catalog.CharacterId.Equals(
                        entry.CharacterId, StringComparison.OrdinalIgnoreCase) &&
                    catalog.VoiceSources.Keys.Any(key =>
                        key.Equals(entry.VoiceId, StringComparison.OrdinalIgnoreCase))))
            {
                throw new InvalidDataException(
                    $"当前语音索引中没有：{entry.CharacterId}/{entry.VoiceId}");
            }
        }
    }

    private static IEnumerable<RouteKey> ResolveSourceMedia(
        CatalogIndex index,
        Replacement replacement)
    {
        var result = new SortedSet<RouteKey>();
        foreach (CatalogSet catalog in index.Catalogs)
        {
            if (!catalog.CharacterId.Equals(
                    replacement.CharacterId, StringComparison.OrdinalIgnoreCase))
            {
                continue;
            }
            KeyValuePair<string, List<uint>>? voice = catalog.VoiceSources
                .FirstOrDefault(pair => pair.Key.Equals(
                    replacement.VoiceId, StringComparison.OrdinalIgnoreCase));
            if (voice is null || voice.Value.Value is null) continue;
            var targets = voice.Value.Value.ToHashSet();
            if (catalog.Routes.Count % 3 != 0)
            {
                throw new InvalidDataException("语音索引路由长度无效。");
            }
            for (int offset = 0; offset < catalog.Routes.Count; offset += 3)
            {
                uint sourceLanguage = catalog.Routes[offset];
                uint sourceId = catalog.Routes[offset + 1];
                uint targetId = catalog.Routes[offset + 2];
                if (sourceLanguage < Languages.Length && targets.Contains(targetId))
                {
                    result.Add(new RouteKey(sourceLanguage, sourceId));
                }
            }
        }
        if (result.Count == 0)
        {
            throw new InvalidDataException(
                $"无法从当前语音索引解析：{replacement.CharacterId}/{replacement.VoiceId}");
        }
        return result;
    }

    private static async Task WriteCatalogAsync(
        SortedDictionary<RouteKey, Replacement> routes,
        IReadOnlyList<Replacement> replacements,
        string temporary,
        CancellationToken cancellationToken)
    {
        var payloads = replacements.OrderBy(item => item.VoiceId, StringComparer.Ordinal).ToArray();
        var externalLines = payloads.Where(item => item.External is not null).ToArray();
        var offsets = new Dictionary<string, ulong>(StringComparer.OrdinalIgnoreCase);
        var sizes = new Dictionary<string, uint>(StringComparer.OrdinalIgnoreCase);
        ulong cursor = checked((ulong)HeaderSize + (ulong)EntrySize * (uint)routes.Count);
        foreach (Replacement replacement in payloads)
        {
            var info = new FileInfo(replacement.File);
            if (info.Length <= 0 || info.Length > uint.MaxValue)
            {
                throw new InvalidDataException($"语音文件大小不受支持：{replacement.File}");
            }
            if (externalLines.Length > 0) cursor = (cursor + 15UL) & ~15UL;
            offsets[replacement.VoiceId] = cursor;
            sizes[replacement.VoiceId] = (uint)info.Length;
            cursor = checked(cursor + (ulong)info.Length);
        }
        if (cursor > uint.MaxValue)
        {
            throw new InvalidDataException("自定义语音 catalog 超出 32 位偏移范围。");
        }
        uint durationOffset = (uint)cursor;
        await using (var output = new FileStream(
            temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None,
            1024 * 1024, FileOptions.Asynchronous | FileOptions.SequentialScan))
        {
            using var writer = new BinaryWriter(output, Encoding.UTF8, leaveOpen: true);
            writer.Write("BEVCAT01"u8);
            writer.Write((ushort)(externalLines.Length == 0 ? 3 : 4));
            writer.Write(ushort.MaxValue);
            writer.Write((uint)routes.Count);
            writer.Write(durationOffset);
            writer.Write((ulong)HeaderSize);
            writer.Write((ulong)HeaderSize + (ulong)EntrySize * (uint)routes.Count);
            foreach ((RouteKey key, Replacement replacement) in routes)
            {
                writer.Write(key.MediaId);
                writer.Write(key.MediaId);
                writer.Write(offsets[replacement.VoiceId]);
                writer.Write(sizes[replacement.VoiceId]);
                writer.Write(key.SourceLanguage);
            }
            foreach (Replacement replacement in payloads)
            {
                cancellationToken.ThrowIfCancellationRequested();
                int padding = checked((int)(offsets[replacement.VoiceId] - (ulong)output.Position));
                if (padding != 0) writer.Write(new byte[padding]);
                await using FileStream source = File.OpenRead(replacement.File);
                await source.CopyToAsync(output, 1024 * 1024, cancellationToken);
            }
            writer.Write((uint)payloads.Length);
            foreach (Replacement replacement in payloads)
            {
                byte[] identity = Encoding.UTF8.GetBytes(replacement.VoiceId);
                writer.Write((uint)identity.Length);
                writer.Write(identity);
                writer.Write(replacement.DurationSeconds);
            }
            if (externalLines.Length > 0)
            {
                writer.Write((uint)externalLines.Length);
                foreach (Replacement replacement in externalLines)
                {
                    ExternalVoice external = replacement.External!;
                    byte[] path = Encoding.UTF8.GetBytes(external.Path);
                    writer.Write((uint)path.Length);
                    writer.Write(path);
                    writer.Write(external.AudioDialogKey);
                    writer.Write(external.Codec);
                    writer.Write(external.ExternalEventId);
                    writer.Write(offsets[replacement.VoiceId]);
                    writer.Write(sizes[replacement.VoiceId]);
                }
            }
            await output.FlushAsync(cancellationToken);
            output.Flush(flushToDisk: true);
        }
    }

    private static CatalogIndex LoadIndex()
    {
        using Stream stream = GameResourceStore.OpenCore("voice/voice-catalog-index.json")
            ?? throw new InvalidOperationException("内置语音索引不存在。");
        CatalogIndex? index = JsonSerializer.Deserialize<CatalogIndex>(stream, JsonOptions);
        if (index is not { SchemaVersion: 2, Kind: "betterendfield-voice-catalog-index" })
        {
            throw new InvalidDataException("当前语音索引版本不支持自定义语音包。");
        }
        return index;
    }

    private static PackageManifest ReadManifest(string directory)
    {
        string path = Path.Combine(directory, "manifest.json");
        var info = new FileInfo(path);
        if (!info.Exists || info.Length > 4 * 1024 * 1024)
        {
            throw new InvalidDataException("语音包缺少有效的 manifest.json。");
        }
        try
        {
            return JsonSerializer.Deserialize<PackageManifest>(File.ReadAllText(path), JsonOptions)
                ?? throw new InvalidDataException("语音包清单 JSON 无效。");
        }
        catch (JsonException ex)
        {
            throw new InvalidDataException("语音包清单 JSON 无效。", ex);
        }
    }

    private static string ResolvePackageFile(string root, string relative)
    {
        ValidateRelativePath(relative);
        string path = Path.GetFullPath(Path.Combine(
            root, relative.Replace('/', Path.DirectorySeparatorChar)));
        string prefix = Path.GetFullPath(root) + Path.DirectorySeparatorChar;
        if (!path.StartsWith(prefix, StringComparison.OrdinalIgnoreCase) ||
            !File.Exists(path))
        {
            throw new InvalidDataException($"语音包引用的文件不存在：{relative}");
        }
        for (string? part = path; part is not null && part.Length >= root.Length; part = Path.GetDirectoryName(part))
            if ((File.GetAttributes(part) & FileAttributes.ReparsePoint) != 0)
                throw new InvalidDataException("语音包文件不能通过目录链接读取。");
        return path;
    }

    private static void ValidateRelativePath(string relative)
    {
        if (string.IsNullOrWhiteSpace(relative) ||
            relative.StartsWith("/", StringComparison.Ordinal) ||
            relative.Contains(':') ||
            relative.Split('/').Any(segment =>
                segment is "" or "." or ".."))
        {
            throw new InvalidDataException($"语音包包含非法路径：{relative}");
        }
    }

    private static bool IsSafeId(string id) =>
        !string.IsNullOrWhiteSpace(id) &&
        !id.EndsWith('.') &&
        id.Length <= 128 &&
        id.All(character =>
            char.IsAsciiLetterOrDigit(character) || character is '.' or '_' or '-');
}
