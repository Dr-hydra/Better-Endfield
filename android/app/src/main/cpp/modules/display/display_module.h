#pragma once

#include "modules/module.h"
#include "core/hook_broker.h"
#include "core/runtime.h"

namespace betterendfieldnext {

// Ships the engine's own display controls to the user: the render resolution the
// game asks Unity for, and the frame-rate ceiling it installs.
//
// Nothing is clamped here. A configured value is exactly what the engine
// receives, because the feature exists to remove the game's own caps; picking a
// "safe" upper bound would put back the limit the user is trying to lift. The
// only guard is the hardware one: a buffer size the GPU cannot create is left to
// fail at the engine, which reports it in its own log.
class DisplayModule final : public Module {
public:
    const char* Id() const override { return "betterendfieldnext.display"; }
    ModuleResult Start(Il2CppRuntime& runtime) override;

private:
    HookBroker hook_broker_;
    void* resolution_stub_ = nullptr;
    void* frame_rate_stub_ = nullptr;
    void* geometry_stub_ = nullptr;
    void* surface_rate_stub_ = nullptr;
    void* dpi_factor_stub_ = nullptr;
};

}  // namespace betterendfieldnext
