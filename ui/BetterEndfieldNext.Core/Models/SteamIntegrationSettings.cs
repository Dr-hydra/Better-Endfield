namespace BetterEndfieldNext.Core.Models;

internal sealed class SteamIntegrationSettings
{
    public string SteamExecutablePath { get; set; } = "";
    public string LibraryPath { get; set; } = "";
    public bool AutoUpdateMetadata { get; set; } = true;
    public bool LaunchAsAdministrator { get; set; }

    [System.Text.Json.Serialization.JsonExtensionData]
    public Dictionary<string, System.Text.Json.JsonElement>? AdditionalSettings { get; set; }
}
