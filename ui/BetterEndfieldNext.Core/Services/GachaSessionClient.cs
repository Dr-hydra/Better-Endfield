using System.Diagnostics;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Security.Principal;
using Microsoft.Win32.SafeHandles;
using System.Text.Json;
using BetterEndfieldNext.Core.Models;

namespace BetterEndfieldNext.Core.Services;

public sealed class GachaSessionClient
{
    [DllImport("kernel32.dll", ExactSpelling = true)]
    private static extern bool GetNamedPipeServerProcessId(SafePipeHandle pipe, out uint processId);

    private static readonly JsonSerializerOptions Options = new(JsonSerializerDefaults.Web);

    public async Task<GachaSession?> TryGetSessionAsync(CancellationToken cancellationToken = default)
    {
        string? failure = null;
        var processes = Process.GetProcessesByName("Endfield");
        try
        {
            foreach (Process process in processes)
            {
                string pipe = $"BetterEndfieldNext.Gacha.{process.Id}";
                try
                {
                    await using var client = new NamedPipeClientStream(".", pipe, PipeDirection.InOut,
                        PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly, TokenImpersonationLevel.Identification);
                    await client.ConnectAsync(250, cancellationToken);
                    if (!GetNamedPipeServerProcessId(client.SafePipeHandle, out uint serverId) || serverId != process.Id)
                    {
                        failure = "无法确认寻访管道所属的游戏进程。";
                        continue;
                    }
                    using var response = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
                    response.CancelAfter(TimeSpan.FromSeconds(3));
                    await client.WriteAsync("GET\n"u8.ToArray(), response.Token);
                    await client.FlushAsync(response.Token);
                    byte[] lengthBytes = new byte[4];
                    await client.ReadExactlyAsync(lengthBytes, response.Token);
                    int length = BitConverter.ToInt32(lengthBytes, 0);
                    if (length <= 0 || length > 32 * 1024) throw new JsonException();
                    byte[] payload = new byte[length];
                    await client.ReadExactlyAsync(payload, response.Token);
                    var session = JsonSerializer.Deserialize<GachaSession>(payload, Options);
                    if (session is { Ready: true, Token.Length: > 0 }) return session;
                }
                catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
                {
                    failure = "寻访会话响应超时，请重新打开游戏内寻访记录页。";
                }
                catch (TimeoutException) { failure ??= "寻访管道尚未就绪，请稍后重试。"; }
                catch (UnauthorizedAccessException) { failure = "无法访问游戏内寻访管道。"; }
                catch (IOException) { failure = "寻访会话连接中断，请稍后重试。"; }
                catch (JsonException) { failure = "寻访会话响应无效，请重新打开游戏内寻访记录页。"; }
            }
        }
        finally
        {
            foreach (var process in processes) process.Dispose();
        }
        cancellationToken.ThrowIfCancellationRequested();
        if (failure is not null) throw new InvalidOperationException(failure);
        return null;
    }
}
