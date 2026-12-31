using System.Text.Json;
using BetterEndfieldNext.Core.Models;

namespace BetterEndfieldNext.Core.Services;

public sealed class GachaRecordStore
{
    public sealed record ImportData(List<GachaRecord> Records, List<GachaPoolInfo> Pools);
    private readonly string _directory;
    private readonly string _exportDirectory;

    public GachaRecordStore() : this(
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "BetterEndfieldNext"),
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments), "BetterEndfieldNext"))
    {
    }

    internal GachaRecordStore(string directory, string exportDirectory)
    {
        _directory = directory;
        _exportDirectory = exportDirectory;
    }
    private string RecordsPath => Path.Combine(_directory, "gacha-records.json");
    private string PoolInfoPath => Path.Combine(_directory, "gacha-pools.json");
    private async Task<List<T>> ReadListAsync<T>(string path, bool allowRecovery = false) where T : class
    {
        string? original = await SettingsFile.ReadAsync(path);
        try
        {
            List<T> items = original is null ? [] :
                JsonSerializer.Deserialize<List<T>>(original) ?? throw new JsonException();
            if (items.Any(item => item is null)) throw new JsonException();
            return SettingsFile.Remember(items, original);
        }
        catch (JsonException ex)
        {
            if (!allowRecovery)
                throw new InvalidDataException($"{Path.GetFileName(path)} 无法读取。原文件已保留，可导入备份恢复。", ex);
            // Recovery is only invoked by an explicit import. Never overwrite
            // the unreadable document until its original bytes are recoverable.
            File.Copy(path, path + "." + Guid.NewGuid().ToString("N") + ".bak");
            return SettingsFile.Remember(new List<T>(), original);
        }
    }

    public async Task SaveAsync(IEnumerable<GachaRecord> records)
    {
        var current = await LoadAsync();
        await SettingsFile.CommitAsync(new SettingsFile.Edit(RecordsPath, SettingsFile.Original(current, RecordsPath),
            JsonSerializer.Serialize(records)));
    }

    public Task<List<GachaRecord>> LoadAsync() => ReadListAsync<GachaRecord>(RecordsPath);

    public async Task SavePoolInfosAsync(IEnumerable<GachaPoolInfo> infos)
    {
        var current = await LoadPoolInfosAsync();
        await SettingsFile.CommitAsync(new SettingsFile.Edit(PoolInfoPath, SettingsFile.Original(current, PoolInfoPath),
            JsonSerializer.Serialize(infos)));
    }

    public Task<Dictionary<string, GachaPoolInfo>> LoadPoolInfosAsync() => ReadPoolsAsync(false);

    private async Task<Dictionary<string, GachaPoolInfo>> ReadPoolsAsync(bool allowRecovery)
    {
        var values = await ReadListAsync<GachaPoolInfo>(PoolInfoPath, allowRecovery);
        var pools = new Dictionary<string, GachaPoolInfo>(StringComparer.Ordinal);
        foreach (var pool in values)
            if (!string.IsNullOrWhiteSpace(pool.PoolId)) pools[pool.PoolId] = pool;
        return SettingsFile.Remember(pools, SettingsFile.Original(values, PoolInfoPath));
    }

    internal async Task<int> MergeImportAsync(ImportData imported)
    {
        var validRecords = imported.Records.Where(r => !string.IsNullOrWhiteSpace(r?.SeqId)).ToArray();
        var validPools = imported.Pools.Where(p => !string.IsNullOrWhiteSpace(p?.PoolId)).ToArray();
        var previous = await ReadListAsync<GachaRecord>(RecordsPath, allowRecovery: validRecords.Length > 0);
        var previousPools = await ReadPoolsAsync(allowRecovery: validPools.Length > 0);
        var merged = Merge(previous, validRecords);
        var pools = new Dictionary<string, GachaPoolInfo>(previousPools, StringComparer.Ordinal);
        foreach (var pool in validPools) pools[pool.PoolId] = pool;
        await CommitAsync(previous, previousPools, merged, pools.Values);
        return merged.Count;
    }

    internal Task CommitAsync(List<GachaRecord> previous, Dictionary<string, GachaPoolInfo> previousPools,
        IEnumerable<GachaRecord> records, IEnumerable<GachaPoolInfo> pools) =>
        SettingsFile.CommitAsync(
            new(RecordsPath, SettingsFile.Original(previous, RecordsPath), JsonSerializer.Serialize(records)),
            new(PoolInfoPath, SettingsFile.Original(previousPools, PoolInfoPath), JsonSerializer.Serialize(pools)));

    internal static List<GachaRecord> Merge(IEnumerable<GachaRecord> prior, IEnumerable<GachaRecord> incoming)
    {
        // seqId is the existing local identity. A missing display name is not
        // evidence that the record was removed from a remote pool.
        var merged = new Dictionary<string, GachaRecord>(StringComparer.Ordinal);
        foreach (var record in prior.Concat(incoming))
        {
            if (string.IsNullOrWhiteSpace(record.SeqId)) continue;
            if (!merged.TryAdd(record.SeqId, record.Copy()))
            {
                var existing = merged[record.SeqId];
                existing.CharId ??= record.CharId;
                existing.WeaponId ??= record.WeaponId;
                existing.PoolId ??= record.PoolId;
                existing.PoolType ??= record.PoolType;
                existing.GachaTs ??= record.GachaTs;
                existing.Kind ??= record.Kind;
                if (string.IsNullOrWhiteSpace(existing.CharName)) existing.CharName = record.CharName;
                if (string.IsNullOrWhiteSpace(existing.WeaponName)) existing.WeaponName = record.WeaponName;
                if (string.IsNullOrWhiteSpace(existing.PoolName)) existing.PoolName = record.PoolName;
                if (string.IsNullOrWhiteSpace(existing.PoolCategory)) existing.PoolCategory = record.PoolCategory;
                if (existing.Rarity == 0) existing.Rarity = record.Rarity;
            }
        }
        return merged.Values.ToList();
    }

    public async Task<string> ExportAsync(IEnumerable<GachaRecord> records, IEnumerable<GachaPoolInfo> infos)
    {
        string directory = _exportDirectory;
        Directory.CreateDirectory(directory);
        string path = Path.Combine(directory, $"gacha-export-{DateTime.Now:yyyyMMdd-HHmmss}-{Guid.NewGuid():N}.json");
        var payload = new GachaExportPayload
        {
            ExportedAt = DateTimeOffset.Now,
            Records = records.ToList(),
            Pools = infos.ToList()
        };
        await SettingsFile.CommitAsync(new SettingsFile.Edit(path, null,
            JsonSerializer.Serialize(payload, new JsonSerializerOptions { WriteIndented = true })));
        return path;
    }

    public async Task<ImportData> ImportAsync(string path)
    {
        using JsonDocument document = JsonDocument.Parse(await File.ReadAllTextAsync(path));
        JsonElement root = document.RootElement;
        List<GachaRecord> records = root.TryGetProperty("records", out JsonElement recordValue)
            ? JsonSerializer.Deserialize<List<GachaRecord>>(recordValue.GetRawText()) ?? [] : [];
        List<GachaPoolInfo> pools = root.TryGetProperty("pools", out JsonElement poolValue)
            ? JsonSerializer.Deserialize<List<GachaPoolInfo>>(poolValue.GetRawText()) ?? [] : [];
        return new ImportData(records, pools);
    }
}
