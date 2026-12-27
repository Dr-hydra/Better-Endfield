#pragma once

#include "../../../shared/third_party/nlohmann/json.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace BetterEndfieldNext::CustomModel::Prefab::Events {

// Paths resolve relative to the bound visual hierarchy. The host retains
// original values for restoration and can reject any individual write.
struct Action {
    enum class Kind { Active, Trs, Light, Particle, Trail, Cloth, Material };
    Kind kind{};
    std::string path;
    std::optional<bool> active, enabled, playing;
    std::optional<std::array<float,3>> position, scale;
    std::optional<std::array<float,4>> rotation, color; // xyzw, rgba
    std::optional<float> intensity, range;
    std::optional<float> trail_time,start_width,end_width;
    std::string cloth_group,property;
    std::optional<float> scalar;
    int32_t slot=0;
    // Sampled motion only. Ordinary TRS actions remain immediate local writes.
    float motion_weight=1.f;
    bool motion_override=false;
};
using Sink = std::function<bool(const Action&)>;

// AnimatorStateInfo.shortNameHash and cumulative normalizedTime for one layer.
struct MotionSample { int32_t id{}; float normalized{}; bool loop{}; };
struct MotionSource {
    std::string animator;
    int32_t layer{};
    std::vector<std::string> paths; // Unique track targets for one binding pass.
    std::optional<bool> loop; // Override only the visual sampling of this entry.
};

// Compile one entry's optional "events" block once. Shared programs never
// contain Unity references or mutable state. No usable rules or tracks returns null.
struct Program;
struct VisualTargets {
    std::set<std::string> paths,cloth_groups;
};
std::shared_ptr<const Program> Compile(const nlohmann::json& events,
                                       std::vector<std::string>* warnings=nullptr);

class Instance {
public:
    explicit Instance(std::shared_ptr<const Program> program={});
    Instance(const Instance&)=delete;
    Instance& operator=(const Instance&)=delete;
    Instance(Instance&&) noexcept;
    Instance& operator=(Instance&&) noexcept;
    ~Instance();

    bool Active() const noexcept;
    bool HasTimers() const noexcept;
    std::string_view State() const noexcept;
    const MotionSource* Motion() const noexcept;
    const VisualTargets* Targets() const noexcept;

    // Use the same monotonic millisecond clock throughout an instance's life.
    // Duplicate enter/exit and reentrant calls have no effect. Exit disarms
    // timers and forgets local variables so pool reuse starts from defaults.
    void Enter(uint64_t nowMs,const Sink& sink,const std::map<std::string,std::string>& options={});
    void Emit(std::string_view name,uint64_t nowMs,const Sink& sink);
    // A missing sample exits the previous action. Only delta receives sampled
    // local pose tracks (relative by default, optionally absolute).
    void Animate(std::optional<MotionSample> sample,uint64_t nowMs,const Sink& sink,const Sink& delta);
    void Tick(uint64_t nowMs,const Sink& sink);
    void Exit(uint64_t nowMs,const Sink& sink);

private:
    struct Runtime;
    std::unique_ptr<Runtime> runtime_;
};

} // namespace BetterEndfieldNext::CustomModel::Prefab::Events
