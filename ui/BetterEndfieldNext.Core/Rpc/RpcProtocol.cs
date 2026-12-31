using System.Buffers.Binary;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace BetterEndfieldNext.Core.Rpc;

public sealed class RpcRequest
{
    [JsonPropertyName("jsonrpc")] public string JsonRpc { get; init; } = "2.0";
    [JsonPropertyName("id")] public JsonElement? Id { get; init; }
    [JsonPropertyName("method")] public string Method { get; init; } = "";
    [JsonPropertyName("params")] public JsonElement? Params { get; init; }

    // Long, connection-independent preparations can run while a client reads
    // settings. Confirmation plans, pagination and legacy slots stay on their session.
    public static bool IsPreparation(string method, JsonElement? parameters) =>
        method is "steam.fetchMetadata" or "steam.importMetadata" or "updates.check" or "gacha.sync" or
            "voice.importPack" or "voice.prepareCatalog" or "voice.setPackEnabled" or "voice.movePack" or "voice.removePack" ||
        method == "config.patch" && parameters is { ValueKind: JsonValueKind.Object } args &&
        args.TryGetProperty("key", out var key) && key.ValueKind == JsonValueKind.String &&
        key.GetString() is "mod.VoiceRouterEnabled" or "mod.VoiceLanguageRules";
}

public sealed class RpcError
{
    [JsonPropertyName("code")] public int Code { get; init; }
    [JsonPropertyName("message")] public string Message { get; init; } = "";
    [JsonPropertyName("data")] public JsonElement? Data { get; init; }
}

public sealed class RpcResponse
{
    [JsonPropertyName("jsonrpc")] public string JsonRpc { get; init; } = "2.0";
    [JsonPropertyName("id")] public JsonElement? Id { get; init; }
    [JsonPropertyName("result")] public JsonElement? Result { get; init; }
    [JsonPropertyName("error")] public RpcError? Error { get; init; }
}

public sealed class RpcNotification
{
    [JsonPropertyName("jsonrpc")] public string JsonRpc { get; init; } = "2.0";
    [JsonPropertyName("method")] public string Method { get; init; } = "";
    [JsonPropertyName("params")] public JsonElement? Params { get; init; }
}

[JsonSourceGenerationOptions(DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull)]
[JsonSerializable(typeof(RpcRequest))]
[JsonSerializable(typeof(RpcResponse))]
[JsonSerializable(typeof(RpcNotification))]
[JsonSerializable(typeof(RpcError))]
public partial class RpcJsonContext : JsonSerializerContext { }

public static class RpcFraming
{
    public const int MaxFrameBytes = 16 * 1024 * 1024;

    public static async Task<byte[]?> ReadFrameAsync(Stream stream, CancellationToken ct)
    {
        byte[] header = new byte[4];
        int read = await ReadExactAsync(stream, header, ct);
        if (read == 0) return null;
        if (read < 4) throw new EndOfStreamException("Truncated RPC length header.");

        int length = BinaryPrimitives.ReadInt32LittleEndian(header);
        if (length <= 0 || length > MaxFrameBytes)
            throw new InvalidDataException($"Invalid RPC frame length: {length}");

        byte[] payload = new byte[length];
        if (await ReadExactAsync(stream, payload, ct) < length)
            throw new EndOfStreamException("Truncated RPC payload.");
        return payload;
    }

    public static async Task WriteFrameAsync(Stream stream, ReadOnlyMemory<byte> payload, CancellationToken ct)
    {
        if (payload.Length is <= 0 or > MaxFrameBytes)
            throw new InvalidDataException("Invalid RPC frame length.");
        byte[] header = new byte[4];
        BinaryPrimitives.WriteInt32LittleEndian(header, payload.Length);
        await stream.WriteAsync(header, ct);
        await stream.WriteAsync(payload, ct);
        await stream.FlushAsync(ct);
    }

    private static async Task<int> ReadExactAsync(Stream stream, byte[] buffer, CancellationToken ct)
    {
        int total = 0;
        while (total < buffer.Length)
        {
            int n = await stream.ReadAsync(buffer.AsMemory(total), ct);
            if (n == 0) return total;
            total += n;
        }
        return total;
    }
}
