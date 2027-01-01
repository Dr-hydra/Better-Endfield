using System.Buffers.Binary;
using System.Diagnostics;
using System.Security.Cryptography;
using System.Text.Json;
using BetterEndfieldNext.Core.Services;

internal static class Program
{
    private static int checks;
    private static void Check(bool condition, string message)
    {
        if (!condition) throw new Exception(message);
        checks++;
    }

    private static byte[] Package()
    {
        // One synthetic Wwise media entry. No game payload or executable.
        var bytes = new byte[72];"AKPK"u8.CopyTo(bytes);
        void U(int offset, uint value) => BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(offset), value);
        U(4,48);U(8,1);U(20,28);U(28,1);U(32,100);U(36,1);
        BinaryPrimitives.WriteUInt64LittleEndian(bytes.AsSpan(40),16);U(48,56);U(52,2);
        return bytes;
    }

    private static async Task CheckDisplayAsync(string game, string injector)
    {
        string gameRoot = Path.GetDirectoryName(game)!;
        string payload = Path.Combine(Path.GetDirectoryName(Path.GetDirectoryName(injector))!, "payloads", "optiscaler");
        Directory.CreateDirectory(payload);
        foreach (var name in new[] { "OptiScaler.dll", "OptiScaler.ini", "helper.dll" })
            await File.WriteAllTextAsync(Path.Combine(payload, name), "abc");
        string proxy = Path.Combine(gameRoot, "dxgi.dll");
        string helper = Path.Combine(gameRoot, "helper.dll");
        string receipt = Path.Combine(gameRoot, "BetterEndfieldNext.display.install.json");
        string ini = Path.Combine(gameRoot, "OptiScaler.ini");
        const string original = "; personal\n[Upscalers]\nDx11Upscaler=auto  ; keep\nUnknown=yes\n";
        await File.WriteAllTextAsync(ini, original);
        await OptiScalerDeploymentService.InstallAsync(game, injector);
        Check(await File.ReadAllTextAsync(ini) == original, "Installation replaced a personal OptiScaler configuration.");
        File.Delete(helper);
        await OptiScalerDeploymentService.InstallAsync(game, injector);
        Check(File.Exists(helper), "Repair did not restore a missing component.");
        await OptiScalerDeploymentService.RenameAsync(game, injector, "dxgi.dll", "dxgi.dll.bak");
        Check(!File.Exists(proxy) && File.Exists(proxy + ".bak"), "Renamed proxy was not retained.");
        var options = new BetterEndfieldNext.Core.Models.DisplayConfiguration { Backend = BetterEndfieldNext.Core.Models.UpscalerBackend.Fsr31 };
        await OptiScalerConfigurationService.ApplyAsync(game, injector, options, GpuInfo.Unknown);
        Check(await File.ReadAllTextAsync(ini) == original, "Disabled backend changed the INI.");
        options.Enabled = true;
        var notes = await OptiScalerConfigurationService.ApplyAsync(game, injector, options, GpuInfo.Unknown);
        Check(notes.Count > 0 && await File.ReadAllTextAsync(ini) == original.Replace("=auto", "=fsr31"),
            "Applying the backend rewrote unmanaged options or comments.");
        Directory.Move(payload, payload + ".offline");
        await OptiScalerDeploymentService.UninstallAsync(game, injector);
        Check(!File.Exists(helper) && !File.Exists(proxy + ".bak") && !File.Exists(receipt) && File.Exists(ini),
            "A source-free uninstall lost first-install ownership or deleted a user configuration.");
        Directory.Move(payload + ".offline", payload);
        Directory.CreateDirectory(receipt);
        try { await OptiScalerDeploymentService.InstallAsync(game, injector); throw new Exception("Blocked receipt write accepted."); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            Check(!File.Exists(helper) && !File.Exists(proxy) && File.Exists(ini), "Failed manifest publication left installed files.");
        }
        Directory.Delete(receipt);
        string backup = helper + ".original";
        await File.WriteAllTextAsync(backup, "previous");
        await File.WriteAllTextAsync(helper, "external edit");
        string expected = Convert.ToHexString(SHA256.HashData("abc"u8));
        foreach (var saved in new string?[] { backup, null })
        {
            try { await OptiScalerDeploymentService.RestoreUnchangedAsync(helper, saved, expected);
                throw new Exception("A foreign edit was rolled back."); }
            catch (IOException) { }
            Check(await File.ReadAllTextAsync(helper) == "external edit" && await File.ReadAllTextAsync(backup) == "previous",
                "Rollback changed the new file or consumed its backup.");
        }
        await File.WriteAllTextAsync(helper, "abc");
        await OptiScalerDeploymentService.RestoreUnchangedAsync(helper, backup, expected);
        Check(await File.ReadAllTextAsync(helper) == "previous", "Unchanged file was not rolled back.");
        File.Delete(helper);
        await OptiScalerDeploymentService.InstallAsync(game, injector);
        await File.WriteAllTextAsync(helper, "foreign");
        try { await OptiScalerDeploymentService.UninstallAsync(game, injector); throw new Exception("Changed component deleted."); }
        catch (IOException)
        {
            Check(File.Exists(receipt) && await File.ReadAllTextAsync(helper) == "foreign",
                "Changed component was not retained with its receipt.");
        }
        await File.WriteAllTextAsync(helper, "abc");
        await OptiScalerDeploymentService.UninstallAsync(game, injector);
    }

    public static async Task Main(string[] args)
    {
        if (args.Length==4 && args[0]=="--published-manifest")
        {
            string dependencies=Path.GetFullPath(args[3]);
            System.Runtime.Loader.AssemblyLoadContext.Default.Resolving+=(_,name)=>
            {
                string path=Path.Combine(dependencies,name.Name+".dll");
                return File.Exists(path)?System.Reflection.Assembly.LoadFrom(path):null;
            };
            var assembly=System.Reflection.Assembly.LoadFrom(Path.GetFullPath(args[1]));
            System.Runtime.InteropServices.NativeLibrary.SetDllImportResolver(assembly,(name,_,_)=>
            {
                string path=Path.Combine(dependencies,name.EndsWith(".dll",StringComparison.OrdinalIgnoreCase)?name:name+".dll");
                return System.Runtime.InteropServices.NativeLibrary.TryLoad(path,out nint handle)?handle:0;
            });
            Type type=assembly.GetType(args[2],throwOnError:true)!;
            string json="{\"Product\":\"BetterEndfieldNext.XInputProxy\",\"ProxyFile\":\"xinput1_4.dll\",\"Sha256\":\"ABC\",\"InstallRoot\":\"fixture\",\"GameDirectory\":\"game\",\"InstalledUtc\":\"2026-10-10T00:00:00+00:00\"}";
            object value=JsonSerializer.Deserialize(json,type)!;
            using var roundtrip=JsonDocument.Parse(JsonSerializer.Serialize(value,type));
            Check(roundtrip.RootElement.GetProperty("Product").GetString()=="BetterEndfieldNext.XInputProxy","published manifest product changed");
            Check(roundtrip.RootElement.GetProperty("Sha256").GetString()=="ABC","published manifest digest changed");
            Check(roundtrip.RootElement.GetProperty("InstallRoot").GetString()=="fixture","published manifest root changed");
            Check(roundtrip.RootElement.GetProperty("GameDirectory").GetString()=="game","published manifest game directory changed");
            Console.WriteLine("PASS actual published manifest JSON roundtrip.");
            return;
        }
        string root=Path.Combine(Path.GetFullPath(args[0]),"desktop-launch-"+Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(root);
        ConfigurationService.SettingsDirectory=Path.Combine(root,"settings");
        string game=Path.Combine(root,"game","Endfield.exe");Directory.CreateDirectory(Path.GetDirectoryName(game)!);
        await File.WriteAllTextAsync(game,"Synthetic, never executed.");
        string source=Path.Combine(root,"install","payloads","xinput1_4.dll");Directory.CreateDirectory(Path.GetDirectoryName(source)!);
        await File.WriteAllBytesAsync(source,[1,2,3,4]);
        string injector=Path.Combine(root,"install","loaders","BetterEndfieldNext.Injector.exe");
        Directory.CreateDirectory(Path.GetDirectoryName(injector)!);await File.WriteAllTextAsync(injector,"Synthetic, never executed.");
        string target=Path.Combine(Path.GetDirectoryName(game)!,"xinput1_4.dll");
        string manifest=Path.Combine(Path.GetDirectoryName(game)!,"BetterEndfieldNext.xinput.install.json");
        string pck=Path.Combine(Path.GetDirectoryName(game)!,"Endfield_Data","Persistent","VFS","fixture.chk");
        Directory.CreateDirectory(Path.GetDirectoryName(pck)!);await File.WriteAllBytesAsync(pck,Package());
        var request=new[]{new VoiceCatalogRequest("aglina","chr_0013_aglina","Japanese")};
        var stopwatch=Stopwatch.StartNew();
        using VoiceCatalogPreparation voice=await VoiceCatalogService.PrepareAsync(game,request);
        string firstCatalog=Path.Combine(ConfigurationService.SettingsDirectory,"catalog",voice.FileNames.Single());
        Check(!File.Exists(firstCatalog), "catalog was published during preparation");
        await VoiceCatalogService.CommitAsync(voice);
        Check(voice.FileNames.Count==1,"voice preparation did not complete before loader installation");
        string catalog=Path.Combine(ConfigurationService.SettingsDirectory,"catalog",voice.FileNames[0]);
        byte[] original=await File.ReadAllBytesAsync(catalog);DateTime stamp=File.GetLastWriteTimeUtc(catalog);
        Check(original.AsSpan(0,8).SequenceEqual("BEVCAT01"u8),"invalid prepared voice catalog");
        using var reused = await VoiceCatalogService.PrepareAsync(game,request);
        Check(reused.Staging is null, "unavailable duration data caused an unnecessary rebuild");
        await VoiceCatalogService.CommitAsync(reused);
        Check(File.GetLastWriteTimeUtc(catalog)==stamp,"current voice catalog was regenerated");
        Check((await File.ReadAllBytesAsync(catalog)).SequenceEqual(original),"current voice catalog changed");
        File.SetLastWriteTimeUtc(pck, DateTime.UtcNow.AddMinutes(-3));
        var registry = Path.Combine(ConfigurationService.SettingsDirectory, "catalog", "generated-catalogs.json");
        byte[] savedRegistry = await File.ReadAllBytesAsync(registry);
        string report = await File.ReadAllTextAsync(catalog + ".json");
        using var changed = await VoiceCatalogService.PrepareAsync(game, request);
        Check(changed.Staging is not null && await File.ReadAllTextAsync(catalog + ".json") == report, "staging modified a live catalog");
        try
        {
            await VoiceCatalogService.CommitAsync(changed, default, () => throw new IOException("synthetic INI failure"));
            throw new Exception("configuration failure ignored");
        }
        catch (IOException)
        {
            Check(Enumerable.SequenceEqual(savedRegistry, await File.ReadAllBytesAsync(registry)) &&
                Enumerable.SequenceEqual(original, await File.ReadAllBytesAsync(catalog)) && report == await File.ReadAllTextAsync(catalog + ".json"),
                "failed catalog commit did not restore registry, audio and report");
        }
        try
        {
            await VoiceCatalogService.PrepareAsync(game, [request[0], new("absent", "chr_missing", "Japanese")]);
            throw new Exception("invalid second rule accepted");
        }
        catch (InvalidOperationException)
        {
            Check(report == await File.ReadAllTextAsync(catalog + ".json") &&
                !Directory.EnumerateDirectories(Path.GetDirectoryName(catalog)!, ".prepare-*").Any(),
                "failed second rule modified the prior output or leaked staging");
        }
        Console.WriteLine($"Voice prepare+commit completed in {stopwatch.ElapsedMilliseconds} ms; next stage: XInput.");

        var status=await XInputDeploymentService.InspectAsync(game,injector);
        Check(status.State==XInputDeploymentState.NotInstalled,"initial proxy status incorrect");
        status=await XInputDeploymentService.InstallAsync(game,injector);
        Check(status.State==XInputDeploymentState.Installed && File.Exists(manifest),"installation did not persist ownership");
        using (var json=JsonDocument.Parse(await File.ReadAllTextAsync(manifest)))
        {
            Check(json.RootElement.GetProperty("Product").GetString()=="BetterEndfieldNext.XInputProxy","manifest product contract changed");
            Check(json.RootElement.GetProperty("ProxyFile").GetString()=="xinput1_4.dll","manifest filename contract changed");
        }
        status=await XInputDeploymentService.InspectAsync(game,injector);
        Check(status.State==XInputDeploymentState.Installed && status.CanUninstall && !status.CanInstall,"post-install status did not refresh");
        await XInputDeploymentService.InstallAsync(game,injector);
        Check(File.Exists(manifest),"idempotent launcher installation lost the manifest");
        File.Delete(manifest);
        await XInputDeploymentService.InstallAsync(game,injector);
        Check(File.Exists(manifest),"same-hash proxy left by interrupted installation was not repaired");
        await File.WriteAllBytesAsync(source,[5,6,7,8]);
        status=await XInputDeploymentService.InspectAsync(game,injector);
        Check(status.State==XInputDeploymentState.UpdateAvailable && status.CanInstall && status.CanUninstall,"owned old proxy manifest could not be deserialized");
        await XInputDeploymentService.InstallAsync(game,injector);
        Check(Enumerable.SequenceEqual(await File.ReadAllBytesAsync(source), await File.ReadAllBytesAsync(target)),"proxy update failed");
        await XInputDeploymentService.UninstallAsync(game,injector);
        status=await XInputDeploymentService.InspectAsync(game,injector);
        Check(status.State==XInputDeploymentState.NotInstalled && !File.Exists(manifest),"post-uninstall state incorrect");
        await File.WriteAllTextAsync(manifest, "unrelated");
        try { await XInputDeploymentService.InstallAsync(game, injector); throw new Exception("Unowned manifest replaced."); }
        catch (IOException)
        {
            Check(await File.ReadAllTextAsync(manifest) == "unrelated" && !File.Exists(target),
                "A manifest conflict must preserve the original and roll back a staged proxy.");
        }
        File.Delete(manifest);
        await XInputDeploymentService.InstallAsync(game, injector);
        File.Move(source, source + ".offline");
        status = await XInputDeploymentService.InspectAsync(game, injector);
        Check(status.State == XInputDeploymentState.Unavailable && status.CanUninstall && status.LocksLoaderMode,
            "Missing payload must allow verified removal but must not bypass the launch guard.");
        await XInputDeploymentService.UninstallAsync(game, injector);
        Check(!File.Exists(target) && !File.Exists(manifest), "Verified uninstall required the original payload.");
        await File.WriteAllBytesAsync(target,[9,9,9]);
        try { await XInputDeploymentService.UninstallAsync(game, injector); throw new Exception("Unknown proxy removed without payload."); }
        catch (IOException) { Check((await File.ReadAllBytesAsync(target)).SequenceEqual(new byte[] { 9, 9, 9 }), "Foreign proxy changed."); }
        File.Move(source + ".offline", source);
        status=await XInputDeploymentService.InspectAsync(game,injector);
        Check(status.State==XInputDeploymentState.Conflict && !status.CanInstall && !status.CanUninstall,"unknown proxy was not protected");
        try {await XInputDeploymentService.InstallAsync(game,injector);throw new Exception("unknown proxy was overwritten");}
        catch(IOException) {Check((await File.ReadAllBytesAsync(target)).SequenceEqual(new byte[]{9,9,9}),"unknown proxy changed");}
        if (args.Length > 1)
        {
            // Exercise the real published 4.0.0 bytes, not a fake ownership hash.
            byte[] previous = await File.ReadAllBytesAsync(args[1]);
            await File.WriteAllBytesAsync(target, previous);
            status = await XInputDeploymentService.InspectAsync(game, injector);
            Check(status.State == XInputDeploymentState.UpdateAvailable && status.CanInstall && status.CanUninstall,
                "official 4.0.0 proxy without ownership record was treated as unknown");
            await XInputDeploymentService.InstallAsync(game, injector);
            Check(File.Exists(manifest) && Enumerable.SequenceEqual(await File.ReadAllBytesAsync(target), await File.ReadAllBytesAsync(source)),
                "upgrade did not replace the released 4.0.0 proxy and repair its manifest");
            File.Delete(manifest);
            byte[] tampered = (byte[])previous.Clone(); tampered[^1] ^= 1;
            await File.WriteAllBytesAsync(target, tampered);
            status = await XInputDeploymentService.InspectAsync(game, injector);
            Check(status.State == XInputDeploymentState.Conflict && !status.CanInstall && !status.CanUninstall,
                "modified released proxy was incorrectly claimed");
            try { await XInputDeploymentService.InstallAsync(game, injector); throw new Exception("modified proxy was overwritten"); }
            catch (IOException) { Check((await File.ReadAllBytesAsync(target)).SequenceEqual(tampered), "modified proxy changed"); }
            await File.WriteAllBytesAsync(target, previous);
            await XInputDeploymentService.UninstallAsync(game, injector);
            Check(!File.Exists(target) && !File.Exists(manifest), "unmarked official proxy could not be uninstalled");
        }
        else Console.WriteLine("SKIP official 4.0.0 proxy recovery fixture not supplied.");
        await VoiceCatalogService.CommitAsync(new VoiceCatalogPreparation([]));
        Check(!File.Exists(catalog),"disabled voice catalog was not retired");
        await CheckDisplayAsync(game, injector);
        Console.WriteLine($"PASS {checks} desktop voice, display and XInput checks.");
    }
}
