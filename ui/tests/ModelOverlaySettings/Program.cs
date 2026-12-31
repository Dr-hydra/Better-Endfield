using BetterEndfieldNext.Core.Services;

static class Program
{
    private static int checks;
    private static void Expect(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
        checks++;
    }
    private static Dictionary<string, Dictionary<string, string>> Settings(string enabled = "false", string option = "outfit:a") => new(StringComparer.Ordinal)
    {
        ["CustomModel"] = new(StringComparer.Ordinal) { ["hot_switch"] = "true", ["overlay_hotkey"] = "PLUS", ["fast_loading"] = "false" },
        ["Mod.a"] = new(StringComparer.Ordinal) { ["enabled"] = enabled, ["options"] = option, ["parameters_saved"] = "height:700&old_slider:300" },
        ["Mod.b"] = new(StringComparer.Ordinal) { ["enabled"] = "false" },
        ["Unknown"] = new(StringComparer.Ordinal) { ["author"] = "中文作者" }
    };

    private static void MetadataFixture(string path, string id, string character,
        Dictionary<string, object>? gameBaseline = null)
    {
        byte[] metadata = System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(new
        {
            schema = 1, package_id = id, name = "Test " + id, author = "Synthetic", version = "1.0",
            game_baseline = gameBaseline,
            target = new
            {
                platform = "windows-x64", character_id = character,
                world_resource = character + ".world", ui_resource = character + ".ui"
            },
            default_appearance_id = "a", appearances = new[] { new { id = "a", name = "A" }, new { id = "b", name = "B" } }
        }, new System.Text.Json.JsonSerializerOptions
        { DefaultIgnoreCondition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull });
        using var writer = new BinaryWriter(File.Create(path));
        writer.Write(new byte[] { 66, 69, 77, 0, 80, 75, 71, 0 }); writer.Write((ushort)1); writer.Write((ushort)0);
        writer.Write(40u); writer.Write((ulong)(40 + metadata.Length)); writer.Write((ulong)metadata.Length);
        writer.Write(0u); writer.Write(0u); writer.Write(metadata);
    }

    private static void CheckPreviewFiles(string root)
    {
        string scene = Directory.CreateDirectory(Path.Combine(root, "scene")).FullName;
        string game = Directory.CreateDirectory(Path.Combine(root, "游戏模型缓存")).FullName;
        string models = Directory.CreateDirectory(Path.Combine(game, "models")).FullName;
        const string relative = "models/chr_0000_test.glb";
        string model = Path.Combine(game, relative);
        string index = Path.Combine(scene, "local-files.json");
        File.WriteAllText(Path.Combine(scene, "scene.json"), "{}");
        File.WriteAllBytes(Path.Combine(scene, "0.bin"), [70]);
        File.WriteAllBytes(Path.Combine(scene, "game-0.bin"), [71]);
        File.WriteAllBytes(Path.Combine(scene, "motion-1.bin"), [72]);
        File.WriteAllBytes(Path.Combine(root, "outside.glb"), [73]);
        File.WriteAllBytes(Path.Combine(models, "image.webp"), [74]);

        BemPreviewFiles Map(string path = relative, string source = "gameAssets", long size = 1)
        {
            var map = new Dictionary<string, object> { ["game-0.bin"] = new { root = source, path, size } };
            File.WriteAllText(index, System.Text.Json.JsonSerializer.Serialize(map));
            return new BemPreviewFiles(scene, game);
        }
        var files = Map();
        int Read(string key)
        {
            using var stream = files.Open(key);
            if (stream?.CanWrite == true) throw new InvalidOperationException("Preview opened a writable stream.");
            return stream?.ReadByte() ?? -1;
        }

        Expect(Read("scene.json") == '{' && Read("0.bin") == 70, "Index shadowed scene-owned data.");
        Expect(Read("game-0.bin") == -1, "Missing extracted GLB must not fall back to a scene file.");
        File.WriteAllBytes(model, [75]);
        Expect(Read("game-0.bin") == 75, "Extracted model was not read on demand.");
        var first = Map();
        Expect(!first.CanReuseModel(files), "Missing source was considered reusable.");
        if (OperatingSystem.IsWindows())
            Expect(Map().CanReuseModel(first), "Unchanged base GLB was not reusable.");
        var modified = File.GetLastWriteTimeUtc(model).AddMinutes(-1);
        File.SetLastWriteTimeUtc(model, modified);
        var updated = Map();
        Expect(!updated.CanReuseModel(first), "In-place GLB update reused the previous scene.");
        var replacement = Path.Combine(models, "replacement.glb");
        File.WriteAllBytes(replacement, [76]);
        File.SetLastWriteTimeUtc(replacement, modified);
        File.Move(replacement, model, true);
        Expect(!Map().CanReuseModel(updated), "Equal-length replacement with preserved mtime reused the old GLB.");
        foreach (string name in new[] { "local-files.json", "unknown.bin", "../outside.glb", "game-0.bin/../0.bin",
                                        "game-0.bin:payload", "game-1.bin", "motion-1.bin", "game-0.bin\n", "game-0.bin.exe" })
            Expect(Read(name) == -1, $"Unexpected preview leaf accepted: {name}");
        foreach (string origin in new[] { "gameRoot", "localAssets", "nativeAssets", "unknown" })
        {
            files = Map(source: origin);
            Expect(Read("game-0.bin") == -1, $"Unexpected mapping root accepted: {origin}");
        }
        foreach (string path in new[] { "../outside.glb", model, "models/image.webp", @"models\chr_0000_test.glb",
                                        "models/../" + relative, "models//chr_0000_test.glb" })
        {
            files = Map(path);
            Expect(Read("game-0.bin") == -1, $"Unsafe model path accepted: {path}");
        }
        foreach (long size in new[] { 0L, 2L, 256L * 1024 * 1024 + 1 })
        {
            files = Map(size: size);
            Expect(Read("game-0.bin") == -1, $"Invalid size accepted: {size}");
        }
        files = Map();
        File.WriteAllBytes(model, [77, 78]);
        Expect(Read("game-0.bin") == -1, "Size was not rechecked on a subsequent open.");
        string other = Path.Combine(root, "other");
        Directory.Move(models, other);
        File.WriteAllBytes(Path.Combine(other, Path.GetFileName(model)), [79]);
        try { Directory.CreateSymbolicLink(models, other); }
        catch (Exception ex) when (ex is UnauthorizedAccessException or IOException)
        {
            Console.WriteLine("SKIP creating a test symlink: " + ex.Message);
        }
        if (Directory.Exists(models))
        {
            Expect(Read("game-0.bin") == -1, "A directory link installed after indexing was followed.");
            Directory.Delete(models);
        }
        File.WriteAllText(index, "{");
        files = new BemPreviewFiles(scene, game);
        Expect(Read("0.bin") == 70 && Read("game-0.bin") == -1,
            "A broken local index hid package geometry or exposed stale game data.");
    }

    public static async Task<int> Main(string[] arguments)
    {
        if (arguments.Length > 1) throw new ArgumentException("Provide at most one temporary workspace test directory.");
        string root = Path.GetFullPath(arguments.Length == 1 ? arguments[0] :
            Path.Combine(Environment.GetEnvironmentVariable("BE_WORKSPACE_TEMP_ROOT") ?? Path.GetTempPath(),
                "model-overlay-settings-" + Guid.NewGuid().ToString("N")));
        Directory.CreateDirectory(root);
        CheckPreviewFiles(Path.Combine(root, Guid.NewGuid().ToString("N")));
        {
            string dir = Directory.CreateDirectory(Path.Combine(root, Guid.NewGuid().ToString("N"))).FullName;
            string target = Path.Combine(dir, "模型 v1 [12345678].bem");
            string stage = Path.Combine(dir, "stage"), temp = Path.Combine(dir, "temp");
            string assets = BemPackageService.PanelDirectory(target);
            Directory.CreateDirectory(Path.Combine(stage, "ui"));
            File.WriteAllText(Path.Combine(stage, "ui", "index.html"), "first");
            File.WriteAllText(temp, "one");
            BemPackageService.PublishPackage(temp, target, "a", stage);
            string page = Path.Combine(assets, "ui", "index.html");
            Expect(File.ReadAllText(page) == "first", "Panel was not installed by actual filename");
            Directory.CreateDirectory(stage);
            File.WriteAllText(Path.Combine(stage, "preview.png"), "new");
            try { BemPackageService.PublishPackage(temp, target, "a", stage); }
            catch (FileNotFoundException) { }
            Expect(File.ReadAllText(page) == "first" && File.ReadAllText(target) == "one", "Panel update did not roll back");
            File.WriteAllText(temp, "two");
            BemPackageService.PublishPackage(temp, target, "a", stage);
            Expect(!File.Exists(page) && File.Exists(Path.Combine(assets, "preview.png")), "Stale script left after update");
            File.WriteAllText(temp, "three");
            BemPackageService.PublishPackage(temp, target, "a", null);
            Expect(!Directory.Exists(assets), "Removed package assets survived an update");
            Directory.CreateDirectory(assets);
            File.WriteAllText(Path.Combine(assets,"own.txt"), "user");
            File.WriteAllText(temp, "four");
            BemPackageService.PublishPackage(temp, target, "a", null);
            Expect(File.Exists(Path.Combine(assets,"own.txt")), "User sidecar deleted");
        }
        using (var fixture = System.Text.Json.JsonDocument.Parse("""
            {"target":{"kind":"effect","resources":[{"id":"spark","name":"fx","platforms":["windows-x64"]}]},
             "prefab_plan":{"entries":[{"target":"spark","events":{"scope":{"caster":"chr_test"}}},
                                        {"target":"fx","operations":[{"op":"hide","platform":"android-arm64"}]}]}}
            """))
        {
            Expect(!BemPrefabCache.Inspect(fixture.RootElement).Global, "Scoped events or mobile-only edits marked shared");
            using var shared = System.Text.Json.JsonDocument.Parse(fixture.RootElement.GetRawText().Replace("android-arm64","windows-x64"));
            Expect(BemPrefabCache.Inspect(shared.RootElement).Global, "Unmarked shared effect edits must be visible");
        }
        var baseline = Settings();
        var latest = Settings("true", "outfit:b");
        latest["CustomModel"]["opaque_overlay_field"] = "keep";
        var desired = Settings();
        desired["CustomModel"]["fast_loading"] = "true";
        var merged = BemRuntimeSettings.Merge(latest, baseline, desired, null);
        Expect(merged["Mod.a"]["enabled"] == "true", "Untouched overlay enable state was lost.");
        Expect(merged["Mod.a"]["options"] == "outfit:b", "Untouched overlay component selection was lost.");
        Expect(merged["CustomModel"]["fast_loading"] == "true", "The explicit desktop edit was lost.");
        Expect(merged["CustomModel"]["opaque_overlay_field"] == "keep" && merged["Unknown"]["author"] == "中文作者", "Unknown fields changed.");
        Expect(merged["Mod.a"]["parameters_saved"] == "height:700&old_slider:300", "Removed slider memory changed.");

        // Explicitly disabling all must act on the newest state, even with a stale UI.
        merged = BemRuntimeSettings.Merge(latest, baseline, Settings(), new HashSet<string> { "a", "b" });
        Expect(merged["Mod.a"]["enabled"] == "false" && merged["Mod.b"]["enabled"] == "false", "Disable-all did not close the externally enabled package.");
        desired = Settings(); desired["Mod.b"]["enabled"] = "true";
        merged = BemRuntimeSettings.Merge(latest, baseline, desired, new HashSet<string> { "a", "b" });
        Expect(merged["Mod.a"]["enabled"] == "false" && merged["Mod.b"]["enabled"] == "true", "Explicit same-character selection was not exclusive.");

        // Missing keys represented by UI defaults must not overwrite external values.
        var defaults = Settings(); defaults["CustomModel"]["overlay_visible"] = "false";
        latest = Settings(); latest["CustomModel"]["overlay_visible"] = "true";
        merged = BemRuntimeSettings.Merge(latest, defaults, defaults, null, Settings());
        Expect(merged["CustomModel"]["overlay_visible"] == "true", "A default overwrote a newly stored setting.");

        string ini = Path.Combine(root, "runtime.ini");
        var initial = BemRuntimeSettings.Commit(ini, new(StringComparer.Ordinal), Settings(), null);
        var changed = Settings("true", "outfit:b");
        BemRuntimeSettings.Commit(ini, initial.Settings, changed, null);
        var saved = BemRuntimeSettings.Commit(ini, baseline, desired, new HashSet<string> { "a", "b" });
        Expect(saved.Settings["Mod.b"]["enabled"] == "true" && BemRuntimeSettings.Read(ini)["Mod.a"]["options"] == "outfit:b", "Atomic commit lost a concurrent selection.");
        var info = new FileInfo(ini);
        Expect(saved.Stamp == (info.LastWriteTimeUtc.Ticks, info.Length), "Commit stamp does not describe its saved snapshot.");
        byte[] before = File.ReadAllBytes(ini);
        using (var occupied = new FileStream(ini, FileMode.Open, FileAccess.Read, FileShare.None))
        {
            try { BemRuntimeSettings.Commit(ini, baseline, desired, null); throw new InvalidOperationException("Expected a locked-file failure."); }
            catch (IOException) { }
        }
        Expect(File.ReadAllBytes(ini).SequenceEqual(before), "Failed commit damaged the old file.");
        Expect(!Directory.EnumerateFiles(root, "*.tmp").Any(), "Commit leaked a temporary file.");
        foreach (var (input, expected) in new[] { ("=", "PLUS"), ("+", "PLUS"), ("OEM_PLUS", "PLUS"), ("Shift+=", "SHIFT+PLUS"), ("NUMPAD_PLUS", "ADD"), ("Ctrl+NumPad_Plus", "CTRL+ADD"), ("NONE", "NONE") })
            Expect(HotkeyService.TryNormalize(input, out string actual) && actual == expected, $"Hotkey normalization failed: {input}");
        Expect(HotkeyService.GetKeyName(0x0D, false) == "ENTER" && HotkeyService.GetKeyName(0x0D, true) == "NUMPAD_ENTER", "Keypad Enter was not distinguished.");
        Expect(!HotkeyService.TryNormalize("CTRL", out _), "Modifier-only key was accepted.");

        ConfigurationService.SettingsDirectory = Path.Combine(root, "profile");
        BemPackageService.GameRunningProbe = () => false;
        {
            string profile = ConfigurationService.SettingsDirectory;
            ConfigurationService.SettingsDirectory = Path.Combine(root, "live-profile");
            try
            {
                BemPackageService.GameRunningProbe = () => true;
                var live = new BemPackageService();
                // These metadata-only fixtures do not contain a converter payload.
                live.Load();
                Expect(!live.SplitUpload && live.FastLoading && !live.HotSwitch && live.ProbeLevel == 0 &&
                    live.ProbeHotkey == "CTRL+SHIFT+F9", "Unexpected model runtime defaults.");
                live.SkipValidation = true;
                live.HotSwitch = true;
                live.SplitUpload = true;
                live.ProbeLevel = 2;
                live.ProbeHotkey = "ctrl+shift+F10";
                await live.SaveAsync();
                live.Load();
                Expect(live.SplitUpload && !live.FastLoading && live.HotSwitch && live.ProbeLevel == 2 &&
                    live.ProbeHotkey == "CTRL+SHIFT+F10", "Model upload or probe preferences were lost.");
                string source = Path.Combine(root, "live.bem");
                string runtimePath = Path.Combine(live.Root, "runtime.ini");
                var versions = new Dictionary<string, object>
                    { ["windows-x64"] = "1.6.3", ["android-arm64"] = "1.6.4", ["hotfix"] = "0" };
                MetadataFixture(source, "live", "character.live", versions);
                Expect(BemPackageService.ReadMetadata(source).GameBaseline is { Hotfix: 0, Windows: "1.6.3", Android: "1.6.4" },
                    "Complete game baseline was dropped.");
                versions["extra"] = 1;
                MetadataFixture(source, "live", "character.live", versions);
                Expect(BemPackageService.ReadMetadata(source).GameBaseline is null, "Malformed game baseline was used.");
                MetadataFixture(source, "live", "character.live");
                await live.ImportAsync(source, root);
                var first = live.Packages.Single();
                first.SelectedAppearance = "b";
                await live.SetEnabledAsync(first, true);
                BemPackageService.SetCover(first, "RIFF0000WEBP"u8.ToArray());
                var stale = new BemPackageService(); stale.Load();
                string current;
                using (var held = File.OpenRead(first.File))
                {
                    await live.ImportAsync(source, root);
                    var replacement = live.Packages.Single();
                    current = replacement.File;
                    Expect(current != first.File && held.Length > 0 && File.Exists(first.File), "Live update overwrote the reader's file.");
                    Expect(replacement.Enabled && replacement.SelectedAppearance == "b" &&
                        File.Exists(Path.Combine(BemPackageService.PanelDirectory(current), "thumbnail.webp")),
                        "Live update lost selection or local cover.");
                    try { await stale.SaveAsync(); throw new Exception("Stale edit reverted the new generation."); }
                    catch (InvalidOperationException) { }
                    Expect(BemRuntimeSettings.Read(runtimePath)["Mod.live"]["package"] == "packages/" + Path.GetFileName(current),
                        "A stale edit published the wrong generation.");
                    using (var reading = File.OpenRead(current)) await live.RemoveAsync(replacement);
                    live.Load();
                    Expect(live.Packages.Count == 0 && !BemRuntimeSettings.Read(runtimePath).ContainsKey("Mod.live"),
                        "Removed package reappeared from a resident file.");
                    BemPackageService.GameRunningProbe = () => false;
                    live.Load();
                    Expect(File.Exists(first.File) && !File.Exists(current), "The collector did not respect open readers.");
                }
                live.Load();
                Expect(!File.Exists(first.File) && !Directory.Exists(BemPackageService.PanelDirectory(first.File)) &&
                    !BemRuntimeSettings.Read(runtimePath).ContainsKey(BemRuntimeSettings.RetiredSection),
                    "Released files or their retirement records survived a refresh.");
            }
            finally { ConfigurationService.SettingsDirectory = profile; BemPackageService.GameRunningProbe = () => false; }
        }
        if (Environment.GetEnvironmentVariable("BEM_TEST_V2_FIXTURES") is { Length: > 0 } v2)
        {
            var fixedModel = BemPackageService.ReadMetadata(Path.Combine(v2, "fixed.2.bem"));
            var combo = BemPackageService.ReadMetadata(Path.Combine(v2, "combo.2.bem"));
            var attachment = BemPackageService.ReadMetadata(Path.Combine(v2, "plan.bem"));
            Expect(new[] {fixedModel,combo,attachment}.All(p => p.FormatMajor == 2 && p.FormatMinor == 0 &&
                p.SupportsCurrentPlatform), "A 2.0 model was misclassified.");
            Expect(!fixedModel.IsComposable && fixedModel.Appearances.Count > 0 && combo.IsComposable &&
                combo.OptionGroups.Count > 0, "A 2.0 selection layout was lost.");
            Expect(!attachment.IsComposable && attachment.Appearances.Count == 0 && attachment.OptionGroups.Count == 0,
                "A plan-only model gained a fake appearance.");
        }
        if (Environment.GetEnvironmentVariable("BEM_TEST_PREFAB_PACKAGE") is { Length: > 0 } prefab)
        {
            // Optional integration with a local package, its extracted snapshot and the actual compiler.
            string profile = ConfigurationService.SettingsDirectory;
            ConfigurationService.SettingsDirectory = Path.Combine(root, "prefab-profile");
            string? python = Environment.GetEnvironmentVariable("BE_BEM_PREFAB_PYTHON");
            string? tools = Environment.GetEnvironmentVariable("BE_BEM_PREFAB_TOOLS");
            try
            {
                var service2 = new BemPackageService();
                service2.UseInstallRoot(Path.Combine(root, "prefab-app"));
                string file = Path.Combine(service2.PackageDirectory, "装配 测试.bem");
                File.Copy(prefab, file);
                service2.Load();
                var model = service2.Packages.Single();
                string cache = file + ".prefab", pointer = Path.Combine(cache, "current.json");
                string Generation() => Path.Combine(cache, System.Text.Json.JsonSerializer.Deserialize<Dictionary<string, string>>(
                    File.ReadAllText(pointer))!["generation"]);
                await service2.EnsurePrefabCachesAsync();
                Expect(model.PreparePrefab && !Directory.Exists(cache), "An inactive package started the prefab compiler.");
                if (model.HasPrefabPhysics)
                {
                    Environment.SetEnvironmentVariable("BE_BEM_PREFAB_TOOLS", Path.Combine(root, "missing-tools"));
                    await service2.SetEnabledAsync(model, true);
                    await service2.EnsurePrefabCachesAsync();
                    Expect(model.Enabled && !Directory.Exists(cache) && service2.Notices.Count(n => n.Contains("物理缓存")) == 1,
                        "Missing optional tools blocked activation or did not produce a single physics notice.");
                    Environment.SetEnvironmentVariable("BE_BEM_PREFAB_TOOLS", tools);
                }
                service2.CompatibilityMode = true;
                await service2.SetEnabledAsync(model, true);
                Expect(model.Enabled && File.Exists(pointer) == (model.FormatMajor == 2),
                    "Compatibility mode should bypass compilation only for BEM 1.x. " + string.Join(" ", service2.Notices));
                service2.CompatibilityMode = false;
                await service2.SetEnabledAsync(model, true);
                Expect(File.Exists(pointer), "No compact cache. " + string.Join(" ", service2.Notices));
                string firstGen = Generation();
                if (model.HasPrefabPhysics)
                {
                    Environment.SetEnvironmentVariable("BE_BEM_PREFAB_TOOLS", Path.Combine(root, "missing-tools"));
                    await service2.EnsurePrefabCachesAsync();
                    Expect(!service2.Notices.Any(n => n.Contains("物理缓存")), "An available physics cache still triggered a warning.");
                    // Only a cache built from this package can supply its physics.
                    string indexPath = Path.Combine(firstGen, "index.json");
                    var originalIndex = File.ReadAllBytes(indexPath);
                    var lastWrite = File.GetLastWriteTimeUtc(indexPath);
                    var oldIndex = System.Text.Json.Nodes.JsonNode.Parse(originalIndex)!;
                    oldIndex["overlays"] = System.Text.Json.Nodes.JsonNode.Parse("""[{"package_id":"old.attachment"}]""");
                    File.WriteAllText(indexPath, oldIndex.ToJsonString());
                    await service2.EnsurePrefabCachesAsync();
                    Expect(service2.Notices.Any(n => n.Contains("物理缓存")), "A mixed cache still qualified as a standalone assembly.");
                    File.WriteAllBytes(indexPath, originalIndex);
                    File.SetLastWriteTimeUtc(indexPath, lastWrite);
                    await service2.EnsurePrefabCachesAsync();
                    Expect(!service2.Notices.Any(n => n.Contains("物理缓存")), "Valid cache was not accepted after replacement.");
                    Environment.SetEnvironmentVariable("BE_BEM_PREFAB_TOOLS", tools);
                    // The report can be refreshed independently by a local compiler. Keep its
                    // successful roots usable and offer a retry without starting one on every edit.
                    string reportPath = Path.Combine(firstGen, "report.json");
                    var report = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(reportPath))!;
                    report["root_issues"] = System.Text.Json.Nodes.JsonNode.Parse(
                        """[{"resource":"missing_ui","reason":"unavailable snapshot root"}]""");
                    File.WriteAllText(reportPath, report.ToJsonString());
                    await service2.EnsurePrefabCachesAsync(retryFailures: false);
                    Expect(model.Enabled && service2.Notices.Count(n => n.Contains("missing_ui")) == 1,
                        "Partial assembly was not reported or disabled the package.");
                    await service2.SaveAsync();
                    await service2.EnsurePrefabCachesAsync(retryFailures: false);
                    Expect(Generation() == firstGen && service2.Notices.Any(n => n.Contains("missing_ui")),
                        "An unrelated edit repeatedly rebuilt the partial cache.");
                    await service2.EnsurePrefabCachesAsync();
                    Expect(Generation() != firstGen && !service2.Notices.Any(n => n.Contains("missing_ui")),
                        "Explicit refresh did not repair the partial cache or clear its warning.");
                    firstGen = Generation();
                }
                await service2.SaveAsync();
                Expect(Generation() == firstGen && File.Exists(Path.Combine(firstGen, "index.json")), "Unchanged selection built a new cache.");
                string invalid = Path.Combine(root, "invalid-python.exe");
                File.WriteAllText(invalid, "Unusable optional tool");
                Environment.SetEnvironmentVariable("BE_BEM_PREFAB_PYTHON", invalid);
                await service2.SetEnabledAsync(model, true);
                service2.Load();
                model = service2.Packages.Single();
                Expect(model.Enabled && service2.Notices.Any(n => n.Contains("Prefab")) && Generation() == firstGen,
                    "A failed tool damaged the previous cache, rolled back activation or went unreported.");
                Environment.SetEnvironmentVariable("BE_BEM_PREFAB_PYTHON", python);
                await service2.EnsurePrefabCachesAsync();
                Expect(Generation() == firstGen && !service2.Notices.Any(n => n.Contains("Prefab")),
                    "A successful cache hit failed to clear the previous warning.");
                if (model.Appearances.Count > 1)
                {
                    model.SelectedAppearance = model.Appearances.First(a => a.Id != model.SelectedAppearance).Id;
                    await service2.SaveAsync();
                    Expect(Generation() != firstGen && !service2.Notices.Any(n => n.Contains("Prefab")),
                        "A new appearance did not update the active generation. " + string.Join(" ", service2.Notices));
                }
                // Appearance changes can evict the initial generation.
                Expect(Directory.EnumerateDirectories(cache, "gen-*").Count() is >= 1 and <= 2,
                    "A selection change left obsolete compact generations behind.");
                string unknown = Path.Combine(Generation(), "overlay", "manual.ab");
                File.WriteAllText(unknown, "personal");
                BemPackageService.GameRunningProbe = () => true;
                await service2.RemoveAsync(model);
                Expect(File.Exists(file) && File.Exists(pointer), "An in-use cache was collected too early.");
                BemPackageService.GameRunningProbe = () => false;
                service2.Load();
                Expect(!File.Exists(file) && !File.Exists(pointer) && File.Exists(unknown) &&
                    Directory.EnumerateFiles(cache, "*", SearchOption.AllDirectories).Single() == unknown,
                    "Cache collection left generated files or removed unrelated content.");
            }
            finally
            {
                ConfigurationService.SettingsDirectory = profile;
                BemPackageService.GameRunningProbe = () => false;
                Environment.SetEnvironmentVariable("BE_BEM_PREFAB_PYTHON", python);
                Environment.SetEnvironmentVariable("BE_BEM_PREFAB_TOOLS", tools);
            }
        }
        if (Environment.GetEnvironmentVariable("BEM_TEST_ASSET_FIXTURES") is { Length: > 0 } fixtures)
        {
            string profile = ConfigurationService.SettingsDirectory;
            ConfigurationService.SettingsDirectory = Path.Combine(root, "asset-profile");
            try
            {
                var imports = new BemPackageService();
                imports.Load();
                await imports.ImportAsync(Path.Combine(fixtures, "model.bem"), fixtures);
                var first = imports.Packages.Single();
                string dir = BemPackageService.PanelDirectory(first.File);
                Expect(first.HasPanelAssets && File.Exists(Path.Combine(dir,"preview.png")) &&
                    File.Exists(Path.Combine(dir,"ui","index.html")), "Binary panel import incomplete");
                File.Delete(Path.Combine(dir, "preview.png"));
                await imports.EnsurePanelAssetsAsync(fixtures, CancellationToken.None);
                Expect(File.Exists(Path.Combine(dir, "preview.png")), "Missing packaged cover was not restored.");
                BemPackageService.SetCover(first, "RIFF0000WEBP"u8.ToArray());
                string raw = Path.Combine(imports.PackageDirectory, first.Id + ".bem");
                File.Move(first.File, raw);
                Directory.Move(dir, BemPackageService.PanelDirectory(raw));
                imports.Load();
                Expect(await imports.NormalizePackageFileNamesAsync() == 1 &&
                    File.Exists(Path.Combine(dir,"ui","index.html")), "Readable-name migration lost the panel");
                imports.HotSwitch = true;
                await imports.SetEnabledAsync(imports.Packages.Single(), true);
                BemPackageService.GameRunningProbe = () => true;
                using (var lease = File.OpenRead(imports.Packages.Single().File))
                using (var zip = await imports.PrepareBundleAsync(Path.Combine(fixtures,"model.zip"),fixtures))
                {
                    await imports.ImportAsync(zip.Packages.Single().File, fixtures);
                    var current = imports.Packages.Single();
                    Expect(!imports.SkipValidation && current.Enabled && current.File != lease.Name &&
                        File.Exists(Path.Combine(BemPackageService.PanelDirectory(current.File),"ui","index.html")),
                        "Validated live ZIP update lost its generation or custom panel");
                }
                BemPackageService.GameRunningProbe = () => false;
                imports.Load();
                Expect(!Directory.Exists(dir), "Retired ZIP update left its old panel");
                await imports.ImportAsync(Path.Combine(fixtures,"plain.bem"), fixtures);
                dir = BemPackageService.PanelDirectory(imports.Packages.Single().File);
                Expect(File.Exists(Path.Combine(dir, "thumbnail.webp")) && !File.Exists(Path.Combine(dir, "preview.png")) &&
                    !Directory.Exists(Path.Combine(dir, "ui")), "Local cover or stale assets mishandled on update");
                await imports.ImportAsync(Path.Combine(fixtures,"model.bem"), fixtures);
                if (Directory.Exists(Path.Combine(fixtures,"models")) &&
                    Directory.EnumerateFiles(Path.Combine(fixtures,"models"),"*.bem").Any())
                    throw new InvalidOperationException("Asset fixture directory must be isolated.");
                imports.UseInstallRoot(fixtures);
                Expect(await imports.MigrateLegacyPackagesAsync() == 1 && !Directory.Exists(dir),
                    "Package migration left assets at the old location");
                dir = BemPackageService.PanelDirectory(imports.Packages.Single().File);
                Expect(File.Exists(Path.Combine(dir,"ui","index.html")), "Migrated package lost its panel");
                await imports.RemoveAsync(imports.Packages.Single());
                Expect(!Directory.Exists(dir), "Uninstall left stale assets");
            }
            finally { ConfigurationService.SettingsDirectory = profile; }
        }
        var service = new BemPackageService();
        Directory.CreateDirectory(service.PackageDirectory);
        MetadataFixture(Path.Combine(service.PackageDirectory, "a.bem"), "a", "character.one");
        MetadataFixture(Path.Combine(service.PackageDirectory, "b.bem"), "b", "character.one");
        MetadataFixture(Path.Combine(service.PackageDirectory, "c.bem"), "c", "character.two");
        service.Load();
        Expect(service.Packages.Count == 3 && service.Packages.All(p => p.PreparePrefab) && !service.CompatibilityMode,
            "Synthetic legacy packages did not default to the prefab route.");
        var packageA = service.Packages.Single(item => item.Id == "a");
        BemPackageService.SetCover(packageA, "RIFF0000WEBP"u8.ToArray());
        string localCover = Path.Combine(BemPackageService.PanelDirectory(packageA.File), "thumbnail.webp");
        Expect(File.Exists(localCover), "A plain package must support a local cover.");
        BemPackageService.SetCover(packageA, null);
        Expect(!File.Exists(localCover) && File.Exists(packageA.File), "Restoring the cover removed a package.");
        await service.SetSelectionEnabledAsync(new HashSet<string> { "a", "c" }, true, new HashSet<string>());
        foreach (var ids in new[] { new[] { "a", "b" }, new[] { "b" } })
        {
            bool refused = false;
            try { await service.SetSelectionEnabledAsync(ids.ToHashSet(), true, new HashSet<string>()); }
            catch (InvalidOperationException) { refused = true; }
            service.Load();
            Expect(refused && service.Packages.Where(p => p.Enabled).Select(p => p.Id).ToHashSet().SetEquals(["a", "c"]),
                "Unconfirmed conflicts must not partially apply.");
        }
        await service.SetSelectionEnabledAsync(new HashSet<string> { "b" }, true, new HashSet<string> { "a" });
        service.Load();
        Expect(service.Packages.Where(p => p.Enabled).Select(p => p.Id).ToHashSet().SetEquals(["b", "c"]),
            "Replacing an approved conflict affected unrelated packages.");
        await service.SetSelectionEnabledAsync(new HashSet<string> { "b", "c" }, false, new HashSet<string>());
        service.Load();
        Expect(!service.Packages.Any(p => p.Enabled), "Group disable did not persist.");
        Expect(!service.CloneSupport, "Clone support must default off.");
        Expect(!service.ReleaseRetiredResources, "Retired resource cleanup must default off.");
        service.ReleaseRetiredResources = true;
        service.CloneSupport = true;
        await service.SaveAsync();
        service.Load();
        Expect(service.CloneSupport && !service.HotSwitch, "Clone support did not persist independently of hot switch.");
        Expect(service.ReleaseRetiredResources, "Retired resource cleanup setting did not persist.");
        service.ReleaseRetiredResources = false;
        await service.SaveAsync();
        service.Load();
        Expect(!service.ReleaseRetiredResources && service.CloneSupport, "Cleanup must turn off independently of clone support.");
        string runtime = Path.Combine(service.Root, "runtime.ini");
        var loaded = BemRuntimeSettings.Read(runtime);
        var external = BemRuntimeSettings.Clone(loaded);
        external["Mod.a"]["enabled"] = "true"; external["Mod.a"]["appearance"] = "b";
        external["Mod.c"]["enabled"] = "true";
        external["CustomModel"]["overlay_visible"] = "true";
        external["CustomModel"]["compatibility_mode"] = "true";
        BemRuntimeSettings.Commit(runtime, loaded, external, null);
        Expect(service.HasExternalChanges(), "External write was not detectable.");
        service.FastLoading = true; await service.SaveAsync();
        var persisted = BemRuntimeSettings.Read(runtime);
        Expect(persisted["Mod.a"]["appearance"] == "b" && persisted["Mod.a"]["enabled"] == "true", "Real service clobbered overlay package selection.");
        Expect(service.ModelOverlayVisible && service.Packages.Single(p => p.Id == "a").SelectedAppearance == "b", "Real service failed to adopt acknowledged external state.");
        Expect(service.CompatibilityMode && persisted["CustomModel"]["compatibility_mode"] == "true",
            "A concurrent overlay compatibility preference was overwritten.");
        Expect(!service.HasExternalChanges(), "Successful service commit has a stale stamp.");
        service.CompatibilityMode = false;
        await service.SetEnabledAsync(service.Packages.Single(p => p.Id == "b"), true);
        persisted = BemRuntimeSettings.Read(runtime);
        Expect(persisted["CustomModel"]["compatibility_mode"] == "false", "The desktop could not re-enable the prefab route.");
        Expect(persisted["Mod.a"]["enabled"] == "false" && persisted["Mod.b"]["enabled"] == "true" && persisted["Mod.c"]["enabled"] == "true", "Real service mutual exclusion changed another character or missed its peer.");
        loaded = BemRuntimeSettings.Read(runtime); external = BemRuntimeSettings.Clone(loaded);
        external["Mod.a"]["enabled"] = "true"; external["Mod.b"]["enabled"] = "false";
        external["Mod.missing"] = new(StringComparer.Ordinal) { ["enabled"] = "true", ["opaque"] = "retain" };
        BemRuntimeSettings.Commit(runtime, loaded, external, null);
        await service.DisableAllAsync();
        persisted = BemRuntimeSettings.Read(runtime);
        Expect(persisted.Where(p => p.Key.StartsWith("Mod.")).All(p => p.Value["enabled"] == "false"), "Real service disable-all missed stale external state.");
        Expect(persisted["Mod.missing"]["opaque"] == "retain", "Disabling an unavailable package lost its unknown fields.");
        // Preview drafts must commit atomically without enabling packages or mutating live state on failure.
        var previewPackage = service.Packages.Single(p => p.Id == "a");
        previewPackage.RestoreParameters("removed:250");
        await service.SaveAsync();
        string oldAppearance = previewPackage.SelectedAppearance;
        using (var occupied = new FileStream(runtime, FileMode.Open, FileAccess.Read, FileShare.None))
        {
            try { await service.SavePreviewAsync(previewPackage, "b", "removed:250"); throw new InvalidOperationException("Expected preview save failure."); }
            catch (IOException) { }
        }
        Expect(previewPackage.SelectedAppearance == oldAppearance, "Failed preview save changed the live selection.");
        await service.SavePreviewAsync(previewPackage, "b", "removed:250");
        persisted = BemRuntimeSettings.Read(runtime);
        Expect(previewPackage.SelectedAppearance == "b" && persisted["Mod.a"]["appearance"] == "b", "Preview save did not persist and refresh live state.");
        Expect(persisted["Mod.a"]["enabled"] == "false", "Saving a preview enabled the package.");
        Expect(persisted["Mod.a"]["parameters_saved"].Contains("removed:250"), "Preview save lost removed slider memory.");
        await service.SavePreviewAsync(previewPackage, "a", "removed:250");
        loaded = BemRuntimeSettings.Read(runtime); external = BemRuntimeSettings.Clone(loaded);
        external["Mod.a"]["appearance"] = "b";
        BemRuntimeSettings.Commit(runtime, loaded, external, null);
        await service.SavePreviewAsync(previewPackage, "a", "removed:350");
        persisted = BemRuntimeSettings.Read(runtime);
        Expect(persisted["Mod.a"]["appearance"] == "a", "Explicit preview save lost to a concurrent appearance edit.");
        Expect(persisted["Mod.a"]["parameters_saved"].Contains("removed:350"), "Explicit preview slider draft was not saved.");
        service.Packages.Remove(previewPackage);
        try { await service.SavePreviewAsync(previewPackage, "a", ""); throw new InvalidOperationException("Expected removed-package failure."); }
        catch (InvalidOperationException error) when (!error.Message.StartsWith("Expected")) { checks++; }
        service.Load();
        // Readable filenames: a package stored under its bare id is renamed to
        // "name v1.0 [id tail]", the registry follows, the pass is idempotent, and
        // a name the user chose by hand is never rewritten.
        {
            int renamed = await service.NormalizePackageFileNamesAsync();
            Expect(renamed == 3, $"Readable-name pass renamed {renamed} of 3 raw-id packages.");
            var renamedA = service.Packages.Single(p => p.Id == "a");
            Expect(Path.GetFileName(renamedA.File) == "Test a v1.0 [a].bem",
                $"Unexpected readable filename: {Path.GetFileName(renamedA.File)}");
            Expect(File.Exists(renamedA.File) && !File.Exists(Path.Combine(service.PackageDirectory, "a.bem")),
                "The raw-id file survived the rename.");
            // The registry stores an absolute path beside the program and a
            // relative "packages/..." one in the profile fallback; either way it
            // has to resolve to the renamed file.
            string storedPackage = BemRuntimeSettings.Read(runtime)["Mod.a"]["package"];
            string resolvedPackage = Path.GetFullPath(Path.IsPathRooted(storedPackage)
                ? storedPackage : Path.Combine(service.Root, storedPackage));
            Expect(resolvedPackage == Path.GetFullPath(renamedA.File),
                $"The registry still points at the pre-rename path: {resolvedPackage}");
            Expect(await service.NormalizePackageFileNamesAsync() == 0, "A second readable-name pass must be a no-op.");
            string custom = Path.Combine(service.PackageDirectory, "我的手改包名.bem");
            MetadataFixture(custom, "custom", "character.three");
            service.Load();
            await service.NormalizePackageFileNamesAsync();
            Expect(File.Exists(custom), "A hand-chosen package filename must survive normalization.");
            // Hostile display names must still yield a legal, bounded filename.
            var hostile = new BemPackage
            {
                Id = "bem.0123456789abcdef0123456789abcdef",
                Name = new string('模', 60) + ":a/b?c", Version = "1.0.0"
            };
            Expect(BemPackageService.PackageFileStem(hostile) == new string('模', 40) + " v1.0.0 [89abcdef]",
                $"Unexpected stem for a hostile name: {BemPackageService.PackageFileStem(hostile)}");
            var device = new BemPackage { Id = "con", Name = "con" };
            Expect(BemPackageService.PackageFileStem(device) == "_con [con]",
                $"A reserved device name must be escaped: {BemPackageService.PackageFileStem(device)}");
        }
        // Section 13 driver hotkeys: the table round-trips through the same
        // `id:key&id:key` shape as parameters, an empty value means unbound, and
        // a duplicate key is dropped instead of silently driving two controllers.
        var driverPackage = new BemPackage
        {
            Id = "hotkey-test", Name = "Hotkey", Character = "chr", TargetKind = "character",
            Drivers =
            [
                new BemDriverInfo { Id = "thrust", Name = "Thrust" },
                new BemDriverInfo { Id = "plug", Name = "Plug" },
                new BemDriverInfo { Id = "cycle", Name = "Cycle" }
            ]
        };
        Expect(!driverPackage.RestoreDriverHotkeys("thrust:F1&plug:CTRL+F2&cycle:"),
            "A valid hotkey table must not report repairs.");
        Expect(driverPackage.DriverHotkeys["thrust"] == "F1", "Driver hotkey is restored.");
        Expect(driverPackage.DriverHotkeys["plug"] == "CTRL+F2", "Modifier hotkey is restored.");
        Expect(!driverPackage.DriverHotkeys.ContainsKey("cycle"), "An empty value leaves the driver unbound.");
        Expect(driverPackage.EncodedDriverHotkeys() == "thrust:F1&plug:CTRL+F2&cycle:",
            "Hotkeys re-encode to the same documented shape.");
        Expect(driverPackage.RestoreDriverHotkeys("thrust:F1&plug:F1"),
            "A duplicate key must be reported as a repair.");
        Expect(driverPackage.DriverHotkeys.Count == 1 && driverPackage.DriverHotkeys["thrust"] == "F1",
            "The duplicate key is dropped rather than bound twice.");
        Expect(driverPackage.RestoreDriverHotkeys("removed:F1"),
            "A binding for a driver the package no longer declares must be dropped.");
        Expect(driverPackage.DriverHotkeys.Count == 0, "Stale driver bindings are cleared.");

        // Reads the real deployed package, when present, to prove the GUI really
        // surfaces its section 13 drivers. Read-only: nothing is written back.
        const string realPackage = @"E:\Better Endfield\models\学院-完全版-anim.bem";
        if (File.Exists(realPackage))
        {
            var real = BemPackageService.ReadMetadata(realPackage);
            Expect(real.Drivers.Count == 4,
                $"Real package must expose its 4 drivers, got {real.Drivers.Count}.");
            Expect(real.Drivers.Any(x => x.Id == "driver_dildo"), "Real package exposes driver_dildo.");
            Console.WriteLine("real drivers: " + string.Join(", ", real.Drivers.Select(x => x.Id)));
        }

        // Regression: the clash check used to dereference a default KeyValuePair,
        // throwing before SaveAsync ran. Binding a key must never throw.
        {
            var probe = new BemPackage
            {
                Id = "clash", Name = "Clash", Character = "chr", TargetKind = "character",
                Drivers = [new BemDriverInfo { Id = "a", Name = "A" }, new BemDriverInfo { Id = "b", Name = "B" }]
            };
            Expect(probe.DriverHotkeyClash("a", "F1") is null, "No clash expected on a fresh table.");
            probe.DriverHotkeys["b"] = "F1";
            Expect(probe.DriverHotkeyClash("a", "F1") == "b", "Clash must be reported as a real driver id.");
            Expect(probe.DriverHotkeyClash("b", "F1") is null, "A driver never clashes with itself.");
            Expect(probe.DriverHotkeyClash("a", "NUMPAD1") is null, "Distinct keys must not clash.");
        }

        // End-to-end: the real package, the real service, a real write. This is the
        // check that would have caught the binding silently never reaching disk.
        {
            var e2eRoot = Path.Combine(root, "e2e");
            var e2ePackages = Path.Combine(e2eRoot, "catalog", "custom-model", "packages");
            Directory.CreateDirectory(e2ePackages);
            const string realSource = @"E:\Better Endfield\models\学院-完全版-anim.bem";
            if (File.Exists(realSource))
            {
                string copied = Path.Combine(e2ePackages, "school.bem");
                File.Copy(realSource, copied, true);
                var previousSettings = ConfigurationService.SettingsDirectory;
                ConfigurationService.SettingsDirectory = e2eRoot;
                try
                {
                    var e2e = new BemPackageService();
                    e2e.Load();
                    Expect(e2e.Packages.Count == 1, "E2E package did not load.");
                    var pkg = e2e.Packages[0];
                    Expect(pkg.Drivers.Count == 4, $"E2E expected 4 drivers, got {pkg.Drivers.Count}.");
                    pkg.DriverHotkeys["driver_dildo"] = "F1";
                    pkg.DriverHotkeys["driver_anal_plug"] = "CTRL+F2";
                    await e2e.SaveAsync();
                    string e2eIni = Path.Combine(e2eRoot, "catalog", "custom-model", "runtime.ini");
                    var disk = BemRuntimeSettings.Read(e2eIni);
                    string? written = disk.TryGetValue("Mod." + pkg.Id, out var section)
                        ? section.GetValueOrDefault("driver_hotkeys") : null;
                    Expect(written is not null, "E2E driver_hotkeys was never written to disk.");
                    Expect(written!.Contains("driver_dildo:F1"), $"E2E wrote '{written}', expected driver_dildo:F1.");
                    Expect(written.Contains("driver_anal_plug:CTRL+F2"), $"E2E lost the modifier binding: '{written}'.");
                    e2e.Load();
                    var reloaded = e2e.Packages[0];
                    Expect(reloaded.DriverHotkeys.GetValueOrDefault("driver_dildo") == "F1",
                        "E2E binding did not survive a reload.");
                }
                finally { ConfigurationService.SettingsDirectory = previousSettings; }
            }
        }
        Console.WriteLine($"Model overlay settings: {checks} checks passed.");
        return 0;
    }
}
