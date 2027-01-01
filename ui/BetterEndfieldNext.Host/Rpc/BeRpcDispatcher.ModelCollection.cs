using System.Text.Json;
using BetterEndfieldNext.Core.Services;

namespace BetterEndfieldNext.Host.Rpc;

public sealed partial class BeRpcDispatcher
{
    private static HashSet<string> ModelIds(JsonElement? parameters, string key) =>
        RequiredParameter(parameters, key).EnumerateArray().Select(item =>
            item.GetString() ?? throw new ArgumentException(key)).ToHashSet(StringComparer.Ordinal);

    // Local library metadata follows stable package IDs, never the versioned filenames.
    // Access is serialized with package changes by _libraryGate.
    private sealed class ModelCollection
    {
        public HashSet<string> Favorites { get; init; } = [];
        public Dictionary<string, HashSet<string>> Groups { get; init; } = [];

        [System.Text.Json.Serialization.JsonExtensionData]
        public Dictionary<string, JsonElement>? Extra { get; init; }

        private bool damaged;

        private static string Location(BemPackageService service) => Path.Combine(service.Root, "collection.json");

        public static ModelCollection Load(BemPackageService service)
        {
            var path = Location(service);
            if (!File.Exists(path)) return new();
            try
            {
                var data = JsonSerializer.Deserialize<ModelCollection>(File.ReadAllBytes(path), DesktopJson);
                if (data?.Favorites != null && data.Groups != null && data.Groups.Values.All(ids => ids != null))
                    return data;
            }
            catch (JsonException) { }
            // Keep browsing available. The first explicit edit below archives
            // the unreadable bytes atomically instead of overwriting them.
            return new() { damaged = true };
        }

        public void EditGroup(BemPackageService service, JsonElement? parameters)
        {
            string original = RequiredParameter(parameters, "original").GetString() ?? "";
            string name = RequiredParameter(parameters, "name").GetString()?.Trim() ?? "";
            if (original.Length > 0 && !Groups.Remove(original))
                throw new ArgumentException("Group no longer exists.");
            if (name.Length > 0)
            {
                if (Groups.Keys.Any(group => group.Equals(name, StringComparison.OrdinalIgnoreCase)))
                    throw new ArgumentException("Group already exists.");
                var ids = ModelIds(parameters, "ids");
                if (ids.Except(service.Packages.Select(p => p.Id)).Any())
                    throw new ArgumentException("Model list changed.");
                Groups.Add(name, ids);
            }
            Save(service);
        }

        public void Save(BemPackageService service)
        {
            Directory.CreateDirectory(service.Root);
            string temp = Path.Combine(service.Root, Guid.NewGuid() + ".tmp");
            try
            {
                File.WriteAllBytes(temp, JsonSerializer.SerializeToUtf8Bytes(this, DesktopJson));
                var path = Location(service);
                if (damaged)
                {
                    File.Replace(temp, path, path + "." + Guid.NewGuid().ToString("N") + ".bak");
                    damaged = false;
                }
                else File.Move(temp, path, true);
            }
            finally { if (File.Exists(temp)) File.Delete(temp); }
        }
    }
}
