namespace BetterEndfieldNext.Core.Services;

public sealed record DisplayDll(string Name, string Version);
public sealed record DisplayComponentState(
    DisplayDll[] Files, string[] Names, bool HasIni, string? Error, Dictionary<string, string> Settings, bool UsesFfx);
public sealed record DisplayFilesState(
    string Directory, string[] Occupied, DisplayComponentState OptiScaler, DisplayComponentState ReShade);
