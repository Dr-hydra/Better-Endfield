using System.Diagnostics;
using System.Text;
using System.Text.Json.Serialization;

namespace BetterEndfieldNext.BemTools.Cli;

internal sealed record CliSuccessDto(bool Ok, string Command, string Output);
internal sealed record CliErrorDto(bool Ok, string Error);

[JsonSourceGenerationOptions(
    PropertyNamingPolicy = JsonKnownNamingPolicy.CamelCase,
    DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull)]
[JsonSerializable(typeof(CliSuccessDto))]
[JsonSerializable(typeof(CliErrorDto))]
internal partial class CliJsonContext : JsonSerializerContext { }

internal static class BemConverterRunner
{
    public static string ResolveExecutable(string installRoot)
    {
        string executableRoot = Path.GetDirectoryName(Environment.ProcessPath) ?? AppContext.BaseDirectory;
        foreach (string root in new[] { installRoot, executableRoot }.Distinct(StringComparer.OrdinalIgnoreCase))
        {
            foreach (string relative in new[]
            {
                Path.Combine("tools", "BemConverter", "BetterEndfieldNext.BemConverter.exe"),
                "BetterEndfieldNext.BemConverter.exe"
            })
            {
                string tool = Path.Combine(root, relative);
                if (File.Exists(tool)) return Path.GetFullPath(tool);
            }
        }
        throw new FileNotFoundException(
            "缺少 BEM 转换工具（BetterEndfieldNext.BemConverter.exe）。请使用完整的 BEM Tools 工具包，或包含 tools/BemConverter 的 Better Endfield Next 构建。");
    }

    public static async Task<(int Code, string Output, string Error)> RunAsync(string installRoot, IEnumerable<string> args, CancellationToken token = default)
    {
        string tool = ResolveExecutable(installRoot);
        var info = new ProcessStartInfo(tool)
        {
            WorkingDirectory = Environment.CurrentDirectory,
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            StandardOutputEncoding = Encoding.UTF8,
            StandardErrorEncoding = Encoding.UTF8
        };
        foreach (string arg in args) info.ArgumentList.Add(arg);
        using var process = Process.Start(info) ?? throw new InvalidOperationException("无法启动 BEM 转换工具。");
        using var cancel = token.Register(() => { try { if (!process.HasExited) process.Kill(true); } catch (InvalidOperationException) { } });
        Task<string> stdout = process.StandardOutput.ReadToEndAsync(token);
        Task<string> stderr = process.StandardError.ReadToEndAsync(token);
        await process.WaitForExitAsync(token);
        return (process.ExitCode, await stdout, await stderr);
    }
}
