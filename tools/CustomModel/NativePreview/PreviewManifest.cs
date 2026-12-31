using System.IO.Compression;
using System.Runtime.InteropServices;
using Beyond.ManifestBinary;

namespace NativePreview;

/// <summary>Project the catalog onto UI prefabs and their dependencies only.</summary>
internal static class PreviewManifest
{
    public const string Folder = "assets/beyond/dynamicassets/gameplay/prefabs/uimodels/";
    private const int AssetStride = 24, BundleStride = 48;

    public static (IEnumerable<AssetInfo> Assets, Dictionary<int, Bundle> Bundles, int Total) Read(byte[] bytes)
    {
        try
        {
            return Project(bytes);
        }
        catch (Exception error) when (error is InvalidDataException or IOException or ArgumentException or OverflowException)
        {
            // Older/different layouts still have the full reader that shipped with the extractor.
            var full = new ManifestDataBinary().InitBinary(bytes);
            return (full.Assets, full.Bundles.ToDictionary(b => b.bundleIndex), full.Assets.Count);
        }
    }

    // ManifestBinary 1.0.1 stores three length-prefixed tables followed by the variable
    // data section. Avoid expanding the reverse index and the entire managed object tree.
    private static (AssetInfo[], Dictionary<int, Bundle>, int) Project(byte[] bytes)
    {
        using var input = new BrotliStream(new MemoryStream(bytes, false), CompressionMode.Decompress);
        using var reader = new BinaryReader(input);
        if (reader.ReadUInt32() != ManifestDataBinary.HEAD1) throw new InvalidDataException();
        Utils.ReadLenUnicodeString(reader);
        if (reader.ReadUInt32() != ManifestDataBinary.HEAD2) throw new InvalidDataException();
        Utils.ReadLenUnicodeString(reader);
        Utils.ReadLenUnicodeString(reader);
        byte[] Section()
        {
            var block = GC.AllocateUninitializedArray<byte>(reader.ReadInt32());
            input.ReadExactly(block);
            return block;
        }

        var assets = Section();
        int skip = reader.ReadInt32();
        var buffer = new byte[64 * 1024];
        while (skip > 0)
        {
            int n = Math.Min(skip, buffer.Length);
            input.ReadExactly(buffer.AsSpan(0, n));
            skip -= n;
        }
        var bundles = Section();
        var data = Section();
        int first = checked(4 + 8 * BitConverter.ToInt32(assets, 0));
        int bundleCount = BitConverter.ToInt32(bundles, 0);
        if (first < 4 || first > assets.Length || (assets.Length - first) % AssetStride != 0 ||
            bundles.Length != 4L + (long)bundleCount * BundleStride || !BitConverter.IsLittleEndian)
            throw new InvalidDataException("Unexpected manifest table layout.");
        int count = (assets.Length - first) / AssetStride;
        int workers = PreviewWork.Workers;
        var matches = new List<AssetInfo>[workers];
        try
        {
            Parallel.For(0, workers, i =>
            {
                int start = first + (int)((long)count * i / workers) * AssetStride;
                int end = first + (int)((long)count * (i + 1) / workers) * AssetStride;
                matches[i] = ScanPaths(assets, data, start, end);
            });
        }
        catch (AggregateException e) when (e.InnerExceptions.All(x => x is InvalidDataException or ArgumentException or IOException))
        {
            throw new InvalidDataException("Unexpected asset path encoding.", e);
        }
        var prefabs = matches.SelectMany(part => part).ToArray();
        if (prefabs.Length == 0) throw new InvalidDataException("No UI prefab paths found.");

        var graph = new Dictionary<int, Bundle>();
        using var strings = new BinaryReader(new MemoryStream(data, false));
        var pending = new Stack<int>(prefabs.Select(p => p.bundleIndex));
        while (pending.TryPop(out int index))
        {
            if (graph.ContainsKey(index)) continue;
            int row = checked(4 + index * BundleStride);
            if ((uint)index >= bundleCount || BitConverter.ToInt32(bundles, row) != index)
                throw new InvalidDataException("Manifest uses a non-contiguous bundle index.");
            int Offset(int column) => BitConverter.ToInt32(bundles, row + column);
            var bundle = graph[index] = new Bundle
            {
                bundleIndex = index,
                name = Utils.ReadStringAt(strings, 0, Offset(4)),
                dependencies = Utils.ReadIntArrayAt(strings, 0, Offset(8)),
                directDependencies = Utils.ReadIntArrayAt(strings, 0, Offset(16))
            };
            foreach (int child in bundle.dependencies) pending.Push(child);
            foreach (int child in bundle.directDependencies) pending.Push(child);
        }
        return (prefabs, graph, count);
    }

    private static List<AssetInfo> ScanPaths(byte[] assets, byte[] data, int start, int end)
    {
        var found = new List<AssetInfo>();
        using var reader = new BinaryReader(new MemoryStream(data, false));
        Span<byte> scratch = stackalloc byte[1024];
        for (int row = start; row < end; row += AssetStride)
        {
            int offset = BitConverter.ToInt32(assets, row + 8);
            var compressed = data.AsSpan(offset + 4, BitConverter.ToInt32(data, offset));
            // The descriptor is shared read-only. Each worker reuses a local path buffer.
            // Longer names are decoded with the library instead of truncating the path.
            ReadOnlySpan<char> path = BrotliDecoder.TryDecompress(compressed, scratch, out int length)
                ? MemoryMarshal.Cast<byte, char>(scratch[..length])
                : Utils.ReadCompressStringAt(reader, 0, offset);
            if (path.StartsWith(Folder, StringComparison.OrdinalIgnoreCase))
                found.Add(new AssetInfo { path = path.ToString(), bundleIndex = BitConverter.ToInt32(assets, row + 12) });
        }
        return found;
    }
}
