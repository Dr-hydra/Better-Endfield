#pragma once
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <cstdint>
#include <memory>

namespace BetterEndfieldNext::CustomModel {
// Unity names an instance "<prefab>(Clone)". Formation and model pools
// append instance labels such as "_slot2" and "#27" to that name.
inline std::string_view ResourceBaseName(std::string_view name) {
    if (const auto clone=name.find("(Clone)");clone!=std::string_view::npos)
        return name.substr(0,clone);
    if (const auto hash=name.rfind('#');hash!=std::string_view::npos && hash+1<name.size() &&
        name.find_first_not_of("0123456789",hash+1)==std::string_view::npos) return name.substr(0,hash);
    return name;
}
struct ComponentIdentity {
    const char* name;
    uint32_t indices;
    const char* receiver_path = "";
    bool static_mesh = false;
    // Resources compact their component lists independently; driver bindings
    // still address the package-wide target.components table.
    uint32_t manifest_id = UINT32_MAX;
};
// Authored distribution identity (BEM section 15). An absent label is a current
// package, never a request to infer an old version from the mesh or filename.
struct PackageBaseline {
    std::string_view windows,android;
    int hotfix = -1;
    constexpr bool Known() const { return !windows.empty() && !android.empty() && hotfix>=0; }
    constexpr bool operator==(const PackageBaseline&) const = default;
};
struct CharacterAdapter {
    const char* id;
    const char* world_resource;
    const char* ui_resource;
    const char* default_package;
    bool union_texture_masks;
    std::span<const ComponentIdentity> components;
    const char* resource_id = "";
    const char* asset_path = "";
    uint32_t receiver_lod = 0;
    bool explicit_resource = false;
    PackageBaseline baseline{};
    bool bem2 = false;
    uint32_t ManifestComponent(uint32_t local) const {
        return local<components.size() && components[local].manifest_id!=UINT32_MAX?
            components[local].manifest_id:local;
    }
};
struct EnabledMod {
    const CharacterAdapter* adapter = nullptr;
    std::filesystem::path package;
    std::string appearance;
    bool skip_validation = false;
    bool loading_optimization = false;
    std::string selection_key;
    std::string parameters;
    std::string drivers;
    std::string resource_id;
    std::string package_id; // Conflict/reload identity independent of owner ID.
    std::string section;
    std::string prefab_plan_json;
    bool attachment=false;
    bool prepared_world=false, prepared_ui=false;
    // Keep the adapter's source format intact. A failed private build can
    // still use the original package reader and platform donor mapping.
    bool migrate_legacy=false;
    bool weapon=false;
    bool runtime_world=false, runtime_ui=false;
    bool UsesPrefab() const { return adapter && (adapter->bem2 || migrate_legacy); }
    bool HasArchive(std::string_view resource) const {
        return adapter && ((prepared_world && resource==adapter->world_resource) ||
            (prepared_ui && resource==adapter->ui_resource));
    }
    bool PreparedFor(std::string_view resource) const {
        return HasArchive(resource) || BuildsLocally(resource);
    }
    bool BuildsLocally(std::string_view resource) const {
        return adapter && ((runtime_world && resource==adapter->world_resource) ||
            (runtime_ui && resource==adapter->ui_resource));
    }
    std::filesystem::file_time_type prefab_stamp{};
    std::filesystem::path prefab_cache; // current.json, adjacent to the installed BEM unless overridden.
    bool has_drivers=true; // Unknown until manifest metadata is available.
};
struct OwnedCharacterAdapter {
    std::string id, world, ui;
    std::string resource_id, asset_path;
    std::string baseline_windows,baseline_android;
    std::vector<std::string> names;
    std::vector<std::string> receiver_paths;
    std::vector<ComponentIdentity> components;
    CharacterAdapter adapter{};
};
struct ModRegistry {
    bool standalone_lod = false;
    bool skip_validation = false;
    bool hot_switch = false;
    bool compatibility_mode = false;
    bool force_apply = false; // Experimental runtime force apply, latched at game startup.
    bool clone_support = false; // Experimental, latched at game startup.
    bool release_retired_resources = false; // Experimental delayed cleanup, latched at startup.
    // Payload move/release parsing; verified byte-identical, always on.
    bool loading_optimization = true;
    // Optional: fewer render-thread syncs while uploading (faster, higher peak).
    bool fast_loading = true;
    int probe_level=0;
    std::string probe_hotkey="CTRL+SHIFT+F9";
    std::vector<std::string> rejected_sections;
    std::vector<EnabledMod> enabled;
    std::vector<std::string> diagnostics;
    std::vector<std::shared_ptr<OwnedCharacterAdapter>> owned_adapters;
    const EnabledMod* Match(std::string_view resource) const;
};
std::span<const CharacterAdapter> CharacterAdapters();
bool ParseModRegistry(std::string_view ini, const std::filesystem::path& package_root,
    ModRegistry& output, std::string& error);
}
