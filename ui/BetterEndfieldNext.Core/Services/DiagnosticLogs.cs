using System.Diagnostics;
using System.Globalization;
using System.IO.Compression;
using System.Text;
using System.Text.RegularExpressions;

namespace BetterEndfieldNext.Core.Services;

/// <summary>Managed front end and RPC service. Each process writes its own file.</summary>
public static class DiagnosticLogs
{
    private const int MaxBytes = 4 * 1024 * 1024;
    private static readonly string[] Levels = ["off", "error", "warn", "info", "debug", "trace"];
    private static readonly object PendingLock = new(), WriterLock = new();
    private static readonly Timer Timer = new(_ => Flush());
    private static readonly List<string> Pending = [];
    private static readonly HashSet<(string, string)> Recent = [];
    private static long window;
    private static int dropped;
    private static string file = "better_endfield_gui.log";
    private static string source = "manager";
    private static volatile int threshold = 3;
    public static string Folder => Path.Combine(ConfigurationService.SettingsDirectory, "logs");
    public static string ManagerLevel => Levels[threshold];

    public static void Start(bool backend)
    {
        if (backend) { source = "manager.rpc"; file = "better_endfield_rpc.log"; }
        Reload();
        Trace.Listeners.Add(new ManagedTrace());
        AppDomain.CurrentDomain.ProcessExit += (_, _) => Flush();
        try
        {
            Directory.CreateDirectory(Folder);
            foreach (var path in Versions(Path.Combine(Folder, file)))
                if (Regular(path) && File.GetLastWriteTimeUtc(path) < DateTime.UtcNow.AddDays(-7)) File.Delete(path);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
    }

    public static void Reload()
    {
        try
        {
            string ini = ConfigurationService.GetNativeConfigurationPath("");
            var settings = ConfigurationService.ReadLogging(File.Exists(ini) ? File.ReadAllText(ini) : "");
            threshold = Array.IndexOf(Levels, settings.Modules.GetValueOrDefault("manager", settings.Level));
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or DecoderFallbackException) { }
    }

    private static readonly Regex Credentials = new(
        """(?i)(\b(?:[\w-]*token|password|passwd|secret|account(?:[_-]?id)?|uid|user[_-]?id|username|phone|email|session_?id|auth(?:key)?|api[_-]?key|access_key|ticket|signature|sign)\b["']?[ \t]*[:=][ \t]*)(?:"(?:\\.|[^"\\\r\n])*"|'(?:\\.|[^'\\\r\n])*'|[^\s&,;}\]]+)""",
        RegexOptions.CultureInvariant, TimeSpan.FromMilliseconds(150));
    private static readonly Regex Header = new(
        """(?i)(\b(?:authorization|(?:set-)?cookie)\b["']?[ \t]*[:=][ \t]*)[^\r\n]*|(\bbearer\s+)[^\s&,;"']+|([\\/]Users[\\/]|/home/)[^\\/\r\n]+""",
        RegexOptions.CultureInvariant, TimeSpan.FromMilliseconds(150));

    public static string Redact(string? message)
    {
        if (string.IsNullOrEmpty(message)) return "";
        try { return Credentials.Replace(Header.Replace(message, "$1$2$3********"), "$1********"); }
        catch (RegexMatchTimeoutException) { return "[redacted]"; }
    }

    public static void Write(string level, string? message)
    {
        int severity = Array.IndexOf(Levels, level);
        if (severity <= 0 || severity > threshold || string.IsNullOrEmpty(message)) return;
        if (message.Length > 16384) message = message[..16384] + "…";
        bool immediate = severity == 1;
        lock (PendingLock)
        {
            long now = Environment.TickCount64;
            if (now - window >= 2000) { Recent.Clear(); window = now; }
            var key = (level, message);
            if (Recent.Contains(key) || Pending.Count >= 1024 && !immediate) { ++dropped; return; }
            if (Recent.Count < 64) Recent.Add(key);
            Pending.Add($"{DateTime.Now:yyyy-MM-dd HH:mm:ss.fff} [{level.ToUpperInvariant()}] [{source}] [tid={Environment.CurrentManagedThreadId}] {message}");
            if (Pending.Count == 1 && !immediate) Timer.Change(150, Timeout.Infinite);
        }
        if (immediate) Flush();
    }

    public static void Flush()
    {
        lock (WriterLock)
        {
            string[] batch;
            lock (PendingLock)
            {
                if (dropped > 0 && threshold > 0)
                    Pending.Add($"{DateTime.Now:yyyy-MM-dd HH:mm:ss.fff} [{Levels[Math.Min(3, threshold)].ToUpperInvariant()}] [{source}] [tid={Environment.CurrentManagedThreadId}] Suppressed {dropped} repeated or excess messages");
                dropped = 0;
                if (Pending.Count == 0) return;
                batch = Pending.ToArray();
                Pending.Clear();
            }
            try
            {
                Directory.CreateDirectory(Folder);
                string path = Path.Combine(Folder, file);
                var buffer = new StringBuilder();
                long bytes = File.Exists(path) ? new FileInfo(path).Length : 0;
                foreach (string line in batch)
                {
                    string text = Redact(line).ReplaceLineEndings(" ") + Environment.NewLine;
                    int length = Encoding.UTF8.GetByteCount(text);
                    if (bytes + length > MaxBytes)
                    {
                        if (buffer.Length > 0) File.AppendAllText(path, buffer.ToString());
                        buffer.Clear();
                        Rotate(path);
                        bytes = 0;
                    }
                    buffer.Append(text);
                    bytes += length;
                }
                if (buffer.Length > 0) File.AppendAllText(path, buffer.ToString());
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        }
    }

    private sealed class ManagedTrace : TraceListener
    {
        public override void Write(string? message) => DiagnosticLogs.Write("info", message);
        public override void WriteLine(string? message) => Write(message);
        public override void TraceEvent(TraceEventCache? cache, string source, TraceEventType type, int id, string? message)
            => DiagnosticLogs.Write(type switch {
                TraceEventType.Critical or TraceEventType.Error => "error", TraceEventType.Warning => "warn",
                TraceEventType.Verbose => "trace", _ => "info"
            }, message);
        public override void TraceEvent(TraceEventCache? cache, string source, TraceEventType type, int id, string? format, params object?[]? args)
            => TraceEvent(cache, source, type, id, args == null ? format : string.Format(CultureInfo.InvariantCulture, format ?? "", args));
    }

    private static void Rotate(string path)
    {
        for (int i = 3; i > 0; --i)
        {
            string older = i == 1 ? path : path + "." + (i - 1);
            if (Regular(older)) File.Move(older, path + "." + i, true);
        }
    }

    private static bool Regular(string path) =>
        File.Exists(path) && !File.GetAttributes(path).HasFlag(FileAttributes.ReparsePoint);

    private static IEnumerable<string> Versions(string path)
    {
        yield return path;
        for (int i=1; i<=3; ++i) yield return path + "." + i;
    }

    // Only fixed names owned by this application. Do not collect arbitrary
    // files, user exports, game recordings or configuration directories.
    private static IEnumerable<(string Name, string Path)> Files()
    {
        string root = ConfigurationService.SettingsDirectory;
        var folders = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            [Folder] = "logs", [root] = "legacy"
        };
        if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("BE_HUD_SETTINGS_ROOT")))
            folders.TryAdd(Path.Combine(AppContext.BaseDirectory, "logs"), "desktop");
        foreach (var (directory, section) in folders)
        {
            if (!Directory.Exists(directory) || File.GetAttributes(directory).HasFlag(FileAttributes.ReparsePoint)) continue;
            string[] names = section switch {
                "legacy" => ["combat-overlay.log", "mmd-overlay.log"],
                "desktop" => ["better_endfield_gui.log", "crash.log", "exit.log"],
                _ => ["BetterEndfieldNext.log", "better_endfield_gui.log", "better_endfield_rpc.log",
                      "combat-overlay.log", "mmd-overlay.log", "model-overlay.log", "MediaInputBridge.log", "crash.log", "exit.log"]
            };
            foreach (var name in names)
                foreach (var path in Versions(Path.Combine(directory, name)))
                    if (Regular(path)) yield return (section + "/" + Path.GetFileName(path), path);
        }
    }

    public static int Clear()
    {
        int failed = 0;
        lock (WriterLock)
        {
            lock (PendingLock) { Pending.Clear(); Recent.Clear(); dropped = 0; }
            foreach (var (_, path) in Files())
            {
                try { File.Delete(path); }
                catch (IOException)
                {
                    // An active native writer keeps an append handle open.
                    try { using var stream = new FileStream(path, FileMode.Truncate, FileAccess.Write, FileShare.ReadWrite | FileShare.Delete); }
                    catch (Exception e) when (e is IOException or UnauthorizedAccessException) { ++failed; }
                }
                catch (UnauthorizedAccessException) { ++failed; }
            }
        }
        return failed;
    }

    public static int Export(string destination)
    {
        Flush();
        string path = Path.GetFullPath(destination);
        string temp = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        int count = 0;
        try
        {
            using (var archive = ZipFile.Open(temp, ZipArchiveMode.Create))
            {
                foreach (var (name, sourceFile) in Files())
                {
                    if (StringComparer.OrdinalIgnoreCase.Equals(path, sourceFile)) throw new IOException("不能覆盖运行日志");
                    try
                    {
                        using var stream = new FileStream(sourceFile, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
                        if (stream.Length == 0) continue;
                        // Never start an export in the middle of a credential.
                        using var reader = new StreamReader(stream, Encoding.UTF8, true);
                        using var writer = new StreamWriter(archive.CreateEntry(name, CompressionLevel.Fastest).Open());
                        long remaining = MaxBytes;
                        while (remaining > 0 && reader.ReadLine() is { } line)
                        {
                            remaining -= line.Length + 1;
                            writer.WriteLine(Redact(line));
                        }
                        ++count;
                    }
                    catch (FileNotFoundException) { /* Rotation raced this snapshot. */ }
                }
            }
            if (count > 0) File.Move(temp, path, true);
            return count;
        }
        finally { if (File.Exists(temp)) File.Delete(temp); }
    }
}
