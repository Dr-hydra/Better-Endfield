using System.Diagnostics;
using BetterEndfieldNext.Core.Models;

namespace BetterEndfieldNext.Core.Services;

internal sealed class MediaCaptureService : IDisposable
{
    private const string Instance = @"Local\BetterEndfieldNext.MediaCapture.V3.Instance";
    private Process? process;
    private bool enabled;
    internal void Configure(MediaScreenConfiguration configuration)
    {
        enabled = configuration.Enabled && (configuration.WallScreenEnabled || configuration.DeskScreenEnabled) && configuration.Source == "window";
        EnsureRunning();
    }
    private void EnsureRunning()
    {
        if (!enabled) return;
        try {
            if (process is { HasExited: false }) return;
            process?.Dispose(); process = null;
            try { using var instance = Mutex.OpenExisting(Instance); return; }
            catch (WaitHandleCannotBeOpenedException) { }
            string installRoot = Environment.GetEnvironmentVariable("BE_HUD_INSTALL_ROOT") is { Length: > 0 } root
                ? Path.GetFullPath(root)
                : Path.GetDirectoryName(Environment.ProcessPath) ?? AppContext.BaseDirectory;
            string executable = Path.Combine(installRoot, "runtime", "BetterEndfieldNext.MediaCapture.exe");
            if (!File.Exists(executable)) return;
            var start = new ProcessStartInfo(executable) { UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = Path.GetDirectoryName(executable)! };
            start.ArgumentList.Add("--owner"); start.ArgumentList.Add(Environment.ProcessId.ToString(System.Globalization.CultureInfo.InvariantCulture));
            process = Process.Start(start);
        } catch (Exception error) { Debug.WriteLine($"Media capture helper: {error.Message}"); }
    }
    public void Dispose()
    {
        process?.Dispose();
        process = null;
    }
}
