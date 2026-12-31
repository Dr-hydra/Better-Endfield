using BetterEndfieldNext.Core.Services;

static void Check(bool ok, string why) { if (!ok) throw new InvalidOperationException(why); }
if (args is ["--presentation"])
{
    // Compatibility entry point. The desktop state suite owns these checks.
    BemReportChecks.Run(Check);
    Console.WriteLine("PASS: readiness, import, ambiguity and failure guidance");
    return;
}
if (args is ["--import-real", var settingsRoot, var toolRoot, var sourcePackage])
{
    // Explicitly isolated evidence setup: never select the user's model library.
    string root = Path.GetFullPath(settingsRoot);
    Directory.CreateDirectory(root);
    if ((File.GetAttributes(root) & FileAttributes.ReparsePoint) != 0 || Directory.EnumerateFileSystemEntries(root).Any())
        throw new InvalidOperationException("Use an empty, isolated directory for the import fixture.");
    ConfigurationService.SettingsDirectory = root;
    var service = new BemPackageService();
    service.Load();
    service.SkipValidation = false;
    await service.ImportAsync(sourcePackage, toolRoot);
    var package = service.Packages.Single();
    Check(!package.Enabled, "real import must initially remain disabled");
    service.HotSwitch = true;
    await service.SetEnabledAsync(package, true);
    service.Load();
    package = service.Packages.Single();
    Check(package.Enabled && service.HotSwitch && !service.SkipValidation,
        "isolated activation did not preserve strict validation and hot switching");
    Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(new
    {
        result = "PASS", package.Id, package.Name, package.TargetKind, package.TargetId,
        package.SupportsCurrentPlatform, package.Enabled, service.HotSwitch, service.SkipValidation,
        root = service.Root, packageFile = package.File, runtimeConfig = Path.Combine(service.Root, "runtime.ini")
    }, new System.Text.Json.JsonSerializerOptions { WriteIndented = true }));
    return;
}
var fixture = Directory.CreateTempSubdirectory("BemManagerChecks-");
ConfigurationService.SettingsDirectory = fixture.FullName;
try
{
    if (args is ["--v14"])
    {
        await TargetChecks.Run();
        return;
    }
    var service = new BemPackageService();
    if (args is ["--v11", var packagePath])
    {
        var package = BemPackageService.ReadMetadata(packagePath);
        Check(package.IsComposable && package.OptionGroups.Count > 0, "BEM 1.1 metadata/groups not loaded");
        var group = package.OptionGroups[0];
        string alternate = group.Choices.First(c => c.Id != group.Default).Id;
        package.RestoreOptions(group.Id + ":" + alternate);
        Check(package.SelectedOptions[group.Id] == alternate && package.OptionsValid(), "BEM 1.1 selection not restored");
        service.Packages.Add(package);
        await service.SaveAsync();
        string ini = File.ReadAllText(Path.Combine(service.Root, "runtime.ini"));
        Check(ini.Contains("options=" + group.Id + ":" + alternate) && !ini.Contains("appearance="),
            "BEM 1.1 runtime configuration not written");
        Check(!service.SkipValidation, "developer option must default off");
        Check(!service.HotSwitch && !service.FastLoading, "experiments must default off");
        service.HotSwitch = true; await service.SaveAsync(); service.Load();
        Check(service.HotSwitch && !service.FastLoading, "hot-switch option not persisted independently");
        service.FastLoading = true; await service.SaveAsync(); service.Load();
        Check(service.HotSwitch && service.FastLoading, "fast loading option not persisted");
        ini = File.ReadAllText(Path.Combine(service.Root, "runtime.ini"));
        Check(ini.Contains("fast_loading=true") && !ini.Contains("loading_optimization"), "fast loading key not written or legacy key kept");
        service.HotSwitch = false; service.FastLoading = false; await service.SaveAsync(); service.Load();
        Check(!service.HotSwitch && !service.FastLoading, "experiment options not disabled");
        service.SkipValidation = true; await service.SaveAsync(); service.Load();
        Check(service.SkipValidation && File.ReadAllText(Path.Combine(service.Root, "runtime.ini")).Contains("skip_validation=true"),
            "developer option not restored from runtime configuration");
        service.SkipValidation = false; await service.SaveAsync(); service.Load();
        Check(!service.SkipValidation, "normal validation not restored");
        Console.WriteLine("PASS: BEM 1.1 groups, selection restore and runtime options");
        return;
    }
    if (args.Length != 4) throw new ArgumentException("install-root, original.bem, second-package.bem, updated.bem");
    service.Load(); Check(service.Packages.Count == 0 && !service.EffectiveLod, "empty library");
    await service.ImportAsync(args[1], args[0]);
    Check(service.Packages.Count == 1 && !service.Packages[0].Enabled, "new import must be disabled");
    var first = service.Packages[0]; first.SelectedAppearance = "hidden";
    await service.SetEnabledAsync(first, true);
    Check(service.EffectiveLod && !service.StandaloneLod, "mod must force LOD without changing preference");
    service.Load(); Check(service.Packages[0].SelectedAppearance == "hidden" && service.Packages[0].Enabled, "selection persistence");
    await service.ImportAsync(args[2], args[0]);
    var second = service.Packages.Single(p => p.Id == "test.second");
    await service.SetEnabledAsync(second, true);
    Check(service.Packages.Count(p => p.Enabled) == 1, "same-role conflict");
    await service.SetEnabledAsync(second, false); Check(!service.EffectiveLod, "restore independent LOD");
    service.StandaloneLod = true; await service.SaveAsync(); service.Load(); Check(service.EffectiveLod, "standalone persistence");
    first = service.Packages.Single(p => p.Id == "test.package"); await service.SetEnabledAsync(first, true);
    await service.ImportAsync(args[3], args[0]);
    first = service.Packages.Single(p => p.Id == "test.package");
    Check(first.Enabled && first.SelectedAppearance == "default" && service.Notices.Count > 0, "update fallback preserves enabled state");
    var corrupt = Path.Combine(ConfigurationService.SettingsDirectory, "broken.bem");
    File.WriteAllText(corrupt, "broken");
    try { await service.ImportAsync(corrupt, args[0]); throw new InvalidOperationException("bad import accepted"); }
    catch (InvalidDataException) { }
    Check(service.Packages.Count == 2, "failed import changed library");
    await service.RemoveAsync(first); Check(service.Packages.Count == 1 && service.EffectiveLod, "remove/standalone state");
    string zip = Path.Combine(ConfigurationService.SettingsDirectory, "collection.zip");
    using (var archive = System.IO.Compression.ZipFile.Open(zip, System.IO.Compression.ZipArchiveMode.Create))
    {
        System.IO.Compression.ZipFileExtensions.CreateEntryFromFile(archive, args[1], "nested/first.bem");
        System.IO.Compression.ZipFileExtensions.CreateEntryFromFile(archive, args[2], "second.bem");
        using var bad = new StreamWriter(archive.CreateEntry("broken.bem").Open()); bad.Write("broken");
    }
    string stagedFile;
    using (var bundle = await service.PrepareBundleAsync(zip, args[0]))
    {
        Check(bundle.Packages.Count == 2 && bundle.Issues.Count == 1, "ZIP partial validation");
        var selected = bundle.Packages.Single(p => p.Id == "test.package"); stagedFile = selected.File;
        await service.ImportAsync(selected.File, args[0]);
        Check(service.Packages.Count == 2 && !service.Packages.Single(p => p.Id == selected.Id).Enabled, "selected ZIP import state");
    }
    Check(!File.Exists(stagedFile), "ZIP staging cleanup");
    service.SkipValidation = true; await service.SaveAsync();
    using (var bundle = await service.PrepareBundleAsync(zip, args[0]))
        Check(bundle.Packages.Count == 2 && bundle.Issues.Count == 1, "developer ZIP import lost structural checks");
    try { await service.ImportAsync(corrupt, args[0]); throw new InvalidOperationException("developer mode accepted a truncated header"); }
    catch (InvalidDataException) { }
    var uncheckedFile = Path.Combine(ConfigurationService.SettingsDirectory, "unchecked.bem");
    byte[] uncheckedBytes = File.ReadAllBytes(args[1]);
    byte[] capability = System.Text.Encoding.UTF8.GetBytes("\"native-materials\"");
    byte[] unknownCapability = System.Text.Encoding.UTF8.GetBytes("\"unknown-featurex\"");
    int capabilityOffset = uncheckedBytes.AsSpan(40, checked((int)BitConverter.ToUInt64(uncheckedBytes, 24))).IndexOf(capability);
    Check(capabilityOffset >= 0 && capability.Length == unknownCapability.Length, "capability fixture mismatch");
    Array.Copy(unknownCapability, 0, uncheckedBytes, 40 + capabilityOffset, unknownCapability.Length);
    File.WriteAllBytes(uncheckedFile, uncheckedBytes);
    service.SkipValidation = false; await service.SaveAsync();
    try { await service.ImportAsync(uncheckedFile, args[0]); throw new InvalidOperationException("normal import skipped capability validation"); }
    catch (InvalidDataException) { }
    service.SkipValidation = true; await service.SaveAsync();
    await service.ImportAsync(uncheckedFile, args[0]); service.Load();
    Check(service.SkipValidation && service.Packages.Count == 2, "developer import was revalidated or flag lost");
    service.SkipValidation = false; await service.SaveAsync();
    Console.WriteLine("PASS: staged validation, import/update/remove, appearance fallback, same-role selection and LOD persistence");
}
finally
{
    fixture.Delete(recursive: true);
}
