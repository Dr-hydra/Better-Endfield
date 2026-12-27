#pragma once
// Runtime mesh upload representation. These structs are NOT the BEMv1 wire format.
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "material_overrides.h"
namespace BetterEndfieldNext::CustomModel {
constexpr uint32_t kMaxBemComponents = 64;
// BEM 1.2 limits; 1.0/1.1 packages keep their own tighter limits in bem.cpp.
constexpr uint32_t kMaxBemTextures = 64;
constexpr uint32_t kMaxBemTextureBytes = 256u * 1024u * 1024u;
constexpr uint64_t kMaxBemResidentBytes = 1536ull * 1024ull * 1024ull;
constexpr uint32_t kBemFlagIndex16 = 1u << 2;
constexpr uint32_t kBemFlagRawStream0 = 1u << 5;
constexpr uint32_t kBemFlagRawStream1 = 1u << 6;
constexpr uint32_t kBemFlagRawStream2 = 1u << 7;
constexpr uint32_t kBemFlagTextures = 1u << 8;
#pragma pack(push, 1)
struct BemFileHeader {
    char magic[8];
    uint32_t version;
    uint32_t component_count;
    uint32_t texture_count;
    uint32_t flags;
    uint32_t reserved;
};
#pragma pack(pop)
static_assert(sizeof(BemFileHeader) == 28);

#pragma pack(push, 1)
struct BemComponentHeaderRaw {
    uint32_t component_id;
    // Source index count is an additional compatibility check, not resource identity.
    uint32_t original_index_count;
    uint32_t vertex_count;
    uint32_t index_count;
    uint32_t max_bone;
    uint32_t stream_count;
    uint32_t stride0;
    uint32_t stride1;
    uint32_t stride2;
    uint32_t index_element_size; // v24: 2; v25: 2 or 4 (explicit UInt32 extension)
    uint32_t reserved0;
    uint32_t flags;
    uint32_t reserved1;
};
#pragma pack(pop)
static_assert(sizeof(BemComponentHeaderRaw) == 52);

// A component the mod does not replace is still carried, so the runtime can
// identify its renderer while working out which components bind each texture.
constexpr uint32_t kComponentFlagHidden = 1u << 0;
constexpr uint32_t kComponentFlagNoGeometry = 1u << 1;

#pragma pack(push, 1)
struct BemTextureEntryRaw {
    uint32_t width;
    uint32_t height;
    uint32_t mip_count;
    uint32_t data_size;
    // How to rebuild the replacement surface: the DDS payload's own format.
    int32_t create_format;
    int32_t create_srgb;
    // How to find the slot it belongs to: the format of the original texture
    // EFMI's content hash identifies, which is what the live material still
    // holds. These two differ whenever the mod ships a re-encoded replacement.
    int32_t slot_format;
    int32_t slot_srgb;
    // Which components' draws sampled the original texture. This is the actual
    // slot key: the same set can be computed from the live materials, so a
    // texture EFMI saw in exactly components {1,4} is the one texture both the
    // face and the eyebrow material bind.
    uint32_t component_mask;
    // Internal compatibility fields used by upload helpers, never serialized by BEMv1.
    int32_t explicit_slot;
    uint32_t name_length;
    uint32_t reserved;
};
#pragma pack(pop)
static_assert(sizeof(BemTextureEntryRaw) == 48);

struct BemTexture {
    BemTextureEntryRaw info{};
    std::string name;
    std::vector<uint8_t> data;  // complete block-compressed mip chain
    std::string original_name;
    // LoadBem(..., defer_texture_payloads=true) leaves `data` empty and records
    // the package extent of this entry. DecodeBemTexturePayload decodes exactly
    // one texture on demand, so a caller can release it right after upload.
    uint32_t payload_id = UINT32_MAX, payload_codec = 0;
    uint64_t payload_offset = 0, payload_stored = 0;
    bool Deferred() const { return data.empty() && payload_id != UINT32_MAX; }
};
// Package generation a deferred texture belongs to. Decoding refuses a file
// whose size or write time changed after the selection was loaded.
struct BemPayloadSource {
    std::filesystem::path path;
    uint64_t file_size = 0;
    int64_t write_time = 0;
    bool zip = false; // payload_offset then identifies a ZIP member, not a raw byte offset.
};

// Section 10 sparse position record. During decoding, index is a mesh vertex.
// Once published it addresses BemMorphSet::vertices and the matching accumulator
// directly, so a driver tick needs no per-delta vertex lookup.
struct BemMorphDelta {
    uint32_t index;
    float dx, dy, dz;
};
struct BemMorphFrame {
    uint32_t tick = 0;
    bool neutral = false;  // authored as "neutral": no payload, no displacement
    std::vector<BemMorphDelta> deltas;
};
// One `mesh_deformations` channel lowered onto the mesh it belongs to. The
// parameter tick domain is copied from the manifest so a normalised driver
// weight can be mapped onto the frame ladder without the JSON again.
struct BemMorphChannel {
    std::string parameter;
    uint32_t min_tick = 0, max_tick = 0, step = 1, neutral_tick = 0;
    std::vector<BemMorphFrame> frames;  // ascending by tick
    // Frames and weights the load-time parameter tick selected. A driver that
    // takes over one parameter replays these for every channel it does not
    // drive, so the authored pose of the other sliders survives playback.
    std::vector<std::pair<uint32_t, float>> settled;
};

// Runtime morph source for one component: the channels plus the position stream
// as delivered by the package. `base` is kept whole because a partial
// vertex-buffer upload writes contiguous bytes and the stride between two
// touched vertices also carries skin and UV data that must stay intact.
struct BemMorphSet {
    std::vector<BemMorphChannel> channels;
    std::vector<uint32_t> vertices;  // ascending, union over every channel
    uint32_t stream = 0, offset = 0, stride = 0;
    std::vector<uint8_t> base;
};

struct BemSkeletonNode {
    std::string path, parent, source_path, driver, driver_source_path;
    std::array<float, 10> source_rest{}, target_rest{};
};
struct BemSkeletonResource {
    std::string resource_id, root_path;
    std::vector<BemSkeletonNode> nodes;
};
struct BemPropOffset {
    std::string anchor_path, prop_name;
    std::array<float, 3> translation{};
    std::array<float, 4> rotation{0.f,0.f,0.f,1.f};
};
using BemPropOffsets = std::vector<BemPropOffset>;

struct BemComponentPalette {
    std::string resource_id;
    std::vector<std::string> bone_paths;
    std::vector<std::array<float, 16>> bindposes;
};

// Adds one channel's weighted deltas into `accumulated`, which holds 3 floats
// per entry of BemMorphSet::vertices. A negative weight replays the load-time
// weights, which is how a paused driver hands its parameter back. Kept free of
// engine calls and of exceptions: it runs inside the render tick and is unit
// tested directly.
void SampleMorphChannel(const BemMorphChannel& channel, const BemMorphSet& set,
    float range_low, float range_high, float weight, std::vector<float>& accumulated);

// BEMv1 resources lowered into the established native upload representation.
struct BemComponent {
    bool skip_validation = false;
    bool static_mesh = false; // BEM 1.4 MeshRenderer + MeshFilter, no skin/palette.
    BemComponentHeaderRaw info{};
    std::array<std::vector<uint8_t>, 3> streams;
    std::vector<uint8_t> indices;
    uint32_t layout_crc=0; // v25 exact native VertexAttributeDescriptor sequence
    // v25: palette indices in the packed skin stream address this table.
    struct BoneSource { uint32_t component, index, name_crc; };
    // `textures` is a bit mask over BemPocData::textures (at most kMaxBemTextures).
    struct Draw { uint32_t start, count, material_component, material_slot, material_crc, reserved; uint64_t textures; };
    struct KeepMaterialOverride { uint32_t material_slot, material_crc; uint64_t textures; };
    std::vector<BoneSource> bones;
    std::vector<Draw> draws;
    std::vector<BemMaterialOverrides> draw_material_overrides;
    std::vector<KeepMaterialOverride> keep_material_overrides;
    std::vector<std::string> keep_material_names;
    std::vector<std::array<int32_t,4>> attributes;
    std::vector<std::string> bone_names, material_names;
    std::vector<BemComponentPalette> skeleton_palettes;
    // BEM 1.2: other names a resource's renderer may carry for palette bone i
    // (a bone the game names differently in its world and UI skeletons).
    std::vector<std::vector<std::string>> bone_aliases;
    // Alias names split by resource: [0] world, [1] UI.
    std::vector<std::array<std::vector<std::string>,2>> bone_aliases_by_resource;
    // Sections 10 and 13 runtime morph source. Null unless this mesh owns at
    // least one mesh_deformations channel; shared because a component can be
    // built into more than one live mesh (world and UI) with identical samples.
    std::shared_ptr<const BemMorphSet> morph;
    // Largest number of nonzero influences in a worker-verified skin stream.
    // Zero means the stream has not been verified. This is never serialized.
    uint8_t validated_influences = 0;
    // The live runtime preserves a failed slot so donor IDs stay stable.
    // Strict import and validation paths never return an omitted component.
    bool runtime_omitted = false;
    std::string omission_reason;
    // Local info.component_id addresses this resource's donor table. Offline
    // prefab bindings instead refer to the original manifest table.
    uint32_t manifest_component_id=UINT32_MAX;
    bool BoneNameMatches(size_t i, std::string_view name) const {
        if (bone_names[i] == name) return true;
        if (i < bone_aliases.size())
            for (const auto& alias : bone_aliases[i]) if (alias == name) return true;
        return false;
    }
    bool BoneNameMatchesForResource(size_t i, std::string_view name, size_t resource) const {
        if (i >= bone_names.size()) return false;
        if (bone_names[i] == name) return true;
        if (i < bone_aliases_by_resource.size() && resource < 2)
            for (const auto& alias : bone_aliases_by_resource[i][resource]) if (alias == name) return true;
        return false;
    }
};
static_assert(sizeof(BemComponent::BoneSource) == 12);
static_assert(sizeof(BemComponent::Draw) == 32);
static_assert(sizeof(BemComponent::KeepMaterialOverride) == 16);

struct BemPocData {
    BemFileHeader header{};
    std::vector<BemComponent> components;
    std::vector<BemSkeletonResource> skeletons;
    std::vector<std::pair<std::string,BemPropOffsets>> prop_offsets;
    std::vector<BemTexture> textures;
    BemRootOffset root_offset;
    bool skip_validation = false; // Developer option, never read from a package.
    bool loading_optimization = false; // Experimental runtime option, never read from a package.
    // Set only for deferred texture payloads. Metadata only (path/size/time).
    std::shared_ptr<const BemPayloadSource> payload_source;
    // Wire format, independent of the selected geometry/appearance dialect.
    uint16_t major = 1, minor = 0;
    std::string prefab_plan_json;
    bool HasPrefabPlan() const { return !prefab_plan_json.empty(); }
};

struct BemSelectionMetadata;
struct BemResourceInfo {
    std::string id, name, asset_path;
    std::vector<std::string> platforms;
    uint32_t lod = 0;
    std::vector<uint32_t> component_ids; // Manifest-global IDs, lowered per load.
};
struct BemPackageInfo {
    uint16_t major = 1, minor = 0;
    std::string package_id, name, author, version, character_id;
    // character_id remains the owner ID for legacy UI integrations.
    std::string target_kind = "character", target_id;
    // Provenance batch label copied from the catalog the package was built from.
    std::string revision;
    std::vector<std::string> resource_keys;
    std::vector<BemResourceInfo> resources;
    std::vector<std::string> component_resources, component_paths;
    std::vector<bool> component_static;
    std::string world_resource, ui_resource, default_appearance;
    std::string default_options, option_groups_json, selection_constraints_json;
    // BEM 1.3 position morph controls. Saved values are UInt32 ticks, not floats.
    std::string default_parameters, parameter_groups_json;
    // Authored frame ticks for bounded native validator sampling, parallel to parameters.
    std::vector<std::vector<uint32_t>> parameter_frame_values;
    std::vector<std::string> appearances, component_names;
    std::vector<uint32_t> original_counts;
    // Section 15 game baseline. Empty when the package predates the field, and
    // `baseline_hotfix` is -1 then. The values are lookup keys for version-based
    // repairs, never compared by magnitude, so this is metadata only.
    std::string baseline_windows, baseline_android;
    int baseline_hotfix = -1;
    // Validated manifest for metadata-only management/selection. No payload bytes.
    std::string manifest_json;
    std::shared_ptr<const BemSelectionMetadata> selection_metadata;
    // Preserve the authored plan rather than expanding it for a particular
    // platform, target or game baseline. Empty entries need no runtime work.
    std::string prefab_plan_json;
    bool HasPrefabPlan() const { return !prefab_plan_json.empty(); }
    bool UsesOptions() const { return major==1 ? minor!=0 : !option_groups_json.empty(); }
    bool prefab_extension=false, global_scope=false, prefab_bundle=false, events_only=false;
    bool has_drivers=false;
    bool IsPrefabOverlay() const { return prefab_extension; }
    bool HasGlobalScope() const { return global_scope; }
    bool HasPrefabBundle() const { return prefab_bundle; }
};
struct BemSelection {
    std::string options, parameters, parameters_saved;
    std::vector<std::string> available_groups, available_parameters;
};
// Deferred texture decoding is also used by strict tools, so runtime recovery
// is an explicit choice independent of the streaming and creator preferences.
enum class BemLoadMode { Strict, Runtime };
// Management reads metadata, including the 1.6 skeleton directory if present.
// Full validation remains the responsibility of the loader.
bool ReadBemManagementInfo(const std::filesystem::path&, BemPackageInfo&, std::string& error,
    bool skip_validation = false, BemLoadMode mode = BemLoadMode::Strict);
bool ResolveBemSelection(const BemPackageInfo&, std::string_view options,
    std::string_view parameters_saved, BemSelection&, std::string& error);
struct BemLoadStats {
    std::vector<uint32_t> payload_ids;
    uint64_t decoded_cache_peak_bytes = 0, decoded_cache_remaining_bytes = 0;
    uint64_t payload_copy_bytes = 0, payload_move_bytes = 0;
};
// Conservative decoded backing bound (cache, output copies and morph playback).
// Excludes compressed input, decoder workspace and metadata allocations.
struct BemLoadPlan {
    BemPackageInfo package;
    uint64_t decoded_payload_bytes = 0;
    uint64_t reservation_bytes = 0;
    std::vector<uint32_t> payload_ids;
};
bool ReadBemLoadPlan(const std::filesystem::path&, BemLoadPlan&, std::string& error,
    std::string_view appearance = {}, bool skip_validation = false,
    std::string_view parameters = {}, bool defer_texture_payloads = false,
    std::string_view resource_id = {}, BemLoadMode mode = BemLoadMode::Strict);
bool ReadBemPackageInfo(const std::filesystem::path&, BemPackageInfo&, std::string& error, bool skip_validation = false,
    BemLoadMode mode = BemLoadMode::Strict);
bool ResolveBemParameters(const BemPackageInfo&, std::string_view requested,
    std::string& canonical, std::string& error);

constexpr uint32_t kBemStreamCount = 3;
constexpr int32_t kIndexElementSize = 2;


bool ParseBem(std::span<const uint8_t> bytes, BemPocData& output, std::string& error,
    bool skip_validation = false, bool loading_optimization = false,
    std::string_view resource_id = {});
// A failed runtime load may report that every requested change in this
// resource was omitted. Importers can still inspect another independent root.
bool LoadBem(const std::filesystem::path& path, BemPocData& output, std::string& error,
    std::string_view appearance = {}, BemLoadStats* stats = nullptr, bool skip_validation = false,
    bool loading_optimization = false, std::string_view parameters = {},
    uint64_t max_decoded_reservation = UINT64_MAX, bool defer_texture_payloads = false,
    std::string_view resource_id = {}, BemLoadMode mode = BemLoadMode::Strict,
    bool* all_components_omitted = nullptr);
// Writes one payload's decoded bytes to `output` (binary BEM and ZIP alike).
// Used for self-contained driver sound effects: the payload is materialised
// once on disk because both platform audio backends need a file path.
bool ExtractBemPayload(const std::filesystem::path& package, uint32_t payload_id,
    const std::filesystem::path& output, std::string& error);
// Reads and decodes one deferred texture entry (streaming Zstd; the stored
// bytes are never held whole). `output` receives exactly info.data_size bytes.
bool DecodeBemTexturePayload(const BemPayloadSource& source, const BemTexture& texture,
    std::vector<uint8_t>& output, std::string& error);
// Streams validated decoded bytes in bounded chunks. Consumers must discard partial
// results on failure. An optional Zstd window limit bounds preview decoder memory.
bool VisitBemTexturePayload(const BemPayloadSource& source, const BemTexture& texture,
    const std::function<void(std::span<const uint8_t>)>& consume, std::string& error,
    int max_window_log = 0);
} // namespace BetterEndfieldNext::CustomModel
