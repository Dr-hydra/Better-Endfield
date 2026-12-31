using BetterEndfieldNext.Core.Services;
using System.Text.Json;

namespace BetterEndfieldNext.Core.Models;

internal class AssetOption
{
    public string DisplayName { get; set; } = string.Empty;

    public string Path { get; set; } = string.Empty;

    public string PathHash { get; set; } = string.Empty;
}

internal sealed class ModelOption
{
    public string Path { get; set; } = string.Empty;

    public string PathHash { get; set; } = string.Empty;

    public string BundleHash { get; set; } = string.Empty;
}

internal sealed class ActionOption : AssetOption
{
    public string Id { get; set; } = string.Empty;

    public bool NativeLoop { get; set; }

    public double? Duration { get; set; }
}

internal sealed class CharacterOption
{
    public string Id { get; set; } = string.Empty;

    public string DisplayName { get; set; } = string.Empty;

    public ModelOption Model { get; set; } = new();

    public AssetOption SitLoop { get; set; } = new();

    public AssetOption SitSpecial { get; set; } = new();

    public AssetOption SitToWalk { get; set; } = new();

    public string DefaultActionId { get; set; } = string.Empty;

    public List<ActionOption> Actions { get; set; } = [];
}

internal sealed class CharacterPresetCatalog
{
    public int SchemaVersion { get; set; }

    public List<CharacterOption> Characters { get; set; } = [];
}

// Read names without initializing the animation or combat catalogs in the WPF process.
public static class CharacterNameCatalog
{
    private static readonly GameResourceStore.Cache<IReadOnlyDictionary<string, string>> Zh =
        new(() => Load("model/character-names.json"), names => names.Count != 0);
    private static readonly GameResourceStore.Cache<IReadOnlyDictionary<string, string>> En =
        new(() => Load("model/character-names-en.json"), names => names.Count != 0);
    public static IReadOnlyDictionary<string, string> Chinese => Zh.Value;
    public static IReadOnlyDictionary<string, string> English => En.Value;

    public static void Refresh() => GameResourceStore.RefreshCore();

    private static IReadOnlyDictionary<string, string> Load(string path)
    {
        using var stream = Services.GameResourceStore.OpenCore(path);
        var names = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        if (stream is null) return names;
        try
        {
            var entries = JsonSerializer.Deserialize<Dictionary<string, string>>(stream);
            if (entries != null)
                foreach (var (id, name) in entries)
                    if (!string.IsNullOrWhiteSpace(name)) names[id] = name;
        }
        catch (Exception ex) when (ex is JsonException or IOException)
        {
            System.Diagnostics.Trace.TraceWarning($"Cannot read {path}: {ex.Message}");
        }
        return names;
    }
}

internal static class PresetOptions
{
    private static readonly GameResourceStore.Cache<IReadOnlyDictionary<string, string>> Chinese =
        new(LoadChineseCharacterNames, names => names.Count != 0);
    private static readonly GameResourceStore.Cache<IReadOnlyList<CharacterOption>> Presets =
        new(LoadCharacters, items => items.Count != 0);
    private static readonly GameResourceStore.Cache<JsonElement> Dictionary = new(LoadCombatDictionary, doc => doc.ValueKind == JsonValueKind.Object);
    private static readonly GameResourceStore.Cache<IReadOnlyDictionary<string, string>> Dungeons = new(LoadDungeonNames, names => names.Count != 0);
    private static readonly GameResourceStore.Cache<IReadOnlyDictionary<string, string>> Weapons = new(() => LoadCategoryNames("weapons"), names => names.Count != 0);
    private static readonly GameResourceStore.Cache<IReadOnlyDictionary<string, string>> Suits = new(() => LoadCategoryNames("suits"), names => names.Count != 0);
    private static readonly GameResourceStore.Cache<IReadOnlyDictionary<string, string>> Skills = new(() => LoadCategoryNames("skills"), names => names.Count != 0);
    private static readonly GameResourceStore.Cache<IReadOnlyDictionary<string, int>> Categories = new(LoadSkillCategories, map => map.Count != 0);

    public static IReadOnlyDictionary<string, string> CharacterNamesZh => Chinese.Value;
    public static IReadOnlyDictionary<string, string> CharacterNamesEn => CharacterNameCatalog.English;
    public static IReadOnlyDictionary<string, string> CharacterNames =>
        LocalizationService.Instance.IsChinese ? CharacterNamesZh : CharacterNamesEn;
    public static IReadOnlyDictionary<string, string> DungeonNames => Dungeons.Value;
    public static IReadOnlyDictionary<string, string> WeaponNames => Weapons.Value;
    public static IReadOnlyDictionary<string, string> SuitNames => Suits.Value;
    public static IReadOnlyDictionary<string, string> SkillNames => Skills.Value;
    public static IReadOnlyDictionary<string, int> SkillCategories => Categories.Value;
    public static IReadOnlyList<CharacterOption> Characters => Presets.Value;

    public static string GetCharacterName(string? characterId)
    {
        if (string.IsNullOrWhiteSpace(characterId)) return string.Empty;
        bool isZh = Services.LocalizationService.Instance.IsChinese;
        if (isZh)
        {
            if (CharacterNamesZh.TryGetValue(characterId, out string? zhName) && !string.IsNullOrWhiteSpace(zhName))
            {
                return zhName;
            }
        }
        else
        {
            if (CharacterNamesEn.TryGetValue(characterId, out string? enName) && !string.IsNullOrWhiteSpace(enName))
            {
                return enName;
            }
        }

        if (CharacterNamesZh.TryGetValue(characterId, out string? fallbackZh) && !string.IsNullOrWhiteSpace(fallbackZh))
        {
            return fallbackZh;
        }

        return characterId;
    }

    public static void RefreshCharacterDisplayNames() => Presets.Invalidate();

    public static string? FormatDungeonName(string? id, string? name)
    {
        if (!string.IsNullOrWhiteSpace(name)) return name;
        if (string.IsNullOrWhiteSpace(id)) return null;
        if (DungeonNames.TryGetValue(id, out string? mapped) && !string.IsNullOrWhiteSpace(mapped))
        {
            return mapped;
        }
        return id;
    }

    public static string TranslateSemanticStatus(string status) => status.ToLowerInvariant() switch
    {
        "verified" => "已验证",
        "candidate" => "候选",
        "excluded" => "已排除",
        "unknown" => "未知",
        "dropped" => "丢弃",
        _ => status
    };

    public static string TranslateSemanticZone(string zone) => zone.ToLowerInvariant() switch
    {
        "direct" or "direct_damage" => "直伤",
        "attack" or "atk" => "攻击力",
        "damage" or "damage_boost" or "dmg_inc" => "增伤",
        "abnormal_increase" => "异常增伤",
        "amplification" or "amp" => "增幅",
        "critical" => "暴击",
        "independent_zone" or "combo" => "独立乘区",
        "vulnerability" or "fragile" => "脆弱",
        "vulnerability_taken" or "vuln_taken" => "承伤",
        "defense" => "减防",
        "resistance" or "res" or "def_res" => "减防/减抗",
        "spell_intensity" or "intensity" or "arts_strength" => "法术强度",
        "other" => "其他",
        _ => zone
    };

    public static string NormalizeCharacterId(string value) =>
        value.ToLowerInvariant() switch
        {
            "aglina" => "chr_0013_aglina",
            "lizhiyan" => "chr_0032_lizhiyan",
            _ => value
        };

    public static string NormalizeActionId(string value) =>
        value.ToLowerInvariant() switch
        {
            "aglina_shy2_loop" => "a_actor_aglina_dialog_state_shy2_walk_loop",
            "aglina_runbye" => "a_actor_aglina_dialog_single_runbye",
            "aglina_dash_attack" => "a_actor_aglina_battle_dash_attack",
            "lizhiyan_walk_l" => "a_actor_lizhiyan_dialog_virtual_single_walk_l",
            _ => value
        };

    private static IReadOnlyList<CharacterOption> LoadCharacters()
    {
        using Stream? stream = BetterEndfieldNext.Core.Services.GameResourceStore.OpenCore("model/character-presets.json");
        if (stream is null) return [];
        CharacterPresetCatalog catalog =
            JsonSerializer.Deserialize<CharacterPresetCatalog>(stream, new JsonSerializerOptions
            {
                PropertyNameCaseInsensitive = true
            }) ?? throw new InvalidOperationException("Preset catalog is invalid.");
        if (catalog.SchemaVersion != 1 || catalog.Characters.Count == 0)
        {
            throw new InvalidOperationException(
                $"Unsupported preset catalog schema: {catalog.SchemaVersion}");
        }

        foreach (CharacterOption character in catalog.Characters)
        {
            character.DisplayName = GetCharacterName(character.Id);
        }

        return catalog.Characters;
    }

    private static JsonElement LoadCombatDictionary()
    {
        try
        {
            using var stream = GameResourceStore.OpenCore("combat/combat-dictionary.json");
            if (stream is null) return default;
            using var document = JsonDocument.Parse(stream);
            return document.RootElement.Clone();
        }
        catch (Exception ex) when (ex is JsonException or IOException)
        {
            System.Diagnostics.Trace.TraceWarning("Cannot read combat dictionary: {0}", ex.Message);
            return default;
        }
    }

    private static IReadOnlyDictionary<string, string> LoadCategoryNames(string categoryKey)
    {
        var result = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        var doc = Dictionary.Value;
        if (doc.ValueKind == JsonValueKind.Object && doc.TryGetProperty(categoryKey, out JsonElement catEl) &&
            catEl.ValueKind == JsonValueKind.Object)
        {
            foreach (JsonProperty prop in catEl.EnumerateObject())
            {
                string key = prop.Name;
                string name = string.Empty;
                if (prop.Value.ValueKind == JsonValueKind.Object &&
                    prop.Value.TryGetProperty("name", out JsonElement nameEl) && nameEl.ValueKind == JsonValueKind.String)
                {
                    name = nameEl.GetString() ?? string.Empty;
                }
                else if (prop.Value.ValueKind == JsonValueKind.String)
                {
                    name = prop.Value.GetString() ?? string.Empty;
                }
                if (!string.IsNullOrWhiteSpace(name))
                {
                    result[key] = name;
                }
            }
        }
        return result;
    }

    private static IReadOnlyDictionary<string, string> LoadChineseCharacterNames()
    {
        var names = new Dictionary<string, string>(LoadCategoryNames("characters"), StringComparer.OrdinalIgnoreCase);
        foreach (var (key, value) in CharacterNameCatalog.Chinese)
        {
            // The game dictionary gives both protagonists the same name.
            if (key is "chr_0002_endminm" or "chr_0003_endminf")
                names[key] = value;
            else
                names.TryAdd(key, value);
        }
        return names;
    }

    private static IReadOnlyDictionary<string, int> LoadSkillCategories()
    {
        var result = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
        var doc = Dictionary.Value;
        if (doc.ValueKind != JsonValueKind.Object ||
            !doc.TryGetProperty("skills", out JsonElement skills) ||
            skills.ValueKind != JsonValueKind.Object)
        {
            return result;
        }
        var categories = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase)
        {
            ["attack"] = 0,
            ["skill"] = 1,
            ["ultimate"] = 2,
            ["combo"] = 3,
            ["passive"] = 4
        };
        foreach (JsonProperty group in skills.EnumerateObject())
        {
            if (group.Value.ValueKind != JsonValueKind.Object ||
                !group.Value.TryGetProperty("category", out JsonElement categoryValue) ||
                categoryValue.ValueKind != JsonValueKind.String ||
                !categories.TryGetValue(categoryValue.GetString() ?? string.Empty,
                    out int category))
            {
                continue;
            }
            result[group.Name] = category;
            if (!group.Value.TryGetProperty("skillIds", out JsonElement skillIds) ||
                skillIds.ValueKind != JsonValueKind.Array) continue;
            foreach (JsonElement skillId in skillIds.EnumerateArray())
            {
                if (skillId.ValueKind == JsonValueKind.String &&
                    !string.IsNullOrWhiteSpace(skillId.GetString()))
                {
                    result[skillId.GetString()!] = category;
                }
            }
        }
        return result;
    }

    private static IReadOnlyDictionary<string, string> LoadDungeonNames()
    {
        var result = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        var doc = Dictionary.Value;
        if (doc.ValueKind == JsonValueKind.Object && doc.TryGetProperty("dungeons", out JsonElement dungsEl) &&
            dungsEl.ValueKind == JsonValueKind.Object)
        {
            foreach (JsonProperty prop in dungsEl.EnumerateObject())
            {
                string id = prop.Name;
                if (prop.Value.ValueKind == JsonValueKind.Object)
                {
                    string name = prop.Value.TryGetProperty("name", out JsonElement nameEl) && nameEl.ValueKind == JsonValueKind.String
                        ? (nameEl.GetString() ?? string.Empty)
                        : string.Empty;
                    string seriesName = prop.Value.TryGetProperty("seriesName", out JsonElement sEl) && sEl.ValueKind == JsonValueKind.String
                        ? (sEl.GetString() ?? string.Empty)
                        : string.Empty;

                    if (!string.IsNullOrWhiteSpace(name))
                    {
                        result[id] = !string.IsNullOrWhiteSpace(seriesName) && !name.Contains(seriesName)
                            ? $"{seriesName} · {name}"
                            : name;
                    }
                }
            }
        }
        return result;
    }
}
