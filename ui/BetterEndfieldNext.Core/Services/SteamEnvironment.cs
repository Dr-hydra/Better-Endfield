using System.Diagnostics;
using Microsoft.Win32;

namespace BetterEndfieldNext.Core.Services;

internal sealed class SteamRegistryCompatibilityStore : ISteamCompatibilityStore
{
    private const string Layers = @"Software\Microsoft\Windows NT\CurrentVersion\AppCompatFlags\Layers";
    public string? Read(string executable)
    {
        using var key = Registry.CurrentUser.OpenSubKey(Layers);
        return key?.GetValue(executable) as string;
    }
    public void Write(string executable, string? flags)
    {
        using var key = Registry.CurrentUser.CreateSubKey(Layers, writable: true);
        if (flags is null) key.DeleteValue(executable, throwOnMissingValue: false);
        else key.SetValue(executable, flags, RegistryValueKind.String);
    }
    public static bool MachineAdministrator(string executable)
    {
        using var key = Registry.LocalMachine.OpenSubKey(Layers);
        return SteamCompatibilityService.HasAdministrator(key?.GetValue(executable) as string);
    }
}

internal static class SteamEnvironment
{
    public static string DiscoverExecutable()
    {
        using var user = Registry.CurrentUser.OpenSubKey(@"Software\Valve\Steam");
        using var machine = Registry.LocalMachine.OpenSubKey(@"Software\WOW6432Node\Valve\Steam");
        foreach (string? root in new[] { user?.GetValue("SteamPath") as string, machine?.GetValue("InstallPath") as string,
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "Steam") })
        {
            if (root is not null && File.Exists(Path.Combine(root, "steam.exe"))) return Path.GetFullPath(Path.Combine(root, "steam.exe"));
        }
        return "";
    }

    public static IReadOnlyList<string> DiscoverLibraries(string executable) => DiscoverLibraries(executable, strict: true, out _);

    // Status screens may still display the primary library if an optional
    // VDF is unreadable. Deployment checks must see a complete inventory.
    internal static IReadOnlyList<string> DiscoverLibraries(string executable, bool strict, out bool incomplete)
    {
        incomplete = false;
        var libraries = new List<string>();
        if (!File.Exists(executable)) return libraries;
        string root = Path.GetDirectoryName(Path.GetFullPath(executable))!;
        if (Directory.Exists(Path.Combine(root, "steamapps"))) libraries.Add(root);
        string file = Path.Combine(root, "steamapps", "libraryfolders.vdf");
        if (File.Exists(file))
        {
            try
            {
                var folders = SteamKeyValues.Parse(File.ReadAllText(file)).Object("libraryfolders")
                    ?? throw new InvalidDataException("Steam library list is missing.");
                foreach (var (_, folder) in folders.Objects)
                    if (folder.String("path") is string path && Directory.Exists(Path.Combine(path, "steamapps")))
                        libraries.Add(Path.GetFullPath(path));
            }
            catch (Exception ex) when (!strict && ex is IOException or InvalidDataException or UnauthorizedAccessException or ArgumentException)
            {
                incomplete = true;
            }
        }
        return libraries.Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
    }

    public static bool IsRunning()
    {
        var processes = Process.GetProcessesByName("steam");
        try { return processes.Length > 0; }
        finally { foreach (var process in processes) process.Dispose(); }
    }

    public static uint? ActiveAccountId()
    {
        using var key = Registry.CurrentUser.OpenSubKey(@"Software\Valve\Steam\ActiveProcess");
        return key?.GetValue("ActiveUser") is int value && value != 0 ? unchecked((uint)value) : null;
    }

    public static void Launch(string executable, bool administrator, bool game)
    {
        executable = Path.GetFullPath(executable);
        if (!File.Exists(executable) || !Path.GetFileName(executable).Equals("steam.exe", StringComparison.OrdinalIgnoreCase))
            throw new SteamIntegrationException("invalid_steam_path");
        // An existing Steam instance handles the request with its current privileges.
        if (IsRunning()) administrator = false;
        Process.Start(new ProcessStartInfo(executable)
        {
            UseShellExecute = true,
            Verb = administrator ? "runas" : "open",
            Arguments = game ? "-applaunch " + SteamMetadata.EndfieldAppId : "",
            WorkingDirectory = Path.GetDirectoryName(executable)!
        });
    }
}
