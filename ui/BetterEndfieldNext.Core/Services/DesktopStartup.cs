using System.Text.Json;

namespace BetterEndfieldNext.Core.Services;

/// <summary>Provides startup settings and command-line compatibility for the desktop entry point.</summary>
public static class DesktopStartup
{
    public static string SavedLanguage() => ConfigurationService.LoadAppSettings().Language;

    public static void RunIfRequested(string[] arguments)
    {
        if (arguments.Length == 1 && arguments[0] == "--check-core-resources")
        {
            try
            {
                var snapshot = GameResourceStore.Resolve("core")
                    ?? throw new InvalidDataException("Core resource pack is missing: " + GameResourceStore.Root);
                int files = 0;
                foreach (var file in snapshot.Manifest.GetProperty("files").EnumerateObject())
                {
                    snapshot.File(file.Name);
                    files++;
                }
                using Stream presets = GameResourceStore.OpenCore("model/character-presets.json")
                    ?? throw new InvalidDataException("Character presets could not be opened.");
                using var catalog = JsonDocument.Parse(presets);
                ExitCommand(0, new Dictionary<string, object?> { ["ok"] = true,
                    ["root"] = GameResourceStore.Root, ["version"] = snapshot.Version,
                    ["files"] = files, ["characters"] = catalog.RootElement.GetProperty("characters").GetArrayLength() });
            }
            catch (Exception error)
            {
                ExitCommand(4, new Dictionary<string, object?> { ["ok"] = false, ["error"] = error.Message });
            }
            return;
        }
        if (TryRunOmniMixCommand(arguments))
        {
            return;
        }
        // --uninstall-xinput-silent 是旧名，已安装版本的卸载日志里记的是它，必须继续接受。
        if (arguments.Any(argument =>
                argument.Equals("--uninstall-game-files-silent", StringComparison.OrdinalIgnoreCase) ||
                argument.Equals("--uninstall-xinput-silent", StringComparison.OrdinalIgnoreCase)))
        {
            var removed = Task.Run(async () =>
            {
                var settings = await ConfigurationService.LoadAppSettingsAsync();
                try { _ = SettingsFile.Original(settings, ConfigurationService.SettingsPath); }
                catch (IOException) { return (XInput: false, Display: false); }
                // Both deployment receipts must refer to the same saved game
                // path, even when another manager edits the profile concurrently.
                string path = settings.GameExecutablePath;
                if (string.IsNullOrWhiteSpace(path)) return (XInput: true, Display: true);
                async Task<bool> TryRemoveAsync(Func<string, string, Task> remove)
                {
                    try
                    {
                        await remove(path, RuntimePathDiscoveryService.BundledInjectorPath);
                        return true;
                    }
                    catch (Exception error) when (error is IOException or InvalidDataException or UnauthorizedAccessException
                        or InvalidOperationException or ArgumentException or JsonException)
                    {
                        return false;
                    }
                }
                return (XInput: await TryRemoveAsync(XInputDeploymentService.UninstallAsync),
                    Display: await TryRemoveAsync(OptiScalerDeploymentService.UninstallAsync));
            }).GetAwaiter().GetResult();
            bool ok = removed.XInput && removed.Display;
            ExitCommand(ok ? 0 : 4, new { ok, removed.XInput, removed.Display });
        }
    }

    private static bool TryRunOmniMixCommand(string[] arguments)
    {
        int registerIndex = Array.FindIndex(arguments, argument => argument.Equals(
            "--register-omnimix-backend", StringComparison.OrdinalIgnoreCase));
        int registerCount = arguments.Count(argument => argument.Equals(
            "--register-omnimix-backend", StringComparison.OrdinalIgnoreCase));
        int queryCount = arguments.Count(argument => argument.Equals(
            "--query-omnimix-registration", StringComparison.OrdinalIgnoreCase));
        int unregisterCount = arguments.Count(argument => argument.Equals(
            "--unregister-omnimix", StringComparison.OrdinalIgnoreCase));
        bool query = queryCount != 0;
        bool unregister = unregisterCount != 0;
        if (registerIndex < 0 && !query && !unregister)
        {
            return false;
        }

        int commandCount = registerCount + queryCount + unregisterCount;
        if (commandCount != 1)
        {
            ExitCommand(2, new { schemaVersion = 1, error = "conflicting_commands" });
            return true;
        }

        try
        {
            OmniMixRegistrationStatus status;
            if (registerIndex >= 0)
            {
                if (registerIndex + 1 >= arguments.Length ||
                    arguments[registerIndex + 1].StartsWith("--", StringComparison.Ordinal))
                {
                    ExitCommand(2, new { schemaVersion = 1, error = "path_missing" });
                    return true;
                }
                bool validShape = registerIndex == 0 &&
                    (arguments.Length == 2 ||
                        (arguments.Length == 3 && arguments[2].Equals(
                            "--silent", StringComparison.OrdinalIgnoreCase)));
                if (!validShape)
                {
                    ExitCommand(2, new { schemaVersion = 1, error = "unknown_argument" });
                    return true;
                }
                status = Task.Run(() =>
                    OmniMixRegistrationService.RegisterAsync(
                        arguments[registerIndex + 1])).GetAwaiter().GetResult();
            }
            else if (query)
            {
                bool validShape = arguments.Length == 1 ||
                    (arguments.Length == 2 && arguments[1].Equals(
                        "--silent", StringComparison.OrdinalIgnoreCase));
                if (!validShape)
                {
                    ExitCommand(2, new { schemaVersion = 1, error = "unknown_argument" });
                    return true;
                }
                status = Task.Run(
                    OmniMixRegistrationService.QueryAsync)
                    .GetAwaiter().GetResult();
            }
            else
            {
                bool validShape = arguments.Length == 1 ||
                    (arguments.Length == 2 && arguments[1].Equals(
                        "--silent", StringComparison.OrdinalIgnoreCase));
                if (!validShape)
                {
                    ExitCommand(2, new { schemaVersion = 1, error = "unknown_argument" });
                    return true;
                }
                status = Task.Run(
                    OmniMixRegistrationService.UnregisterAsync)
                    .GetAwaiter().GetResult();
            }
            ExitCommand(0, status);
        }
        catch (OmniMixRegistrationException exception)
        {
            ExitCommand(exception.ExitCode, new
            {
                schemaVersion = 1,
                error = exception.Reason,
                message = exception.Message
            });
        }
        catch (Exception exception) when (
            exception is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            ExitCommand(4, new
            {
                schemaVersion = 1,
                error = "configuration_io_failed",
                message = exception.Message
            });
        }
        catch (Exception exception)
        {
            ExitCommand(10, new
            {
                schemaVersion = 1,
                error = "internal_error",
                message = exception.Message
            });
        }
        return true;
    }

    private static void ExitCommand(int exitCode, object payload)
    {
        try
        {
            using Stream standardOutput = Console.OpenStandardOutput();
            using var writer = new StreamWriter(standardOutput) { AutoFlush = true };
            writer.WriteLine(JsonSerializer.Serialize(payload, new JsonSerializerOptions
            {
                PropertyNamingPolicy = JsonNamingPolicy.CamelCase
            }));
        }
        catch (IOException)
        {
        }
        Environment.Exit(exitCode);
    }
}
