namespace BetterEndfieldNext.Core.Services;

/// <summary>
/// Headless DTOs for combat history charts & breakdowns (replaces WinUI Brush/ImageSource).
/// </summary>
public sealed record CombatCategoryColor(int CategoryId, string Name, string ColorHex);

public sealed record CombatCharacterSummaryDto(
    string CharacterId,
    string DisplayName,
    string ColorHex,
    string? AvatarPath,
    double TotalDamage,
    double SharePercent,
    long Hits,
    long CriticalHits);

public sealed record CombatSessionSummaryDto(
    string SessionId,
    string DateText,
    string CharacterSummary,
    double TotalDamage,
    string Summary,
    IReadOnlyList<CombatCharacterSummaryDto> Characters);

public static class CombatPalette
{
    public static readonly string[] CharacterColorsHex =
    [
        "#43C9FF", "#FFCE52", "#FF7A67", "#AA82FF",
        "#57D99B", "#FF8BD4", "#78A7FF", "#D7DFEB"
    ];

    public static string GetCharacterColorHex(int index) =>
        CharacterColorsHex[Math.Abs(index) % CharacterColorsHex.Length];
}

// Compact history for the desktop list and its inline ranking. No raw actions or timeline.
public sealed record CombatHistoryEntry(
    string Id, string Path, DateTimeOffset StartedAt, double DurationSeconds,
    double TotalDamage, double Dps, bool UsesRdps, string? DungeonName,
    string[] Squad, CombatRankingEntry[] Characters)
{
    public Models.CombatCompleteness? Completeness { get; init; }
    public bool HasRdpsData { get; init; }
}

public sealed record CombatRankingEntry(
    string Id, string DisplayName, double Damage, ulong Hits, ulong CriticalHits, double[] DamageByCategory);
