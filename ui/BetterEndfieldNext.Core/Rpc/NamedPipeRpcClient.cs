using System.Collections.Concurrent;
using System.Diagnostics;
using System.IO.Pipes;
using System.Security.Principal;
using System.Text.Json;

namespace BetterEndfieldNext.Core.Rpc;

public sealed class NamedPipeRpcClient : IAsyncDisposable
{
    private readonly NamedPipeClientStream _pipe;
    private readonly SemaphoreSlim _writeGate = new(1, 1);
    private readonly ConcurrentDictionary<long, TaskCompletionSource<RpcResponse>> _pending = new();
    private readonly CancellationTokenSource _lifetime = new();
    private readonly Task _reader;
    private long _nextId;

    private NamedPipeRpcClient(NamedPipeClientStream pipe)
    {
        _pipe = pipe;
        _reader = ReadResponsesAsync(_lifetime.Token);
    }

    public event Action<RpcNotification>? NotificationReceived;

    public bool IsConnected => !_lifetime.IsCancellationRequested && _pipe.IsConnected;

    public static string SharedPipeName()
    {
        using var identity = WindowsIdentity.GetCurrent();
        using var process = Process.GetCurrentProcess();
        return $"BetterEndfieldNext.Core.{identity.User!.Value}.{process.SessionId}";
    }

    public static async Task<NamedPipeRpcClient> ConnectAsync(string pipeName, CancellationToken ct = default)
    {
        var pipe = new NamedPipeClientStream(".", pipeName, PipeDirection.InOut,
            PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly, TokenImpersonationLevel.Identification);
        try
        {
            await pipe.ConnectAsync(5000, ct).ConfigureAwait(false);
            return new NamedPipeRpcClient(pipe);
        }
        catch
        {
            await pipe.DisposeAsync().ConfigureAwait(false);
            throw;
        }
    }

    public async Task<JsonElement> CallAsync(string method, JsonElement? parameters = null, CancellationToken ct = default)
    {
        long id = Interlocked.Increment(ref _nextId);
        var completion = new TaskCompletionSource<RpcResponse>(TaskCreationOptions.RunContinuationsAsynchronously);
        _pending.TryAdd(id, completion);
        try
        {
            using var waiting = CancellationTokenSource.CreateLinkedTokenSource(ct, _lifetime.Token);
            var request = new RpcRequest { Id = JsonSerializer.SerializeToElement(id), Method = method, Params = parameters };
            var bytes = JsonSerializer.SerializeToUtf8Bytes(request, RpcJsonContext.Default.RpcRequest);
            await _writeGate.WaitAsync(waiting.Token).ConfigureAwait(false);
            try
            {
                await RpcFraming.WriteFrameAsync(_pipe, bytes, _lifetime.Token).ConfigureAwait(false);
            }
            catch (IOException) { _lifetime.Cancel(); throw; }
            finally { _writeGate.Release(); }
            RpcResponse response = await completion.Task.WaitAsync(waiting.Token).ConfigureAwait(false);
            if (response.Error is { } error) throw new RpcCallException(error.Code, error.Message);
            return response.Result ?? throw new InvalidDataException("RPC response has no result.");
        }
        finally { _pending.TryRemove(id, out _); }
    }

    private async Task ReadResponsesAsync(CancellationToken ct)
    {
        try
        {
            while (await RpcFraming.ReadFrameAsync(_pipe, ct).ConfigureAwait(false) is { } bytes)
            {
                using var document = JsonDocument.Parse(bytes);
                if (document.RootElement.TryGetProperty("method", out _))
                {
                    if (document.RootElement.Deserialize(RpcJsonContext.Default.RpcNotification) is { } notification)
                        foreach (Action<RpcNotification> subscriber in NotificationReceived?.GetInvocationList() ?? [])
                        {
                            try { subscriber(notification); }
                            catch (Exception error) { Trace.TraceError(error.ToString()); }
                        }
                }
                else if (document.RootElement.Deserialize(RpcJsonContext.Default.RpcResponse) is { Id: { } id } response &&
                    id.TryGetInt64(out long requestId) && _pending.TryGetValue(requestId, out var completion))
                    completion.TrySetResult(response);
            }
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested) { }
        catch (ObjectDisposedException) when (ct.IsCancellationRequested) { }
        catch (IOException error) { Trace.TraceWarning(error.Message); }
        catch (JsonException error) { Trace.TraceWarning(error.Message); }
        finally { _lifetime.Cancel(); }
    }

    public async ValueTask DisposeAsync()
    {
        _lifetime.Cancel();
        await _pipe.DisposeAsync().ConfigureAwait(false);
        await _reader.ConfigureAwait(false);
    }
}

public sealed class RpcCallException(int code, string message) : Exception(message)
{
    public int Code { get; } = code;
}
