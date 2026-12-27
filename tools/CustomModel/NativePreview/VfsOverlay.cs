using System.Diagnostics;
using System.Numerics;
using System.Text;
using System.Text.RegularExpressions;

namespace NativePreview;

/// <summary>
/// Read-only access to Endfield's encrypted VFS overlay. The same layout is
/// used by the Windows game directory and by the Android game's VFS folder,
/// so only the byte source differs (local files versus ADB exec-out).
/// </summary>
internal abstract class VfsOverlay : IDisposable
{
    private static readonly byte[] Key = Convert.FromHexString(
        "E95B317AC4F828569D23A86BF271DCB53E846FA75C924D671DBA8E38F4CA52E1");

    internal sealed record Record(string RelativePath, string Chunk, long Offset, long Size, bool Encrypted, long IvSeed);

    private readonly Dictionary<string, Record> records = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, string> chunks = new(StringComparer.OrdinalIgnoreCase);

    protected abstract byte[] ReadChunk(string chunkId, long offset, int size);
    protected abstract string ChunkLocation(string chunkId);
    protected abstract byte[] ReadIndex(string blockDirectory, string blockName);

    protected abstract void Discover(out IEnumerable<(string Layer, string BlockDirectory, string BlockName)> blocks,
                                    out IEnumerable<(string BlockDirectory, string BlockName, string ChunkId)> chunkFiles);

    protected abstract string ChunkKey(string blockDirectory, string chunkFileStem);

    protected Regex Target { get; }

    public string Platform { get; }

    protected VfsOverlay(string platform)
    {
        Platform = platform;
        Target = new Regex(
            $@"^(?:Bundles/{Regex.Escape(platform)}/(?:manifest\.hgmmap|.+\.ab))$",
            RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
    }

    protected void Build()
    {
        Discover(out var blocks, out var chunkFiles);
        // Later overlay layers win, matching the engine's StreamingAssets -> Persistent order.
        foreach (var (directory, _, chunkId) in chunkFiles)
            chunks[ChunkKey(directory, chunkId)] = chunkId;
        foreach (var (_, directory, name) in blocks)
        {
            byte[] blc;
            try { blc = ReadIndex(directory, name); }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidDataException) { continue; }
            foreach (var record in ParseBlc(blc, Target))
                records[record.RelativePath] = record;
        }
    }

    public bool Has(string relativePath) => records.ContainsKey(relativePath);

    public byte[]? TryRead(string relativePath)
    {
        if (!records.TryGetValue(relativePath, out var record)) return null;
        if (record.Size <= 0 || record.Size > 256L * 1024 * 1024) throw new InvalidDataException("Invalid VFS payload size.");
        var location = ChunkLocation(record.Chunk);
        if (!chunks.ContainsKey(record.Chunk)) throw new FileNotFoundException("Missing VFS chunk " + record.Chunk);
        var data = ReadChunk(record.Chunk, record.Offset, checked((int)record.Size));
        if (data.Length != record.Size) throw new InvalidDataException("Short VFS read for " + relativePath);
        return record.Encrypted ? DecryptPerFile(data, record.IvSeed) : data;
    }

    protected int RecordCount => records.Count;

    protected static string Normalize(string value)
    {
        var normalized = Regex.Replace(value, @"[^\x20-\x7e/\\]", "").Replace('\\', '/');
        var match = Regex.Match(normalized, @"(Data/|Assets/)[A-Za-z0-9_./-]+");
        if (match.Success) normalized = match.Value;
        foreach (var prefix in new[] { "Assets/StreamingAssets/", "Assets/", "Data/" })
            if (normalized.StartsWith(prefix, StringComparison.Ordinal))
            {
                normalized = normalized[prefix.Length..];
                break;
            }
        return normalized;
    }

    private static IEnumerable<Record> ParseBlc(byte[] encrypted, Regex target)
    {
        if (encrypted.Length < 12 + 4) throw new InvalidDataException("Truncated BLC header.");
        var nonce = encrypted.AsSpan(0, 12).ToArray();
        var cipher = encrypted.AsSpan(12).ToArray();
        var plain = ChaCha20(nonce, 1, cipher);
        if (plain.Length < 4) throw new InvalidDataException("Truncated BLC payload.");
        plain = plain.AsSpan(0, plain.Length - 4).ToArray(); // trailing CRC32
        int offset = 0;
        int rawVersion = ReadI32(plain, ref offset);
        int codeVersion;
        if (rawVersion < 11)
        {
            codeVersion = rawVersion;
            _ = ReadI32(plain, ref offset);
        }
        else codeVersion = 3;
        if (codeVersion is not (4 or 5)) throw new InvalidDataException("Unsupported VFS code version " + codeVersion + ".");
        bool hasExtension = codeVersion >= 5;
        int nameLength = ReadU16(plain, ref offset);
        offset += nameLength;
        offset += 8; // directory hash
        _ = ReadI32(plain, ref offset); // file count
        offset += 8; // chunks length
        offset += 1; // block type
        int chunkCount = ReadI32(plain, ref offset);
        var result = new List<Record>();
        for (int chunk = 0; chunk < chunkCount; chunk++)
        {
            var chunkMd5 = plain.AsSpan(offset, 16).ToArray();
            offset += 16;
            offset += 16; // content md5
            offset += 8; // length
            offset += 1; // chunk type
            offset += 4; // main tag
            if (hasExtension) offset += 4;
            int files = ReadI32(plain, ref offset);
            if (files < 0) throw new InvalidDataException("Invalid BLC file count.");
            var chunkId = Convert.ToHexString(chunkMd5);
            for (int i = 0; i < files; i++)
            {
                int fileNameLength = ReadU16(plain, ref offset);
                if (fileNameLength < 0 || offset + fileNameLength > plain.Length) throw new InvalidDataException("Truncated BLC entry.");
                var fileName = Encoding.ASCII.GetString(plain, offset, fileNameLength);
                offset += fileNameLength;
                offset += 8 + 16 + 16; // filename hash, chunk md5, data md5
                long fileOffset = BitConverter.ToInt64(plain, offset); offset += 8;
                long fileSize = BitConverter.ToInt64(plain, offset); offset += 8;
                offset += 1; // file type
                bool encryptedFile = plain[offset++] != 0;
                long ivSeed = 0;
                if (encryptedFile)
                {
                    ivSeed = BitConverter.ToInt64(plain, offset);
                    offset += 8;
                }
                offset += 4; // file tag
                if (hasExtension) offset += 4;
                if (offset > plain.Length) throw new InvalidDataException("Truncated BLC entry.");
                var relative = Normalize(fileName);
                if (!target.IsMatch(relative)) continue;
                result.Add(new Record(relative, chunkId, fileOffset, fileSize, encryptedFile, ivSeed));
            }
        }
        return result;
    }

    private static int ReadI32(byte[] data, ref int offset)
    {
        if (offset + 4 > data.Length) throw new InvalidDataException("Truncated BLC integer.");
        int value = BitConverter.ToInt32(data, offset); offset += 4; return value;
    }

    private static int ReadU16(byte[] data, ref int offset)
    {
        if (offset + 2 > data.Length) throw new InvalidDataException("Truncated BLC integer.");
        int value = BitConverter.ToUInt16(data, offset); offset += 2; return value;
    }

    private static uint RotateLeft(uint value, int bits) => BitOperations.RotateLeft(value, bits);

    private static void Block(uint[] state, byte[] output)
    {
        var working = (uint[])state.Clone();
        static void Quarter(uint[] s, int a, int b, int c, int d)
        {
            s[a] += s[b]; s[d] = RotateLeft(s[d] ^ s[a], 16);
            s[c] += s[d]; s[b] = RotateLeft(s[b] ^ s[c], 12);
            s[a] += s[b]; s[d] = RotateLeft(s[d] ^ s[a], 8);
            s[c] += s[d]; s[b] = RotateLeft(s[b] ^ s[c], 7);
        }
        for (int round = 0; round < 10; round++)
        {
            Quarter(working, 0, 4, 8, 12); Quarter(working, 1, 5, 9, 13);
            Quarter(working, 2, 6, 10, 14); Quarter(working, 3, 7, 11, 15);
            Quarter(working, 0, 5, 10, 15); Quarter(working, 1, 6, 11, 12);
            Quarter(working, 2, 7, 8, 13); Quarter(working, 3, 4, 9, 14);
        }
        for (int i = 0; i < 16; i++)
            BitConverter.TryWriteBytes(output.AsSpan(i * 4, 4), unchecked(working[i] + state[i]));
    }

    private static uint[] InitialState(byte[] nonce, uint counter)
    {
        if (nonce.Length != 12) throw new ArgumentException("ChaCha20 requires a 12-byte nonce.");
        var state = new uint[16];
        state[0] = 0x61707865; state[1] = 0x3320646e; state[2] = 0x79622d32; state[3] = 0x6b206574;
        for (int i = 0; i < 8; i++) state[4 + i] = BitConverter.ToUInt32(Key, i * 4);
        state[12] = counter;
        for (int i = 0; i < 3; i++) state[13 + i] = BitConverter.ToUInt32(nonce, i * 4);
        return state;
    }

    private static byte[] ChaCha20(byte[] nonce, uint counter, byte[] data)
    {
        var result = new byte[data.Length];
        var block = new byte[64];
        var state = InitialState(nonce, counter);
        for (int position = 0; position < data.Length; position += 64)
        {
            Block(state, block);
            state[12]++;
            int length = Math.Min(64, data.Length - position);
            for (int i = 0; i < length; i++) result[position + i] = (byte)(data[position + i] ^ block[i]);
        }
        return result;
    }

    private static byte[] DecryptPerFile(byte[] data, long ivSeed)
    {
        var nonce = new byte[12];
        BitConverter.TryWriteBytes(nonce.AsSpan(0, 4), 3);
        BitConverter.TryWriteBytes(nonce.AsSpan(4, 8), ivSeed);
        return ChaCha20(nonce, 1, data);
    }

    public virtual void Dispose() { }
}

internal sealed class WindowsVfsOverlay : VfsOverlay
{
    public string Platform { get; }
    private readonly List<(string Layer, string Directory)> roots = new();

    public WindowsVfsOverlay(string gameRoot) : base(Detect(gameRoot))
    {
        if (Platform == "Windows")
        {
            foreach (var layer in new[] { "StreamingAssets", "Persistent" })
            {
                var root = Path.Combine(gameRoot, "Endfield_Data", layer, "VFS");
                if (Directory.Exists(root)) roots.Add((layer, root));
            }
        }
        else roots.Add(("Persistent", gameRoot));
        if (roots.Count == 0) throw new DirectoryNotFoundException("Endfield_Data VFS directory was not found.");
        Build();
    }

    // The same helper also accepts an Android VFS folder directly (useful with
    // root on-device, where the Windows-style Endfield_Data layout is absent).
    private static string Detect(string gameRoot) =>
        Directory.Exists(Path.Combine(gameRoot, "Endfield_Data")) ? "Windows" : "Android";

    protected override void Discover(out IEnumerable<(string Layer, string BlockDirectory, string BlockName)> blocks,
                                    out IEnumerable<(string BlockDirectory, string BlockName, string ChunkId)> chunkFiles)
    {
        var discoveredBlocks = new List<(string, string, string)>();
        var discoveredChunks = new List<(string, string, string)>();
        foreach (var (layer, root) in roots)
        {
            foreach (var directory in Directory.EnumerateDirectories(root).OrderBy(path => path, StringComparer.Ordinal))
            {
                var name = Path.GetFileName(directory);
                if (File.Exists(Path.Combine(directory, name + ".blc"))) discoveredBlocks.Add((layer, directory, name));
                foreach (var chunk in Directory.EnumerateFiles(directory, "*.chk"))
                    discoveredChunks.Add((directory, Path.GetFileNameWithoutExtension(chunk), Path.GetFileNameWithoutExtension(chunk)));
            }
        }
        blocks = discoveredBlocks; chunkFiles = discoveredChunks;
    }

    protected override string ChunkKey(string blockDirectory, string chunkFileStem) => chunkFileStem;

    protected override string ChunkLocation(string chunkId) => chunkId;

    protected override byte[] ReadIndex(string blockDirectory, string blockName) =>
        File.ReadAllBytes(Path.Combine(blockDirectory, blockName + ".blc"));

    protected override byte[] ReadChunk(string chunkId, long offset, int size)
    {
        string? path = null;
        foreach (var (_, root) in roots)
        {
            foreach (var directory in Directory.EnumerateDirectories(root))
            {
                var candidate = Path.Combine(directory, chunkId + ".chk");
                if (File.Exists(candidate)) path = candidate;
            }
        }
        if (path is null) throw new FileNotFoundException("Missing VFS chunk " + chunkId);
        using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
        if (offset < 0 || size < 0 || offset + size > stream.Length) throw new InvalidDataException("VFS range outside chunk " + chunkId);
        stream.Seek(offset, SeekOrigin.Begin);
        var data = new byte[size];
        stream.ReadExactly(data);
        return data;
    }
}


/// <summary>
/// Android production layout: the base VFS lives inside the installed game APK
/// (assets/VFS, stored uncompressed) and updated blocks are downloaded to the
/// app's external files/VFS directory. Both layers are read through the same
/// record/chunk model; the external directory overrides the packaged layer.
/// </summary>
internal sealed class AndroidLayeredVfsOverlay : VfsOverlay
{
    private sealed record ZipEntry(long DataOffset, long Size);

    private readonly string folder;
    private readonly string apk;
    private readonly Dictionary<string, ZipEntry> zipEntries = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, string> chunkFiles = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, string> blocks = new(StringComparer.OrdinalIgnoreCase);
    private FileStream? zip;

    public AndroidLayeredVfsOverlay(string vfsFolder, string apkPath) : base("Android")
    {
        folder = vfsFolder.TrimEnd('/');
        apk = apkPath;
        IndexApk();
        IndexFolder();
        Console.WriteLine($"Android VFS: {blocks.Count} blocks, {chunkFiles.Count} external chunks, {zipEntries.Count} packaged entries.");
        Build();
    }

    private void IndexFolder()
    {
        if (!Directory.Exists(folder)) return;
        foreach (var directory in Directory.EnumerateDirectories(folder).OrderBy(path => path, StringComparer.Ordinal))
        {
            var name = Path.GetFileName(directory);
            if (File.Exists(Path.Combine(directory, name + ".blc"))) blocks[name] = Path.Combine(directory, name + ".blc");
            foreach (var chunk in Directory.EnumerateFiles(directory, "*.chk"))
                chunkFiles[Path.GetFileNameWithoutExtension(chunk)] = chunk;
        }
    }

    private void IndexApk()
    {
        try
        {
            zip = new FileStream(apk, FileMode.Open, FileAccess.Read, FileShare.Read);
            var length = zip.Length;
            var tailLength = (int)Math.Min(length, 66000);
            var tail = new byte[tailLength];
            zip.Seek(length - tailLength, SeekOrigin.Begin);
            zip.ReadExactly(tail);
            int eocd = -1;
            for (int i = tailLength - 22; i >= 0; i--)
                if (tail[i] == 0x50 && tail[i + 1] == 0x4b && tail[i + 2] == 0x05 && tail[i + 3] == 0x06) { eocd = i; break; }
            if (eocd < 0) throw new InvalidDataException("Game APK has no central directory.");
            var entries = BitConverter.ToUInt16(tail, eocd + 10);
            var directorySize = BitConverter.ToUInt32(tail, eocd + 12);
            var directoryOffset = BitConverter.ToUInt32(tail, eocd + 16);
            if (directoryOffset + directorySize > length) throw new InvalidDataException("Game APK central directory is invalid.");
            var directory = new byte[directorySize];
            zip.Seek(directoryOffset, SeekOrigin.Begin);
            zip.ReadExactly(directory);
            int p = 0;
            for (int index = 0; index < entries && p + 46 <= directory.Length; index++)
            {
                if (directory[p] != 0x50 || directory[p + 1] != 0x4b || directory[p + 2] != 0x01 || directory[p + 3] != 0x02)
                    throw new InvalidDataException("Game APK central directory entry is invalid.");
                int method = BitConverter.ToUInt16(directory, p + 10);
                long compressed = BitConverter.ToUInt32(directory, p + 20);
                long uncompressed = BitConverter.ToUInt32(directory, p + 24);
                int nameLength = BitConverter.ToUInt16(directory, p + 28);
                int extraLength = BitConverter.ToUInt16(directory, p + 30);
                int commentLength = BitConverter.ToUInt16(directory, p + 32);
                long localOffset = BitConverter.ToUInt32(directory, p + 42);
                string name = Encoding.UTF8.GetString(directory, p + 46, nameLength);
                p += 46 + nameLength + extraLength + commentLength;
                if (!name.StartsWith("assets/VFS/", StringComparison.Ordinal)) continue;
                if (method != 0 || compressed != uncompressed) throw new InvalidDataException("Packaged VFS entry is not stored: " + name);
                var relative = name["assets/VFS/".Length..];
                var slash = relative.IndexOf('/');
                if (slash <= 0) continue;
                var block = relative[..slash];
                var leaf = relative[(slash + 1)..];
                // Resolve the local header lazily for every entry once (small APK index scan).
                zip.Seek(localOffset, SeekOrigin.Begin);
                var header = new byte[30];
                zip.ReadExactly(header);
                if (header[0] != 0x50 || header[1] != 0x4b || header[2] != 0x03 || header[3] != 0x04)
                    throw new InvalidDataException("Game APK local header is invalid for " + name);
                long dataOffset = localOffset + 30 + BitConverter.ToUInt16(header, 26) + BitConverter.ToUInt16(header, 28);
                zipEntries[relative] = new ZipEntry(dataOffset, compressed);
            }
        }
        catch (Exception error) when (error is IOException or InvalidDataException or UnauthorizedAccessException)
        {
            throw new InvalidDataException("Cannot read the game APK VFS: " + error.Message, error);
        }
    }

    protected override void Discover(out IEnumerable<(string Layer, string BlockDirectory, string BlockName)> blockList,
                                    out IEnumerable<(string BlockDirectory, string BlockName, string ChunkId)> chunkList)
    {
        var discoveredBlocks = new List<(string, string, string)>();
        // Packaged blocks first so the downloaded folder layer overrides them.
        foreach (var entry in zipEntries.Keys.Where(name => name.EndsWith(".blc", StringComparison.OrdinalIgnoreCase)).OrderBy(name => name, StringComparer.Ordinal))
        {
            var slash = entry.IndexOf('/');
            if (slash <= 0) continue;
            discoveredBlocks.Add(("StreamingAssets", "zip", entry));
        }
        foreach (var (name, path) in blocks.OrderBy(pair => pair.Key, StringComparer.Ordinal))
            discoveredBlocks.Add(("Persistent", path, Path.GetFileNameWithoutExtension(path)));
        var discoveredChunks = new List<(string, string, string)>();
        foreach (var id in chunkFiles.Keys) discoveredChunks.Add(("Persistent", id, id));
        foreach (var entry in zipEntries.Keys.Where(name => name.EndsWith(".chk", StringComparison.OrdinalIgnoreCase)))
            discoveredChunks.Add(("StreamingAssets", "zip", Path.GetFileNameWithoutExtension(entry)));
        blockList = discoveredBlocks;
        chunkList = discoveredChunks;
    }

    protected override string ChunkKey(string blockDirectory, string chunkFileStem) => chunkFileStem;

    protected override string ChunkLocation(string chunkId) => chunkId;

    protected override byte[] ReadIndex(string blockDirectory, string blockName)
    {
        if (blockDirectory == "zip") return ReadZip(blockName);
        return File.ReadAllBytes(blockDirectory);
    }

    protected override byte[] ReadChunk(string chunkId, long offset, int size)
    {
        if (chunkFiles.TryGetValue(chunkId, out var path))
        {
            using var handle = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
            if (offset < 0 || size < 0 || offset + size > handle.Length) throw new InvalidDataException("VFS range outside chunk " + chunkId);
            handle.Seek(offset, SeekOrigin.Begin);
            var data = new byte[size];
            handle.ReadExactly(data);
            return data;
        }
        foreach (var (name, entry) in zipEntries)
        {
            if (!name.EndsWith("/" + chunkId + ".chk", StringComparison.OrdinalIgnoreCase)) continue;
            if (offset < 0 || size < 0 || offset + size > entry.Size) throw new InvalidDataException("VFS range outside packaged chunk " + chunkId);
            var data = new byte[size];
            zip!.Seek(entry.DataOffset + offset, SeekOrigin.Begin);
            zip.ReadExactly(data);
            return data;
        }
        var grouped = zipEntries.Keys.FirstOrDefault(name => string.Equals(Path.GetFileNameWithoutExtension(name), chunkId, StringComparison.OrdinalIgnoreCase));
        if (grouped is not null) return ReadZipRange(grouped, offset, size);
        throw new FileNotFoundException("Missing VFS chunk " + chunkId);
    }

    private byte[] ReadZip(string name)
    {
        if (!zipEntries.TryGetValue(name, out var entry)) throw new FileNotFoundException("Missing packaged VFS file " + name);
        return ReadZipRange(name, 0, checked((int)entry.Size));
    }

    private byte[] ReadZipRange(string name, long offset, int size)
    {
        if (!zipEntries.TryGetValue(name, out var entry)) throw new FileNotFoundException("Missing packaged VFS file " + name);
        if (offset < 0 || size < 0 || offset + size > entry.Size) throw new InvalidDataException("VFS range outside packaged entry " + name);
        var data = new byte[size];
        lock (zipEntries)
        {
            zip!.Seek(entry.DataOffset + offset, SeekOrigin.Begin);
            zip.ReadExactly(data);
        }
        return data;
    }

    public override void Dispose()
    {
        zip?.Dispose();
        zip = null;
    }
}

internal sealed class AndroidVfsOverlay : VfsOverlay
{
    private readonly AndroidTarget target;
    private readonly string remote;
    private readonly Dictionary<string, string> chunkPaths = new(StringComparer.OrdinalIgnoreCase);
    private readonly HashSet<string> blocks = new(StringComparer.OrdinalIgnoreCase);

    public AndroidVfsOverlay(AndroidTarget target) : base("Android")
    {
        this.target = target;
        remote = $"/sdcard/Android/data/{target.Package}/files/VFS";
        if (!Regex.IsMatch(target.Package, @"^[a-zA-Z0-9_.]+$")) throw new ArgumentException("Invalid Android package name.");
        var script =
            $"ls -1 {Quote(remote)} 2>/dev/null; find {Quote(remote)} -type f \\( -name '*.blc' -o -name '*.chk' \\) 2>/dev/null";
        var listing = Encoding.UTF8.GetString(Exec(script));
        var entries = listing.Split('\n', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        var blcFiles = new List<string>();
        foreach (var entry in entries)
        {
            var path = entry.StartsWith(remote, StringComparison.Ordinal) ? entry : remote + "/" + entry;
            if (path.EndsWith(".blc", StringComparison.OrdinalIgnoreCase)) blcFiles.Add(path);
            else if (path.EndsWith(".chk", StringComparison.OrdinalIgnoreCase))
                chunkPaths[Path.GetFileNameWithoutExtension(path)] = path;
        }
        foreach (var path in blcFiles.OrderBy(item => item, StringComparer.Ordinal))
        {
            var block = Path.GetFileNameWithoutExtension(path);
            if (!blocks.Add(block)) continue;
            // Block directory on device is the parent of <hash>.blc.
            var directory = path[..path.LastIndexOf('/')];
            blockDirectories[block] = directory;
        }
        Console.WriteLine($"Android: {chunkPaths.Count} available game chunks; ADB {(target.Root ? "su" : "shell")}.");
        Build();
    }

    private readonly Dictionary<string, string> blockDirectories = new(StringComparer.OrdinalIgnoreCase);

    protected override void Discover(out IEnumerable<(string Layer, string BlockDirectory, string BlockName)> blocksOut,
                                    out IEnumerable<(string BlockDirectory, string BlockName, string ChunkId)> chunkFiles)
    {
        blocksOut = blockDirectories.Select(pair => ("Persistent", pair.Value, pair.Key)).ToArray();
        chunkFiles = chunkPaths.Select(pair => ("", pair.Key, pair.Key)).ToArray();
    }

    protected override string ChunkKey(string blockDirectory, string chunkFileStem) => chunkFileStem;

    protected override string ChunkLocation(string chunkId) => chunkPaths.TryGetValue(chunkId, out var path) ? path : throw new FileNotFoundException("Missing VFS chunk " + chunkId);

    protected override byte[] ReadIndex(string blockDirectory, string blockName) =>
        Exec($"cat {Quote(blockDirectory + "/" + blockName + ".blc")}");

    protected override byte[] ReadChunk(string chunkId, long offset, int size)
    {
        var path = chunkPaths.TryGetValue(chunkId, out var value) ? value : throw new FileNotFoundException("Missing VFS chunk " + chunkId);
        return Exec($"dd if={Quote(path)} bs=65536 skip={offset} count={size} iflag=skip_bytes,count_bytes 2>/dev/null");
    }

    private static string Quote(string value) => "'" + value.Replace("'", "'\\''") + "'";

    private byte[] Exec(string command)
    {
        var info = new ProcessStartInfo(target.Adb)
        {
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true
        };
        if (!string.IsNullOrWhiteSpace(target.Serial))
        {
            info.ArgumentList.Add("-s"); info.ArgumentList.Add(target.Serial);
        }
        if (target.Root)
        {
            info.ArgumentList.Add("exec-out"); info.ArgumentList.Add("su"); info.ArgumentList.Add("-c"); info.ArgumentList.Add(command);
        }
        else
        {
            info.ArgumentList.Add("exec-out"); info.ArgumentList.Add("sh"); info.ArgumentList.Add("-c"); info.ArgumentList.Add(command);
        }
        using var process = Process.Start(info) ?? throw new IOException("Cannot start ADB.");
        using var output = new MemoryStream();
        var copy = process.StandardOutput.BaseStream.CopyToAsync(output);
        var errors = process.StandardError.ReadToEndAsync();
        if (!process.WaitForExit(120000))
        {
            process.Kill(entireProcessTree: true);
            throw new TimeoutException("ADB command timed out.");
        }
        copy.GetAwaiter().GetResult();
        var stderr = errors.GetAwaiter().GetResult();
        if (process.ExitCode != 0) throw new IOException("ADB failed: " + (string.IsNullOrWhiteSpace(stderr) ? command : stderr.Trim()));
        return output.ToArray();
    }
}
