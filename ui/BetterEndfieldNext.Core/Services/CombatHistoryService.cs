using System.Text.Json;
using BetterEndfieldNext.Core.Models;

namespace BetterEndfieldNext.Core.Services;

internal static class CombatHistoryService
{
    private sealed class MutableCharacter
    {
        public double Damage;
        public ulong Hits;
        public ulong CriticalHits;
        public double[] Categories = new double[CombatRdpsCategories.Count];
    }

    private sealed class MutableTimeline
    {
        public double[] Categories = [];
        public Dictionary<string, double> Characters = new(StringComparer.OrdinalIgnoreCase);
    }

    private sealed class DerivedRecord
    {
        public List<CombatCharacterDamage> Characters { get; } = [];
        public List<CombatTimelinePoint> Timeline { get; } = [];
        public List<CombatBuffInterval> Buffs { get; } = [];
        public List<CombatStaggerInterval> Staggers { get; } = [];
        public List<CombatActionRecord> Actions { get; } = [];
        public double TotalDamage { get; set; }
        public long Hits { get; set; }
        public long CriticalHits { get; set; }
    }

    private const double RankingBarWidth = 360.0;

    internal sealed record History(IReadOnlyList<CombatSessionRecord> Records, int Unreadable, int Invalid, int Unsupported);

    // Only the runtime's completed, atomically published files may be restored.
    // If the primary directory is still unavailable the next refresh retries.
    private static int RestorePending(string directory, CancellationToken cancellationToken)
    {
        var target = new DirectoryInfo(directory);
        if (target.Name != "combat-sessions" || target.Parent is null) return 0;
        var recovery = new DirectoryInfo(Path.Combine(target.Parent.FullName, "combat-recovery"));
        if (!recovery.Exists || recovery.Attributes.HasFlag(FileAttributes.ReparsePoint)) return 0;
        int pending = 0;
        try
        {
            target.Create();
            if (target.Attributes.HasFlag(FileAttributes.ReparsePoint)) return 1;
            foreach (var file in recovery.EnumerateFiles("combat-*.json"))
            {
                cancellationToken.ThrowIfCancellationRequested();
                try
                {
                    if (file.Attributes.HasFlag(FileAttributes.ReparsePoint)) continue;
                    string path = Path.Combine(directory, file.Name);
                    if (File.Exists(path)) path = Path.ChangeExtension(path, ".recovered.json");
                    File.Move(file.FullName, path);
                }
                catch (FileNotFoundException) { } // Another reader already restored it.
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { pending++; }
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { pending++; }
        return pending;
    }

    public static History Load(string directory, bool useRdps = false, CancellationToken cancellationToken = default)
    {
        int unreadable = RestorePending(directory, cancellationToken);
        if (!Directory.Exists(directory)) return new([], unreadable, 0, 0);
        var records = new List<CombatSessionRecord>();
        int invalid = 0, unsupported = 0;
        foreach (string path in Directory.EnumerateFiles(directory, "combat-*.json"))
        {
            cancellationToken.ThrowIfCancellationRequested();
            try { records.Add(Parse(path, useRdps, summaryOnly: true)); }
            catch (NotSupportedException) { unsupported++; }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { unreadable++; }
            catch (Exception ex) when (ex is JsonException or InvalidOperationException or FormatException) { invalid++; }
        }
        return new(records.OrderByDescending(record => record.StartedAt)
            .ThenBy(record => record.FileName, StringComparer.Ordinal).ToArray(), unreadable, invalid, unsupported);
    }

    public static string CategoryName(int category, bool rdps = false)
    {
        string[] names = rdps ? CombatRdpsCategories.Names : CombatSkillCategories.Names;
        return names[Math.Clamp(category, 0, names.Length - 1)];
    }

    internal static CombatSessionRecord Parse(string path, bool useRdps, bool summaryOnly = false)
    {
        using JsonDocument document = JsonDocument.Parse(File.ReadAllText(path));
        JsonElement root = document.RootElement;
        long schemaVersion = Integer(root, "schemaVersion");
        if (schemaVersion == 0) throw new InvalidOperationException("缺少战报版本。");
        // schema 15 (2026-09-06): adds statusApply.nominalEffects, the
        // magnitude a buff is configured for, next to the measured multiplier.
        // 14 brought the per-hit ledger / contributors, the 13-category
        // contribution index and per-status stacking settings. Older schemas
        // are not read.
        if (schemaVersion != 15)
        {
            throw new NotSupportedException("仅支持 schema 15");
        }
        if (!root.TryGetProperty("battle", out JsonElement battle) ||
            battle.ValueKind != JsonValueKind.Object ||
            !root.TryGetProperty("summary", out JsonElement summary) ||
            summary.ValueKind != JsonValueKind.Object)
        {
            throw new InvalidOperationException("schema 15 结构不完整");
        }
        double duration = Number(battle, "durationSeconds");
        if (duration <= 0 || duration > TimeSpan.MaxValue.TotalSeconds)
            throw new InvalidOperationException("战斗时长无效");
        double? rdps = NullableNumber(summary, "rdps");
        bool usesRdps = useRdps && rdps.HasValue;
        DerivedRecord derived = DeriveRecord(root, usesRdps, duration, summaryOnly);
        root.TryGetProperty("completeness", out var coverage);
        var completeness = new CombatCompleteness(
            Integer(coverage, "queued"), Integer(coverage, "dropped"), Integer(coverage, "omittedDamage"),
            Integer(coverage, "omittedActions"), Integer(coverage, "omittedStatuses"), Integer(coverage, "truncatedAttribution"));
        if (completeness.OmittedDamage > 0)
        {
            derived.TotalDamage = Math.Max(derived.TotalDamage, Number(summary, "totalDamage"));
            derived.Hits = Math.Max(derived.Hits, Integer(summary, "hitCount"));
            derived.CriticalHits = Math.Max(derived.CriticalHits, Integer(summary, "criticalCount"));
        }
        if (!summaryOnly) BuildSegments(derived.Characters, usesRdps);
        JsonElement dictionary = root.TryGetProperty(
            "dictionary", out JsonElement dictionaryValue) ? dictionaryValue : default;
        string dungeonId = Text(battle, "dungeonId");
        string dungeonName = Text(battle, "dungeonName");
        string modeId = Text(battle, "modeId");
        return new CombatSessionRecord
        {
            Path = path,
            FileName = Path.GetFileName(path),
            StartedAt = ParseStartedAt(root, path),
            DurationSeconds = duration,
            TotalDamage = derived.TotalDamage,
            Dps = usesRdps ? rdps!.Value : derived.TotalDamage / duration,
            UsesRdps = usesRdps,
            HasRdpsData = rdps.HasValue,
            Completeness = completeness,
            HitCount = derived.Hits,
            CriticalCount = derived.CriticalHits,
            Characters = derived.Characters,
            Timeline = derived.Timeline,
            BuffIntervals = derived.Buffs,
            Squad = ParseSquad(root),
            StaggerIntervals = derived.Staggers,
            Actions = derived.Actions,
            DungeonId = string.IsNullOrWhiteSpace(dungeonId) ? null : dungeonId,
            DungeonName = string.IsNullOrWhiteSpace(dungeonName) ? null : dungeonName,
            ModeId = string.IsNullOrWhiteSpace(modeId) ? null : modeId,
            SemanticCatalogSchema = (int)Integer(dictionary, "schemaVersion"),
            SemanticGameVersion = Text(dictionary, "gameVersion"),
            SemanticHotfixVersion = Text(dictionary, "hotfixVersion")
        };
    }

    private static DerivedRecord DeriveRecord(
        JsonElement root, bool useRdps, double duration, bool summaryOnly)
    {
        if (!root.TryGetProperty("actions", out JsonElement actions) ||
            actions.ValueKind != JsonValueKind.Array ||
            !root.TryGetProperty("effects", out JsonElement effects) ||
            effects.ValueKind != JsonValueKind.Array)
        {
            throw new InvalidOperationException("schema 15 缺少操作或结果事件");
        }
        var result = new DerivedRecord();
        foreach (JsonElement action in summaryOnly ? Enumerable.Empty<JsonElement>() : actions.EnumerateArray())
        {
            string actorId = NormalizeCharacterId(Text(action, "actorId"));
            if (string.IsNullOrWhiteSpace(actorId)) continue;
            result.Actions.Add(new CombatActionRecord
            {
                Id = (ulong)Math.Max(0, Integer(action, "id")),
                StartTime = Number(action, "start"),
                EndTime = NullableNumber(action, "end"),
                ObservedUntil = Number(action, "observedUntil",
                    Number(action, "end", Number(action, "start"))),
                ActorId = actorId,
                ActionType = Text(action, "type"),
                SkillId = Text(action, "skillId"),
                ParentActionId = (ulong)Math.Max(0, Integer(action, "parentActionId")),
                Result = Text(action, "result")
            });
        }

        var direct = new Dictionary<string, MutableCharacter>(StringComparer.OrdinalIgnoreCase);
        var rdps = new Dictionary<string, MutableCharacter>(StringComparer.OrdinalIgnoreCase);
        var timeline = new SortedDictionary<int, MutableTimeline>();
        var openStatuses = new Dictionary<string, JsonElement>(StringComparer.Ordinal);
        foreach (JsonElement effect in effects.EnumerateArray())
        {
            string type = Text(effect, "type");
            if (type == "damage")
            {
                string actor = NormalizeCharacterId(Text(effect, "sourceId"));
                if (string.IsNullOrWhiteSpace(actor)) actor = "<unknown>";
                double amount = Math.Abs(Number(effect, "value"));
                bool critical = Boolean(effect, "critical");
                int category = Text(effect, "category") switch
                {
                    "basic_attack" => 0, "skill" => 1, "ultimate" => 2,
                    "combo" => 3, "passive" => 4, "other" => 5,
                    _ => LegacySkillCategory(effect)
                };
                result.TotalDamage += amount;
                result.Hits++;
                if (critical) result.CriticalHits++;
                MutableCharacter directCharacter = GetCharacter(direct, actor);
                AddHit(directCharacter, amount, critical);
                directCharacter.Categories[category] += amount;
                if (summaryOnly && !useRdps) continue;

                var shares = new Dictionary<(string Source, int Kind), double>();
                if (effect.TryGetProperty("rdpsShares", out JsonElement shareValues) &&
                    shareValues.ValueKind == JsonValueKind.Array)
                {
                    foreach (JsonElement share in shareValues.EnumerateArray())
                    {
                        string source = NormalizeCharacterId(Text(share, "sourceId"));
                        double fraction = Number(share, "fraction");
                        int kind = (int)Math.Clamp(Integer(share, "contributionType"),
                            0, CombatRdpsCategories.Count - 1);
                        if (string.IsNullOrWhiteSpace(source) || source == actor ||
                            fraction <= 0 || !double.IsFinite(fraction)) continue;
                        shares[(source, kind)] = shares.GetValueOrDefault((source, kind)) + fraction;
                    }
                }
                double rawTransferred = shares.Values.Sum(value => Math.Max(0, value));
                double scale = rawTransferred > 0.999999 ? 0.999999 / rawTransferred : 1;
                double transferred = Math.Min(0.999999, rawTransferred);
                double retained = amount * (1 - transferred);
                MutableCharacter rdpsAttacker = GetCharacter(rdps, actor);
                AddHit(rdpsAttacker, retained, critical);
                rdpsAttacker.Categories[0] += retained;
                foreach (var share in shares)
                {
                    double credited = amount * Math.Max(0, share.Value) * scale;
                    MutableCharacter support = GetCharacter(rdps, share.Key.Source);
                    support.Damage += credited;
                    support.Categories[share.Key.Kind] += credited;
                }

                if (summaryOnly) continue;
                int bucketIndex = (int)Math.Max(0, Math.Floor(Number(effect, "time") / 0.25));
                if (!timeline.TryGetValue(bucketIndex, out MutableTimeline? bucket))
                {
                    bucket = new MutableTimeline
                    {
                        Categories = new double[useRdps
                            ? CombatRdpsCategories.Count : CombatSkillCategories.Count]
                    };
                    timeline[bucketIndex] = bucket;
                }
                if (useRdps)
                {
                    bucket.Categories[0] += retained;
                    bucket.Characters[actor] = bucket.Characters.GetValueOrDefault(actor) + retained;
                    foreach (var share in shares)
                    {
                        double credited = amount * Math.Max(0, share.Value) * scale;
                        bucket.Categories[share.Key.Kind] += credited;
                        bucket.Characters[share.Key.Source] =
                            bucket.Characters.GetValueOrDefault(share.Key.Source) + credited;
                    }
                }
                else
                {
                    bucket.Categories[category] += amount;
                    bucket.Characters[actor] = bucket.Characters.GetValueOrDefault(actor) + amount;
                }
                continue;
            }

            if (summaryOnly) continue;
            string instanceId = Text(effect, "statusInstanceId");
            if (string.IsNullOrWhiteSpace(instanceId)) continue;
            if (type is "statusApply" or "statusRefresh")
            {
                openStatuses.TryAdd(instanceId, effect);
            }
            else if (type == "statusRemove" && openStatuses.Remove(instanceId, out JsonElement start))
            {
                AppendStatusInterval(result, start, Number(effect, "time"));
            }
        }
        foreach (JsonElement start in openStatuses.Values)
            AppendStatusInterval(result, start, duration);

        Dictionary<string, MutableCharacter> selected = useRdps ? rdps : direct;
        foreach ((string id, MutableCharacter value) in selected
            .OrderByDescending(pair => pair.Value.Damage))
        {
            result.Characters.Add(new CombatCharacterDamage
            {
                Id = id,
                DisplayName = id == "<unknown>"
                    ? (LocalizationService.Instance.IsChinese ? "未知来源" : "Unknown Source")
                    : PresetOptions.GetCharacterName(id),
                Damage = value.Damage,
                Hits = value.Hits,
                CriticalHits = value.CriticalHits,
                DamageByCategory = value.Categories.Take(useRdps
                    ? CombatRdpsCategories.Count : CombatSkillCategories.Count).ToArray()
            });
        }
        result.Timeline.AddRange(timeline.Select(pair => new CombatTimelinePoint
        {
            Time = pair.Key * 0.25,
            DamageByCategory = pair.Value.Categories,
            DamageByCharacter = pair.Value.Characters
        }));
        result.Actions.Sort((left, right) => left.StartTime.CompareTo(right.StartTime));
        result.Buffs.Sort((left, right) => left.StartTime.CompareTo(right.StartTime));
        result.Staggers.Sort((left, right) => left.StartTime.CompareTo(right.StartTime));
        if (!double.IsFinite(result.TotalDamage) || !double.IsFinite(result.TotalDamage / duration))
            throw new InvalidOperationException("战报伤害数据超出范围。");
        return result;
    }

    private static MutableCharacter GetCharacter(
        Dictionary<string, MutableCharacter> values, string id)
    {
        if (!values.TryGetValue(id, out MutableCharacter? value))
        {
            value = new MutableCharacter();
            values[id] = value;
        }
        return value;
    }

    private static void AddHit(MutableCharacter value, double damage, bool critical)
    {
        value.Damage += damage;
        value.Hits++;
        if (critical) value.CriticalHits++;
    }

    private static void AppendStatusInterval(
        DerivedRecord result, JsonElement start, double end)
    {
        double startTime = Number(start, "time");
        if (end <= startTime) return;
        string statusId = Text(start, "statusId");
        string targetId = NormalizeCharacterId(Text(start, "targetId"));
        if (Text(start, "statusKind") == "stagger")
        {
            result.Staggers.Add(new CombatStaggerInterval
            {
                TargetId = targetId,
                StartTime = startTime,
                EndTime = end,
                BuffId = statusId
            });
            return;
        }
        result.Buffs.Add(new CombatBuffInterval
        {
            StartTime = startTime,
            EndTime = end,
            BuffId = statusId,
            SourceId = NormalizeCharacterId(Text(start, "creditedActorId",
                Text(start, "sourceId"))),
            TargetId = targetId,
            TargetEntityId = Text(start, "targetEntityId"),
            OriginSkillId = Text(start, "skillId"),
            SourceEntityId = Text(start, "sourceEntityId"),
            SourceKind = Text(start, "sourceKind", "unknown"),
            SourceTemplateId = Text(start, "sourceTemplateId"),
            SourceAttribution = Text(start, "sourceAttribution", "unknown"),
            AttributionReason = Text(start, "attributionReason"),
            ContributionType = (int)Math.Clamp(Integer(start, "contributionType"),
                0, CombatRdpsCategories.Count - 1),
            EffectKind = (int)Math.Clamp(Integer(start, "effectKind"), 0, 2),
            EffectMin = Number(start, "effectMin"),
            EffectMax = Number(start, "effectMax")
        });
    }

    private static IReadOnlyList<CombatSquadMember> ParseSquad(JsonElement root)
    {
        if (!root.TryGetProperty("squad", out JsonElement squad) ||
            squad.ValueKind != JsonValueKind.Array)
        {
            return [];
        }
        var result = new List<CombatSquadMember>();
        foreach (JsonElement item in squad.EnumerateArray())
        {
            string charId = Text(item, "charId");
            if (string.IsNullOrWhiteSpace(charId)) continue;
            result.Add(new CombatSquadMember
            {
                CharId = NormalizeCharacterId(charId),
                CharInstId = Text(item, "charInstId"),
                Potential = (uint)Integer(item, "potential"),
                Level = (int)Integer(item, "level"),
                BreakStage = (int)Integer(item, "breakStage"),
                SkillGroupCount = ArrayLength(item, "skillGroups"),
                EquipSuitCount = ArrayLength(item, "equipSuits")
            });
        }
        return result;
    }

    private static void BuildSegments(
        IReadOnlyList<CombatCharacterDamage> characters, bool useRdps)
    {
        double maximum = Math.Max(1.0, characters.Count == 0
            ? 1.0
            : characters.Max(character => character.Damage));
        foreach (CombatCharacterDamage character in characters)
        {
            var segments = new List<CombatDamageSegment>();
            double typedTotal = character.DamageByCategory.Sum(value => Math.Max(0, value));
            if (typedTotal <= 0)
            {
                segments.Add(new CombatDamageSegment
                {
                    Width = RankingBarWidth * character.Damage / maximum,
                    ToolTip = $"未分类：{CombatNumberFormatter.Format(character.Damage)}"
                });
            }
            else
            {
                foreach ((double amount, int category) in character.DamageByCategory
                    .Select((amount, category) => (amount, category)))
                {
                    if (amount <= 0) continue;
                    segments.Add(new CombatDamageSegment
                    {
                        Width = RankingBarWidth * character.Damage / maximum * amount / typedTotal,
                        ToolTip = $"{CategoryName(category, useRdps)}：{CombatNumberFormatter.Format(amount)}"
                    });
                }
            }
            character.Segments = segments;
        }
    }

    private static string NormalizeCharacterId(string value)
    {
        int separator = value.LastIndexOf('_');
        return separator > 0 && value[(separator + 1)..].All(char.IsDigit)
            ? value[..separator]
            : value;
    }

    // Older schema-15 events predate category. Match the producer's precedence
    // in native/modules/combat_stats/damage_category.h, then consult the local
    // dictionary only when neither the origin id nor the runtime mask resolved it.
    private static int LegacySkillCategory(JsonElement effect)
    {
        string skill = Text(effect, "skillId");
        if (skill.Contains("_combo_skill", StringComparison.Ordinal)) return 3;
        bool attack = skill.Contains("_attack", StringComparison.Ordinal);
        if (skill.Contains("_ultimate", StringComparison.Ordinal) ||
            attack && skill.EndsWith("_ult", StringComparison.Ordinal)) return 2;
        if (skill.Contains("_talent", StringComparison.Ordinal) || skill.Contains("passive", StringComparison.Ordinal)) return 4;

        if (effect.TryGetProperty("decorateMask", out var value) &&
            value.ValueKind == JsonValueKind.Number && value.TryGetUInt64(out ulong mask))
        {
            if ((mask & (1UL << 13)) != 0) return 3; // combo
            if ((mask & (1UL << 9)) != 0) return 2;  // ultimate
            if ((mask & (1UL << 8)) != 0) return 1;  // skill
            if ((mask & (1UL << 7)) != 0) return 0;  // normal attack
            if ((mask & (1UL << 29)) != 0) return 4; // talent
        }
        if (skill.Contains("_normal_skill", StringComparison.Ordinal)) return 1;
        if (attack) return 0; // Includes _power_attack and _plunging_attack.
        return PresetOptions.SkillCategories.GetValueOrDefault(skill, 5);
    }

    private static DateTimeOffset ParseStartedAt(JsonElement root, string path)
    {
        JsonElement source = root.TryGetProperty("battle", out JsonElement battle) &&
            battle.ValueKind == JsonValueKind.Object ? battle : root;
        long seconds = Integer(source, "startedUnixSeconds");
        if (seconds > 0)
        {
            try { return DateTimeOffset.FromUnixTimeSeconds(seconds); }
            catch (ArgumentOutOfRangeException) { }
        }
        System.Text.RegularExpressions.Match match = System.Text.RegularExpressions.Regex.Match(
            Path.GetFileName(path), @"^combat-(\d+)-");
        if (match.Success && long.TryParse(match.Groups[1].Value, out seconds))
        {
            try { return DateTimeOffset.FromUnixTimeSeconds(seconds); }
            catch (ArgumentOutOfRangeException) { }
        }
        return File.GetLastWriteTime(path);
    }

    private static double Number(JsonElement element, string property, double fallback = 0) =>
        NullableNumber(element, property) ?? fallback;

    private static double? NullableNumber(JsonElement element, string property) =>
        element.ValueKind == JsonValueKind.Object &&
        element.TryGetProperty(property, out JsonElement value) &&
        value.ValueKind == JsonValueKind.Number && value.TryGetDouble(out double result) && double.IsFinite(result)
            ? result
            : null;

    private static long Integer(JsonElement element, string property) =>
        element.ValueKind == JsonValueKind.Object &&
        element.TryGetProperty(property, out JsonElement value) && value.ValueKind == JsonValueKind.Number && value.TryGetInt64(out long result)
            ? result
            : 0;

    private static string Text(
        JsonElement element, string property, string fallback = "") =>
        element.ValueKind == JsonValueKind.Object &&
        element.TryGetProperty(property, out JsonElement value) &&
        value.ValueKind == JsonValueKind.String
            ? value.GetString() ?? string.Empty
            : fallback;

    private static bool Boolean(JsonElement element, string property) =>
        element.ValueKind == JsonValueKind.Object &&
        element.TryGetProperty(property, out JsonElement value) &&
        value.ValueKind is JsonValueKind.True or JsonValueKind.False &&
        value.GetBoolean();

    private static int ArrayLength(JsonElement element, string property) =>
        element.ValueKind == JsonValueKind.Object &&
        element.TryGetProperty(property, out JsonElement value) &&
        value.ValueKind == JsonValueKind.Array
            ? value.GetArrayLength()
            : 0;

}
