using System.Text.Json;
using BetterEndfieldNext.BemTools.Cli;

bool jsonMode = args.Contains("--json", StringComparer.OrdinalIgnoreCase);
string[] filtered = args.Where(a => !string.Equals(a, "--json", StringComparison.OrdinalIgnoreCase)).ToArray();

// Double-click guard: prevent black console window from flashing and disappearing!
if (filtered.Length == 0 && !Console.IsInputRedirected)
{
    RunInteractiveGuard();
    return 0;
}

if (filtered.Length == 0 || filtered[0] is "-h" or "--help" or "help")
{
    PrintHelp(jsonMode);
    return 0;
}

try
{
    string command = filtered[0].ToLowerInvariant();
    string installRoot = AppContext.BaseDirectory;

    // Support direct drag-and-drop of a .bemproj.json onto BemTools.exe
    if (command.EndsWith(".bemproj.json", StringComparison.OrdinalIgnoreCase) && File.Exists(filtered[0]))
    {
        filtered = ["convert", filtered[0]];
        command = "convert";
    }

    switch (command)
    {
        case "convert":
        case "pack":
        case "inspect":
        case "validate":
            string output = await BemConverterRunner.RunAsync(installRoot, filtered);
            EmitSuccess(jsonMode, command, output);
            return 0;

        default:
            EmitError(jsonMode, $"Unknown command: {command}. Run 'BemTools --help' for usage.");
            return 2;
    }
}
catch (Exception ex)
{
    EmitError(jsonMode, ex.Message);
    return 1;
}

static void RunInteractiveGuard()
{
    Console.Title = "Better Endfield Next - BemTools CLI";
    Console.WriteLine("============================================================");
    Console.WriteLine("  BemTools 是面向终端与 AI Agent 的命令行工具（无图形界面）");
    Console.WriteLine("============================================================");
    Console.WriteLine();
    Console.WriteLine("常用方式：");
    Console.WriteLine("  1. 在 PowerShell / 终端中运行：BemTools --help");
    Console.WriteLine("  2. 让 AI Agent 直接调用（推荐附带 --json 获取结构化输出）");
    Console.WriteLine("  3. 或直接把 .bemproj.json 文件拖到本窗口中按回车执行转换：");
    Console.WriteLine();
    Console.Write("拖入 .bemproj.json 路径后按回车（直接回车退出）> ");

    string? line = Console.ReadLine()?.Trim().Trim('"');
    if (!string.IsNullOrWhiteSpace(line) && File.Exists(line))
    {
        try
        {
            string res = BemConverterRunner.RunAsync(AppContext.BaseDirectory, ["convert", line]).GetAwaiter().GetResult();
            Console.WriteLine(res);
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine($"执行失败: {ex.Message}");
        }
        Console.WriteLine("\n按任意键退出...");
        Console.ReadKey(intercept: true);
    }
}

static void PrintHelp(bool jsonMode)
{
    if (jsonMode)
    {
        Console.WriteLine(JsonSerializer.Serialize(
            new CliHelpDto(
                "BemTools",
                ["convert <file.bemproj.json>", "pack <args...>", "inspect <file.bem>", "validate <file.bem>"],
                ["--json", "--help"]),
            CliJsonContext.Default.CliHelpDto));
        return;
    }

    Console.WriteLine("Usage: BemTools <command> [options] [--json]");
    Console.WriteLine("Commands:");
    Console.WriteLine("  convert <project.bemproj.json>   Convert a BEM export project");
    Console.WriteLine("  pack <args...>                   Package BEM assets");
    Console.WriteLine("  inspect <file.bem>               Inspect BEM metadata & capabilities");
    Console.WriteLine("  validate <file.bem>              Validate BEM package integrity");
}

static void EmitSuccess(bool jsonMode, string command, string output)
{
    if (jsonMode)
        Console.WriteLine(JsonSerializer.Serialize(new CliSuccessDto(true, command, output), CliJsonContext.Default.CliSuccessDto));
    else
        Console.WriteLine(output);
}

static void EmitError(bool jsonMode, string message)
{
    if (jsonMode)
        Console.Error.WriteLine(JsonSerializer.Serialize(new CliErrorDto(false, message), CliJsonContext.Default.CliErrorDto));
    else
        Console.Error.WriteLine($"Error: {message}");
}
