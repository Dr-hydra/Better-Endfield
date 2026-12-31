using System.Net;
using System.Net.Http.Json;
using System.Text.Json;
using BetterEndfieldNext.Core.Models;

namespace BetterEndfieldNext.Core.Services;

public sealed class GachaApiClient
{
    private static readonly string[] CharacterPools =
    [
        "E_CharacterGachaPoolType_Special", "E_CharacterGachaPoolType_Joint",
        "E_CharacterGachaPoolType_Standard", "E_CharacterGachaPoolType_Beginner"
    ];
    private readonly HttpClient _http;
    private readonly TimeSpan _pageDelay;
    private readonly int _pageBudget;

    public GachaApiClient() : this(new HttpClient { Timeout = TimeSpan.FromSeconds(15) }, TimeSpan.FromMilliseconds(350), 100) { }

    internal GachaApiClient(HttpClient http, TimeSpan pageDelay, int pageBudget)
    {
        _http = http;
        _pageDelay = pageDelay;
        _pageBudget = pageBudget;
    }

    internal sealed class PageProgress
    {
        public Dictionary<string, string> Resume { get; init; } = new(StringComparer.Ordinal);
        public Dictionary<string, string> Pending { get; } = new(StringComparer.Ordinal);
    }

    internal HashSet<string> MissingPoolMetadata { get; } = new(StringComparer.Ordinal);

    public async Task<Dictionary<string, GachaPoolInfo>> FetchPoolInfosAsync(
        GachaSession session, IEnumerable<GachaRecord> records,
        IReadOnlyDictionary<string, GachaPoolInfo>? existing = null,
        CancellationToken cancellationToken = default)
    {
        MissingPoolMetadata.Clear();
        var result = existing is null ? new Dictionary<string, GachaPoolInfo>(StringComparer.Ordinal) :
            new Dictionary<string, GachaPoolInfo>(existing, StringComparer.Ordinal);
        List<GachaRecord> recordList = records.ToList();
        foreach (string poolId in recordList.Select(x => x.PoolId).Where(x => !string.IsNullOrWhiteSpace(x)).Select(x => x!).Distinct(StringComparer.Ordinal))
        {
            if (existing is not null && existing.TryGetValue(poolId, out GachaPoolInfo? cached) && cached.Category != "其他")
            {
                result[poolId] = cached;
                continue;
            }
            string? fallbackType = recordList.FirstOrDefault(x => x.PoolId == poolId)?.PoolType;
            try
            {
                var info = await FetchPoolInfoAsync(session, poolId, fallbackType, cancellationToken);
                if (info is not null) result[poolId] = info;
                else MissingPoolMetadata.Add(poolId);
            }
            catch (Exception ex) when (!cancellationToken.IsCancellationRequested &&
                ex is HttpRequestException or IOException or OperationCanceledException or JsonException or FormatException)
            {
                MissingPoolMetadata.Add(poolId);
            }
            await Task.Delay(100, cancellationToken);
        }
        return result;
    }

    private async Task<GachaPoolInfo?> FetchPoolInfoAsync(GachaSession session, string poolId, string? fallbackType, CancellationToken cancellationToken)
    {
        string host = GetHost(session);
        string server = GetServerId(session);
        string url = $"https://{host}/api/content?lang=zh-cn&token={Uri.EscapeDataString(session.Token!)}&server_id={Uri.EscapeDataString(server)}&pool_id={Uri.EscapeDataString(poolId)}";
        using HttpResponseMessage response = await _http.GetAsync(url, cancellationToken);
        EnsureSession(response);
        if (!response.IsSuccessStatusCode) return null;
        using JsonDocument document = await JsonDocument.ParseAsync(await response.Content.ReadAsStreamAsync(cancellationToken), cancellationToken: cancellationToken);
        JsonElement root = document.RootElement;
        if (root.ValueKind != JsonValueKind.Object || !root.TryGetProperty("code", out JsonElement code) ||
            code.ValueKind != JsonValueKind.Number || !code.TryGetInt32(out int status)) return null;
        if (status is 401 or 403) throw new InvalidOperationException("寻访会话已失效或无权访问。确认游戏账号后，请关闭再开启寻访查询并重试。");
        if (status != 0 || !root.TryGetProperty("data", out JsonElement data) || data.ValueKind != JsonValueKind.Object ||
            !data.TryGetProperty("pool", out JsonElement pool) || pool.ValueKind != JsonValueKind.Object) return null;
        string name = ReadString(pool, "pool_name");
        string type = ReadString(pool, "pool_type");
        var upIds = new List<string>();
        string upName = ReadString(pool, "up6_name");
        if (!string.IsNullOrWhiteSpace(upName) && pool.TryGetProperty("all", out JsonElement all) && all.ValueKind == JsonValueKind.Array)
            foreach (JsonElement item in all.EnumerateArray())
                if (ReadString(item, "name") == upName && !string.IsNullOrWhiteSpace(ReadString(item, "id"))) upIds.Add(ReadString(item, "id"));
        string? pityCarryGroup = ReadOptionalString(pool, "pity_carry_group", "pity_group", "inherit_pity_group", "rerun_group");
        string category = ClassifyCategory(type, ReadString(pool, "pool_gacha_type"), poolId, fallbackType);
        return new GachaPoolInfo { PoolId = poolId, PoolType = type, PoolName = name, Category = category,
            CategoryId = GachaCategoryKeys.FromLabel(category), UpIds = upIds.Distinct(StringComparer.Ordinal).ToList(), PityCarryGroup = pityCarryGroup };
    }

    private static string ClassifyCategory(string poolType, string gachaType, string poolId, string? fallbackType)
    {
        if (fallbackType is "E_CharacterGachaPoolType_Special") return "限定";
        if (fallbackType is "E_CharacterGachaPoolType_Joint") return "庆典";
        if (fallbackType is "E_CharacterGachaPoolType_Standard") return "常驻";
        if (fallbackType is "E_CharacterGachaPoolType_Beginner") return "新手";
        if (fallbackType is "weapon") return "武器";
        string value = $"{poolType} {gachaType} {poolId}".ToLowerInvariant();
        if (value.Contains("weapon") || value.Contains("arms")) return "武器";
        if (value.Contains("beginner") || value.Contains("newbie")) return "新手";
        if (value.Contains("joint") || value.Contains("extra") || value.Contains("festival")) return "庆典";
        if (value.Contains("constant") || value.Contains("standard")) return "常驻";
        if (value.Contains("special") || value.Contains("charter")) return "限定";
        return "其他";
    }

    private static string ReadString(JsonElement element, string name) =>
        element.ValueKind == JsonValueKind.Object && element.TryGetProperty(name, out JsonElement value) && value.ValueKind == JsonValueKind.String ? value.GetString() ?? "" : "";

    private static string? ReadOptionalString(JsonElement element, params string[] names)
    {
        foreach (string name in names)
        {
            string value = ReadString(element, name);
            if (!string.IsNullOrWhiteSpace(value)) return value;
        }
        return null;
    }

    public async Task<List<GachaRecord>> FetchCharactersAsync(GachaSession session,
        IEnumerable<GachaRecord>? existing = null, CancellationToken cancellationToken = default)
    {
        var known = (existing ?? []).Where(record => record.CharName is not null || record.CharId is not null ||
            CharacterPools.Contains(record.PoolType)).ToList();
        var changes = await FetchChangesAsync(session, known, new(), characters: true, weapons: false, cancellationToken);
        return GachaRecordStore.Merge(known, changes).OrderByDescending(x => x.GachaTs).ToList();
    }

    public async Task<List<GachaRecord>> FetchWeaponsAsync(GachaSession session,
        IEnumerable<GachaRecord>? existing = null, CancellationToken cancellationToken = default)
    {
        var known = (existing ?? []).Where(record => record.WeaponName is not null || record.WeaponId is not null ||
            record.PoolType == "weapon").ToList();
        var changes = await FetchChangesAsync(session, known, new(), characters: false, weapons: true, cancellationToken);
        return GachaRecordStore.Merge(known, changes).OrderByDescending(x => x.GachaTs).ToList();
    }

    internal async Task<List<GachaRecord>> FetchChangesAsync(GachaSession session, IEnumerable<GachaRecord> known,
        PageProgress progress, bool characters, bool weapons, CancellationToken cancellationToken)
    {
        var knownIds = known.Select(record => record.SeqId).ToHashSet(StringComparer.Ordinal);
        var changes = new List<GachaRecord>();
        if (characters)
            foreach (string pool in CharacterPools)
                await ReadPoolAsync("record/char", "pool_type", pool, pool);
        if (weapons)
        {
            string url = $"https://{GetHost(session)}/api/record/weapon/pool?lang=zh-cn&token={Uri.EscapeDataString(session.Token!)}&server_id={Uri.EscapeDataString(GetServerId(session))}";
            using var response = await _http.GetAsync(url, cancellationToken);
            EnsureSession(response);
            response.EnsureSuccessStatusCode();
            var pools = await response.Content.ReadFromJsonAsync<WeaponPoolResponse>(cancellationToken);
            if (pools?.Code != 0 || pools.Data is null) throw new InvalidOperationException("无法取得武器卡池列表。");
            foreach (var pool in pools.Data)
                await ReadPoolAsync("record/weapon", "pool_id", pool.PoolId, "weapon");
        }
        return changes;

        async Task ReadPoolAsync(string endpoint, string key, string pool, string type)
        {
            string id = endpoint + "/" + pool;
            string? cursor = progress.Resume.GetValueOrDefault(id);
            var visited = new HashSet<string>(StringComparer.Ordinal);
            if (cursor is not null) visited.Add(cursor);
            for (int page = 0; page < _pageBudget; page++)
            {
                string query = $"lang=zh-cn&token={Uri.EscapeDataString(session.Token!)}" +
                    $"&server_id={Uri.EscapeDataString(GetServerId(session))}&{key}={Uri.EscapeDataString(pool)}";
                if (cursor is not null) query += $"&seq_id={Uri.EscapeDataString(cursor)}";
                using var response = await _http.GetAsync($"https://{GetHost(session)}/api/{endpoint}?{query}", cancellationToken);
                EnsureSession(response);
                response.EnsureSuccessStatusCode();
                var result = await response.Content.ReadFromJsonAsync<GachaPageResponse>(cancellationToken);
                if (result?.Code != 0 || result.Data?.List is not { } records)
                    throw new InvalidOperationException("寻访接口返回无效数据。");
                foreach (var record in records)
                {
                    if (string.IsNullOrWhiteSpace(record?.SeqId)) throw new InvalidDataException("寻访记录缺少序号。");
                    record.PoolType ??= type;
                    record.PoolId ??= pool;
                    changes.Add(record);
                }
                if (!result.Data.HasMore) return;
                if (records.Count == 0 || !visited.Add(records[^1].SeqId))
                    throw new InvalidDataException("寻访分页未前进，已保留此前记录。请稍后重试。");
                // A single known row at the end of a mixed page cannot prove
                // the intervening history is complete. Explicit repair starts
                // with an empty known set and follows every cursor.
                if (records.All(item => knownIds.Contains(item.SeqId))) return;
                cursor = records[^1].SeqId;
                if (page + 1 == _pageBudget)
                {
                    progress.Pending[id] = cursor;
                    return;
                }
                await Task.Delay(_pageDelay, cancellationToken);
            }
        }
    }

    private static void EnsureSession(HttpResponseMessage response)
    {
        if (response.StatusCode is HttpStatusCode.Unauthorized or HttpStatusCode.Forbidden)
            throw new InvalidOperationException("寻访会话已失效或无权访问。确认游戏账号后，请关闭再开启寻访查询并重试。");
    }

    private static string GetHost(GachaSession session) =>
        ContainsGlobalMarker(session.Channel) || ContainsGlobalMarker(session.Region)
            ? "ef-webview.gryphline.com" : "ef-webview.hypergryph.com";

    private static bool ContainsGlobalMarker(string? value) => value is not null &&
        (value.Contains("gryphline", StringComparison.OrdinalIgnoreCase) ||
         value.Contains("global", StringComparison.OrdinalIgnoreCase) ||
         value.Contains("oversea", StringComparison.OrdinalIgnoreCase));

    private static string GetServerId(GachaSession session) =>
        GetHost(session).Contains("hypergryph", StringComparison.Ordinal) ? "1" : session.Region ?? "";
}
