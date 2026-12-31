using System.IO.Pipes;
using System.Text.Json;
using System.Threading.Channels;

namespace BetterEndfieldNext.Host.Rpc;

public sealed class NamedPipeRpcServer(string pipeName, BeRpcDispatcher dispatcher)
{
    public async Task RunAsync(CancellationToken ct)
    {
        using var shutdown = CancellationTokenSource.CreateLinkedTokenSource(ct);
        CancellationToken serverToken = shutdown.Token;
        var clients = new List<Task>();
        try
        {
            while (!ct.IsCancellationRequested)
            {
                var pipe = new NamedPipeServerStream(pipeName, PipeDirection.InOut,
                    NamedPipeServerStream.MaxAllowedServerInstances, PipeTransmissionMode.Byte,
                    PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
                try
                {
                    await pipe.WaitForConnectionAsync(serverToken);
                }
                catch
                {
                    await pipe.DisposeAsync();
                    throw;
                }
                clients.RemoveAll(client => client.IsCompletedSuccessfully);
                clients.Add(ServeConnectionAsync(pipe, serverToken));
            }
        }
        finally
        {
            shutdown.Cancel();
            await Task.WhenAll(clients);
        }
    }

    private async Task ServeConnectionAsync(NamedPipeServerStream pipe, CancellationToken ct)
    {
        await using var connection = pipe;
        using var lifetime = CancellationTokenSource.CreateLinkedTokenSource(ct);
        const int capacity = 64;
        var outgoing = Channel.CreateBounded<byte[]>(capacity);
        var session = new RpcSession();

        void OnNotification(RpcNotification notification)
        {
            // Do not let a burst of download progress occupy the space needed
            // for configuration notifications and request results.
            if (notification.Method is "event.resourceProgress" or "event.progress" &&
                outgoing.Reader.CanCount && outgoing.Reader.Count >= capacity * 3 / 4) return;
            outgoing.Writer.TryWrite(JsonSerializer.SerializeToUtf8Bytes(notification,
                RpcJsonContext.Default.RpcNotification));
        }

        dispatcher.NotificationProduced += OnNotification;
        Task writer = WriteRepliesAsync();
        Task? resourceUpdate = null;
        Task? preview = null;
        Task? preparation = null;
        try
        {
            while (await RpcFraming.ReadFrameAsync(pipe, lifetime.Token) is { } frame)
            {
                RpcRequest? request;
                try
                {
                    request = JsonSerializer.Deserialize(frame, RpcJsonContext.Default.RpcRequest);
                }
                catch (JsonException)
                {
                    await SendResponseAsync(new RpcResponse
                    {
                        Error = new RpcError { Code = -32700, Message = "Invalid JSON." }
                    });
                    continue;
                }
                if (request is null || string.IsNullOrWhiteSpace(request.Method)) continue;
                // A preview uses its own connection. Keep reading it to notice window close / cancellation
                // while the native tool is loading game resources.
                if (request.Method == "model.previewPackage")
                {
                    if (preview is not null) await preview;
                    preview = DispatchAsync(request);
                    continue;
                }
                if (RpcRequest.IsPreparation(request.Method, request.Params))
                {
                    // Keep reading while a dedicated worker prepares files or
                    // waits for a response body, so disconnection cancels it.
                    if (preparation is not null) await preparation;
                    preparation = DispatchAsync(request);
                    continue;
                }
                if (request.Method is "resources.update" or "resources.check" or "resources.import" or "resources.setPinned")
                {
                    if (resourceUpdate is { IsCompleted: false })
                    {
                        if (request.Id.HasValue)
                            await SendResponseAsync(new RpcResponse
                            {
                                Id = request.Id,
                                Error = new RpcError { Code = -32000, Message = "A resource update is already running." }
                            });
                        continue;
                    }
                    if (resourceUpdate is not null) await resourceUpdate;
                    resourceUpdate = DispatchAsync(request);
                    continue;
                }
                await DispatchAsync(request);
            }
        }
        catch (IOException) { }
        catch (InvalidDataException) { }
        catch (OperationCanceledException) when (lifetime.IsCancellationRequested) { }
        finally
        {
            dispatcher.NotificationProduced -= OnNotification;
            lifetime.Cancel();
            try
            {
                await Task.WhenAll(resourceUpdate ?? Task.CompletedTask, preview ?? Task.CompletedTask,
                    preparation ?? Task.CompletedTask, writer);
            }
            catch (OperationCanceledException) when (lifetime.IsCancellationRequested) { }
        }

        async Task DispatchAsync(RpcRequest request)
        {
            RpcResponse response = await dispatcher.DispatchAsync(request, session, lifetime.Token);
            if (request.Id.HasValue) await SendResponseAsync(response);
        }

        async ValueTask SendResponseAsync(RpcResponse response)
        {
            byte[] payload = JsonSerializer.SerializeToUtf8Bytes(response, RpcJsonContext.Default.RpcResponse);
            if (payload.Length > RpcFraming.MaxFrameBytes)
                payload = JsonSerializer.SerializeToUtf8Bytes(new RpcResponse
                {
                    Id = response.Id,
                    Error = new RpcError { Code = -32000, Message = "RPC response exceeds the frame size limit." }
                }, RpcJsonContext.Default.RpcResponse);
            await outgoing.Writer.WriteAsync(payload, lifetime.Token);
        }

        async Task WriteRepliesAsync()
        {
            try
            {
                await foreach (byte[] payload in outgoing.Reader.ReadAllAsync(lifetime.Token))
                    await RpcFraming.WriteFrameAsync(pipe, payload, lifetime.Token);
            }
            catch (IOException) { }
            catch (OperationCanceledException) when (lifetime.IsCancellationRequested) { }
            finally
            {
                lifetime.Cancel();
            }
        }
    }
}
