using System.Collections.Concurrent;

namespace BetterEndfieldNext.Core.Services;

/// <summary>
/// WinUI-free replacement for GachaIconService: resolves local icon file paths
/// so the C++ D3D11/WIC frontend can load textures directly.
/// </summary>
public static class GachaIconPathService
{
    private static readonly ConcurrentDictionary<string, string?> Cache = new(StringComparer.OrdinalIgnoreCase);

    public static string? ResolvePath(string? itemId, string? installRoot = null)
    {
        if (string.IsNullOrWhiteSpace(itemId)) return null;
        return Cache.GetOrAdd(itemId, id => FindIconPath(id, installRoot ?? AppContext.BaseDirectory));
    }

    public static void ClearCache() => Cache.Clear();

    private static string? FindIconPath(string itemId, string baseDir)
    {
        string[] candidates =
        [
            Path.Combine(baseDir, "resources", "gacha-icons", $"{itemId}.png"),
            Path.Combine(baseDir, "Assets", "gacha", $"{itemId}.png"),
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                "BetterEndfieldNext", "gacha-icons", $"{itemId}.png")
        ];
        foreach (string path in candidates)
        {
            if (File.Exists(path)) return path;
        }
        return null;
    }
}
