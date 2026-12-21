using System.Diagnostics;
using BetterEndfieldNext.UI.Models;
#if !HUD_CORE
using Microsoft.UI.Xaml;
#endif

namespace BetterEndfieldNext.UI.Services;

internal sealed class MediaCaptureService : IDisposable
{
    private const string Instance = @"Local\BetterEndfieldNext.MediaCapture.V3.Instance";
#if !HUD_CORE
    private readonly DispatcherTimer timer = new() { Interval = TimeSpan.FromSeconds(3) };
#endif
    private Process? process;
    private bool enabled;
#if !HUD_CORE
    internal MediaCaptureService() => timer.Tick += (_, _) => EnsureRunning();
#endif
    internal void Configure(MediaScreenConfiguration configuration)
    {
        enabled = configuration.Enabled && configuration.Source == "window";
#if HUD_CORE
        EnsureRunning();
#else
        if (enabled) { EnsureRunning(); timer.Start(); } else timer.Stop();
#endif
    }
    private void EnsureRunning()
    {
        if (!enabled) return;
        try {
            if (process is { HasExited: false }) return;
            process?.Dispose(); process = null;
            try { using var instance = Mutex.OpenExisting(Instance); return; }
            catch (WaitHandleCannotBeOpenedException) { }
#if HUD_CORE
            string installRoot = Environment.GetEnvironmentVariable("BE_HUD_INSTALL_ROOT") is { Length: > 0 } root
                ? Path.GetFullPath(root)
                : Path.GetDirectoryName(Environment.ProcessPath) ?? AppContext.BaseDirectory;
#else
            string installRoot = AppContext.BaseDirectory;
#endif
            string executable = Path.Combine(installRoot, "runtime", "BetterEndfieldNext.MediaCapture.exe");
            if (!File.Exists(executable)) return;
            var start = new ProcessStartInfo(executable) { UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = Path.GetDirectoryName(executable)! };
            start.ArgumentList.Add("--owner"); start.ArgumentList.Add(Environment.ProcessId.ToString(System.Globalization.CultureInfo.InvariantCulture));
            process = Process.Start(start);
        } catch (Exception error) { Debug.WriteLine($"Media capture helper: {error.Message}"); }
    }
    public void Dispose()
    {
#if !HUD_CORE
        timer.Stop();
#endif
        process?.Dispose();
        process = null;
    }
}
