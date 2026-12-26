using System.Diagnostics;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace BetterEndfieldNext.Core.Services;

internal sealed class BemAppearance
{
    public string Id { get; init; } = "";
    public string Name { get; init; } = "";
    public string Description { get; init; } = "";
    public override string ToString() => Name;
}

internal sealed class BemOptionChoice
{
    public string Id { get; init; } = "";
    public string Name { get; init; } = "";
    public override string ToString() => Name;
}

internal sealed class BemOptionGroup
{
    public string Id { get; init; } = "";
    public string Name { get; init; } = "";
    public string Default { get; init; } = "";
    public List<BemOptionChoice> Choices { get; init; } = [];
    public JsonElement? AvailableWhen { get; init; }
    public IReadOnlyList<BemComponentBinding> RelatedComponents { get; init; } = [];
}

// Wire values use fixed ticks so both platforms serialize exactly the same weight.
internal sealed class BemParameterGroup
{
    public string Id { get; init; } = "";
    public string Name { get; init; } = "";
    public uint Min { get; init; }
    public uint Max { get; init; }
    public uint Default { get; init; }
    public uint Neutral { get; init; }
    public uint Step { get; init; }
    public JsonElement? AvailableWhen { get; init; }
    public bool Accepts(uint value) => value >= Min && value <= Max && (value - Min) % Step == 0;
    public uint Snap(double value) => (uint)Math.Clamp(Min + Math.Round((value - Min) / Step) * Step, Min, Max);
}

// One section 13 driver, as the GUI needs it: the id is the key the hotkey
// table and the overlay controls use, the name is the row title.
internal sealed class BemDriverInfo
{
    public string Id { get; init; } = "";
    public string Name { get; init; } = "";
    public bool Once { get; init; }
}

/// <summary>Section 15: the game version a package was built against, per platform.</summary>
internal sealed class BemGameBaseline
{
    public string Windows { get; init; } = "";
    public string Android { get; init; } = "";
    public int Hotfix { get; init; }
    public override string ToString() => $"{Windows} / {Android} / hf{Hotfix}";
}

internal sealed class BemPackage
{
    public bool HasPanelAssets { get; init; }
    public bool HasPreview { get; init; }
    public bool HasAuthorPage { get; init; }
    public string Id { get; init; } = "";
    public string Name { get; init; } = "";
    public string Author { get; init; } = "";
    public string Version { get; init; } = "";
    // Provenance copied from the catalog batch this package was built from.
    public string Revision { get; init; } = "";
    // Null when the package predates section 15 or declares nothing at all.
    public BemGameBaseline? GameBaseline { get; init; }
    public string Character { get; init; } = "";
    public string TargetKind { get; init; } = "character";
    public string TargetId => Character;
    public string TargetKey => TargetKind + ":" + TargetId;
    public ushort FormatMajor { get; init; } = 1;
    public ushort FormatMinor { get; init; }
    internal bool PreparePrefab { get; init; }
    internal bool HasPrefabPhysics { get; init; }
    internal string[] PrefabReferences { get; init; } = [];
    internal bool CanStack { get; init; }
    public bool IsAttachment { get; init; }
    public bool HasGlobalScope { get; init; }
    public bool StackPaused { get; internal set; }
    public IReadOnlySet<string> ResourceKeys { get; init; } = new HashSet<string>(StringComparer.Ordinal);
    private bool LegacyRoots => FormatMajor == 1 && FormatMinor < 4;
    public bool SupportsCurrentPlatform => LegacyRoots || ResourceKeys.Any(key => key.StartsWith("windows-x64:", StringComparison.Ordinal));
    public bool ConflictsWith(BemPackage other)
    {
        if (Id.Length > 0 && Id == other.Id) return true;
        // Pausing automatic stacking keeps the enabled choices. Only the primary package runs.
        if (CanStack && other.CanStack && TargetKey == other.TargetKey && (IsAttachment || other.IsAttachment)) return false;
        return (LegacyRoots && other.LegacyRoots && TargetKey == other.TargetKey) ||
            (ResourceKeys.Count > 0 && other.ResourceKeys.Count > 0 ? ResourceKeys.Any(key => key.StartsWith("windows-x64:", StringComparison.Ordinal) && other.ResourceKeys.Contains(key)) : TargetKey == other.TargetKey);
    }
    // Mutable: normalization renames a package on disk and the service has to
    // carry the new path forward without rebuilding the whole library.
    public string File { get; set; } = "";
    public long Size { get; init; }
    internal string FileGeneration { get; init; } = "";
    public string DefaultAppearance { get; init; } = "";
    public List<BemAppearance> Appearances { get; init; } = [];
    public bool Enabled { get; set; }
    public string SelectedAppearance { get; set; } = "";
    public bool IsComposable { get; init; }
    public List<BemOptionGroup> OptionGroups { get; init; } = [];
    public IReadOnlyList<BemComponentBinding> Components { get; init; } = [];
    public List<JsonElement> SelectionConstraints { get; init; } = [];
    public Dictionary<string, string> SelectedOptions { get; } = new(StringComparer.Ordinal);
    public List<BemParameterGroup> Parameters { get; init; } = [];
    public List<BemDriverInfo> Drivers { get; init; } = [];
    public Dictionary<string, uint> SelectedParameters { get; } = new(StringComparer.Ordinal);
    // Section 13 desktop hotkeys, keyed by driver id. An empty string means the
    // driver is deliberately unbound, which is the documented default.
    public Dictionary<string, string> DriverHotkeys { get; } = new(StringComparer.Ordinal);
    // Which other driver, if any, already owns `key`. Kept here (not in the
    // view) so it is unit-testable: a null-reference in this check once threw
    // before the save ran, so every binding was silently discarded on restart.
    public string? DriverHotkeyClash(string driverId, string key)
    {
        foreach (var pair in DriverHotkeys)
            if (pair.Key != driverId &&
                pair.Value.Equals(key, StringComparison.OrdinalIgnoreCase))
                return pair.Key;
        return null;
    }
    public string EncodedDriverHotkeys() =>
        DriverHotkeys.Count == 0 ? "" :
        string.Join("&", Drivers.Select(d => d.Id + ":" + DriverHotkeys.GetValueOrDefault(d.Id, "")));
    // Kept separately from runtime selection, so downgrading then upgrading a package
    // does not lose sliders which are temporarily absent from its metadata.
    private readonly Dictionary<string, uint> _rememberedParameters = new(StringComparer.Ordinal);

    public bool ParameterAvailable(BemParameterGroup parameter) => parameter.AvailableWhen is null || Evaluate(parameter.AvailableWhen.Value, EffectiveOptions());
    public string EncodedParameters() => string.Join("&", Parameters.Select(p => p.Id + ":" + SelectedParameters[p.Id]));
    public string RememberedParameters()
    {
        foreach (var item in SelectedParameters) _rememberedParameters[item.Key] = item.Value;
        return string.Join("&", _rememberedParameters.Select(p => p.Key + ":" + p.Value));
    }
    public bool RestoreParameters(string saved)
    {
        _rememberedParameters.Clear(); SelectedParameters.Clear();
        foreach (string pair in saved.Split('&', StringSplitOptions.RemoveEmptyEntries))
        {
            string[] parts = pair.Split(':');
            if (parts.Length != 2 || !Regex.IsMatch(parts[0], @"\A[A-Za-z0-9][A-Za-z0-9_.-]{0,95}\z") ||
                !Regex.IsMatch(parts[1], @"\A[0-9]+\z") || !uint.TryParse(parts[1], out uint tick) || tick > 1000 ||
                !_rememberedParameters.TryAdd(parts[0], tick)) throw new InvalidDataException(BemText.Get("BEM 滑条设置不合法。"));
        }
        bool repaired = false;
        foreach (var parameter in Parameters)
        {
            uint value = _rememberedParameters.GetValueOrDefault(parameter.Id, parameter.Default);
            if (!parameter.Accepts(value)) { value = parameter.Default; repaired = true; }
            SelectedParameters[parameter.Id] = value;
        }
        return repaired;
    }

    public Dictionary<string, string> EffectiveOptions()
    {
        var active = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var group in OptionGroups)
            if (group.AvailableWhen is null || Evaluate(group.AvailableWhen.Value, active))
                active[group.Id] = SelectedOptions[group.Id];
        return active;
    }

    // Hotkeys are validated against the drivers this package actually declares:
    // a stale id from a previous version of the package is dropped rather than
    // silently kept, and a duplicate key is a configuration error.
    public bool RestoreDriverHotkeys(string saved)
    {
        DriverHotkeys.Clear();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        bool repaired = false;
        foreach (string pair in saved.Split('&', StringSplitOptions.RemoveEmptyEntries))
        {
            int split = pair.IndexOf(':');
            if (split <= 0) { repaired = true; continue; }
            string id = pair[..split], key = pair[(split + 1)..].Trim();
            if (!Drivers.Any(d => d.Id == id)) { repaired = true; continue; }
            if (key.Length == 0 || key == "NONE") continue;
            if (!HotkeyService.TryNormalize(key, out string normalized) || normalized == "NONE")
            { repaired = true; continue; }
            if (!seen.Add(normalized)) { repaired = true; continue; }
            DriverHotkeys[id] = normalized;
        }
        return repaired;
    }

    public bool OptionsValid() => SelectionConstraints.All(rule => Evaluate(rule, EffectiveOptions()));

    private static bool Evaluate(JsonElement condition, IReadOnlyDictionary<string, string> active)
    {
        if (condition.ValueKind is JsonValueKind.True or JsonValueKind.False) return condition.GetBoolean();
        if (condition.TryGetProperty("eq", out var eq))
            return active.TryGetValue(eq[0].GetString() ?? "", out string? value) && value == eq[1].GetString();
        if (condition.TryGetProperty("all", out var all)) return all.EnumerateArray().All(child => Evaluate(child, active));
        if (condition.TryGetProperty("any", out var any)) return any.EnumerateArray().Any(child => Evaluate(child, active));
        if (condition.TryGetProperty("not", out var negated)) return !Evaluate(negated, active);
        throw new InvalidDataException(BemText.Get("BEM 选项条件不合法。"));
    }

    public string EncodedOptions() => string.Join("&", OptionGroups.Select(g => g.Id + ":" + SelectedOptions[g.Id]));

    public void RestoreOptions(string saved)
    {
        var parsed = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (string pair in saved.Split('&', StringSplitOptions.RemoveEmptyEntries))
        {
            string[] parts = pair.Split(':');
            if (parts.Length != 2 || !parsed.TryAdd(parts[0], parts[1])) throw new InvalidDataException(BemText.Get("BEM 选项设置不合法。"));
        }
        if (parsed.Keys.Any(id => OptionGroups.All(group => group.Id != id))) throw new InvalidDataException(BemText.Get("BEM 选项组已移除。"));
        foreach (var group in OptionGroups)
        {
            string choice = parsed.GetValueOrDefault(group.Id, group.Default);
            if (group.Choices.All(item => item.Id != choice)) throw new InvalidDataException(BemText.Get("BEM 选项值已移除。"));
            SelectedOptions[group.Id] = choice;
        }
        if (!OptionsValid()) throw new InvalidDataException(BemText.Get("BEM 选项组合不可达。"));
    }
}

internal sealed class BemPackageService
{
    public string Root { get; } = Path.Combine(ConfigurationService.SettingsDirectory, "catalog", "custom-model");
    private string LegacyPackageDirectory => Path.Combine(Root, "packages");
    // Packages live beside the program when its directory is writable; settings stay in the profile.
    public string PackageDirectory { get; private set; } = Path.Combine(ConfigurationService.SettingsDirectory, "catalog", "custom-model", "packages");
    public List<BemPackage> Packages { get; } = [];
    private static IOrderedEnumerable<BemPackage> ByName(IEnumerable<BemPackage> packages) =>
        packages.OrderBy(p => p.Name).ThenBy(p => p.Id, StringComparer.Ordinal);
    internal IEnumerable<BemPackage> LibraryOrder => ByName(Packages);
    private readonly List<Func<string>> _notices = [];
    public IReadOnlyList<string> Notices => _notices.Select(notice => notice())
        .Concat(Packages.Select(BemPrefabCache.Notice).OfType<string>()).ToArray();
    public bool StandaloneLod { get; set; }
    public bool SkipValidation { get; set; }
    public bool ForceApply { get; set; }
    public bool HotSwitch { get; set; }
    public bool AutoStack { get; set; } = true;
    public bool CloneSupport { get; set; }
    public bool ReleaseRetiredResources { get; set; }
    public bool FastLoading { get; set; } = true;
    // The existing native key describes the opposite policy. Keep explicit
    // settings from older installations and expose the actual action in the UI.
    public bool SplitUpload { get => !FastLoading; set => FastLoading = !value; }
    public bool ModelOverlayEnabled { get; set; } = true;
    public bool ModelOverlayVisible { get; set; }
    public string ModelOverlayHotkey { get; set; } = "PLUS";
    public int ProbeLevel { get; set; }
    public string ProbeHotkey { get; set; } = "CTRL+SHIFT+F9";
    public bool EffectiveLod => StandaloneLod || Packages.Any(p => p.Enabled);
    public bool IsSaving => _gate.CurrentCount == 0;
    private readonly SemaphoreSlim _gate = new(1, 1);
    private Dictionary<string, Dictionary<string, string>> _settings = new(StringComparer.Ordinal);
    private Dictionary<string, Dictionary<string, string>> _baseline = new(StringComparer.Ordinal);
    private (long Ticks, long Size) _settingsStamp;
    private string _installRoot = AppContext.BaseDirectory;

    private (long Ticks, long Size) SettingsStamp()
    {
        var file = new FileInfo(Path.Combine(Root, "runtime.ini"));
        return file.Exists ? (file.LastWriteTimeUtc.Ticks, file.Length) : (0, 0);
    }
    public bool HasExternalChanges() => SettingsStamp() != _settingsStamp;

    private static int ParseProbeLevel(string? value) => value switch { "1" => 1, "2" => 2, "3" => 3, _ => 0 };

    private void ApplyCommonSettings(Dictionary<string, Dictionary<string, string>> settings)
    {
        settings.TryGetValue("CustomModel", out var common);
        StandaloneLod = common?.GetValueOrDefault("standalone_lod") is "true" or "1";
        SkipValidation = common?.GetValueOrDefault("skip_validation") is "true" or "1";
        ForceApply = common?.GetValueOrDefault("force_apply") is "true" or "1";
        HotSwitch = common?.GetValueOrDefault("hot_switch") is "true" or "1";
        AutoStack = common?.GetValueOrDefault("auto_stack") is not ("false" or "0");
        CloneSupport = common?.GetValueOrDefault("clone_support") is "true" or "1";
        ReleaseRetiredResources = common?.GetValueOrDefault("release_retired_resources") is "true" or "1";
        SplitUpload = common?.GetValueOrDefault("fast_loading") is "false" or "0";
        ProbeLevel = ParseProbeLevel(common?.GetValueOrDefault("probe_level"));
        ProbeHotkey = HotkeyService.TryNormalize(common?.GetValueOrDefault("probe_hotkey"), out string probeKey)
            ? probeKey : "CTRL+SHIFT+F9";
        ModelOverlayEnabled = common?.GetValueOrDefault("overlay_enabled", "true") is "true" or "1" || common == null;
        ModelOverlayVisible = common?.GetValueOrDefault("overlay_visible") is "true" or "1";
        ModelOverlayHotkey = HotkeyService.TryNormalize(common?.GetValueOrDefault("overlay_hotkey", "PLUS"), out string hotkey)
            ? hotkey : "PLUS";
    }

    private static string StableId(JsonElement e, string key)
    {
        string value = e.GetProperty(key).GetString() ?? "";
        if (!Regex.IsMatch(value, @"\A[A-Za-z0-9][A-Za-z0-9_.-]{0,95}\z"))
            throw new InvalidDataException(BemText.Format("BEM: 无效的 {0}", key));
        return value;
    }

    private static (string Kind, string Id, HashSet<string> Resources) ReadTarget(JsonElement target, bool useDefaults)
    {
        var keys = new HashSet<string>(StringComparer.Ordinal);
        // The target structure decides the contract, not the header version:
        // 1.5 extends 1.3, so a 1.5 package may still use the legacy roots.
        if (!target.TryGetProperty("resources", out _))
        {
            if (target.TryGetProperty("kind", out _) || target.TryGetProperty("id", out _))
                throw new InvalidDataException(BemText.Get("BEM 资源目标不合法。"));
            string id = StableId(target, "character_id");
            foreach (string platform in new[] { "windows-x64", "android-arm64" })
                foreach (string field in new[] { "world_resource", "ui_resource" })
                    keys.Add(platform + ":" + (useDefaults && !target.TryGetProperty(field, out _)
                        ? id + (field == "world_resource" ? "_postmodel" : "_uimodel") : StableId(target, field)));
            if (keys.Count != 4) throw new InvalidDataException(BemText.Get("BEM 资源目标不合法。"));
            return ("character", id, keys);
        }
        string kind = target.GetProperty("kind").GetString() ?? "";
        if (kind is not ("character" or "weapon") &&
            (!useDefaults || kind is not ("npc" or "enemy" or "object" or "scene" or "effect")))
            throw new InvalidDataException(BemText.Get("BEM 目标类别不合法。"));
        string owner = StableId(target, "id");
        var resources = target.GetProperty("resources");
        if (resources.ValueKind != JsonValueKind.Array || resources.GetArrayLength() < 1)
            throw new InvalidDataException(BemText.Get("BEM 资源目标不合法。"));
        var ids = new HashSet<string>(StringComparer.Ordinal);
        var paths = new HashSet<string>(StringComparer.Ordinal);
        foreach (var resource in resources.EnumerateArray())
        {
            string id = StableId(resource, "id"), name = StableId(resource, "name");
            string path = resource.GetProperty("asset_path").GetString() ?? "";
            int lod = resource.GetProperty("lod").GetInt32();
            if (!ids.Add(id) || name != name.ToLowerInvariant() || lod is < 0 or > 3 || !path.StartsWith("assets/", StringComparison.Ordinal) ||
                !path.EndsWith(".prefab", StringComparison.Ordinal) || path.Contains('\\') || path.Contains(':') ||
                path != path.ToLowerInvariant() || Encoding.UTF8.GetByteCount(path) > 1024 || Path.GetFileNameWithoutExtension(path) != name ||
                path.Any(char.IsControl) || path.Split('/').Any(part => part is "" or "." or ".."))
                throw new InvalidDataException(BemText.Get("BEM 资源目标不合法。"));
            var platforms = resource.GetProperty("platforms");
            if (platforms.ValueKind != JsonValueKind.Array || platforms.GetArrayLength() is < 1 or > 2)
                throw new InvalidDataException(BemText.Get("BEM 资源目标不合法。"));
            foreach (var value in platforms.EnumerateArray())
            {
                string platform = value.GetString() ?? "";
                if (platform is not ("windows-x64" or "android-arm64") || !keys.Add(platform + ":" + name) || !paths.Add(platform + ":" + path))
                    throw new InvalidDataException(BemText.Get("BEM 资源目标不合法。"));
            }
        }
        return (kind, owner, keys);
    }

    /// <summary>
    /// Section 15 baseline. A malformed or partial field reads as absent: the
    /// runtime ignores the field, so the GUI must never refuse a package over it.
    /// </summary>
    private static BemGameBaseline? ReadGameBaseline(JsonElement manifest)
    {
        if (!manifest.TryGetProperty("game_baseline", out var baseline) || baseline.ValueKind != JsonValueKind.Object ||
            baseline.EnumerateObject().Count() != 3)
            return null;
        string windows = baseline.TryGetProperty("windows-x64", out var w) && w.ValueKind == JsonValueKind.String ? w.GetString() ?? "" : "";
        string android = baseline.TryGetProperty("android-arm64", out var a) && a.ValueKind == JsonValueKind.String ? a.GetString() ?? "" : "";
        int hotfix = -1;
        if (baseline.TryGetProperty("hotfix", out var h))
            hotfix = h.ValueKind switch
            {
                JsonValueKind.Number when h.TryGetInt32(out int value) => value,
                JsonValueKind.String when h.GetString() is { Length: > 0 and <= 10 } digits &&
                    digits.All(char.IsAsciiDigit) && int.TryParse(digits, out int value) => value,
                _ => -1
            };
        static bool ValidVersion(string value) =>
            value.Length is > 0 and <= 64 && value.All(c => c is >= ' ' and <= '~');
        if (!ValidVersion(windows) || !ValidVersion(android) || hotfix < 0) return null;
        return new BemGameBaseline { Windows = windows, Android = android, Hotfix = hotfix };
    }

    public static BemPackage ReadMetadata(string path, bool skipValidation = false)
    {
        using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
        using var r = new BinaryReader(stream, Encoding.UTF8);
        if (!r.ReadBytes(8).SequenceEqual(new byte[] { 66, 69, 77, 0, 80, 75, 71, 0 }))
            throw new InvalidDataException(BemText.Get("BEM 包头不合法。"));
        ushort major = r.ReadUInt16(), fileMinor = r.ReadUInt16();
        bool v2 = major == 2 && fileMinor == 0;
        if ((!v2 && (major != 1 || fileMinor > 6)) || r.ReadUInt32() != 40)
            throw new InvalidDataException(BemText.Get("仅支持 BEM 1.0–1.6 和 2.0 包。"));
        ulong fileSize = r.ReadUInt64(), manifestSize = r.ReadUInt64();
        uint count = r.ReadUInt32(), flags = r.ReadUInt32();
        if (fileSize != (ulong)stream.Length || manifestSize == 0 || manifestSize > int.MaxValue || flags != 0 ||
            manifestSize > fileSize - 40 || count > (fileSize - 40 - manifestSize) / 32 ||
            (!v2 && !skipValidation && (fileSize > 2UL * 1024 * 1024 * 1024 || manifestSize > 4194304 || count > (fileMinor >= 2 ? 16384u : 4096u))))
            throw new InvalidDataException(BemText.Get("BEM 文件长度或目录不合法。"));
        using var document = JsonDocument.Parse(r.ReadBytes((int)manifestSize));
        var m = document.RootElement;
        // 2.0 keeps the two existing selection layouts. A plan can also stand
        // on its own, without a fake appearance, receiver or empty draw.
        bool fixedLayout = v2 ? m.TryGetProperty("appearances", out var apps) && apps.GetArrayLength() != 0 : fileMinor == 0;
        bool hasGroups = m.TryGetProperty("option_groups", out var groupList);
        bool composable = v2 ? !fixedLayout && hasGroups && (groupList.GetArrayLength() > 0 ||
            (m.TryGetProperty("component_rules", out var rules) && rules.GetArrayLength() > 0)) : fileMinor != 0;
        int minor = v2 ? 6 : fileMinor;
        if (m.GetProperty("schema").GetInt32() != major || (!v2 && !skipValidation && m.GetProperty("target").GetProperty("platform").GetString() != "windows-x64"))
            throw new InvalidDataException(BemText.Get("不支持的 BEM schema 或目标平台。"));
        bool hasAssets = false;
        foreach (var key in new[] { "preview", "ui" })
        {
            if (!m.TryGetProperty(key, out var reference)) continue;
            if (reference.ValueKind != JsonValueKind.Number || !reference.TryGetUInt32(out var index) || index >= count)
                throw new InvalidDataException(BemText.Get("BEM 文件长度或目录不合法。"));
            hasAssets = true;
        }
        if (fixedLayout ? m.GetProperty("appearances").EnumerateArray().Any(a => a.TryGetProperty("preview", out _))
            : composable && groupList.EnumerateArray().Any(g => g.GetProperty("choices").EnumerateArray().Any(c => c.TryGetProperty("preview", out _))))
            throw new InvalidDataException(BemText.Get("BEM 外观目录不合法。"));
        var targetNode = m.GetProperty("target");
        var target = ReadTarget(targetNode, v2);
        string revision = targetNode.TryGetProperty("revision", out var revisionNode) &&
            revisionNode.ValueKind == JsonValueKind.String ? revisionNode.GetString() ?? "" : "";
        var appearances = fixedLayout ? m.GetProperty("appearances").EnumerateArray().Select(a => new BemAppearance
        {
            Id = StableId(a, "id"), Name = a.GetProperty("name").GetString() ?? "",
            Description = a.TryGetProperty("description", out var d) ? d.GetString() ?? "" : ""
        }).ToList() : [];
        string def = fixedLayout ? StableId(m, "default_appearance_id") : "";
        if (fixedLayout && (appearances.Count < 1 || appearances.Select(a => a.Id).Distinct().Count() != appearances.Count || !appearances.Any(a => a.Id == def)))
            throw new InvalidDataException(BemText.Get("BEM 外观目录不合法。"));
        var bindings = BemOptionBindings.Read(m);
        var groups = composable ? groupList.EnumerateArray().Select(g => new BemOptionGroup
        {
            Id = StableId(g, "id"), Name = g.GetProperty("name").GetString() ?? "",
            Default = StableId(g, "default"), RelatedComponents = bindings.GetValueOrDefault(StableId(g, "id"), []),
            Choices = g.GetProperty("choices").EnumerateArray().Select(c => new BemOptionChoice
            {
                Id = StableId(c, "id"), Name = c.GetProperty("name").GetString() ?? ""
            }).ToList(),
            AvailableWhen = g.TryGetProperty("available_when", out var condition) ? condition.Clone() : null
        }).ToList() : [];
        if (composable && ((minor < 3 && groups.Count < 1) || groups.Select(g => g.Id).Distinct().Count() != groups.Count ||
            groups.Any(g => g.Choices.Count < 1 || g.Choices.Select(c => c.Id).Distinct().Count() != g.Choices.Count ||
                            g.Choices.All(c => c.Id != g.Default))))
            throw new InvalidDataException(BemText.Get("BEM 选项组目录不合法。"));
        var parameters = minor >= 3 && m.TryGetProperty("parameters", out var parameterList) ? parameterList.EnumerateArray().Select(p => new BemParameterGroup
        {
            Id = StableId(p, "id"), Name = p.GetProperty("name").GetString() ?? "",
            Min = p.GetProperty("min").GetUInt32(), Max = p.GetProperty("max").GetUInt32(),
            Default = p.GetProperty("default").GetUInt32(), Neutral = p.GetProperty("neutral").GetUInt32(),
            Step = p.GetProperty("step").GetUInt32(),
            AvailableWhen = p.TryGetProperty("available_when", out var condition) ? condition.Clone() : null
        }).ToList() : [];
        if (parameters.Select(p => p.Id).Distinct().Count() != parameters.Count ||
            parameters.Any(p => p.Min > p.Max || p.Max > 1000 || p.Step == 0 || p.Step > 1000 ||
                (p.Max - p.Min) % p.Step != 0 || !p.Accepts(p.Default) || !p.Accepts(p.Neutral)))
            throw new InvalidDataException(BemText.Get("BEM 滑条目录不合法。"));
        // Section 13 drivers are only used by the GUI to build the hotkey rows.
        // Malformed entries are skipped here; the runtime already logs and drops
        // them, and a bad driver must never block loading the package.
        var drivers = new List<BemDriverInfo>();
        if (minor >= 5 && m.TryGetProperty("drivers", out var driverList) &&
            driverList.ValueKind == JsonValueKind.Array)
        {
            foreach (var driver in driverList.EnumerateArray())
            {
                if (driver.ValueKind != JsonValueKind.Object ||
                    !driver.TryGetProperty("id", out var idNode) ||
                    idNode.ValueKind != JsonValueKind.String) continue;
                string idValue = idNode.GetString() ?? "";
                if (!Regex.IsMatch(idValue, @"\A[A-Za-z0-9][A-Za-z0-9_.-]{0,95}\z")) continue;
                string nameValue = driver.TryGetProperty("name", out var nameNode) &&
                    nameNode.ValueKind == JsonValueKind.String ? nameNode.GetString() ?? "" : "";
                bool onceValue = driver.TryGetProperty("playback", out var playbackNode) &&
                    playbackNode.ValueKind == JsonValueKind.String &&
                    playbackNode.GetString() == "once";
                drivers.Add(new BemDriverInfo { Id = idValue, Name = nameValue.Length == 0 ? idValue : nameValue, Once = onceValue });
            }
        }
        var plan = v2 ? BemPrefabCache.Inspect(m) : default;
        bool hasModel = fixedLayout || composable ||
            (m.TryGetProperty("meshes", out var geometry) && geometry.ValueKind == JsonValueKind.Array && geometry.GetArrayLength() != 0);
        bool stackable = v2 && !plan.Bundle && target.Kind == "character" && (hasModel || plan.Local || plan.Events);
        var package = new BemPackage
        {
            HasPanelAssets = hasAssets,
            PreparePrefab = v2 && (hasModel || plan.Local),
            HasPrefabPhysics = plan.Cloth && !plan.Bundle,
            PrefabReferences = v2 ? BemPrefabCache.ReferenceSources(m) : [],
            CanStack = stackable, IsAttachment = stackable && !hasModel, HasGlobalScope = plan.Global,
            FileGeneration = FileGeneration(path),
            HasPreview = m.TryGetProperty("preview", out _),
            HasAuthorPage = m.TryGetProperty("ui", out _),
            Id = StableId(m, "package_id"), Name = m.GetProperty("name").GetString() ?? "",
            Author = m.GetProperty("author").GetString() ?? "", Version = m.GetProperty("version").GetString() ?? "",
            Revision = revision, GameBaseline = ReadGameBaseline(m),
            Character = target.Id, TargetKind = target.Kind, FormatMajor = major, FormatMinor = fileMinor, ResourceKeys = target.Resources, File = path, Size = stream.Length,
            Appearances = appearances, DefaultAppearance = def, SelectedAppearance = def,
            IsComposable = composable, OptionGroups = groups, Components = BemOptionBindings.Components(m), Parameters = parameters, Drivers = drivers,
            SelectionConstraints = composable && m.TryGetProperty("selection_constraints", out var constraints)
                ? constraints.EnumerateArray().Select(c => c.Clone()).ToList() : []
        };
        if (composable) package.RestoreOptions("");
        package.RestoreParameters("");
        return package;
    }

    // Device names are rejected by Windows even when an extension is attached.
    private static readonly HashSet<string> ReservedNames = new(StringComparer.OrdinalIgnoreCase)
    {
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"
    };

    // Strips what Windows refuses in a filename and bounds the length so a long
    // CJK package name cannot push the full path past MAX_PATH.
    private static string SafeStemPart(string text, int maxChars)
    {
        var builder = new StringBuilder(text.Length);
        foreach (char c in text)
            if (!char.IsControl(c) && c is not ('<' or '>' or ':' or '"' or '/' or '\\' or '|' or '?' or '*'))
                builder.Append(c);
        string cleaned = builder.ToString().Trim();
        if (cleaned.Length > maxChars)
        {
            int cut = maxChars;
            if (char.IsHighSurrogate(cleaned[cut - 1])) cut--;
            cleaned = cleaned[..cut];
        }
        // Windows also rejects a name that ends in a space or a dot, including one
        // the truncation above just exposed.
        return cleaned.TrimEnd('.', ' ');
    }

    /// <summary>
    /// The on-disk name a package is stored under: "name v1.0 [id fragment]".
    /// The trailing id fragment keeps two packages with the same name apart and
    /// stays greppable from runtime.ini, where only the id is recorded.
    /// </summary>
    public static string PackageFileStem(BemPackage package)
    {
        string name = SafeStemPart(package.Name, 40);
        if (name.Length == 0) name = SafeStemPart(package.Id, 40);
        if (name.Length == 0) name = "model";
        if (ReservedNames.Contains(name)) name = "_" + name;
        var stem = new StringBuilder(name);
        string version = SafeStemPart(package.Version, 16);
        if (version.Length > 0) stem.Append(" v").Append(version);
        string tail = SafeStemPart(package.Id.Length <= 8 ? package.Id : package.Id[^8..], 8);
        if (tail.Length > 0) stem.Append(" [").Append(tail).Append(']');
        return stem.ToString();
    }

    /// <summary>
    /// Renames packages still stored under their bare id to the readable name
    /// above, so a user browsing the folder can tell which file to share. Only a
    /// file whose stem is exactly the package id is touched: a name the user
    /// edited by hand survives, which is also what makes the pass idempotent
    /// without keeping a marker file. Refused while the game runs because it may
    /// hold the package open.
    /// </summary>
    public async Task<int> NormalizePackageFileNamesAsync(CancellationToken token = default)
    {
        var moves = new List<(string Source, string Target, BemPackage Package)>();
        foreach (var package in Packages)
        {
            if (!Path.GetFileNameWithoutExtension(package.File).Equals(package.Id, StringComparison.OrdinalIgnoreCase)) continue;
            string directory = Path.GetDirectoryName(package.File)!;
            string target = Path.Combine(directory, PackageFileStem(package) + ".bem");
            if (target.Equals(package.File, StringComparison.OrdinalIgnoreCase) || System.IO.File.Exists(target)
                || Directory.Exists(PanelDirectory(target))) continue;
            moves.Add((package.File, target, package));
        }
        if (moves.Count == 0) return 0;
        RequireGameClosed();
        try
        {
            foreach (var move in moves)
            {
                token.ThrowIfCancellationRequested();
                MoveInstalledFile(move.Source, move.Target, move.Package.Id);
                move.Package.File = move.Target;
            }
            // The registry stores absolute paths: a rename that is not written back
            // would point the next game launch at a file that no longer exists.
            await SaveAsync();
        }
        catch
        {
            foreach (var move in moves.AsEnumerable().Reverse())
            {
                try
                {
                    if (System.IO.File.Exists(move.Target) && !System.IO.File.Exists(move.Source))
                    { MoveInstalledFile(move.Target, move.Source, move.Package.Id); move.Package.File = move.Source; }
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
            }
            throw;
        }
        foreach (var move in moves)
            if (move.Package.FormatMajor == 2) BemPrefabCache.Remove(move.Source, move.Package.Id);
        return moves.Count;
    }

    /// <summary>One package that can be backfilled, with the batch its revision matched.</summary>
    public sealed record BemBaselinePlanItem(BemPackage Package, BemBaselineBatch Batch);

    /// <summary>What a backfill pass would do, computed without touching any file.</summary>
    public sealed record BemBaselinePlan(IReadOnlyList<BemBaselinePlanItem> Pending,
        IReadOnlyList<BemPackage> Recorded, IReadOnlyList<BemPackage> Unknown);

    public sealed record BemBaselineBackfillResult(int Written, int Skipped, int Unmatched, int Failed);

    /// <summary>
    /// Section 15 backfill: only a package whose own `target.revision` names a
    /// declared batch is offered. A revision the table does not know stays
    /// unknown on purpose — the value is a lookup key, so a guess would silently
    /// select the wrong repair later.
    /// </summary>
    public BemBaselinePlan PlanBaselineBackfill()
    {
        var pending = new List<BemBaselinePlanItem>();
        var recorded = new List<BemPackage>();
        var unknown = new List<BemPackage>();
        foreach (var package in Packages)
        {
            if (package.GameBaseline is not null) { recorded.Add(package); continue; }
            var batch = BemBaselineTable.Match(package.Revision);
            if (batch is null) unknown.Add(package);
            else pending.Add(new BemBaselinePlanItem(package, batch));
        }
        return new BemBaselinePlan(pending, recorded, unknown);
    }

    public async Task<BemBaselineBackfillResult> BackfillGameBaselinesAsync(string installRoot, CancellationToken token = default)
    {
        var plan = PlanBaselineBackfill();
        if (plan.Pending.Count == 0) return new BemBaselineBackfillResult(0, plan.Recorded.Count, plan.Unknown.Count, 0);
        RequireGameClosed();
        string map = Path.Combine(Path.GetTempPath(), "bem-baseline-" + Guid.NewGuid().ToString("N") + ".json");
        try
        {
            var batches = BemBaselineTable.All.Select(batch => new Dictionary<string, object?>
            {
                ["revision"] = batch.Revision,
                ["windows-x64"] = batch.Windows,
                ["android-arm64"] = batch.Android,
                ["hotfix"] = batch.Hotfix
            }).ToList();
            File.WriteAllText(map, JsonSerializer.Serialize(new Dictionary<string, object?>
            {
                ["schema"] = 1, ["kind"] = "bem-game-baseline-map", ["batches"] = batches
            }));
            // One converter call covers the whole folder, and the batch table travels
            // with it so the outcome never depends on a map shipped beside the tool.
            string report = await BemToolService.RunAsync(installRoot, ["set-baseline", PackageDirectory, "--map", map], token);
            using var document = JsonDocument.Parse(report);
            var backfill = document.RootElement.TryGetProperty("backfill", out var node) ? node : default;
            int Count(string name) => backfill.ValueKind == JsonValueKind.Object &&
                backfill.TryGetProperty(name, out var value) && value.TryGetInt32(out int number) ? number : 0;
            var result = new BemBaselineBackfillResult(Count("written"), Count("skipped"), Count("unmatched"), Count("failed"));
            Load();
            await SaveAsync();
            return result;
        }
        finally
        {
            if (File.Exists(map)) File.Delete(map);
        }
    }

    public void UseInstallRoot(string? installRoot)
    {
        _installRoot = string.IsNullOrEmpty(installRoot) ? AppContext.BaseDirectory : Path.GetFullPath(installRoot);
        string? candidate = string.IsNullOrEmpty(installRoot) ? null : Path.Combine(installRoot, "models");
        PackageDirectory = candidate != null && CanWrite(candidate) ? Path.GetFullPath(candidate) : LegacyPackageDirectory;
    }

    private static bool CanWrite(string directory)
    {
        try
        {
            Directory.CreateDirectory(directory);
            string probe = Path.Combine(directory, Guid.NewGuid() + ".tmp");
            System.IO.File.WriteAllBytes(probe, []); System.IO.File.Delete(probe);
            return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return false; }
    }

    private bool UsesLegacyDirectory => SameDirectory(PackageDirectory, LegacyPackageDirectory);
    private static bool SameDirectory(string a, string b) =>
        string.Equals(Path.GetFullPath(a).TrimEnd('\\'), Path.GetFullPath(b).TrimEnd('\\'), StringComparison.OrdinalIgnoreCase);

    public bool HasLegacyPackages => !UsesLegacyDirectory && Directory.Exists(LegacyPackageDirectory)
        && Directory.EnumerateFiles(LegacyPackageDirectory, "*.bem").Any();

    /// <summary>Moves profile-stored packages beside the program. Skipped while the game may read them.</summary>
    public async Task<int> MigrateLegacyPackagesAsync(CancellationToken token = default)
    {
        if (!HasLegacyPackages) return 0;
        RequireGameClosed();
        int moved = 0;
        await Task.Run(async () =>
        {
            Directory.CreateDirectory(PackageDirectory);
            foreach (string source in Directory.EnumerateFiles(LegacyPackageDirectory, "*.bem").ToArray())
            {
                token.ThrowIfCancellationRequested();
                string target = Path.Combine(PackageDirectory, Path.GetFileName(source));
                if (System.IO.File.Exists(target) || Directory.Exists(PanelDirectory(target))) continue;
                string temp = Path.Combine(PackageDirectory, Guid.NewGuid() + ".tmp");
                try
                {
                    System.IO.File.Copy(source, temp);
                    if (new FileInfo(temp).Length != new FileInfo(source).Length) throw new IOException(BemText.Get("模型包迁移校验失败。"));
                    var package = ReadMetadata(source, SkipValidation);
                    string installRoot = Directory.GetParent(PackageDirectory)!.FullName;
                    await InstallWithAssetsAsync(package, temp, target, package, installRoot, token, migrate: true);
                    RemoveInstalledPackage(package);
                    moved++;
                }
                finally { if (System.IO.File.Exists(temp)) System.IO.File.Delete(temp); }
            }
        }, token);
        Load(); await SaveAsync();
        return moved;
    }

    private static void RestorePackageSettings(BemPackage p, Dictionary<string, string> state, List<Func<string>>? notices = null)
    {
        p.Enabled = state.GetValueOrDefault("enabled") is "true" or "1";
        try
        {
            if (p.RestoreParameters(state.GetValueOrDefault("parameters_saved", state.GetValueOrDefault("parameters", ""))))
                notices?.Add(() => BemText.Format("{0}：部分滑条范围已变化，回退作者默认值。", p.Name));
        }
        catch (InvalidDataException) { p.RestoreParameters(""); notices?.Add(() => BemText.Format("{0}：滑条设置损坏，回退作者默认值。", p.Name)); }
        // Hotkeys must be restored before any save: BuildDesiredSettings
        // writes the table from DriverHotkeys, and an unrestored (empty)
        // map would look like the user cleared every binding.
        if (p.RestoreDriverHotkeys(state.GetValueOrDefault("driver_hotkeys", "")))
            notices?.Add(() => BemText.Format("{0}：部分动效快捷键不可用，已忽略。", p.Name));
        if (p.IsComposable)
        {
            try { p.RestoreOptions(state.GetValueOrDefault("options", "")); }
            catch (InvalidDataException) { p.RestoreOptions(""); notices?.Add(() => BemText.Format("{0}：原选项已移除或不可达，回退默认组合。", p.Name)); }
        }
        else if (p.Appearances.Count != 0)
        {
            string selected = state.GetValueOrDefault("appearance", p.DefaultAppearance);
            if (p.Appearances.Any(a => a.Id == selected)) p.SelectedAppearance = selected;
            else
            {
                p.SelectedAppearance = p.DefaultAppearance;
                notices?.Add(() => BemText.Format("{0}：原外观已移除，回退到默认外观。", p.Name));
            }
        }
    }

    public void Load()
    {
        Packages.Clear(); _notices.Clear(); StandaloneLod = false; SkipValidation = false;
        HotSwitch = false; SplitUpload = false; CloneSupport = false; ReleaseRetiredResources = false; ForceApply = false;
        var stamp = SettingsStamp();
        var settings = BemRuntimeSettings.Read(SettingsPath);
        if (settings.ContainsKey(RetiredSection) && !GameRunningProbe())
        {
            settings = CollectRetiredPackages();
            stamp = SettingsStamp();
        }
        _settings = settings;
        ApplyCommonSettings(settings);
        var directories = new List<string> { PackageDirectory };
        if (!UsesLegacyDirectory) directories.Add(LegacyPackageDirectory);
        var files = directories.Where(Directory.Exists).SelectMany(dir => Directory.EnumerateFiles(dir, "*.bem").Order()).ToArray();
        foreach (string path in files)
        {
            try
            {
                var p = ReadMetadata(path, SkipValidation);
                if (settings.TryGetValue(RetiredSection, out var retired) && IsRetired(p, retired)) continue;
                // A copy not yet migrated from the profile yields to the one beside the program.
                bool legacy = !UsesLegacyDirectory && SameDirectory(Path.GetDirectoryName(path)!, LegacyPackageDirectory);
                if (legacy && Packages.Any(x => x.Id == p.Id)) continue;
                if (Packages.Any(x => x.Id == p.Id)) throw new InvalidDataException(BemText.Get("重复包 ID"));
                if (settings.TryGetValue("Mod." + p.Id, out var state)) RestorePackageSettings(p, state, _notices);
                Packages.Add(p);
            }
            catch (Exception ex) when (ex is IOException or InvalidDataException or JsonException or InvalidOperationException or KeyNotFoundException or OverflowException or FormatException)
            { _notices.Add(() => Path.GetFileName(path) + BemText.Colon + ex.Message); }
        }
        foreach (var p in Packages.Where(p => p.Enabled && !p.SupportsCurrentPlatform))
        {
            p.Enabled = false;
            _notices.Add(() => BemText.Format("{0}：模型包没有 Windows 资源目标，已停用。", p.Name));
        }
        var enabledPackages = Packages.Where(p => p.Enabled).ToArray();
        foreach (var p in enabledPackages.Where(p => enabledPackages.Any(other => other != p && p.ConflictsWith(other))))
        {
            p.Enabled = false;
            _notices.Add(() => BemText.Format("{0}：资源目标与其他启用包重叠，已在界面停用，请重新选择。", p.Name));
        }
        _baseline = BuildDesiredSettings();
        _settingsStamp = stamp;
    }

    private static void WriteStackOrder(Dictionary<string, Dictionary<string, string>> settings, IEnumerable<BemPackage> packages)
    {
        string order = string.Join(",", ByName(packages.Where(p => p.CanStack)).Select(p => p.Id));
        if (order.Length == 0) { settings.GetValueOrDefault("CustomModel")?.Remove("stack_order"); return; }
        if (!settings.TryGetValue("CustomModel", out var common)) settings["CustomModel"] = common = new(StringComparer.Ordinal);
        common["stack_order"] = order;
    }

    private Dictionary<string, Dictionary<string, string>> BuildDesiredSettings()
    {
        var settings = BemRuntimeSettings.Clone(_settings);
        if (!settings.TryGetValue("CustomModel", out var common)) settings["CustomModel"] = common = new(StringComparer.Ordinal);
        common["standalone_lod"] = StandaloneLod ? "true" : "false";
        common["skip_validation"] = SkipValidation ? "true" : "false";
        common["force_apply"] = ForceApply ? "true" : "false";
        common["hot_switch"] = HotSwitch ? "true" : "false";
        common["auto_stack"] = AutoStack ? "true" : "false";
        WriteStackOrder(settings, Packages);
        common["clone_support"] = CloneSupport ? "true" : "false";
        common["release_retired_resources"] = ReleaseRetiredResources ? "true" : "false";
        common["fast_loading"] = FastLoading ? "true" : "false";
        common["overlay_enabled"] = ModelOverlayEnabled ? "true" : "false";
        common["overlay_visible"] = ModelOverlayVisible ? "true" : "false";
        common["overlay_hotkey"] = HotkeyService.TryNormalize(ModelOverlayHotkey, out string hotkey) ? hotkey : "PLUS";
        common["probe_level"] = ProbeLevel.ToString(System.Globalization.CultureInfo.InvariantCulture);
        common["probe_hotkey"] = HotkeyService.TryNormalize(ProbeHotkey, out string probeKey) ? probeKey : "CTRL+SHIFT+F9";
        common.Remove("loading_optimization");
        foreach (var p in Packages)
        {
            if (!settings.TryGetValue("Mod." + p.Id, out var values)) settings["Mod." + p.Id] = values = new(StringComparer.Ordinal);
            WritePackageSettings(p, values);
        }
        return settings;
    }

    private void WritePackageSettings(BemPackage p, Dictionary<string, string> values)
    {
        values["enabled"] = p.Enabled ? "true" : "false";
        values["package"] = SameDirectory(Path.GetDirectoryName(p.File)!, LegacyPackageDirectory)
            ? "packages/" + Path.GetFileName(p.File) : Path.GetFullPath(p.File);
        values.Remove(p.IsComposable ? "appearance" : "options");
        if (p.IsComposable) values["options"] = p.EncodedOptions();
        else if (p.Appearances.Count != 0) values["appearance"] = p.SelectedAppearance;
        else values.Remove("appearance");
        values["parameters"] = p.EncodedParameters();
        values["parameters_saved"] = p.RememberedParameters();
        // Written per package so switching packages switches the key table,
        // and a disabled package simply stops responding.
        string hotkeys = p.EncodedDriverHotkeys();
        if (hotkeys.Length > 0) values["driver_hotkeys"] = hotkeys;
        else values.Remove("driver_hotkeys");
    }

    public Task SaveAsync() => SaveCoreAsync(null);

    public async Task EnsurePrefabCachesAsync(CancellationToken token = default, bool retryFailures = true,
        bool checkFiles = true)
    {
        foreach (var package in Packages.Where(p => (p.PreparePrefab || p.CanStack) && !p.Enabled))
        {
            package.StackPaused = false;
            BemPrefabCache.Forget(package);
        }
        foreach (var group in LibraryOrder.Where(p => (p.PreparePrefab || p.CanStack) && p.Enabled).GroupBy(p => p.TargetKey))
        {
            // The main model leads even if it sorts after an attachment. Without one,
            // choose the first structural add-on before any event-only add-on. Events run on
            // the instantiated object and never change the local prefab cache.
            var primary = group.FirstOrDefault(p => p.CanStack && !p.IsAttachment)
                ?? group.FirstOrDefault(p => p.IsAttachment && p.PreparePrefab)
                ?? group.FirstOrDefault(p => p.IsAttachment);
            var overlays = group.Where(p => p != primary && p.IsAttachment && p.PreparePrefab).ToArray();
            foreach (var package in group)
            {
                bool secondary = package != primary && package.IsAttachment;
                package.StackPaused = secondary && !AutoStack;
                if (secondary || !package.PreparePrefab) { BemPrefabCache.Forget(package); continue; }
                await BemPrefabCache.EnsureAsync(package, _installRoot, package == primary && AutoStack ? overlays : [],
                    token, retryFailures, checkFiles);
            }
        }
    }

    // Preview drafts enter the same transaction without changing live UI objects before commit.
    public Task SavePreviewAsync(BemPackage package, string selection, string parameters) =>
        SaveCoreAsync(null, preview: (package, selection, parameters));

    private async Task SaveCoreAsync(IReadOnlySet<string>? forcedEnabledIds, bool disableAll = false,
        (BemPackage Package, string Selection, string Parameters)? preview = null, IReadOnlySet<string>? protectedIds = null)
    {
        await _gate.WaitAsync();
        try
        {
            var desired = BuildDesiredSettings();
            var submittedUi = BemRuntimeSettings.Clone(desired);
            if (preview is { } edit)
            {
                var current = Packages.SingleOrDefault(p => p.Id == edit.Package.Id && p.File == edit.Package.File);
                if (current is null || !System.IO.File.Exists(current.File))
                    throw new InvalidOperationException(BemText.Get("模型包列表已更新，请重新打开预览。"));
                var values = desired["Mod." + current.Id];
                values[current.IsComposable ? "options" : "appearance"] = edit.Selection;
                var remembered = current.RememberedParameters().Split('&', StringSplitOptions.RemoveEmptyEntries)
                    .Select(pair => pair.Split(':')).ToDictionary(pair => pair[0], pair => pair[1], StringComparer.Ordinal);
                foreach (string pair in edit.Parameters.Split('&', StringSplitOptions.RemoveEmptyEntries))
                {
                    string[] parts = pair.Split(':'); remembered[parts[0]] = parts[1];
                }
                values["parameters_saved"] = string.Join("&", remembered.Select(pair => pair.Key + ":" + pair.Value));
                values["parameters"] = string.Join("&", current.Parameters.Select(p => p.Id + ":" + remembered.GetValueOrDefault(p.Id, p.Default.ToString())));
            }
            var baseline = BemRuntimeSettings.Clone(_baseline);
            if (preview is { } explicitEdit && baseline.TryGetValue("Mod." + explicitEdit.Package.Id, out var before))
            {
                // Explicit Save applies this window's validated draft, even if another window or
                // the in-game overlay changed the same field since the UI snapshot was read.
                before.Remove(explicitEdit.Package.IsComposable ? "options" : "appearance");
                before.Remove("parameters"); before.Remove("parameters_saved");
            }
            var disk = BemRuntimeSettings.Clone(_settings);
            var committed = await Task.Run(() => BemRuntimeSettings.Commit(Path.Combine(Root, "runtime.ini"), baseline, desired, forcedEnabledIds, disk, disableAll, protectedIds));
            var advanced = BuildDesiredSettings();
            _settings = committed.Settings;
            ApplyCommonSettings(_settings);
            foreach (var p in Packages)
            {
                if (!_settings.TryGetValue("Mod." + p.Id, out var state)) continue;
                p.Enabled = state.GetValueOrDefault("enabled") is "true" or "1";
                if (p.IsComposable) p.RestoreOptions(state.GetValueOrDefault("options", ""));
                else p.SelectedAppearance = state.GetValueOrDefault("appearance", p.DefaultAppearance);
                p.RestoreParameters(state.GetValueOrDefault("parameters_saved", state.GetValueOrDefault("parameters", "")));
                p.RestoreDriverHotkeys(state.GetValueOrDefault("driver_hotkeys", ""));
            }
            _baseline = BuildDesiredSettings();
            RestoreNewerEdits(advanced, submittedUi);
            _settingsStamp = committed.Stamp;
            // Commit first. A missing SDK, bad snapshot or failed build must not undo any settings.
            await EnsurePrefabCachesAsync(retryFailures: false, checkFiles: forcedEnabledIds != null);
        }
        finally { _gate.Release(); }
    }

    // UI callbacks may queue another edit while the file transaction is running.
    // Restore that edit after recording the acknowledged disk snapshot.
    private void RestoreNewerEdits(Dictionary<string, Dictionary<string, string>> advanced,
        Dictionary<string, Dictionary<string, string>> submitted)
    {
        bool Changed(string section, string key) => advanced.TryGetValue(section, out var values)
            && submitted.TryGetValue(section, out var old) && values.GetValueOrDefault(key) != old.GetValueOrDefault(key);
        var common = advanced["CustomModel"];
        if (Changed("CustomModel", "standalone_lod")) StandaloneLod = common["standalone_lod"] == "true";
        if (Changed("CustomModel", "skip_validation")) SkipValidation = common["skip_validation"] == "true";
        if (Changed("CustomModel", "force_apply")) ForceApply = common["force_apply"] == "true";
        if (Changed("CustomModel", "hot_switch")) HotSwitch = common["hot_switch"] == "true";
        if (Changed("CustomModel", "auto_stack")) AutoStack = common["auto_stack"] == "true";
        if (Changed("CustomModel", "clone_support")) CloneSupport = common["clone_support"] == "true";
        if (Changed("CustomModel", "release_retired_resources")) ReleaseRetiredResources = common["release_retired_resources"] == "true";
        if (Changed("CustomModel", "fast_loading")) FastLoading = common["fast_loading"] == "true";
        if (Changed("CustomModel", "overlay_enabled")) ModelOverlayEnabled = common["overlay_enabled"] == "true";
        if (Changed("CustomModel", "overlay_visible")) ModelOverlayVisible = common["overlay_visible"] == "true";
        if (Changed("CustomModel", "overlay_hotkey")) ModelOverlayHotkey = common["overlay_hotkey"];
        if (Changed("CustomModel", "probe_level")) ProbeLevel = ParseProbeLevel(common["probe_level"]);
        if (Changed("CustomModel", "probe_hotkey")) ProbeHotkey = common["probe_hotkey"];
        foreach (var p in Packages)
        {
            string section = "Mod." + p.Id;
            if (!advanced.TryGetValue(section, out var state)) continue;
            if (Changed(section, "enabled")) p.Enabled = state["enabled"] == "true";
            if (p.IsComposable && Changed(section, "options")) p.RestoreOptions(state["options"]);
            if (!p.IsComposable && Changed(section, "appearance")) p.SelectedAppearance = state["appearance"];
            if (Changed(section, "parameters_saved")) p.RestoreParameters(state["parameters_saved"]);
            if (Changed(section, "driver_hotkeys")) p.RestoreDriverHotkeys(state.GetValueOrDefault("driver_hotkeys", ""));
        }
    }

    // Overridable so the persistence tests can exercise rename and migration
    // logic on a machine where the game happens to be running.
    internal static Func<bool> GameRunningProbe { get; set; } = () =>
    {
        var games = Process.GetProcessesByName("Endfield");
        foreach (var game in games) game.Dispose();
        return games.Length != 0;
    };

    private static void RequireGameClosed()
    {
        if (GameRunningProbe())
            throw new InvalidOperationException(BemText.Get("此维护操作会直接改写已安装的模型文件，请先退出游戏。"));
    }

    public async Task<BemBundleImport> PrepareBundleAsync(string source, string installRoot, CancellationToken token = default)
    {
        string staging = Path.Combine(Path.GetTempPath(), "BemBundle-" + Guid.NewGuid());
        var result = new BemBundleImport(staging);
        try
        {
            using (var zip = System.IO.Compression.ZipFile.OpenRead(source))
            {
                bool hasModels = zip.Entries.Any(e => e.FullName.EndsWith(".bem", StringComparison.OrdinalIgnoreCase));
                if (zip.GetEntry("manifest.json") != null || (!hasModels && zip.Entries.Any(e =>
                    e.FullName.EndsWith("/manifest.json", StringComparison.Ordinal) && e.FullName.Count(c => c == '/') == 1)))
                {
                    Directory.CreateDirectory(staging);
                    string single = Path.Combine(staging, "model.bem");
                    await BemToolService.RunAsync(installRoot, ["import-zip", source, "-o", single], token);
                    result.Packages.Add(ReadMetadata(single, SkipValidation));
                    return result;
                }
            }
            if (SkipValidation)
            {
                Directory.CreateDirectory(staging);
                using var archive = System.IO.Compression.ZipFile.OpenRead(source);
                foreach (var entry in archive.Entries.Where(e => e.FullName.EndsWith(".bem", StringComparison.OrdinalIgnoreCase)))
                {
                    token.ThrowIfCancellationRequested();
                    string path = Path.Combine(staging, Guid.NewGuid() + ".bem");
                    try
                    {
                        if (entry.Length > 2L * 1024 * 1024 * 1024) throw new InvalidDataException(BemText.Get("ZIP 内模型包超过导入文件上限。"));
                        await using (var input = entry.Open())
                        await using (var output = System.IO.File.Create(path)) await input.CopyToAsync(output, token);
                        result.Packages.Add(ReadMetadata(path, true));
                    }
                    catch (Exception ex) when (ex is not OperationCanceledException) { result.Issues.Add($"{entry.FullName}：{ex.Message}"); }
                }
                return result;
            }
            string raw = await BemToolService.RunAsync(installRoot, ["unpack", source, "-o", staging], token);
            using var json = JsonDocument.Parse(raw);
            if (json.RootElement.GetProperty("format").GetString() != "BEM-ZIP") throw new InvalidDataException(BemText.Get("请选择包含 BEM 模型包的 ZIP。"));
            foreach (var item in json.RootElement.GetProperty("packages").EnumerateArray())
            {
                string name = item.GetProperty("file").GetString() ?? "";
                if (Path.GetFileName(name) != name || !name.EndsWith(".bem", StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException(BemText.Get("转换器返回无效文件名。"));
                try { result.Packages.Add(ReadMetadata(Path.Combine(staging, name), SkipValidation)); }
                catch (Exception ex) when (ex is not OperationCanceledException)
                { result.Issues.Add($"{item.GetProperty("entry").GetString()}：{ex.Message}"); }
            }
            foreach (var issue in json.RootElement.GetProperty("issues").EnumerateArray())
                result.Issues.Add($"{issue.GetProperty("entry").GetString()}：{issue.GetProperty("message").GetString()}");
            return result;
        }
        catch { result.Dispose(); throw; }
    }

    internal static string PanelDirectory(string file) =>
        Path.Combine(Path.GetDirectoryName(file)!, "assets", Path.GetFileNameWithoutExtension(file));

    // Never remove a user-created sidecar directory. Only replace trees we installed.
    private static bool OwnsPanel(string directory, string id)
    {
        if (!Directory.Exists(directory)) return false;
        var info = new DirectoryInfo(directory);
        if (info.Attributes.HasFlag(FileAttributes.ReparsePoint) ||
            info.Parent!.Attributes.HasFlag(FileAttributes.ReparsePoint)) return false;
        string marker = Path.Combine(directory, ".bem-owner");
        return File.Exists(marker) && File.ReadAllText(marker) == id;
    }

    private static void MoveInstalledFile(string source, string target, string id)
    {
        File.Move(source, target);
        try
        {
            if (OwnsPanel(PanelDirectory(source), id))
                MovePanel(PanelDirectory(source), PanelDirectory(target));
        }
        catch
        {
            File.Move(target, source);
            throw;
        }
    }

    private const string LocalCover = "thumbnail.webp";

    private static void CarryCover(BemPackage? old, string staged)
    {
        if (old == null) return;
        string dir = PanelDirectory(old.File);
        string cover = Path.Combine(dir, LocalCover);
        if (!OwnsPanel(dir, old.Id) || !File.Exists(cover) ||
            File.GetAttributes(cover).HasFlag(FileAttributes.ReparsePoint)) return;
        Directory.CreateDirectory(staged);
        File.Copy(cover, Path.Combine(staged, LocalCover));
    }

    private async Task InstallWithAssetsAsync(BemPackage package, string temp, string target,
        BemPackage? old, string installRoot, CancellationToken token, bool migrate = false, List<Func<string>>? notices = null)
    {
        string staged = temp + ".assets";
        try
        {
            if (package.HasPanelAssets)
                await BemToolService.RunAsync(installRoot, ["extract-assets", temp, "-o", staged], token);
            CarryCover(old, staged);
            token.ThrowIfCancellationRequested();
            string? panel = Directory.Exists(staged) ? staged : null;
            if (migrate)
            {
                RequireGameClosed();
                PublishPackage(temp, target, package.Id, panel);
            }
            else
            {
                await Task.Run(() => PublishGeneration(package, old, temp, target, panel, notices), token);
            }
        }
        finally { if (Directory.Exists(staged)) Directory.Delete(staged, true); }
    }

    // Also handle packages copied directly into models, without unpacking them on every refresh.
    public async Task EnsurePanelAssetsAsync(string installRoot, CancellationToken token)
    {
        foreach (var package in Packages.Where(p => p.HasPanelAssets))
        {
            string dir = PanelDirectory(package.File);
            if ((!package.HasPreview || File.Exists(Path.Combine(dir, "preview.png"))) &&
                (!package.HasAuthorPage || File.Exists(Path.Combine(dir, "ui", "index.html")))) continue;
            string staged = Path.Combine(Path.GetDirectoryName(package.File)!, Guid.NewGuid() + ".assets");
            try
            {
                if (Directory.Exists(dir) && !OwnsPanel(dir, package.Id)) continue;
                await BemToolService.RunAsync(installRoot, ["extract-assets", package.File, "-o", staged], token);
                CarryCover(package, staged);
                PublishPackage(null, package.File, package.Id, staged);
            }
            catch (Exception ex) when (ex is not OperationCanceledException)
            {
                _notices.Add(() => $"{package.Name} · {ex.Message}");
            }
            finally { if (Directory.Exists(staged)) Directory.Delete(staged, true); }
        }
    }

    public static void SetCover(BemPackage package, byte[]? webp)
    {
        string dir = PanelDirectory(package.File);
        string cover = Path.Combine(dir, LocalCover);
        if (Directory.Exists(dir) && !OwnsPanel(dir, package.Id))
            throw new IOException("This folder contains unmanaged model files.");
        if (webp == null)
        {
            if (Directory.Exists(dir)) File.Delete(cover);
            return;
        }
        if (webp.Length < 12 || !webp.AsSpan(0, 4).SequenceEqual("RIFF"u8) || !webp.AsSpan(8, 4).SequenceEqual("WEBP"u8))
            throw new InvalidDataException("Invalid WebP image.");
        if (!Directory.Exists(dir))
        {
            if (Directory.CreateDirectory(Path.GetDirectoryName(dir)!).Attributes.HasFlag(FileAttributes.ReparsePoint))
                throw new IOException("Cannot install BEM resources through a directory link.");
            Directory.CreateDirectory(dir);
            File.WriteAllText(Path.Combine(dir, ".bem-owner"), package.Id);
        }
        string temp = Path.Combine(dir, Guid.NewGuid() + ".tmp");
        try { File.WriteAllBytes(temp, webp); File.Move(temp, cover, true); }
        finally { if (File.Exists(temp)) File.Delete(temp); }
    }

    // A Windows reader can briefly hold a newly extracted file without delete sharing.
    // Remain on the thread that owns the settings mutex and retry only an unmoved tree.
    private static void MovePanel(string source, string destination)
    {
        for (int attempt = 0; ; ++attempt)
        {
            try { Directory.Move(source, destination); return; }
            catch (Exception ex) when (attempt < 5 && ex is IOException or UnauthorizedAccessException &&
                (ex.HResult & 0xffff) is 5 or 32 or 33 && Directory.Exists(source) && !Directory.Exists(destination))
            {
                Thread.Sleep(10 << attempt);
            }
        }
    }

    internal static void PublishPackage(string? temp, string target, string id, string? staged,
        Action? publishSettings = null, bool replace = true)
    {
        string assets = PanelDirectory(target);
        string backup = (temp ?? staged!) + ".previous";
        string previous = temp + ".previous-bem";
        bool moved = false, installed = false, published = false;
        try
        {
            if (OwnsPanel(assets, id))
            {
                MovePanel(assets, backup);
                moved = true;
            }
            if (staged != null)
            {
                string parent = Path.GetDirectoryName(assets)!;
                if (Directory.CreateDirectory(parent).Attributes.HasFlag(FileAttributes.ReparsePoint))
                    throw new IOException("Cannot install BEM resources through a directory link.");
                File.WriteAllText(Path.Combine(staged, ".bem-owner"), id);
                MovePanel(staged, assets);
                installed = true;
            }
            if (temp != null)
            {
                if (replace && File.Exists(target)) File.Replace(temp, target, previous);
                else File.Move(temp, target);
                published = true;
            }
            publishSettings?.Invoke();
        }
        catch
        {
            if (published)
            {
                if (File.Exists(previous)) File.Move(previous, target, true);
                else File.Delete(target);
            }
            if (installed) MovePanel(assets, staged!);
            if (moved) MovePanel(backup, assets);
            throw;
        }
        // A reader holding a superseded panel cannot invalidate a committed package.
        try
        {
            if (published) File.Delete(previous);
            if (moved) Directory.Delete(backup, true);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
    }

    private static void RemoveInstalledPackage(BemPackage package)
    {
        string assets = PanelDirectory(package.File);
        File.Delete(package.File);
        if (package.FormatMajor == 2) BemPrefabCache.Remove(package.File, package.Id);
        if (OwnsPanel(assets, package.Id)) Directory.Delete(assets, true);
    }

    private const string RetiredSection = BemRuntimeSettings.RetiredSection;
    private string SettingsPath => Path.Combine(Root, "runtime.ini");

    // Keep the file immutable while a game may open it for delayed mesh or
    // texture reads. The native overlay uses this same identity to skip it.
    private static string FileGeneration(string path)
    {
        var file = new FileInfo(path);
        return FormattableString.Invariant($"{file.Length}|{file.CreationTimeUtc.ToFileTimeUtc()}|{file.LastWriteTimeUtc.ToFileTimeUtc()}");
    }

    private static string RetirementKey(BemPackage package) => package.Id + "|" + package.FileGeneration;

    private static bool IsRetired(BemPackage package, Dictionary<string, string> queue) =>
        queue.TryGetValue(RetirementKey(package), out string? path) &&
        string.Equals(path, package.File, StringComparison.OrdinalIgnoreCase);

    private static void Retire(Dictionary<string, Dictionary<string, string>> settings, BemPackage package)
    {
        if (FileGeneration(package.File) != package.FileGeneration)
            throw new InvalidOperationException("Model list changed. Refresh and try again.");
        if (!settings.TryGetValue(RetiredSection, out var queue)) settings[RetiredSection] = queue = new(StringComparer.Ordinal);
        queue[RetirementKey(package)] = package.File;
    }

    private Dictionary<string, Dictionary<string, string>> CollectRetiredPackages() => BemRuntimeSettings.Locked(() =>
    {
        var settings = BemRuntimeSettings.Read(SettingsPath);
        if (!settings.TryGetValue(RetiredSection, out var queue)) return settings;
        int before = queue.Count;
        foreach (var (key, path) in queue.ToArray())
        {
            // Never trust a path supplied by an edited INI. A new package of
            // the same name, even with the same ID, is a different generation.
            if (!Path.IsPathFullyQualified(path) || !path.EndsWith(".bem", StringComparison.OrdinalIgnoreCase)) continue;
            string parent = Path.GetDirectoryName(path)!;
            if (!string.Equals(parent, PackageDirectory, StringComparison.OrdinalIgnoreCase) &&
                !string.Equals(parent, LegacyPackageDirectory, StringComparison.OrdinalIgnoreCase)) continue;
            try
            {
                if (File.Exists(path))
                {
                    if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0) continue;
                    var old = ReadMetadata(path, true);
                    if (key == RetirementKey(old) &&
                        (!settings.TryGetValue("Mod." + old.Id, out var live) ||
                         !string.Equals(Path.GetFullPath(live.GetValueOrDefault("package", ""), Root), path, StringComparison.OrdinalIgnoreCase)))
                        RemoveInstalledPackage(old);
                }
                queue.Remove(key);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
            {
                // A file lease may still be held. Retry on the next refresh.
            }
            catch (Exception ex) when (ex is InvalidDataException or JsonException or InvalidOperationException or KeyNotFoundException or OverflowException or FormatException)
            {
                queue.Remove(key);
            }
        }
        if (queue.Count == 0) settings.Remove(RetiredSection);
        if (queue.Count != before) BemRuntimeSettings.Write(SettingsPath, settings);
        return settings;
    });

    private Dictionary<string, Dictionary<string, string>> CurrentSettingsFor(string section)
    {
        var latest = BemRuntimeSettings.Read(SettingsPath);
        if (latest.GetValueOrDefault(section)?.GetValueOrDefault("package") !=
            _settings.GetValueOrDefault(section)?.GetValueOrDefault("package"))
            throw new InvalidOperationException("Model list changed. Refresh and try again.");
        return latest;
    }

    private void PublishGeneration(BemPackage next, BemPackage? old, string temp, string target, string? staged,
        List<Func<string>>? notices)
    {
        bool replace = old != null && string.Equals(old.File, target, StringComparison.OrdinalIgnoreCase);
        if (replace && !CanReplaceInPlace(target))
        {
            target = Path.Combine(PackageDirectory, PackageFileStem(next) + "-" + Guid.NewGuid().ToString("N")[..8] + ".bem");
            replace = false;
        }
        BemRuntimeSettings.Locked(() =>
        {
            string section = "Mod." + next.Id;
            var latest = CurrentSettingsFor(section);
            if (old != null && !replace) Retire(latest, old);
            if (old != null && replace && FileGeneration(old.File) != old.FileGeneration)
                throw new InvalidOperationException("Model list changed. Refresh and try again.");
            if (!latest.TryGetValue(section, out var state)) latest[section] = state = new(StringComparer.Ordinal);
            else RestorePackageSettings(next, state, notices);
            next.File = target;
            if (next.Enabled && Packages.Any(p => p != old && next.ConflictsWith(p) &&
                latest.GetValueOrDefault("Mod." + p.Id)?.GetValueOrDefault("enabled") is "true" or "1"))
                next.Enabled = false;
            WritePackageSettings(next, state);
            WriteStackOrder(latest, Packages.Where(p => p != old).Append(next));
            PublishPackage(temp, target, next.Id, staged, () => BemRuntimeSettings.Write(SettingsPath, latest), replace);
            return true;
        });
    }

    private static bool CanReplaceInPlace(string path)
    {
        if (GameRunningProbe()) return false;
        try
        {
            using var reader = File.Open(path, FileMode.Open, FileAccess.Read, FileShare.None);
            return true;
        }
        catch (IOException) { return false; }
    }

    public async Task ImportAsync(string source, string installRoot, CancellationToken token = default)
    {
        if (new FileInfo(source).Length > 2L * 1024 * 1024 * 1024) throw new InvalidDataException(BemText.Get("BEM 包超过 2 GiB 上限。"));
        string dir = PackageDirectory; Directory.CreateDirectory(dir);
        string temp = Path.Combine(dir, Guid.NewGuid() + ".tmp");
        try
        {
            await using (var input = System.IO.File.OpenRead(source))
            {
                byte[] signature = new byte[4];
                await input.ReadExactlyAsync(signature, token);
                if (signature.SequenceEqual(new byte[] { 80, 75, 3, 4 }))
                    await BemToolService.RunAsync(installRoot, ["import-zip", source, "-o", temp], token);
                else
                {
                    input.Position = 0;
                    await using var output = System.IO.File.Create(temp);
                    await input.CopyToAsync(output, token);
                }
            }
            var p = ReadMetadata(temp, SkipValidation);
            if (!p.SupportsCurrentPlatform) throw new InvalidDataException(BemText.Get("此模型包没有 Windows 资源目标，无法在当前平台导入或启用。"));
            var old = Packages.FirstOrDefault(x => x.Id == p.Id);
            var caseCollision = Packages.FirstOrDefault(x => x.Id.Equals(p.Id, StringComparison.OrdinalIgnoreCase) && x.Id != p.Id);
            if (caseCollision != null) throw new InvalidDataException(BemText.Get("包 ID 与现有包仅大小写不同，不能安全存储。"));
            if (old != null && old.TargetKey != p.TargetKey) throw new InvalidDataException(BemText.Get("同一个包 ID 不能更新为另一目标。"));
            // Validate the immutable staged file without holding the settings lock.
            var importNotices = new List<Func<string>>();
            if (!SkipValidation) await BemToolService.RunAsync(installRoot, ["validate", temp], token);
            string target = Path.Combine(dir, PackageFileStem(p) + ".bem");
            // Two different packages may share a display name; never overwrite the
            // other one just because the readable stem collided.
            if (System.IO.File.Exists(target) && (old is null || !old.File.Equals(target, StringComparison.OrdinalIgnoreCase)))
                target = Path.Combine(dir, Path.GetFileNameWithoutExtension(target) + "-" + Guid.NewGuid().ToString("N")[..8] + ".bem");
            if (Directory.Exists(PanelDirectory(target)) && !OwnsPanel(PanelDirectory(target), p.Id)
                && (p.HasPanelAssets || old == null || !old.File.Equals(target, StringComparison.OrdinalIgnoreCase)))
                target = Path.Combine(dir, Path.GetFileNameWithoutExtension(target) + "-" + Guid.NewGuid().ToString("N")[..8] + ".bem");
            await InstallWithAssetsAsync(p, temp, target, old, installRoot, token, notices: importNotices);
            if (old?.FormatMajor == 2 && old.File.Equals(p.File, StringComparison.OrdinalIgnoreCase))
                BemPrefabCache.Remove(old.File, old.Id);
            Load();
            _notices.AddRange(importNotices);
            if (old?.Enabled == true || p.Enabled) await EnsurePrefabCachesAsync(retryFailures: false);
        }
        finally { if (System.IO.File.Exists(temp)) System.IO.File.Delete(temp); }
    }

    public async Task RemoveAsync(BemPackage package)
    {
        if (!Packages.Contains(package)) throw new InvalidOperationException("Model list changed. Refresh and try again.");
        await Task.Run(() => BemRuntimeSettings.Locked(() =>
        {
            string section = "Mod." + package.Id;
            var latest = CurrentSettingsFor(section);
            latest.Remove(section);
            WriteStackOrder(latest, Packages.Where(p => p != package));
            Retire(latest, package);
            BemRuntimeSettings.Write(SettingsPath, latest);
            return true;
        }));
        Load();
        if (package.CanStack && package.Enabled) await EnsurePrefabCachesAsync(retryFailures: false);
    }

    public async Task SetEnabledAsync(BemPackage package, bool enabled)
    {
        if (enabled && !package.SupportsCurrentPlatform) throw new InvalidOperationException(BemText.Get("此模型包没有 Windows 资源目标，无法在当前平台导入或启用。"));
        if (enabled)
            foreach (var other in Packages.Where(p => p.ConflictsWith(package))) other.Enabled = false;
        package.Enabled = enabled;
        await SaveCoreAsync((enabled ? Packages.Where(p => p == package || p.ConflictsWith(package)) : new[] { package }).Select(p => p.Id).ToHashSet(StringComparer.Ordinal));
    }

    // The desktop confirms replacements by ID. Recheck against the latest installed
    // packages and commit the entire selection once, preserving unrelated overlay changes.
    public async Task SetSelectionEnabledAsync(IReadOnlySet<string> ids, bool enabled, IReadOnlySet<string> approved)
    {
        var chosen = Packages.Where(p => ids.Contains(p.Id)).ToArray();
        if (chosen.Length != ids.Count || chosen.Length == 0)
            throw new InvalidOperationException("Model list changed. Refresh and try again.");
        var affected = new HashSet<string>(ids, StringComparer.Ordinal);
        var protectedIds = new HashSet<string>(StringComparer.Ordinal);
        if (enabled)
        {
            if (chosen.Any(p => !p.SupportsCurrentPlatform || chosen.Any(q => p != q && p.ConflictsWith(q))))
                throw new InvalidOperationException("The selected models cannot be enabled together.");
            foreach (var other in Packages.Where(p => !ids.Contains(p.Id) && chosen.Any(p.ConflictsWith)))
            {
                if (approved.Contains(other.Id)) affected.Add(other.Id);
                else protectedIds.Add(other.Id);
            }
        }
        foreach (var package in Packages.Where(p => affected.Contains(p.Id)))
            package.Enabled = enabled && ids.Contains(package.Id);
        await SaveCoreAsync(affected, protectedIds: protectedIds);
    }

    public async Task DisableAllAsync()
    {
        foreach (var package in Packages) package.Enabled = false;
        await SaveCoreAsync(Packages.Select(p => p.Id).ToHashSet(StringComparer.Ordinal), disableAll: true);
    }
}

internal sealed class BemBundleImport(string directory) : IDisposable
{
    public List<BemPackage> Packages { get; } = [];
    public List<string> Issues { get; } = [];
    public void Dispose()
    {
        // This directory is allocated internally with a fresh GUID, never from ZIP paths.
        if (Directory.Exists(directory)) Directory.Delete(directory, true);
    }
}
