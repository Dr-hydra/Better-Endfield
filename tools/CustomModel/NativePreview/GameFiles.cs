using System.Text.Json;
using System.Text.RegularExpressions;
using AnimeStudio;

namespace NativePreview;

/// <summary>Character UI prefab plans derived from the game's binary manifest.</summary>
internal sealed class GameFiles : IDisposable
{
    private static readonly ClassIDType[] EnabledTypes =
    {
        (ClassIDType)1, (ClassIDType)4, (ClassIDType)21, (ClassIDType)28, (ClassIDType)43,
        (ClassIDType)74, (ClassIDType)90, (ClassIDType)95, (ClassIDType)137, (ClassIDType)142
    };

    private readonly Dictionary<string, string[]> plans = new(StringComparer.OrdinalIgnoreCase);
    private readonly string scratch;
    private readonly string platform;
    private readonly VfsOverlay overlay;
    private readonly string? planCache;
    private readonly string catalog;
    private bool reused;

    public IEnumerable<string> Characters => plans.Keys.Order(StringComparer.Ordinal);

    private sealed record PlanCache(string Catalog, Dictionary<string, string[]> Plans);

    public GameFiles(string work, VfsOverlay source, string? planCache, string? requested)
    {
        scratch = work;
        overlay = source;
        platform = overlay.Platform;
        var entry = overlay.Manifest ?? throw new FileNotFoundException("manifest.hgmmap was not found in the game VFS.");
        // The game's chunk identity and range change with its manifest. The cache
        // stores this identity and relative names only, never assets or host paths.
        catalog = $"1:{platform}:{entry.Chunk}:{entry.Offset}:{entry.Size}";
        this.planCache = planCache;
        reused = planCache != null && LoadCache(planCache, catalog, requested);
        if (!reused) RefreshPlans();
    }

    private void RefreshPlans()
    {
        reused = false;
        plans.Clear();
        var manifest = overlay.TryRead(overlay.ManifestPath)
            ?? throw new FileNotFoundException("manifest.hgmmap was not found in the game VFS.");
        BuildPlans(manifest);
        if (planCache != null) SaveCache(planCache, catalog);
    }

    private bool LoadCache(string path, string key, string? requested)
    {
        if (!File.Exists(path)) return false;
        try
        {
            using var stream = File.OpenRead(path);
            var cache = JsonSerializer.Deserialize<PlanCache>(stream);
            if (cache?.Catalog != key || cache.Plans is not { Count: > 0 } ||
                (requested != null && !cache.Plans.ContainsKey(requested.ToLowerInvariant()))) return false;
            var bundle = new Regex(@"\ABundles/" + platform + @"/(?:[a-zA-Z0-9_-]+/)*[a-zA-Z0-9_-]+\.ab\z");
            foreach (var (character, paths) in cache.Plans)
            {
                if (!Regex.IsMatch(character, @"\Achr_[0-9]{4}_[a-z0-9_]+\z") ||
                    paths is not { Length: > 0 } || paths.Any(p => p == null || !bundle.IsMatch(p)) ||
                    paths.Distinct(StringComparer.OrdinalIgnoreCase).Count() != paths.Length) return false;
            }
            foreach (var pair in cache.Plans) plans.Add(pair.Key, pair.Value);
            Console.WriteLine($"Reused {plans.Count} UI prefab plans for this manifest.");
            return true;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException) { return false; }
    }

    private void SaveCache(string path, string key)
    {
        var temp = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            using (var file = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                JsonSerializer.Serialize(file, new PlanCache(key, plans));
            File.Move(temp, path, overwrite: true);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            try { File.Delete(temp); } catch (Exception error) when (error is IOException or UnauthorizedAccessException) { }
        }
    }

    private void BuildPlans(byte[] manifestBytes)
    {
        var (assets, byIndex, assetCount) = PreviewManifest.Read(manifestBytes);
        var prefab = new Regex(
            "^" + PreviewManifest.Folder + @"(chr_[0-9]{4}_[a-z0-9_]+)_uimodel\.prefab$",
            RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
        foreach (var asset in assets)
        {
            var match = prefab.Match(asset.path ?? "");
            if (!match.Success) continue;
            var character = match.Groups[1].Value.ToLowerInvariant();
            var stack = new Stack<int>();
            stack.Push(asset.bundleIndex);
            var visited = new HashSet<int>();
            var bundles = new List<string>();
            while (stack.TryPop(out var index))
            {
                if (!visited.Add(index)) continue;
                if (!byIndex.TryGetValue(index, out var bundle)) continue;
                bundles.Add($"Bundles/{platform}/{bundle.name}");
                foreach (var dependency in bundle.dependencies.Concat(bundle.directDependencies))
                    stack.Push(dependency);
            }
            plans[character] = bundles.ToArray();
        }
        if (plans.Count == 0) throw new InvalidDataException("No character UI prefabs in this manifest.");
        Console.WriteLine($"Found {plans.Count} character UI prefabs in {assetCount} assets.");
    }

    public Model Load(string character)
    {
        if (!plans.TryGetValue(character, out var bundles)) throw new InvalidDataException("Unknown character " + character + ".");
        if (!overlay.Resolve(bundles) && reused)
        {
            // A stale name is local to the cached plan. Recover once from the actual catalog.
            RefreshPlans();
            if (!plans.TryGetValue(character, out bundles)) throw new InvalidDataException("Unknown character " + character + ".");
            overlay.Resolve(bundles);
        }
        var input = Path.Combine(scratch, "input");
        if (Directory.Exists(input)) Directory.Delete(input, true);
        Directory.CreateDirectory(input);
        try
        {
            // Only stage independent files concurrently. AnimeStudio's type flags,
            // object tables and stream-backed pointers belong to a single reader.
            var options = new ParallelOptions { MaxDegreeOfParallelism = Math.Min(4, PreviewWork.Workers) };
            Parallel.ForEach(bundles, options, relative =>
            {
                var bytes = overlay.TryRead(relative)
                    ?? throw new FileNotFoundException("Missing game bundle " + relative + ".");
                var destination = Path.Combine(input, relative.Replace('/', Path.DirectorySeparatorChar));
                Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
                File.WriteAllBytes(destination, bytes);
            });
            var files = Directory.GetFiles(input, "*.ab", SearchOption.AllDirectories);
            if (files.Length != bundles.Length) throw new InvalidDataException($"Incomplete prefab dependencies. {files.Length}/{bundles.Length}");
            var reader = new AssetsManager
            {
                Game = new Game((GameType)35, "Arknights Endfield", (GameCategory)1),
                Silent = true
            };
            try
            {
                foreach (var type in Enum.GetValues<ClassIDType>())
                    TypeFlags.SetType(type, EnabledTypes.Contains(type), false);
                reader.LoadFiles(files);
                return new Model(character, reader);
            }
            finally { reader.Clear(); }
        }
        finally
        {
            if (Directory.Exists(input)) Directory.Delete(input, true);
        }
    }

    public void Dispose() => overlay.Dispose();
}
