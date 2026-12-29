using System.Text;
using System.Diagnostics;
using System.Text.Json;
using BetterEndfieldNext.BemTools.Cli;

Console.OutputEncoding = Encoding.UTF8;
if (args.FirstOrDefault() == "preview")
{
    string host = Path.Combine(AppContext.BaseDirectory, "BemPreview", "preview.mjs");
    if (!File.Exists(host))
    {
        Console.Error.WriteLine("Missing BemPreview/preview.mjs. Extract the complete BEM Tools archive.");
        return 1;
    }
    var start = new ProcessStartInfo("node") { UseShellExecute = false };
    start.ArgumentList.Add(host);
    foreach (var argument in args.Skip(1)) start.ArgumentList.Add(argument);
    try
    {
        using var child = Process.Start(start) ?? throw new InvalidOperationException("Unable to start Node.js.");
        await child.WaitForExitAsync();
        return child.ExitCode;
    }
    catch (System.ComponentModel.Win32Exception)
    {
        Console.Error.WriteLine("Preview requires Node.js 18+ on PATH.");
        return 1;
    }
}
if (args.Length == 0 && !Console.IsInputRedirected && !Console.IsOutputRedirected)
{
    Console.Title = "BEM Tools";
    Console.WriteLine("BEM Tools  |  终端工具");
    Console.WriteLine("拖入 .bemproj.json 导出工程，或拖入 .bem 检查模型包。");
    Console.WriteLine("Drop a project to build or a BEM package to inspect. Press Enter to exit.");
    Console.WriteLine("BetterEndfieldNext.BemTools.exe --help");
    while (true)
    {
        Console.Write("\nBEM > ");
        string? path = Console.ReadLine()?.Trim().Trim('"');
        if (string.IsNullOrWhiteSpace(path)) return 0;
        await RunAsync([path], false);
    }
}

// compose owns --json <output-path>. Only the wrapper's --json is a flag.
bool compose = args.FirstOrDefault() == "compose";
bool json = !compose && args.Contains("--json", StringComparer.OrdinalIgnoreCase);
return await RunAsync(json ? args.Where(a => !a.Equals("--json", StringComparison.OrdinalIgnoreCase)).ToArray() : args, json);

static async Task<int> RunAsync(string[] arguments, bool json)
{
    if (arguments.Length == 0 || arguments[0] == "help") arguments = ["--help"];
    if (arguments.Length > 1 && arguments[0] == "convert" && arguments[1].EndsWith(".bemproj.json", StringComparison.OrdinalIgnoreCase))
        arguments[0] = "build";
    if (arguments.Length == 1 && !arguments[0].StartsWith('-'))
    {
        string path = arguments[0];
        if (path.EndsWith(".bemproj.json", StringComparison.OrdinalIgnoreCase)) arguments = ["build", path];
        else if (path.EndsWith(".bem", StringComparison.OrdinalIgnoreCase)) arguments = ["inspect", path];
    }
    try
    {
        var (code, output, error) = await BemConverterRunner.RunAsync(AppContext.BaseDirectory, arguments);
        if (!json)
        {
            Console.Write(output);
            if (arguments[0] == "--help")
                Console.WriteLine("\nBetterEndfieldNext.BemTools.exe preview package.bem [--game GAME_DIRECTORY]");
            Console.Error.Write(error);
        }
        else if (code == 0)
            Console.WriteLine(JsonSerializer.Serialize(new CliSuccessDto(true, arguments[0], output), CliJsonContext.Default.CliSuccessDto));
        else
            WriteError(string.IsNullOrWhiteSpace(error) ? output : error, true);
        return code;
    }
    catch (Exception error)
    {
        WriteError(error.Message, json);
        return 1;
    }
}

static void WriteError(string message, bool json) => Console.Error.WriteLine(json
    ? JsonSerializer.Serialize(new CliErrorDto(false, message), CliJsonContext.Default.CliErrorDto)
    : message);
