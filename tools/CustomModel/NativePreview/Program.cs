using System.Diagnostics;
using System.Text.Json;

namespace NativePreview;

/// <summary>
/// Native-preview resource extractor used by the BEM previewer. It reads the
/// installed game directly (Windows VFS folder or an Android device through
/// ADB), rebuilds the selected character UI model and exports a self-contained
/// glTF binary for the existing offline preview page.
/// </summary>
internal static class Program
{
    private static int Main(string[] args)
    {
        try
        {
            if (args.Contains("--help") || args.Contains("-h"))
            {
                Console.WriteLine("BetterEndfield.NativePreview --export-glb <character> --output-glb <file> [--plan-cache <file>] [--game <dir> [--apk <file>] | --android --adb <adb> [--serial s] [--package p] [--adb-root]]");
                return 0;
            }
            if (args.Contains("--list"))
            {
                var temp = Directory.CreateTempSubdirectory("be-native-preview-list-").FullName;
                using var listing = Open(args, temp, out _);
                foreach (var id in listing.Characters) Console.WriteLine(id);
                try { Directory.Delete(temp, true); } catch (IOException) { }
                return 0;
            }
            string? character = Option(args, "--export-glb");
            string? output = Option(args, "--output-glb");
            if (string.IsNullOrWhiteSpace(character) || string.IsNullOrWhiteSpace(output))
            {
                string? check = Option(args, "--check");
                if (string.IsNullOrWhiteSpace(check)) throw new ArgumentException("--export-glb and --output-glb are required.");
                character = check;
            }
            var scratch = Directory.CreateTempSubdirectory("be-native-preview-").FullName;
            try
            {
                var stopwatch = Stopwatch.StartNew();
                using var source = Open(args, scratch, out _);
                Console.WriteLine($"Index loaded in {stopwatch.Elapsed.TotalSeconds:F2}s.");
                stopwatch.Restart();
                if (string.IsNullOrWhiteSpace(output))
                {
                    var preview = source.Load(character);
                    Console.WriteLine($"Scene ready in {stopwatch.Elapsed.TotalSeconds:F2}s.");
                    return 0;
                }
                var outcome = Extractor.Export(source, character, output, scratch, Console.WriteLine);
                Console.WriteLine(JsonSerializer.Serialize(new
                {
                    success = true,
                    character,
                    output = Path.GetFullPath(output),
                    bytes = outcome.Bytes,
                    nodes = outcome.Nodes,
                    meshes = outcome.Meshes,
                    textures = outcome.Textures,
                    clips = outcome.Clips,
                    warnings = outcome.Warnings
                }));
                return 0;
            }
            finally
            {
                try { Directory.Delete(scratch, true); } catch (IOException) { }
            }
        }
        catch (Exception error)
        {
            Console.Error.WriteLine(error.Message);
            return 1;
        }
    }

    private static GameFiles Open(string[] args, string work, out AndroidTarget? android)
    {
        string repository = Path.GetFullPath(Option(args, "--repo") ?? Path.Combine(AppContext.BaseDirectory, "../../.."));
        android = null;
        if (args.Contains("--android"))
        {
            string adb = Option(args, "--adb") ?? Path.Combine(repository, "tools", "android-toolchain", "sdk", "platform-tools", "adb.exe");
            android = new AndroidTarget(adb, Option(args, "--serial") ?? "", Option(args, "--package") ?? "com.hypergryph.endfield", args.Contains("--adb-root"));
        }
        else if (args.Contains("--adb"))
        {
            android = new AndroidTarget(Option(args, "--adb")!, Option(args, "--serial") ?? "", Option(args, "--package") ?? "com.hypergryph.endfield", args.Contains("--adb-root"));
        }
        string? game = android is null ? (Option(args, "--game") ?? Environment.GetEnvironmentVariable("BE_GAME_DIR") ?? FindGame()) : "";
        if (android is null && (string.IsNullOrWhiteSpace(game) || !Directory.Exists(game)))
            throw new DirectoryNotFoundException("Cannot find the installed game directory. Pass --game or set BE_GAME_DIR.");
        Directory.CreateDirectory(work);
        string? apk = Option(args, "--apk");
        VfsOverlay source = android != null ? new AndroidVfsOverlay(android)
            : !string.IsNullOrWhiteSpace(apk) ? new AndroidLayeredVfsOverlay(game!, apk)
            : new WindowsVfsOverlay(game!);
        try
        {
            return new GameFiles(work, source, Option(args, "--plan-cache"), Option(args, "--export-glb") ?? Option(args, "--check"));
        }
        catch { source.Dispose(); throw; }
    }

    private static string? FindGame()
    {
        foreach (var drive in DriveInfo.GetDrives().Where(d => d.DriveType == DriveType.Fixed))
            foreach (var name in new[] { "Arknights Endfield", "Endfield Game" })
            {
                var path = Path.Combine(drive.RootDirectory.FullName, name);
                if (Directory.Exists(Path.Combine(path, "Endfield_Data", "StreamingAssets", "VFS"))) return path;
            }
        return null;
    }

    private static string? Option(string[] args, string name)
    {
        int index = Array.IndexOf(args, name);
        if (index < 0) return null;
        if (index + 1 >= args.Length) throw new ArgumentException(name + " requires a value.");
        return args[index + 1];
    }
}
