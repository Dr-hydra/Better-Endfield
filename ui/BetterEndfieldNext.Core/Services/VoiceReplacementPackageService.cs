using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;
using System.Text.Json;

namespace BetterEndfieldNext.Core.Services;

internal sealed record VoiceReplacementPack(string Id, string Name, string Version);

internal static class VoiceReplacementPackageService
{
    private const string PackageKind = "betterendfield-voice-pack";
    private const int CatalogVersion = 3;
    private const int HeaderSize = 36;
    private const int EntrySize = 24;
    private const uint AnySourceLanguage = uint.MaxValue;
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
        float DurationSeconds);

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

    private sealed record CatalogRoute(RouteKey Key, Replacement Replacement);

    private sealed class CatalogIndex
    {
        public int SchemaVersion { get; set; }
        public string Kind { get; set; } = string.Empty;
        public List<CatalogSet> Catalogs { get; set; } = [];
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

    public static bool HasInstalledPackages() => List().Count > 0;

    public static IReadOnlyList<VoiceReplacementPack> List()
    {
        if (!Directory.Exists(PackageRoot)) return [];
        var result = new List<VoiceReplacementPack>();
        foreach (string directory in Directory.EnumerateDirectories(PackageRoot))
        {
            try
            {
                PackageManifest manifest = ReadManifest(directory);
                if (Path.GetFileName(directory).Equals(
                        manifest.Id,
                        StringComparison.OrdinalIgnoreCase))
                {
                    result.Add(new VoiceReplacementPack(
                        manifest.Id, manifest.Name, manifest.Version));
                }
            }
            catch (Exception exception) when (
                exception is IOException or InvalidDataException or UnauthorizedAccessException or JsonException)
            {
            }
        }
        return result.OrderBy(pack => pack.Name, StringComparer.CurrentCultureIgnoreCase)
            .ToArray();
    }

    public static async Task<VoiceReplacementPack> ImportAsync(
        string archivePath,
        CancellationToken cancellationToken = default,
        Func<Task>? onChanged = null)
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
            ValidateEntriesAgainstIndex(manifest);
            string destination = Path.Combine(PackageRoot, manifest.Id);
            string previous = destination + ".previous-" + Guid.NewGuid().ToString("N");
            if (Directory.Exists(destination))
            {
                Directory.Move(destination, previous);
            }
            try
            {
                Directory.Move(staging, destination);
                if (onChanged != null) await onChanged();
            }
            catch
            {
                if (Directory.Exists(destination)) Directory.Delete(destination, recursive: true);
                if (Directory.Exists(previous)) Directory.Move(previous, destination);
                throw;
            }
            if (Directory.Exists(previous)) Directory.Delete(previous, recursive: true);
            return new VoiceReplacementPack(
                manifest.Id, manifest.Name, manifest.Version);
        }
        finally
        {
            if (Directory.Exists(staging)) Directory.Delete(staging, recursive: true);
        }
    }

    public static async Task RemoveAsync(
        string id,
        CancellationToken cancellationToken = default,
        Func<Task>? onChanged = null)
    {
        if (!IsSafeId(id)) return;
        string path = Path.Combine(PackageRoot, id);
        if (Directory.Exists(path))
        {
            cancellationToken.ThrowIfCancellationRequested();
            string removed = Path.Combine(PackageRoot, ".removed-" + Guid.NewGuid().ToString("N"));
            Directory.Move(path, removed);
            try
            {
                if (onChanged != null) await onChanged();
            }
            catch
            {
                Directory.Move(removed, path);
                throw;
            }
            await Task.Run(
                () => Directory.Delete(removed, recursive: true));
        }
    }

    public static async Task PrepareAsync(
        CancellationToken cancellationToken = default)
    {
        IReadOnlyList<VoiceReplacementPack> packs = List();
        if (packs.Count == 0)
        {
            if (File.Exists(CatalogPath)) File.Delete(CatalogPath);
            return;
        }

        CatalogIndex index = LoadIndex();
        var replacements = new List<Replacement>();
        var identityOwners = new Dictionary<string, string>(
            StringComparer.OrdinalIgnoreCase);
        foreach (VoiceReplacementPack pack in packs)
        {
            cancellationToken.ThrowIfCancellationRequested();
            string directory = Path.Combine(PackageRoot, pack.Id);
            PackageManifest manifest = ReadManifest(directory);
            ValidateManifest(manifest, directory);
            ValidateEntriesAgainstIndex(manifest, index);
            foreach (PackageEntry entry in manifest.Entries)
            {
                string identity = entry.CharacterId + "\0" + entry.VoiceId;
                if (identityOwners.TryGetValue(identity, out string? owner))
                {
                    throw new InvalidDataException(
                        $"语音包 {owner} 与 {pack.Id} 同时替换 {entry.CharacterId}/{entry.VoiceId}。");
                }
                identityOwners.Add(identity, pack.Id);
                string audioPath = ResolvePackageFile(directory, entry.File);
                replacements.Add(new Replacement(
                    entry.CharacterId,
                    entry.VoiceId,
                    audioPath,
                    (float)entry.DurationSeconds));
            }
        }

        var routeOwners = new SortedDictionary<RouteKey, Replacement>();
        foreach (Replacement replacement in replacements)
        {
            foreach (RouteKey route in ResolveSourceMedia(index, replacement))
            {
                if (!routeOwners.TryAdd(route, replacement))
                {
                    Replacement owner = routeOwners[route];
                    throw new InvalidDataException(
                        $"语音条目 {owner.VoiceId} 与 {replacement.VoiceId} 映射到相同的游戏 Media ID。");
                }
            }
        }
        await WriteCatalogAsync(routeOwners, replacements, cancellationToken);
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
            if (string.IsNullOrWhiteSpace(entry.CharacterId) ||
                string.IsNullOrWhiteSpace(entry.VoiceId) ||
                string.IsNullOrWhiteSpace(entry.File) ||
                !double.IsFinite(entry.DurationSeconds) ||
                entry.DurationSeconds <= 0 || entry.DurationSeconds > 3600 ||
                !identities.Add(entry.CharacterId + "\0" + entry.VoiceId))
            {
                throw new InvalidDataException(
                    $"语音包条目无效或重复：{entry.VoiceId}");
            }
            if (!entry.File.StartsWith("audio/", StringComparison.Ordinal))
            {
                throw new InvalidDataException(
                    $"音频文件必须位于 audio/ 目录：{entry.File}");
            }
            _ = ResolvePackageFile(directory, entry.File);
        }
    }

    private static void ValidateEntriesAgainstIndex(PackageManifest manifest) =>
        ValidateEntriesAgainstIndex(manifest, LoadIndex());

    private static void ValidateEntriesAgainstIndex(
        PackageManifest manifest,
        CatalogIndex index)
    {
        foreach (PackageEntry entry in manifest.Entries)
        {
            if (!index.Catalogs.Any(catalog =>
                    catalog.CharacterId.Equals(
                        entry.CharacterId, StringComparison.OrdinalIgnoreCase) &&
                    catalog.VoiceSources.Keys.Any(key =>
                        key.Equals(entry.VoiceId, StringComparison.OrdinalIgnoreCase))))
            {
                throw new InvalidDataException(
                    $"当前语音索引中没有 {entry.CharacterId}/{entry.VoiceId}。");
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
                $"无法从当前语音索引解析 {replacement.CharacterId}/{replacement.VoiceId}。");
        }
        return result;
    }

    private static async Task WriteCatalogAsync(
        SortedDictionary<RouteKey, Replacement> routes,
        IReadOnlyList<Replacement> replacements,
        CancellationToken cancellationToken)
    {
        string? directory = Path.GetDirectoryName(CatalogPath);
        if (directory is null) throw new InvalidOperationException("catalog 路径无效。");
        Directory.CreateDirectory(directory);
        string temporary = CatalogPath + "." + Guid.NewGuid().ToString("N") + ".tmp";
        var payloads = replacements
            .DistinctBy(replacement => replacement.VoiceId, StringComparer.OrdinalIgnoreCase)
            .OrderBy(replacement => replacement.VoiceId, StringComparer.OrdinalIgnoreCase)
            .ToArray();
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
            offsets[replacement.VoiceId] = cursor;
            sizes[replacement.VoiceId] = (uint)info.Length;
            cursor = checked(cursor + (ulong)info.Length);
        }
        if (cursor > uint.MaxValue)
        {
            throw new InvalidDataException("自定义语音 catalog 超出 32 位偏移范围。");
        }
        uint durationOffset = (uint)cursor;
        try
        {
            await using (var output = new FileStream(
                temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None,
                1024 * 1024, FileOptions.Asynchronous | FileOptions.SequentialScan))
            {
                using var writer = new BinaryWriter(output, Encoding.UTF8, leaveOpen: true);
                writer.Write("BEVCAT01"u8);
                writer.Write((ushort)CatalogVersion);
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
                    await using FileStream source = File.OpenRead(replacement.File);
                    await source.CopyToAsync(output, 1024 * 1024, cancellationToken);
                }
                var durations = replacements
                    .DistinctBy(item => item.VoiceId, StringComparer.OrdinalIgnoreCase)
                    .OrderBy(item => item.VoiceId, StringComparer.Ordinal);
                writer.Write((uint)durations.Count());
                foreach (Replacement replacement in durations)
                {
                    byte[] identity = Encoding.UTF8.GetBytes(replacement.VoiceId);
                    writer.Write((uint)identity.Length);
                    writer.Write(identity);
                    writer.Write(replacement.DurationSeconds);
                }
                await output.FlushAsync(cancellationToken);
                output.Flush(flushToDisk: true);
            }
            File.Move(temporary, CatalogPath, overwrite: true);
        }
        finally
        {
            if (File.Exists(temporary)) File.Delete(temporary);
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
        return JsonSerializer.Deserialize<PackageManifest>(
            File.ReadAllText(path), JsonOptions)
            ?? throw new InvalidDataException("语音包清单 JSON 无效。");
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
