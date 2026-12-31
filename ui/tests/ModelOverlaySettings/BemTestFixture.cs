using System.Text.Json;
using System.Text.Json.Nodes;

namespace BetterEndfieldNext.Core.Services;

// All callers assign isolated profile roots before constructing a package service.
internal static class ConfigurationService
{
    internal static string SettingsDirectory { get; set; } = "";
}

internal static class BemTestFixture
{
    internal static JsonObject Character(string id, string character) => new()
    {
        ["schema"] = 1, ["package_id"] = id, ["name"] = "Test " + id, ["author"] = "Synthetic", ["version"] = "1.0",
        ["target"] = new JsonObject
        {
            ["platform"] = "windows-x64", ["character_id"] = character,
            ["world_resource"] = character + ".world", ["ui_resource"] = character + ".ui"
        },
        ["option_groups"] = new JsonArray()
    };

    // Metadata-only packages exercise the desktop reader. Native payload
    // validation uses the dedicated format and importer fixtures.
    internal static void Write(string path, JsonObject manifest, ushort minor)
    {
        byte[] bytes = JsonSerializer.SerializeToUtf8Bytes(manifest);
        using var writer = new BinaryWriter(File.Create(path));
        writer.Write("BEM\0PKG\0"u8);
        writer.Write((ushort)1); writer.Write(minor); writer.Write(40u);
        writer.Write((ulong)(40 + bytes.Length)); writer.Write((ulong)bytes.Length);
        writer.Write(0u); writer.Write(0u); writer.Write(bytes);
    }
}
