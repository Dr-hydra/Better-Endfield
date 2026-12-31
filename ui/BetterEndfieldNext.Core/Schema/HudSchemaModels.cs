using System.Text.Json;
using System.Text.Json.Serialization;

namespace BetterEndfieldNext.Core.Schema;

public sealed class HudPageSchema
{
    public string ModuleId { get; init; } = "";
    public string ModuleCode { get; init; } = "";
    public string Title { get; init; } = "";
    public string Breadcrumb { get; init; } = "";
    public string? MasterToggleKey { get; init; }
    public bool? MasterToggleValue { get; init; }
    public string? GuideTitle { get; init; }
    public List<string>? GuideSteps { get; init; }
    public List<HudTabSchema> Tabs { get; init; } = [];
}

public sealed class HudTabSchema
{
    public string Id { get; init; } = "";
    public string Title { get; init; } = "";
    public List<HudSectionSchema> Sections { get; init; } = [];
}

public sealed class HudSectionSchema
{
    public string Id { get; init; } = "";
    public string Title { get; init; } = "";
    public string? InfoTooltip { get; init; }
    public bool Collapsible { get; init; }
    public bool CollapsedByDefault { get; init; }
    public List<HudFieldSchema> Fields { get; init; } = [];
}

/// <summary>
/// Supported Control Types rendered by C++ hud_design Schema Renderer:
/// "toggle", "slider", "segmented", "dropdown", "keycap", "path", "color", "text", "button", "action_row", "stat_gauge", "jump_card"
/// </summary>
public sealed class HudFieldSchema
{
    public string Key { get; init; } = "";
    public string Label { get; init; } = "";
    public string Type { get; init; } = "toggle";
    public JsonElement? Value { get; init; }
    public double? Min { get; init; }
    public double? Max { get; init; }
    public double? Step { get; init; }
    public string? Unit { get; init; }
    public List<HudOptionSchema>? Options { get; init; }
    public List<string>? Pills { get; init; }
    public string? Info { get; init; }
    public string? ActionId { get; init; }
    public string? TargetModuleId { get; init; }
    public string? ImageBase64 { get; init; }
}

public sealed class HudOptionSchema
{
    public string Value { get; init; } = "";
    public string Label { get; init; } = "";
}

public sealed class OverviewJumpCardDto
{
    public string ModuleId { get; init; } = "";
    public string Title { get; init; } = "";
    public string Summary { get; init; } = "";
    public bool Enabled { get; init; }
    public string? Pill { get; init; }
}

public sealed class AppBootstrapDto
{
    public string Version { get; init; } = BetterEndfieldNext.Core.Services.UpdateService.CurrentVersion;
    public string GameExecutablePath { get; init; } = "";
    public bool GamePathValid { get; init; }
    public string LoaderMode { get; init; } = Models.AppSettings.DefaultLoaderMode;
    public string Language { get; init; } = "System";
    /// <summary>启动时是否自动检查更新（关于页开关的初值）。</summary>
    public bool AutoCheckUpdates { get; init; } = true;
    public bool AutoUpdateResources { get; init; } = true;
    public List<OverviewJumpCardDto> ActiveFeatures { get; init; } = [];
}
