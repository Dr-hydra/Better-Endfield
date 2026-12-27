#pragma once

#include "../../../shared/include/BetterEndfieldNext/ModuleApi.h"
#include "../mod_registry.h"
#include "../bem.h"

namespace BetterEndfieldNext::CustomModel::Prefab {

// Called by the model module. The owner serializes this API on Unity's
// main thread and excludes reentry from the original completion callback.
// Per-delivery observations use only private resources. No raw managed
// pointer escapes the transfer. The caller resolves live instances by path.
struct DriverTarget {
    std::string path;
    uint32_t component{};
    int32_t mesh_id{};
    std::vector<std::pair<uint32_t,int32_t>> materials;
    std::vector<BemMaterialOverrides> overrides;
    std::shared_ptr<const BemMorphSet> morph;
};
struct UploadHooks {
    void (*preserve_mips)(void* texture,int32_t levels){};
    // A null texture denotes the mesh's raw vertex and index buffers.
    void (*submitted)(void* texture,uint64_t bytes){};
    void (*geometry)(void* mesh,const BemComponent& component){};
};
void Initialize(const BE_HostApiV1* host,UploadHooks uploads={});
void ForgetRoot(int32_t instanceId) noexcept;
void Shutdown();
// Called only when the registry or a cache generation changes.
bool HasRoute(const EnabledMod& mod, std::string_view resource) noexcept;

class Transfer final {
public:
    Transfer() noexcept;
    Transfer(const Transfer&) = delete;
    Transfer& operator=(const Transfer&) = delete;
    ~Transfer();

    // Keep this object alive until the game has accepted the result. nullptr
    // leaves normal resource delivery in the caller's hands.
    enum class Pass { All, BeforeLocal, AfterLocal };
    void* Prepare(void* original, const EnabledMod& mod, std::string_view resource,
                  bool fastLoading,Pass pass=Pass::All,bool deferCache=false) noexcept;
    // Available only for a successfully filled light root. Geometry and
    // texture payloads are already gone. Lifetime ends at ~Transfer.
    const BemPocData* Bindings() const noexcept;
    // The archive supplies the rig and native components; bind the appearance
    // from the installed BEM using this platform's regular mesh path.
    bool BindModel() const noexcept;
    // A known incompatible component cannot be deserialized safely. The
    // caller can still bind the portable geometry to the current game root.
    bool LayoutMismatch() const noexcept { return !state_ && layout_mismatch_; }
    std::vector<DriverTarget> TakeTargets() noexcept;
    void Commit() noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
    bool layout_mismatch_=false;
};

} // namespace BetterEndfieldNext::CustomModel::Prefab
