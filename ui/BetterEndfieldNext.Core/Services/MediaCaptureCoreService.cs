using System.Diagnostics;

namespace BetterEndfieldNext.Core.Services;

/// <summary>
/// WinUI-free replacement for MediaCaptureService using System.Threading.Timer
/// instead of Microsoft.UI.Xaml.DispatcherTimer.
/// </summary>
public sealed class MediaCaptureCoreService : IDisposable
{
    private readonly Timer _timer;
    private Process? _process;
    private int _disposed;

    public event Action<bool>? StateChanged;

    public bool IsRunning => _process is { HasExited: false };

    public MediaCaptureCoreService(TimeSpan? pollInterval = null)
    {
        TimeSpan interval = pollInterval ?? TimeSpan.FromSeconds(3);
        _timer = new Timer(_ => PollProcess(), null, interval, interval);
    }

    public void AttachProcess(Process process)
    {
        _process?.Dispose();
        _process = process;
        StateChanged?.Invoke(IsRunning);
    }

    public void Stop()
    {
        try
        {
            if (_process is { HasExited: false })
            {
                _process.Kill(entireProcessTree: true);
            }
        }
        catch (InvalidOperationException) { }
        catch (System.ComponentModel.Win32Exception) { }
        finally
        {
            _process?.Dispose();
            _process = null;
            StateChanged?.Invoke(false);
        }
    }

    private void PollProcess()
    {
        if (Volatile.Read(ref _disposed) != 0) return;
        if (_process is { HasExited: true })
        {
            _process.Dispose();
            _process = null;
            StateChanged?.Invoke(false);
        }
    }

    public void Dispose()
    {
        if (Interlocked.Exchange(ref _disposed, 1) != 0) return;
        _timer.Dispose();
        _process?.Dispose();
        _process = null;
    }
}
