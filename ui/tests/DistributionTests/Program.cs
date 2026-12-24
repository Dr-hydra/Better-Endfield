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
    using(var doc=JsonDocument.Parse(JsonSerializer.Serialize(new{resources=new object[]{
        new{packageType="core",platform="windows",version="1.6.3.3",gameVersion="1.6.3",resourceApi=1},
        new{packageType="core",platform="windows",version="1.7.2.2",gameVersion="1.7.2",resourceApi=1},
        new{packageType="preview",platform="android",version="1.6.4.3",gameVersion="1.6.4",resourceApi=1},
        new{packageType="preview",platform="windows",version="1.6.3.3",gameVersion="1.6.3",resourceApi=1}}})))
    {
        Check(DistributionService.SelectLatestCandidate(doc.RootElement,"core")?.GetProperty("version").GetString()=="1.7.2.2","select latest core regardless of baseline");
        Check(DistributionService.SelectLatestCandidate(doc.RootElement,"preview")?.GetProperty("version").GetString()=="1.6.3.3","select latest preview across game versions");
        var snap=new GameResourceStore.Snapshot(temp,"1.6.3.3",doc.RootElement);
        Check(DistributionService.IsUpToDate(snap,"1.6.3.3"),"cross-baseline installed preview does not re-download");
        Check(!DistributionService.IsUpToDate(snap,"1.7.2.1"),"newer preview version triggers upgrade");
    }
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
    var pinned = await DistributionService.UpdatePackagesAsync(null,false,false,CancellationToken.None);
    Check(pinned.Count==1 && pinned[0].Status=="pinned","startup skips pinned core and missing optional preview without network access");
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
    await DistributionService.ImportAsync(Archive(packageType:"preview"),CancellationToken.None);
    var preview=GameResourceStore.Resolve("preview")!;
    using (preview.Hold())
    {
        await DistributionService.ImportAsync(Archive("91.2.3.0",packageType:"preview"),CancellationToken.None);
        Check(File.Exists(preview.File("characters.json")),"preview in use remains readable");
    }
    await DistributionService.SyncBundledCoreAsync(CancellationToken.None);
    Check(!Directory.Exists(preview.Root) && GameResourceStore.Resolve("preview")?.Version=="91.2.3.0" && Directory.Exists(active),"preview cleanup cannot delete the active core");
    ZipFile.ExtractToDirectory(Archive(),old);
    File.WriteAllText(marker,"91.2.3.1\nbad-release\n");
    File.Delete(Path.Combine(old,"voice","voice-catalog-index.json"));
    await DistributionService.SyncBundledCoreAsync(CancellationToken.None);
    Check(Directory.Exists(active) && GameResourceStore.Resolve("core")?.Version=="91.2.3.0" &&
        DistributionService.IsPinned("core"),"broken software bundle leaves previous selection usable");
    var staging=Path.Combine(root,"staging");Check(!Directory.Exists(staging)||Directory.GetDirectories(staging).Length==0,"failed imports clean staging");
    Console.WriteLine($"{checks} checks passed");
}
finally
{
    Directory.Delete(temp,true);
}
