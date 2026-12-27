using System.Collections.Concurrent;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace BetterEndfieldNext.Core.Services;

// Optional local authoring tools. Never run an executable, script or path from the package.
internal static class BemPrefabCache
{
    private sealed record Tools(string Script, string Python, string Source, string Reader, string Wrapper,
        string? PythonPath, long Configuration);
    private sealed record Request(string Generation, string Selection, Tools? Tools = null,
        string? Inputs = null, string Output = "");
    private sealed record Attempt(Request Request, string? Error = null, bool MissingPhysics = false, string? Partial = null);
    private static readonly ConcurrentDictionary<string, Attempt> Attempts = new(StringComparer.OrdinalIgnoreCase);
    private static readonly SemaphoreSlim Compiler = new(1, 1);
    private static readonly EnumerationOptions SnapshotFiles = new()
    {
        RecurseSubdirectories = true, AttributesToSkip = FileAttributes.ReparsePoint, IgnoreInaccessible = true
    };

    internal static string[] ReferenceSources(JsonElement manifest)
    {
        if (!manifest.TryGetProperty("prefab_plan", out var plan) || plan.ValueKind != JsonValueKind.Object ||
            !plan.TryGetProperty("resources", out var resources) || resources.ValueKind != JsonValueKind.Array) return [];
        return resources.EnumerateArray().Where(r => r.ValueKind == JsonValueKind.Object &&
            r.TryGetProperty("kind", out var kind) && kind.ValueKind == JsonValueKind.String &&
            kind.GetString() is "native-cloth" or "native-material" &&
            (!r.TryGetProperty("platform", out var single) || single.ValueKind == JsonValueKind.String &&
                single.ValueEquals("windows-x64")) &&
            (!r.TryGetProperty("platforms", out var platforms) || platforms.ValueKind == JsonValueKind.Array &&
                platforms.EnumerateArray().Any(p => p.ValueKind == JsonValueKind.String && p.ValueEquals("windows-x64"))) &&
            r.TryGetProperty("source", out var source) && source.ValueKind == JsonValueKind.String)
            .Select(r => r.GetProperty("source").GetString()!)
            .Where(id => Regex.IsMatch(id, @"\A[A-Za-z0-9][A-Za-z0-9_.-]{0,95}\z")).Distinct().ToArray();
    }

    internal static (bool Local, bool Bundle, bool Global, bool Events, bool Cloth) Inspect(JsonElement manifest)
    {
        static bool IsGlobal(JsonElement item) => item.TryGetProperty("scope", out var scope) &&
            scope.ValueKind == JsonValueKind.String && scope.GetString() == "global";
        static bool OnWindows(JsonElement item) => item.ValueKind == JsonValueKind.Object &&
            (!item.TryGetProperty("platform", out var platform) ||
                platform.ValueKind == JsonValueKind.String && platform.ValueEquals("windows-x64")) &&
            (!item.TryGetProperty("platforms", out var targets) || targets.ValueKind == JsonValueKind.Array &&
             targets.EnumerateArray().Any(t => t.ValueKind == JsonValueKind.String && t.GetString() == "windows-x64"));
        // Mirror the native reader. A shared effect is instance-local only
        // when all edits to that resource are scoped event programs.
        HashSet<string> effects = new(StringComparer.Ordinal);
        bool global = false;
        if (manifest.TryGetProperty("target", out var target) && target.ValueKind == JsonValueKind.Object &&
            target.TryGetProperty("resources", out var resources) && resources.ValueKind == JsonValueKind.Array)
        {
            bool effect = target.TryGetProperty("kind", out var kind) && kind.ValueKind == JsonValueKind.String && kind.ValueEquals("effect");
            foreach (var resource in resources.EnumerateArray())
            {
                if (!OnWindows(resource) || !(effect ||
                    (resource.TryGetProperty("asset_path", out var path) && path.ValueKind == JsonValueKind.String &&
                     path.GetString()!.Contains("/gameplay/effects/", StringComparison.Ordinal)))) continue;
                foreach (var field in new[] { "id", "name" })
                    if (resource.TryGetProperty(field, out var id) && id.ValueKind == JsonValueKind.String) effects.Add(id.GetString()!);
            }
            if (effects.Count != 0 && target.TryGetProperty("components", out var parts) && parts.ValueKind == JsonValueKind.Array)
                global = parts.EnumerateArray().Any(p => p.ValueKind == JsonValueKind.Object &&
                    p.TryGetProperty("resource", out var key) && key.ValueKind == JsonValueKind.String && effects.Contains(key.GetString()!));
        }
        if (!manifest.TryGetProperty("prefab_plan", out var plan) || plan.ValueKind != JsonValueKind.Object)
            return (false, false, global, false, false);
        bool local = false, bundle = false, events = false, cloth = false;
        global |= IsGlobal(plan);
        if (!plan.TryGetProperty("entries", out var entries) || entries.ValueKind != JsonValueKind.Array)
            return (local, bundle, global, events, cloth);
        foreach (var entry in entries.EnumerateArray())
        {
            if (entry.ValueKind != JsonValueKind.Object) continue;
            global |= IsGlobal(entry);
            if (!OnWindows(entry)) continue;
            bool shared = effects.Count != 0 && entry.TryGetProperty("target", out var receiver) &&
                receiver.ValueKind == JsonValueKind.String && effects.Contains(receiver.GetString()!);
            bool bundled = entry.TryGetProperty("bundle", out var archive) && OnWindows(archive);
            bool program = entry.TryGetProperty("events", out var actions) && actions.ValueKind == JsonValueKind.Object;
            bundle |= bundled;
            events |= program;
            global |= shared && (bundled || (program && !actions.TryGetProperty("scope", out _)));
            foreach (string key in new[] { "nodes", "cloth", "operations" })
                if (entry.TryGetProperty(key, out var changes) && changes.ValueKind == JsonValueKind.Array &&
                    changes.EnumerateArray().Any(OnWindows))
                {
                    local = true;
                    global |= shared;
                    cloth |= key == "cloth" || (key == "operations" && changes.EnumerateArray().Any(change =>
                        OnWindows(change) && change.TryGetProperty("op", out var op) &&
                        op.ValueKind == JsonValueKind.String && op.ValueEquals("set_cloth")));
                }
        }
        return (local, bundle, global, events, cloth);
    }

    private static Tools? Resolve(string installRoot, string target)
    {
        // This file is written only by prepare_prefab_tools.py in the local tools directory.
        JsonElement config = default;
        string? Setting(string key, string root)
        {
            var value = Environment.GetEnvironmentVariable("BE_BEM_PREFAB_" + key);
            if (string.IsNullOrEmpty(value) && config.ValueKind == JsonValueKind.Object &&
                config.TryGetProperty(key.ToLowerInvariant(), out var item)) value = item.GetString();
            return string.IsNullOrEmpty(value) ? null : Path.GetFullPath(value, root);
        }
        string folder = Setting("TOOLS", installRoot) ?? Path.Combine(installRoot, "tools", "CustomModel");
        string script = Path.Combine(folder, "prepare_prefab_cache.py");
        if (!File.Exists(script)) return null;
        const string marker = "prefab-tools.json";
        string settings = Path.Combine(folder, marker);
        string? pythonPath = null;
        if (File.Exists(settings))
        {
            config = Metadata(folder, marker);
            if (config.GetProperty("kind").GetString() != "better-endfield-local-prefab" ||
                config.GetProperty("schema").GetInt32() != 1) return null;
            if (config.TryGetProperty("python_path", out var dirs))
                pythonPath = string.Join(Path.PathSeparator, dirs.EnumerateArray().Select(p => Path.GetFullPath(p.GetString()!, folder)));
        }
        string source = Path.Combine(Setting("SOURCES", folder) ?? Path.Combine(folder, "sources"), target);
        if (!Directory.Exists(source) || IsLink(source)) return null;
        string? FilePath(string key, params string[] defaults) =>
            Setting(key, folder) ?? defaults.Select(path => Path.Combine(folder, path)).FirstOrDefault(File.Exists);
        string? python = FilePath("PYTHON", @".venv\Scripts\python.exe", @"python\python.exe", "python.exe");
        string? reader = FilePath("READER", "NativeAssetReader.dll", "NativeAssetReader.exe");
        string? wrapper = FilePath("WRAPPER", "AglinaBundleWrap.exe", "AglinaBundleWrap.dll");
        return File.Exists(python) && File.Exists(reader) && File.Exists(wrapper) &&
            File.Exists(Path.Combine(Path.GetDirectoryName(reader)!, "AnimeStudio.dll"))
                ? new(script, python, source, reader, wrapper, pythonPath, File.GetLastWriteTimeUtc(settings).Ticks) : null;
    }

    private static string Selection(BemPackage p) => p.IsComposable ? p.EncodedOptions() : p.SelectedAppearance;

    private static string Stamp(FileInfo file) => file.Exists ?
        $"{file.FullName}|{file.Length}|{file.LastWriteTimeUtc.Ticks}" : file.FullName + "|missing";

    // Mirror the compiler's inputs without opening the bundles or reading texture data.
    private static string? InputStamp(Tools tools, BemPackage package)
    {
        var source = new DirectoryInfo(tools.Source);
        var files = source.EnumerateFiles("*.ab", SnapshotFiles).Select(Stamp).ToList();
        if (files.Count == 0) return null;
        foreach (string id in package.PrefabReferences.Distinct(StringComparer.OrdinalIgnoreCase))
        {
            var reference = new DirectoryInfo(Path.Combine(source.Parent!.FullName, id));
            if (reference.Exists && !IsLink(reference.FullName))
                files.AddRange(reference.EnumerateFiles("*.ab", SnapshotFiles).Select(Stamp));
        }
        var folder = new FileInfo(tools.Script).Directory!;
        var lab = new DirectoryInfo(Path.Combine(folder.FullName, "prefab_lab"));
        if (lab.Exists) files.AddRange(lab.EnumerateFiles("*.py").Select(Stamp));
        files.AddRange(folder.EnumerateFiles("bem_v*.py").Select(Stamp));
        foreach (string path in new[] { Path.Combine(tools.Source, "extraction.json"), tools.Script,
            Path.Combine(folder.FullName, "bem_tool.py"), Path.Combine(folder.FullName, "parse_native_models.py"),
            Path.Combine(folder.FullName, "bem_projects.py"), Path.Combine(folder.FullName, "bem_assets.py"),
            tools.Python, tools.Reader, tools.Wrapper, Path.ChangeExtension(tools.Reader, ".dll"),
            Path.ChangeExtension(tools.Wrapper, ".dll"), Path.Combine(Path.GetDirectoryName(tools.Reader)!, "AnimeStudio.dll") })
            files.Add(Stamp(new FileInfo(path)));
        return string.Join("\n", files.Order(StringComparer.Ordinal));
    }

    private static string OutputStamp(string cache, out string? directory)
    {
        directory = null;
        var pointer = new FileInfo(Path.Combine(cache, "current.json"));
        if (!pointer.Exists) return "";
        string stamp = Stamp(pointer);
        try
        {
            string generation = Metadata(cache, "current.json").GetProperty("generation").GetString() ?? "";
            if (!Regex.IsMatch(generation, @"\Agen-[a-f0-9]{32}\z")) return stamp;
            string dir = Path.Combine(cache, generation);
            if (IsLink(dir)) return stamp;
            var overlay = new DirectoryInfo(Path.Combine(dir, "overlay"));
            if (!overlay.Exists || IsLink(overlay.FullName)) return stamp;
            var files = new[] { "inputs.json", "index.json", "report.json" }.Select(name => new FileInfo(Path.Combine(dir, name)));
            string result = string.Join("\n", files.Concat(overlay.EnumerateFiles("*.ab")).Select(Stamp).Order(StringComparer.Ordinal));
            directory = dir;
            return stamp + "\n" + result;
        }
        catch (Exception ex) when (Unavailable(ex)) { return stamp; }
    }

    private static string? RootIssues(string? directory)
    {
        if (directory == null) return null;
        try
        {
            var report = Metadata(directory, "report.json");
            if (!report.TryGetProperty("root_issues", out var issues) || issues.ValueKind != JsonValueKind.Array) return null;
            var details = new List<string>();
            foreach (var issue in issues.EnumerateArray())
            {
                if (issue.ValueKind != JsonValueKind.Object) continue;
                string Text(string key) => issue.TryGetProperty(key, out var field) && field.ValueKind == JsonValueKind.String
                    ? field.GetString()!.ReplaceLineEndings(" ").Trim() : "";
                string detail = string.Join(" · ", new[] { Text("resource"), Text("reason") }.Where(t => t.Length > 0));
                if (detail.Length > 0) details.Add(detail.Length > 120 ? detail[..120] + "…" : detail);
                if (details.Count == 2) break;
            }
            return details.Count > 0 ? string.Join(" / ", details) : null;
        }
        catch (Exception ex) when (Unavailable(ex)) { return null; }
    }

    internal static string? Notice(BemPackage p)
    {
        if (!p.Enabled || !p.PreparePrefab || !Attempts.TryGetValue(p.File, out var attempt) ||
            attempt.Request.Generation != p.FileGeneration || attempt.Request.Selection != Selection(p)) return null;
        if (attempt.MissingPhysics)
            return BemText.Format("{0} 未找到匹配的离线物理缓存。游戏加载角色时会尝试用当前模板装配。", p.Name);
        if (attempt.Partial is { } partial)
            return BemText.Format("{0}：部分 Prefab 未装配，其他资源已保留。{1}", p.Name, partial);
        return attempt.Error is { } error ?
            BemText.Format("{0}：Prefab 预装配失败，已保留模型包和当前设置。{1}", p.Name, error) : null;
    }

    // The RPC service is short lived. Remember one attempt per installed file across library
    // refreshes, so a slider drag or a repeated listing never starts a Python process each time.
    internal static void Forget(BemPackage package) => Attempts.TryRemove(package.File, out _);

    internal static async Task EnsureAsync(BemPackage package, string installRoot,
        CancellationToken token, bool retryFailures, bool checkFiles)
    {
        if (!package.PreparePrefab || !package.Enabled) { Forget(package); return; }
        string file = package.File, selection = Selection(package);
        var request = new Request(package.FileGeneration, selection);
        await Compiler.WaitAsync(token);
        try
        {
            Attempts.TryGetValue(file, out var last);
            if (!checkFiles && last != null && last.Request.Generation == request.Generation &&
                last.Request.Selection == selection) return;
            var tools = Resolve(installRoot, package.TargetId);
            string cache = file + ".prefab";
            if (!File.Exists(file) || IsLink(file) || (Directory.Exists(cache) && IsLink(cache)))
            {
                Attempts.TryRemove(file, out _);
                return;
            }
            request = request with { Tools = tools,
                Inputs = tools == null ? null : InputStamp(tools, package),
                Output = OutputStamp(cache, out var directory) };
            bool retry = retryFailures && (last?.Error != null || last?.Partial != null);
            if (last?.Request == request && !retry) return;
            if (tools == null || request.Inputs == null)
            {
                bool ready = directory != null && HasCurrent(directory, package, selection);
                Attempts[file] = new(request, MissingPhysics: package.HasPrefabPhysics && !ready, Partial: ready ? RootIssues(directory) : null);
                return;
            }
            var arguments = new List<string> { "-B", "-X", "utf8", tools.Script, file, "--source", tools.Source,
                "--reader", tools.Reader, "--compact", "--wrapper", tools.Wrapper };
            if (retry && last?.Partial != null) arguments.Add("--rebuild");
            if (package.IsComposable)
            {
                foreach (string pair in selection.Split('&', StringSplitOptions.RemoveEmptyEntries))
                    arguments.AddRange(["--option", pair.Replace(':', '=')]);
            }
            else if (selection.Length != 0) arguments.AddRange(["--appearance", selection]);
            await BemToolService.RunExecutableAsync(tools.Python, arguments, token, Path.GetDirectoryName(tools.Script), tools.PythonPath);
            request = request with { Output = OutputStamp(cache, out directory) };
            if (directory == null) throw new InvalidDataException(BemText.Get("预装配工具没有生成缓存。"));
            Attempts[file] = new(request, Partial: RootIssues(directory));
        }
        catch (Exception error) when (error is not OperationCanceledException)
        {
            string reason = error.Message.Trim().Split('\n').Last().Trim();
            Attempts[file] = new(request, Error: reason.Length <= 300 ? reason : reason[..300] + "…");
        }
        finally { Compiler.Release(); }
    }

    private static bool IsLink(string path) => File.GetAttributes(path).HasFlag(FileAttributes.ReparsePoint);

    private static bool HasCurrent(string dir, BemPackage package, string selection)
    {
        try
        {
            var index = Metadata(dir, "index.json");
            // An older cache may contain edits from a different package.
            if (index.TryGetProperty("overlays", out var layers) && layers.GetArrayLength() != 0) return false;
            if (index.GetProperty("package_id").GetString() != package.Id ||
                index.GetProperty("size").GetInt64() != package.Size ||
                index.GetProperty("time").GetInt64() != File.GetLastWriteTimeUtc(package.File).ToFileTimeUtc() ||
                index.GetProperty("selection").GetString() != selection ||
                index.GetProperty("platform").GetString() != "windows-x64") return false;
            var entries = index.GetProperty("entries");
            if (entries.GetArrayLength() == 0) return false;
            foreach (var entry in entries.EnumerateArray())
            {
                string relative = entry.GetProperty("bundle").GetString() ?? "";
                if (!Regex.IsMatch(relative, @"\Aoverlay/[a-f0-9]{24}\.ab\z")) return false;
                var bundle = new FileInfo(Path.Combine(dir, relative));
                if (!bundle.Exists || IsLink(bundle.FullName) || bundle.Length != entry.GetProperty("size").GetInt64() ||
                    bundle.LastWriteTimeUtc.ToFileTimeUtc() != entry.GetProperty("time").GetInt64()) return false;
            }
            return true;
        }
        catch (Exception ex) when (Unavailable(ex)) { return false; }
    }

    private static JsonElement Metadata(string directory, string file)
    {
        string path = Path.Combine(directory, file);
        if (IsLink(path)) throw new InvalidDataException();
        using var stream = File.OpenRead(path);
        using var doc = JsonDocument.Parse(stream);
        return doc.RootElement.Clone();
    }

    private static bool Unavailable(Exception ex) => ex is IOException or UnauthorizedAccessException or
        InvalidDataException or JsonException or KeyNotFoundException or InvalidOperationException or FormatException;

    // Only clean compact generations that identify this exact package and path. Never
    // recursively erase a user's directory, even if it has the expected extension.
    internal static void Remove(string file, string id)
    {
        Attempts.TryRemove(file, out _);
        string cache = file + ".prefab";
        if (!Directory.Exists(cache)) return;
        try
        {
            if (IsLink(cache)) return;
            bool removed = false;
            string? current = null;
            try { current = Metadata(cache, "current.json").GetProperty("generation").GetString(); }
            catch (Exception ex) when (Unavailable(ex)) { }
            foreach (string dir in Directory.EnumerateDirectories(cache, "gen-*"))
            {
                string name = Path.GetFileName(dir);
                if (!Regex.IsMatch(name, @"\Agen-[a-f0-9]{32}\z") || IsLink(dir)) continue;
                try
                {
                    var input = Metadata(dir, "inputs.json");
                    if (input.GetProperty("schema").GetInt32() != 2 || !input.GetProperty("compact").GetBoolean() ||
                        !file.Equals(input.GetProperty("package").GetString(), StringComparison.OrdinalIgnoreCase)) continue;
                    var index = Metadata(dir, "index.json");
                    if (index.GetProperty("package_id").GetString() != id ||
                        Metadata(dir, "report.json").GetProperty("package_id").GetString() != id) continue;
                    string overlay = Path.Combine(dir, "overlay");
                    if (Directory.Exists(overlay) && IsLink(overlay)) continue;
                    foreach (var entry in index.GetProperty("entries").EnumerateArray())
                    {
                        string relative = entry.GetProperty("bundle").GetString() ?? "";
                        if (!Regex.IsMatch(relative, @"\Aoverlay/[a-f0-9]{24}\.ab\z")) continue;
                        var bundle = new FileInfo(Path.Combine(dir, relative));
                        if (bundle.Exists && !IsLink(bundle.FullName) && bundle.Length == entry.GetProperty("size").GetInt64() &&
                            bundle.LastWriteTimeUtc.ToFileTimeUtc() == entry.GetProperty("time").GetInt64()) bundle.Delete();
                    }
                    if (name == current) File.Delete(Path.Combine(cache, "current.json"));
                    foreach (string metadata in new[] { "index.json", "report.json", "inputs.json" })
                        File.Delete(Path.Combine(dir, metadata));
                    removed = true;
                    if (Directory.Exists(overlay) && !Directory.EnumerateFileSystemEntries(overlay).Any()) Directory.Delete(overlay);
                    if (!Directory.EnumerateFileSystemEntries(dir).Any()) Directory.Delete(dir);
                }
                catch (Exception ex) when (Unavailable(ex)) { }
            }
            if (removed && !Directory.EnumerateFileSystemEntries(cache).Any()) Directory.Delete(cache);
        }
        catch (Exception ex) when (Unavailable(ex)) { }
    }
}
