using System.Text.Json;
using System.Text.Json.Serialization;
using BetterEndfieldNext.Core.Schema;
using BetterEndfieldNext.Core.Services;
using BetterEndfieldNext.UI.Models;
using BetterEndfieldNext.UI.Services;

namespace BetterEndfieldNext.Core.Serialization;

public sealed record PingResultDto(bool Pong, int Pid);
public sealed record OkResultDto(bool Ok, string? Key = null, string? ActionId = null, int? TotalCount = null);
public sealed record ToastEventDto(string Message);
public sealed record ProgressEventDto(string TaskId, int Percent, string Message);
public sealed record ModuleStateChangedEventDto(List<OverviewJumpCardDto> ActiveFeatures);
public sealed record ConfigChangedEventDto(string Key);
internal sealed record ConfigurationSnapshotDto(AppSettings App, ModConfiguration Mod, DisplayConfiguration Display)
{
    public string DisplayBackendName => Display.Backend.ToString();
}
internal sealed record GachaRecordsDto(List<GachaRecord> Records, Dictionary<string, GachaPoolInfo> Pools);
public sealed record CliSuccessDto(bool Ok, string Command, string Output);
public sealed record CliErrorDto(bool Ok, string Error);
public sealed record CliHelpDto(string Tool, string[] Commands, string[] Flags);

[JsonSourceGenerationOptions(
    PropertyNamingPolicy = JsonKnownNamingPolicy.CamelCase,
    DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
    WriteIndented = false)]
[JsonSerializable(typeof(bool))]
[JsonSerializable(typeof(double))]
[JsonSerializable(typeof(int))]
[JsonSerializable(typeof(string))]
[JsonSerializable(typeof(AppSettings))]
[JsonSerializable(typeof(ModConfiguration))]
[JsonSerializable(typeof(DisplayConfiguration))]
[JsonSerializable(typeof(FreeCameraExtras))]
[JsonSerializable(typeof(GachaSession))]
[JsonSerializable(typeof(GachaRecord))]
[JsonSerializable(typeof(List<GachaRecord>))]
[JsonSerializable(typeof(GachaPoolInfo))]
[JsonSerializable(typeof(Dictionary<string, GachaPoolInfo>))]
[JsonSerializable(typeof(HudPageSchema))]
[JsonSerializable(typeof(AppBootstrapDto))]
[JsonSerializable(typeof(OverviewJumpCardDto))]
[JsonSerializable(typeof(CombatSessionSummaryDto))]
[JsonSerializable(typeof(List<CombatSessionSummaryDto>))]
[JsonSerializable(typeof(PingResultDto))]
[JsonSerializable(typeof(OkResultDto))]
[JsonSerializable(typeof(ToastEventDto))]
[JsonSerializable(typeof(ProgressEventDto))]
[JsonSerializable(typeof(ModuleStateChangedEventDto))]
[JsonSerializable(typeof(ConfigChangedEventDto))]
[JsonSerializable(typeof(ConfigurationSnapshotDto))]
[JsonSerializable(typeof(GachaRecordsDto))]
[JsonSerializable(typeof(IReadOnlyList<MmdWork>))]
[JsonSerializable(typeof(CliSuccessDto))]
[JsonSerializable(typeof(CliErrorDto))]
[JsonSerializable(typeof(CliHelpDto))]
[JsonSerializable(typeof(JsonElement))]
internal partial class BeJsonContext : JsonSerializerContext
{
}
