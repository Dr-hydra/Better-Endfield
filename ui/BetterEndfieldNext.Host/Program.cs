using System.Diagnostics;
using BetterEndfieldNext.Host.Rpc;

string pipeName = $"BetterEndfieldNext.Core.{Environment.ProcessId}";
int? parentPid = null;
bool shared = false;

for (int i = 0; i < args.Length; i++)
{
    if (args[i] == "--pipe" && i + 1 < args.Length) pipeName = args[++i];
    else if (args[i] == "--parent-pid" && i + 1 < args.Length && int.TryParse(args[++i], out int pid)) parentPid = pid;
    else if (args[i] == "--shared") shared = true;
}

string? mutexName = null;
if (shared)
{
    pipeName = NamedPipeRpcClient.SharedPipeName();
    mutexName = $@"Local\{pipeName}";
    parentPid = null;
}
bool ownsEndpoint = true;
using var endpoint = mutexName is null ? null : new Mutex(false, mutexName, out ownsEndpoint);
if (!ownsEndpoint) return 0;

using var cts = new CancellationTokenSource();
Console.CancelKeyPress += (_, e) => { e.Cancel = true; cts.Cancel(); };

// Backup lifecycle guard alongside Windows Job Object from C++ frontend.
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
        catch (OperationCanceledException) { return; }
        cts.Cancel();
    });
}

// Local cleanup also runs when the user has disabled online update checks.
if (shared)
{
    try { await BetterEndfieldNext.Core.Services.DistributionService.SyncBundledCoreAsync(cts.Token); }
    catch (Exception ex) { Console.Error.WriteLine($"[BetterEndfieldNext.Host] Resource maintenance: {ex.Message}"); }
}

var dispatcher = new BeRpcDispatcher(() => cts.Cancel(),
    Environment.GetEnvironmentVariable("BE_HUD_INSTALL_ROOT"));
var server = new NamedPipeRpcServer(pipeName, dispatcher);
Task mediaCapture = shared ? dispatcher.RunMediaCaptureAsync(cts.Token) : Task.CompletedTask;

Console.Error.WriteLine($"[BetterEndfieldNext.Host] Listening on pipe: \\\\.\\pipe\\{pipeName}");
try
{
    await server.RunAsync(cts.Token);
}
catch (OperationCanceledException) { }
finally
{
    cts.Cancel();
    await mediaCapture;
}
return 0;
