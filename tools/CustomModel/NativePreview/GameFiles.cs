using System.Diagnostics;
using System.Text.RegularExpressions;
using AnimeStudio;
using Beyond.ManifestBinary;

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

    public IEnumerable<string> Characters => plans.Keys.Order(StringComparer.Ordinal);

    public GameFiles(string repository, string game, string work, string unpacker, AndroidTarget? android)
        : this(work, android is null ? new WindowsVfsOverlay(game) : new AndroidVfsOverlay(android)) { }

    public GameFiles(string work, VfsOverlay source)
    {
        scratch = work;
        overlay = source;
        platform = overlay.Platform;
        var manifest = overlay.TryRead($"Bundles/{platform}/manifest.hgmmap")
            ?? throw new FileNotFoundException("manifest.hgmmap was not found in the game VFS.");
        BuildPlans(manifest);
    }

    private void BuildPlans(byte[] manifestBytes)
    {
        var scheme = new ManifestDataBinary().InitBinary(manifestBytes);
        var byIndex = scheme.Bundles.ToDictionary(bundle => bundle.bundleIndex);
        var prefab = new Regex(
            @"^assets/beyond/dynamicassets/gameplay/prefabs/uimodels/(chr_[0-9]{4}_[a-z0-9_]+)_uimodel\.prefab$",
            RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
        foreach (var asset in scheme.Assets)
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
        Console.WriteLine($"Found {plans.Count} character UI prefabs in {scheme.Assets.Count} assets.");
    }

    public Model Load(string character, bool preferAstc = false)
    {
        if (!plans.TryGetValue(character, out var bundles)) throw new InvalidDataException("Unknown character " + character + ".");
        var input = Path.Combine(scratch, "input");
        if (Directory.Exists(input)) Directory.Delete(input, true);
        Directory.CreateDirectory(input);
        try
        {
            foreach (var relative in bundles)
            {
                var bytes = overlay.TryRead(relative)
                    ?? throw new FileNotFoundException("Missing game bundle " + relative + ".");
                var destination = Path.Combine(input, relative.Replace('/', Path.DirectorySeparatorChar));
                Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
                File.WriteAllBytes(destination, bytes);
            }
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
                return new Model(character, reader, preferAstc);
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
