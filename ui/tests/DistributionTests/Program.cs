using System.IO.Compression;
using System.Text.Json;
using BetterEndfieldNext.Core.Services;

string temp=Path.Combine(Path.GetTempPath(),"be-distribution-tests-"+Guid.NewGuid());Directory.CreateDirectory(temp);
Environment.SetEnvironmentVariable("BE_HUD_INSTALL_ROOT",temp);
string root=GameResourceStore.Root;
string state=Path.Combine(root,"state.json");
int checks=0;
void Check(bool ok,string message){if(!ok)throw new Exception(message);Console.WriteLine("PASS "+message);checks++;}
string Archive(string version="91.2.3.1",string platform="windows",string contents="{}",bool traversal=false,bool wrongLength=false,string packageType="core")
{
    string path=Path.Combine(temp,Guid.NewGuid()+".zip");
    using(var zip=ZipFile.Open(path,ZipArchiveMode.Create))
    {
        var files=new Dictionary<string,long>();
        foreach(string name in packageType=="preview" ? new[]{"characters.json"} : new[]{"model/character-presets.json","model/character-names.json","voice/voice-catalog-index.json"})
        {using var writer=new StreamWriter(zip.CreateEntry(name).Open());writer.Write(contents);files[name]=System.Text.Encoding.UTF8.GetByteCount(contents)+(wrongLength?1:0);}
        using(var writer=new StreamWriter(zip.CreateEntry("manifest.json").Open()))writer.Write(JsonSerializer.Serialize(new{schemaVersion=1,kind="betterendfield-resource-pack",packageType,platform,version,gameVersion="91.2.3",files}));
        if(traversal){using var writer=new StreamWriter(zip.CreateEntry("../escape.json").Open());writer.Write("{}");}
    }
    return path;
}
async Task Reject(string path,string message){try{await DistributionService.ImportAsync(path,CancellationToken.None);throw new Exception("Unexpected acceptance: "+message);}catch(InvalidDataException){Check(true,message);}}
try
{
    Check(UpdateService.ReadRelease("v99.0.0", UpdateService.ReleasesUrl+"/tag/v99.0.0")?.IsUpdateAvailable==true, "newer stable software release");
    Check(UpdateService.ReadRelease("game-resources",UpdateService.ReleasesUrl+"/tag/game-resources") is null &&
          UpdateService.ReadRelease("99.0.0","https://example.org/") is null,"reject resource tag and unrelated download links");
    static object Candidate(string version, string type="core", string platform="windows", string? url=null)
    {
        string asset = $"{type}-{version}-{platform}.zip";
        return new { packageType=type, platform, version, gameVersion=Version.Parse(version).ToString(3), resourceApi=1,
            asset, bytes=123, url=url ?? new Uri(new Uri(DistributionService.IndexUrl), asset).AbsoluteUri };
    }
    static JsonElement Index(params object?[] resources) => JsonSerializer.SerializeToElement(new { resources });
    var index = Index(Candidate("1.6.3.3"), Candidate("1.7.2.2"), Candidate("1.6.4.3","preview","android"), Candidate("99.6.3.3","preview"));
    Check(DistributionService.SelectLatestCandidate(index)?.GetProperty("version").GetString()=="1.7.2.2","select latest Windows core even when the index still lists newer preview resources");
    var snap=new GameResourceStore.Snapshot(temp,"1.6.3.3",index);
    Check(DistributionService.IsUpToDate(snap,"1.6.3.3"),"installed core does not re-download");
    Check(!DistributionService.IsUpToDate(snap,"1.7.2.1"),"newer core version triggers upgrade");
    var mixed = Index(null, new {}, Candidate("1.2.3.4"),
        new { packageType="core", platform="windows", version="2.2.3.4", resourceApi="bad" },
        new { packageType="core", platform="windows", version="2.2.3.4", gameVersion="2.2.3", resourceApi=1 },
        Candidate("2.2.3.4", url:"https://unrelated.invalid/test.zip"));
    Check(DistributionService.SelectLatestCandidate(mixed)?.GetProperty("version").GetString() == "1.2.3.4",
        "a missing download, malformed or untrusted candidate does not eclipse a compatible version");
    Check(DistributionService.LocalStatus(null).Status == "missing", "fresh profile is distinct from a damaged pack");
    await Reject(Archive(traversal:true),"reject archive traversal");
    await Reject(Archive(platform:"android"),"reject wrong platform");
    await Reject(Archive(wrongLength:true),"reject truncated inventory");
    await DistributionService.ImportAsync(Archive(contents:"{\"x\":1}"),CancellationToken.None);
    Check(GameResourceStore.Resolve("core")?.Version=="91.2.3.1","install and activate validated pack");
    await Reject(Archive(contents:"{\"x\":2}"),"reject same-length version mutation");
    await DistributionService.ImportAsync(Archive("91.2.3.0"),CancellationToken.None);
    Check(GameResourceStore.Resolve("core")?.Version=="91.2.3.0","manual rollback activation");
    using(var json=JsonDocument.Parse(File.ReadAllText(state)))Check(!json.RootElement.GetProperty("auto.core.windows").GetBoolean(),"rollback pins automatic updates");
    string windows=Path.Combine(root,"core","windows");
    string old=Path.Combine(windows,"91.2.3.1"), active=Path.Combine(windows,"91.2.3.0");
    Check(!Directory.Exists(old) && Directory.Exists(active),"ZIP rollback prunes the superseded version");
    var pinned = await DistributionService.UpdatePackagesAsync(null,false,CancellationToken.None);
    Check(pinned.Count==1 && pinned[0].Status=="pinned","startup skips pinned core without network access");
    await DistributionService.SetPinnedAsync("core","91.2.3.0",false,CancellationToken.None);
    Check(!DistributionService.IsPinned("core"),"resume automatic updates without downloading");
    try {await DistributionService.SetPinnedAsync("core","91.2.3.9",true,CancellationToken.None);throw new Exception("missing version activated");}
    catch(InvalidDataException){Check(GameResourceStore.Resolve("core")?.Version=="91.2.3.0","stale pin request keeps current version");}
    using (var lease=GameResourceStore.Resolve("core")!.Hold())
    {
        await DistributionService.ImportAsync(Archive(),CancellationToken.None);
        Check(Directory.Exists(active) && File.Exists(Path.Combine(active,"model/character-presets.json")),"busy old pack remains intact");
    }
    string extra=Path.Combine(active,"user.txt");
    File.WriteAllText(extra,"keep");
    await DistributionService.SyncBundledCoreAsync(CancellationToken.None);
    Check(File.Exists(extra) && File.Exists(Path.Combine(active,"manifest.json")),"unknown files protect the old directory");
    File.Delete(extra);
    await DistributionService.SyncBundledCoreAsync(CancellationToken.None);
    Check(!Directory.Exists(active) && Directory.Exists(old),"startup retries cleanup after lease release");
    await DistributionService.ImportAsync(Archive("91.2.3.0"),CancellationToken.None);
    using(var token=new CancellationTokenSource()){token.Cancel();try{await DistributionService.ImportAsync(Archive(),token.Token);throw new Exception("Cancellation ignored");}catch(OperationCanceledException){Check(GameResourceStore.Resolve("core")?.Version=="91.2.3.0","cancellation preserves active version");}}
    // Simulate installing a new software bundle over a ZIP rollback.
    ZipFile.ExtractToDirectory(Archive(),old);
    string marker=Path.Combine(windows,".bundled");
    File.WriteAllText(marker,"91.2.3.1\nnew-release\n");
    string downloads=Directory.CreateDirectory(Path.Combine(root,"downloads")).FullName;
    string part=Path.Combine(downloads,Guid.NewGuid()+".part"), unknown=Path.Combine(downloads,"keep.part");
    File.WriteAllText(part,"partial"); File.WriteAllText(unknown,"user");
    await DistributionService.SyncBundledCoreAsync(CancellationToken.None);
    Check(!File.Exists(part) && File.Exists(unknown),"only interrupted app downloads are removed");
    Check(GameResourceStore.Resolve("core")?.Version=="91.2.3.1" && !Directory.Exists(active) && !DistributionService.IsPinned("core"),"software install adopts verified core then prunes stale pack");
    await DistributionService.ImportAsync(Archive("91.2.3.0"),CancellationToken.None);
    Check(!File.Exists(marker) && !Directory.Exists(old) && DistributionService.IsPinned("core"),"ZIP rollback retires obsolete bundled marker");
    await Reject(Archive(packageType:"preview"),"reject legacy preview resource ZIP");
    Check(!Directory.Exists(Path.Combine(root,"preview")) && Directory.Exists(active),"preview import cannot change the installed core");
    string retired = Path.Combine(root,"preview","windows","91.2.3.1");
    ZipFile.ExtractToDirectory(Archive(packageType:"preview"),retired);
    var startup = await DistributionService.UpdatePackagesAsync(null,false,CancellationToken.None);
    Check(startup is [{PackageType:"core",Status:"pinned"}] && File.Exists(Path.Combine(retired,"characters.json")),
        "startup ignores existing preview files without fetching or deleting them");
    ZipFile.ExtractToDirectory(Archive(),old);
    File.WriteAllText(marker,"91.2.3.1\nbad-release\n");
    File.Delete(Path.Combine(old,"voice","voice-catalog-index.json"));
    await DistributionService.SyncBundledCoreAsync(CancellationToken.None);
    Check(Directory.Exists(active) && GameResourceStore.Resolve("core")?.Version=="91.2.3.0" &&
        DistributionService.IsPinned("core"),"broken software bundle leaves previous selection usable");
    string damaged = Path.Combine(active, "model/character-names.json");
    File.Delete(damaged);
    Check(GameResourceStore.Resolve("core") is null && DistributionService.LocalStatus(null).Status == "damaged",
        "missing payload is not reported current");
    await Reject(Archive("91.2.3.0"), "ordinary import is still immutable even for a damaged version");
    File.WriteAllText(extra, "do not move");
    try { await DistributionService.ImportAsync(Archive("91.2.3.0"), CancellationToken.None, repair: true); throw new Exception("foreign file moved"); }
    catch (InvalidDataException) { Check(File.ReadAllText(extra) == "do not move", "explicit repair leaves foreign files intact"); }
    File.Delete(extra);
    await DistributionService.ImportAsync(Archive("91.2.3.0"), CancellationToken.None, repair: true);
    Check(File.Exists(damaged) && GameResourceStore.Resolve("core")?.Version == "91.2.3.0" &&
        Directory.EnumerateDirectories(windows,".repair-*").Any(), "verified same-version repair preserves the earlier tree");
    string manifestPath = Path.Combine(active, "manifest.json");
    string manifest = File.ReadAllText(manifestPath);
    File.WriteAllText(manifestPath, """{"schemaVersion":2}""");
    Check(GameResourceStore.Resolve("core") is null && DistributionService.LocalStatus(null) == ("91.2.3.0","incompatible"),
        "a newer local resource format is distinct from a missing payload");
    File.WriteAllText(manifestPath, manifest);
    var pinnedState = File.ReadAllText(state);
    File.WriteAllText(marker, "malformed\n");
    Check(DistributionService.IsPinned("core") && GameResourceStore.Resolve("core")?.Version == "91.2.3.0",
        "bad marker cannot clear a verified pin");
    File.Delete(marker);
    foreach (string malformed in new[] { "{", "[]", """{"core.windows":[],"auto.core.windows":""}""" })
    {
        File.WriteAllText(state, malformed);
        Check(!DistributionService.IsPinned("core") && GameResourceStore.Resolve("core") is null &&
            DistributionService.LocalStatus(null).Status == "damaged", "malformed state stays readable without a false pin");
    }
    File.WriteAllText(state, pinnedState);
    var staging=Path.Combine(root,"staging");Check(!Directory.Exists(staging)||Directory.GetDirectories(staging).Length==0,"failed imports clean staging");
    Console.WriteLine($"{checks} checks passed");
}
finally
{
    Directory.Delete(temp,true);
}
