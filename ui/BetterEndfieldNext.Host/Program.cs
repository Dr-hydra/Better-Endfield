using BetterEndfieldNext.Core.Services;
using System.Diagnostics;
using BetterEndfieldNext.Host.Rpc;

string pipeName = $"BetterEndfieldNext.Core.{Environment.ProcessId}";
int? parentPid = null;
bool shared = false;
bool desktop = false;

for (int i = 0; i < args.Length; i++)
{
    if (args[i] == "--pipe" && i + 1 < args.Length) pipeName = args[++i];
    else if (args[i] == "--parent-pid" && i + 1 < args.Length && int.TryParse(args[++i], out int pid)) parentPid = pid;
    else if (args[i] == "--shared") shared = true;
    else if (args[i] == "--desktop") desktop = true;
}

if (shared)
{
    pipeName = NamedPipeRpcClient.SharedPipeName();
    parentPid = null;
}
bool manageDesktopServices = shared || desktop;
string? mutexName = manageDesktopServices ? $@"Local\{pipeName}" : null;
bool ownsEndpoint = true;
using var endpoint = mutexName is null ? null : new Mutex(false, mutexName, out ownsEndpoint);
if (!ownsEndpoint) return 0;
DiagnosticLogs.Start(backend: true);

using var cts = new CancellationTokenSource();
Console.CancelKeyPress += (_, e) => { e.Cancel = true; cts.Cancel(); };

// The UI can exit before the pipe connects, including during startup maintenance.
if (parentPid.HasValue)
{
    _ = Task.Run(async () =>
    {
        try
        {
            using Process parent = Process.GetProcessById(parentPid.Value);
            await parent.WaitForExitAsync(cts.Token);
        }
        catch (ArgumentException) { }
        catch (InvalidOperationException) { }
        catch (OperationCanceledException) { return; }
        cts.Cancel();
    });
}

// Listen immediately. Only requests that read packaged data wait for the
// bundled selection; pruning and interrupted-download cleanup run afterwards.
var resourcesReady = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
Task maintenance = manageDesktopServices ? Task.Run(async () =>
{
    try
    {
        await BetterEndfieldNext.Core.Services.DistributionService.SyncBundledCoreAsync(
            cts.Token, () => resourcesReady.TrySetResult());
    }
    catch (OperationCanceledException) when (cts.IsCancellationRequested) { }
    catch (Exception ex) { Trace.TraceError("Resource maintenance: {0}", ex.Message); }
    finally { resourcesReady.TrySetResult(); }
}) : Task.CompletedTask;

var dispatcher = new BeRpcDispatcher(() => cts.Cancel(),
    Environment.GetEnvironmentVariable("BE_HUD_INSTALL_ROOT"))
    { ResourcesReady = manageDesktopServices ? resourcesReady.Task : Task.CompletedTask };
var server = new NamedPipeRpcServer(pipeName, dispatcher);
Task mediaCapture = manageDesktopServices ? Task.Run(() => dispatcher.RunMediaCaptureAsync(cts.Token)) : Task.CompletedTask;

DiagnosticLogs.Write("info", "RPC service ready");
try
{
    await server.RunAsync(cts.Token);
}
catch (OperationCanceledException) { }
finally
{
    cts.Cancel();
    await Task.WhenAll(mediaCapture, maintenance);
}
return 0;
