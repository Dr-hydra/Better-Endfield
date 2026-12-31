using System.Collections.Generic;
using System.Text;

namespace BetterEndfieldNext.Core.Models;

internal sealed class WeaponAppearanceConfiguration
{
    public bool Enabled { get; set; } = false;
    public bool ReplaceWeapon { get; set; } = true;
    public string WeaponMode { get; set; } = "ink";
    public bool ReplaceCharacter { get; set; } = true;
    public string CharacterMode { get; set; } = "ink";
    public bool ReplaceEffects { get; set; } = true;
    public string EffectsMode { get; set; } = "ink";

    internal static string Mode(string? value, bool character = false) => value?.Trim().ToLowerInvariant() switch
    {
        "ink" or "1" => "ink",
        "unmask" or "unmasked" or "2" when character => "unmask",
        _ => "default"
    };

    public string ToIni()
    {
        var sb = new StringBuilder();
        sb.AppendLine("[betterendfieldnext.weapon_appearance]");
        sb.AppendLine($"enabled={(Enabled ? "true" : "false")}");
        sb.AppendLine($"replace_weapon={(ReplaceWeapon ? "true" : "false")}");
        sb.AppendLine($"weapon_mode={WeaponMode}");
        sb.AppendLine($"replace_character={(ReplaceCharacter ? "true" : "false")}");
        sb.AppendLine($"character_mode={CharacterMode}");
        sb.AppendLine($"replace_effects={(ReplaceEffects ? "true" : "false")}");
        sb.AppendLine($"effects_mode={EffectsMode}");
        sb.AppendLine();
        return sb.ToString();
    }

    public static WeaponAppearanceConfiguration FromValues(IReadOnlyDictionary<string, string> values)
    {
        static bool Flag(IReadOnlyDictionary<string, string> dict, string key, bool fallback) =>
            dict.TryGetValue(key, out var v) ? v.Trim().ToLowerInvariant() is "true" or "1" or "yes" or "on" : fallback;
        string ReadMode(string key, bool character = false) =>
            values.TryGetValue(key, out var text) ? Mode(text, character) : "ink";

        return new WeaponAppearanceConfiguration
        {
            Enabled = Flag(values, "enabled", false),
            ReplaceWeapon = Flag(values, "replace_weapon", true),
            WeaponMode = ReadMode("weapon_mode"),
            ReplaceCharacter = Flag(values, "replace_character", true),
            CharacterMode = ReadMode("character_mode", character: true),
            ReplaceEffects = Flag(values, "replace_effects", true),
            EffectsMode = ReadMode("effects_mode"),
        };
    }
}
