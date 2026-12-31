using System.Text.Json;
using BetterEndfieldNext.Core.Models;
using BetterEndfieldNext.Core.Services;

string root = Path.Combine(Path.GetTempPath(), "be-gacha-store-tests-" + Guid.NewGuid());
Directory.CreateDirectory(root);
int checks = 0;
void Check(bool condition, string message)
{
    if (!condition) throw new Exception(message);
    Console.WriteLine("PASS " + message);
    checks++;
}

try
{
    var store = new GachaRecordStore(Path.Combine(root, "cache"), Path.Combine(root, "exports"));
    var records = new List<GachaRecord>
    {
        new() { SeqId = "100000000000000001", PoolId = "char-pool", PoolType = "limited",
            PoolCategory = "限定", CharId = "char-test", CharName = "测试角色", Kind = "char",
            Rarity = 6, GachaTs = "1793318400", PoolName = "测试卡池", IsFree = true, IsNew = true },
        new() { SeqId = "100000000000000002", PoolId = "weapon-pool", WeaponId = "weapon-test",
            WeaponName = "测试武器", Kind = "weapon", Rarity = 5 }
    };
    var pools = new List<GachaPoolInfo>
    {
        new() { PoolId = "char-pool", PoolType = "limited", PoolName = "测试卡池", Category = "限定",
            CategoryId = "limited", UpIds = ["char-test"], PityCarryGroup = "char-limited" },
        new() { PoolId = "weapon-pool", PoolName = "测试武器池", Category = "武器", UpIds = ["weapon-test"] }
    };

    string path = await store.ExportAsync(records.Where(_ => true), pools.Where(_ => true));
    Check(File.Exists(path) && Path.GetDirectoryName(path) == Path.Combine(root, "exports"),
        "export creates JSON in the configured directory");
    string exported = await File.ReadAllTextAsync(path);
    using (JsonDocument document = JsonDocument.Parse(exported))
    {
        JsonElement data = document.RootElement;
        Check(data.EnumerateObject().Select(p => p.Name).SequenceEqual(new[] { "exportedAt", "records", "pools" })
            && (DateTimeOffset.Now - data.GetProperty("exportedAt").GetDateTimeOffset()).Duration() < TimeSpan.FromMinutes(1),
            "export preserves existing wire keys and timestamp");
        Check(data.GetProperty("records").GetArrayLength() == 2 && data.GetProperty("pools").GetArrayLength() == 2,
            "export includes characters, weapons and pool metadata");
    }
    GachaRecordStore.ImportData imported = await store.ImportAsync(path);
    Check(JsonSerializer.Serialize(imported.Records) == JsonSerializer.Serialize(records)
        && JsonSerializer.Serialize(imported.Pools) == JsonSerializer.Serialize(pools),
        "export/import round trip preserves all record and pool fields");

    var emptyStore = new GachaRecordStore(Path.Combine(root, "cache"), Path.Combine(root, "empty-exports"));
    string emptyPath = await emptyStore.ExportAsync([], []);
    GachaRecordStore.ImportData empty = await emptyStore.ImportAsync(emptyPath);
    Check(empty.Records.Count == 0 && empty.Pools.Count == 0, "empty exports round trip");

    string legacyPath = Path.Combine(root, "legacy.json");
    await File.WriteAllTextAsync(legacyPath, "{\"exportedAt\":\"2026-01-01T00:00:00Z\",\"records\":[{\"seqId\":\"old-1\",\"charName\":\"Old character\",\"rarity\":6}],\"pools\":[{\"PoolId\":\"old-pool\",\"PoolName\":\"Old pool\"}]}");
    GachaRecordStore.ImportData legacy = await store.ImportAsync(legacyPath);
    Check(legacy.Records.Single().SeqId == "old-1" && legacy.Pools.Single().PoolId == "old-pool",
        "imports the existing export format");
    await File.WriteAllTextAsync(legacyPath, "{\"records\":[]}");
    Check((await store.ImportAsync(legacyPath)).Pools.Count == 0, "imports files without optional pools");

    await store.SaveAsync(records);
    await store.SavePoolInfosAsync(pools);
    Check(JsonSerializer.Serialize(await store.LoadAsync()) == JsonSerializer.Serialize(records)
        && (await store.LoadPoolInfosAsync())["char-pool"].UpIds.Single() == "char-test",
        "automatic record and pool caches remain readable");

    string blocked = Path.Combine(root, "blocked");
    await File.WriteAllTextAsync(blocked, "not a directory");
    bool failed = false;
    try { await new GachaRecordStore(Path.Combine(root, "cache"), blocked).ExportAsync(records, pools); }
    catch (IOException) { failed = true; }
    Check(failed && await File.ReadAllTextAsync(path) == exported, "failed export preserves the previous export");
    var secondExport = await store.ExportAsync([], []);
    Check(secondExport != path && await File.ReadAllTextAsync(path) == exported, "same-second export does not replace an earlier file");

    string cache = Path.Combine(root, "cache", "gacha-records.json");
    await File.WriteAllTextAsync(cache, "{broken");
    bool rejected = false;
    try { await store.SaveAsync([]); } catch (InvalidDataException) { rejected = true; }
    Check(rejected && await File.ReadAllTextAsync(cache) == "{broken", "damaged history never turns into an empty sync cache");
    await store.MergeImportAsync(new([new GachaRecord { SeqId = "1", PoolId = "fixture", Rarity = 4 }], pools));
    Check(File.ReadAllText(Directory.GetFiles(Path.GetDirectoryName(cache)!, "*.bak").Single()) == "{broken",
        "explicit recovery preserves unreadable history");
    await store.SavePoolInfosAsync([pools[0], pools[1], pools[0]]);
    Check((await store.LoadPoolInfosAsync()).Count == 2, "duplicate pool metadata does not block other pools");

    var session = new GachaSession(true, "not-a-player", "fixture", null, null);
    GachaApiClient Client(params string[] pages) => new(new HttpClient(new FixtureHandler(pages)), TimeSpan.Zero, 2);
    var progress = new GachaApiClient.PageProgress();
    var previous = await store.LoadAsync();
    var oldPools = await store.LoadPoolInfosAsync();
    var api = Client("""{"code":0,"data":[{"poolId":"fixture"}]}""",
        """{"code":0,"data":{"list":[{"seqId":"4","weaponId":"w"},{"seqId":"1"}],"hasMore":true}}""",
        """{"code":0,"data":{"list":[{"seqId":"3","weaponId":"v"}],"hasMore":true}}""");
    var changes = await api.FetchChangesAsync(session, previous, progress, false, true, default);
    await store.CommitAsync(previous, oldPools, GachaRecordStore.Merge(previous, changes), oldPools.Values);
    var savedRecords = await store.LoadAsync();
    Check(savedRecords.Count == 3 && savedRecords.Single(item => item.SeqId == "1").Rarity == 4 &&
        progress.Pending.Values.Single() == "3", "mixed known page, nameless history and continuation survive incremental sync");
    api = Client("""{"code":0,"data":[{"poolId":"fixture"}]}""",
        """{"code":0,"data":{"list":[{"seqId":"2"}],"hasMore":false}}""");
    var resumed = new GachaApiClient.PageProgress { Resume = progress.Pending };
    var more = await api.FetchChangesAsync(session, savedRecords, resumed, false, true, default);
    Check(more.Single().SeqId == "2" && resumed.Pending.Count == 0, "continuation completes on a later request");

    foreach (string invalid in new[] { "[]", """[{"seqId":"3"}]""" })
    {
        api = Client("""{"code":0,"data":[{"poolId":"fixture"}]}""",
            """{"code":0,"data":{"list":[{"seqId":"3"}],"hasMore":true}}""",
            $$"""{"code":0,"data":{"list":{{invalid}},"hasMore":true} }""");
        rejected = false;
        try { await api.FetchChangesAsync(session, [], new(), false, true, default); }
        catch (InvalidDataException) { rejected = true; }
        Check(rejected && (await store.LoadAsync()).Count == 3, "invalid or repeated page cursor must not report success or overwrite records");
    }
    api = Client("{bad");
    var metadata = await api.FetchPoolInfosAsync(session, savedRecords, new Dictionary<string, GachaPoolInfo>
        { ["fixture"] = new GachaPoolInfo { PoolId = "fixture", PoolName = "saved" } });
    Check(metadata["fixture"].PoolName == "saved" && api.MissingPoolMetadata.Contains("fixture"),
        "invalid optional pool metadata leaves the old description usable");

    GachaRecord Pull(string id, string type, string poolId, int rarity = 4) =>
        new() { SeqId = id, PoolType = type, PoolId = poolId, GachaTs = id, Rarity = rarity };
    var crossed = new[] { Pull("4", GachaPoolRules.Special, "pool_c", 6), Pull("2", "weapon", "weapon"),
        Pull("3", GachaPoolRules.Special, "pool_b"), Pull("1", GachaPoolRules.Special, "pool_a") };
    var infos = crossed.ToDictionary(record => record.PoolId!, record => new GachaPoolInfo
        { PoolId = record.PoolId!, PityCarryGroup = record.PoolId == "pool_b" ? "second" : record.PoolType,
          Category = record.PoolType == "weapon" ? "武器" : "限定" });
    var hud = GachaStatisticsCalculator.GroupByPool(crossed, infos).Single(pool => pool.PoolId == "pool_c");
    var snapshot = GachaWebSnapshotBuilder.Build(crossed.AsEnumerable().Reverse(), infos).Pools.Single(pool => pool.PoolId == "pool_c");
    Check(hud.StartingPity == snapshot.StartingPity && hud.StartingPity == 1 && hud.SixStars.Single().Pity == 2,
        "pity follows the explicit group regardless of pool order or intervening types");
    Check(!snapshot.SixStars.Single().IsUpKnown && snapshot.OffRateCount == 0 && hud.OffRateCount == 0,
        "missing UP metadata is unknown, never an off-rate result");
    Console.WriteLine($"{checks} checks passed");
}
finally
{
    Directory.Delete(root, true);
}

sealed class FixtureHandler(IEnumerable<string> pages) : HttpMessageHandler
{
    private readonly Queue<string> _pages = new(pages);
    protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken ct)
    {
        if (_pages.Count == 0) throw new Exception("Unexpected page request");
        return Task.FromResult(new HttpResponseMessage(System.Net.HttpStatusCode.OK)
            { Content = new StringContent(_pages.Dequeue(), System.Text.Encoding.UTF8, "application/json") });
    }
}
