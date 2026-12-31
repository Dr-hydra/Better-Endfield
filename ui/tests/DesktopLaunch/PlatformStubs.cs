namespace BetterEndfieldNext.Core.Services;

internal static class ConfigurationService
{
    public static string SettingsDirectory { get; set; } = "";
    public static string ResolveInstallRoot(string injectorPath) =>
        Path.GetDirectoryName(Path.GetDirectoryName(injectorPath))!;
}

internal static class RuntimePathDiscoveryService
{
    public static bool IsGameExecutable(string path) => File.Exists(path) &&
        Path.GetFileName(path).Equals("Endfield.exe", StringComparison.OrdinalIgnoreCase);
}

internal sealed class LocalizationService
{
    public static LocalizationService Instance { get; } = new();
    public bool IsChinese => true;
}

internal static class GameResourceStore
{
    public static object Generation { get; } = new();
    internal sealed class Cache<T>(Func<T> load)
    {
        private readonly Lazy<T> data = new(load);
        public T Value => data.Value;
    }
    public static Stream? OpenCore(string path) =>
        typeof(GameResourceStore).Assembly.GetManifestResourceStream(
            "BetterEndfieldNext.Core.Assets." + path.Replace('/', '.'));
}
