using System.Text.Json.Serialization;

namespace BetterEndfieldNext.Core.Models;

/// <summary>
/// Stable, credential-free payload shared with the web page. It intentionally
/// contains only data needed to render and merge gacha statistics.
/// </summary>
public sealed record GachaWebSnapshot(
    [property: JsonPropertyName("schemaVersion")] int SchemaVersion,
    [property: JsonPropertyName("kind")] string Kind,
    [property: JsonPropertyName("createdAt")] DateTimeOffset CreatedAt,
    [property: JsonPropertyName("categories")] IReadOnlyList<GachaSnapshotCategory> Categories,
    [property: JsonPropertyName("pools")] IReadOnlyList<GachaSnapshotPool> Pools);

public sealed record GachaSnapshotCategory(
    [property: JsonPropertyName("id")] string Id,
    [property: JsonPropertyName("name")] string Name,
    [property: JsonPropertyName("totalPulls")] int TotalPulls,
    [property: JsonPropertyName("sixStarCount")] int SixStarCount,
    [property: JsonPropertyName("upCount")] int UpCount,
    [property: JsonPropertyName("offRateCount")] int OffRateCount,
    [property: JsonPropertyName("upAveragePaidPulls")] double? UpAveragePaidPulls);

public sealed record GachaSnapshotPool(
    [property: JsonPropertyName("poolId")] string? PoolId,
    [property: JsonPropertyName("poolType")] string PoolType,
    [property: JsonPropertyName("categoryId")] string CategoryId,
    [property: JsonPropertyName("category")] string Category,
    [property: JsonPropertyName("poolName")] string PoolName,
    [property: JsonPropertyName("totalPulls")] int TotalPulls,
    [property: JsonPropertyName("freePulls")] int FreePulls,
    [property: JsonPropertyName("sixStarCount")] int SixStarCount,
    [property: JsonPropertyName("upCount")] int UpCount,
    [property: JsonPropertyName("offRateCount")] int OffRateCount,
    [property: JsonPropertyName("startingPity")] int StartingPity,
    [property: JsonPropertyName("currentPity")] int CurrentPity,
    [property: JsonPropertyName("lastSeqId")] string? LastSeqId,
    [property: JsonPropertyName("sixStars")] IReadOnlyList<GachaSnapshotStar> SixStars,
    [property: JsonPropertyName("freeSixStars")] IReadOnlyList<GachaSnapshotStar> FreeSixStars);

public sealed record GachaSnapshotStar(
    [property: JsonPropertyName("id")] string Id,
    [property: JsonPropertyName("name")] string Name,
    [property: JsonPropertyName("itemId")] string? ItemId,
    [property: JsonPropertyName("pity")] int Pity,
    [property: JsonPropertyName("carryPity")] int CarryPity,
    [property: JsonPropertyName("isUp")] bool IsUp,
    [property: JsonPropertyName("isFree")] bool IsFree,
    [property: JsonPropertyName("seqId")] string SeqId,
    [property: JsonPropertyName("gachaTs")] string? GachaTs);

public static class GachaWebSnapshotBuilder
{
    public const int CurrentSchemaVersion = 1;
    public const string SnapshotKind = "betterendfieldnext.gacha";

    public static GachaWebSnapshot Build(
        IEnumerable<GachaRecord> records,
        IReadOnlyDictionary<string, GachaPoolInfo>? poolInfos = null,
        DateTimeOffset? createdAt = null)
    {
        ArgumentNullException.ThrowIfNull(records);
        List<GachaRecord> source = records
            .Where(x => !string.IsNullOrWhiteSpace(x.SeqId))
            .ToList();
        IReadOnlyDictionary<string, GachaPoolInfo> infos = poolInfos ??
            new Dictionary<string, GachaPoolInfo>(StringComparer.Ordinal);

        // 每个分类独立结算继承垫抽，避免同一期的武器池打断限定池。
        var groups = source.GroupBy(x => GetCategory(x, infos).Id)
            .OrderBy(x => CategoryOrder(x.Key)).ThenBy(x => x.Key, StringComparer.Ordinal).ToList();
        var pools = new List<GachaSnapshotPool>();
        var categories = new List<GachaSnapshotCategory>();
        foreach (var group in groups)
        {
            var category = GetCategory(group.First(), infos);
            var recordsByPool = group.ToLookup(x => (x.PoolId, x.PoolType ?? "unknown"));
            var poolStats = GachaStatisticsCalculator.GroupByPool(group, infos);
            foreach (var stats in poolStats)
            {
                string? lastSeqId = recordsByPool[(stats.PoolId, stats.PoolType)]
                    .OrderByDescending(x => SortNumber(x.GachaTs))
                    .ThenByDescending(x => SortNumber(x.SeqId))
                    .Select(x => x.SeqId)
                    .FirstOrDefault();
                pools.Add(new(
                    stats.PoolId, stats.PoolType, category.Id, category.Name, stats.PoolName,
                    stats.PaidPulls, stats.FreePulls, stats.SixStarCount, stats.UpCount, stats.OffRateCount,
                    stats.StartingPity, stats.CurrentPity, lastSeqId,
                    stats.SixStars.Select(ToSnapshotStar).ToList(),
                    stats.FreeSixStars.Select(ToSnapshotStar).ToList()));
            }

            // 以实际所在卡池判定 UP，避免将其他期的 UP 角色计入本期。
            int paid = poolStats.Sum(x => x.PaidPulls);
            int up = poolStats.Sum(x => x.UpCount);
            categories.Add(new(category.Id, category.Name, paid, poolStats.Sum(x => x.SixStarCount),
                up, poolStats.Sum(x => x.OffRateCount), up == 0 ? null : (double)paid / up));
        }

        return new(CurrentSchemaVersion, SnapshotKind, createdAt ?? DateTimeOffset.UtcNow, categories, pools);
    }

    private static GachaSnapshotStar ToSnapshotStar(GachaSixStarResult value) => new(
        StableId(value), value.Name, value.ItemId, value.Pity, value.CarryPity,
        value.IsUp, value.IsFree, value.SeqId, value.GachaTs);

    public static string StableId(GachaSixStarResult value) => string.Join('|',
        value.PoolId ?? "", value.SeqId, value.ItemId ?? "", value.GachaTs ?? "");

    private static int CategoryOrder(string value) => value switch
    {
        GachaCategoryKeys.Limited => 0,
        GachaCategoryKeys.Weapon => 1,
        GachaCategoryKeys.Festival => 2,
        GachaCategoryKeys.Standard => 3,
        GachaCategoryKeys.Beginner => 4,
        _ => 5
    };

    private static (string Id, string Name) GetCategory(
        GachaRecord record,
        IReadOnlyDictionary<string, GachaPoolInfo> infos)
    {
        GachaPoolInfo? info = record.PoolId is not null && infos.TryGetValue(record.PoolId, out GachaPoolInfo? value)
            ? value : null;
        string name = info?.Category ?? (string.IsNullOrWhiteSpace(record.PoolCategory) ? "其他" : record.PoolCategory!);
        return (GachaCategoryKeys.Resolve(info, name), name);
    }

    private static long SortNumber(string? value)
    {
        if (long.TryParse(value, out long number)) return number;
        if (DateTimeOffset.TryParse(value, out DateTimeOffset date)) return date.UtcTicks;
        return long.MinValue;
    }
}
