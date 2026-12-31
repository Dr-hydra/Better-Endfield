#pragma once

#include <string_view>

namespace betterendfieldnext {

constexpr bool HasImageLookup(bool image, bool by_name, bool enumerate, bool image_name) {
    return image && (by_name || (enumerate && image_name));
}

// The manager emits a single key per line. Dependencies are evaluated before
// invoking a module, so a delayed assembly cannot trigger a second partial start.
inline bool ConfigEnabled(std::string_view config, std::string_view key) {
    while (!config.empty()) {
        auto end = config.find_first_of("\r\n");
        auto line = config.substr(0, end);
        if (line.starts_with(key) && line.size() > key.size() && line[key.size()] == '=') {
            auto value = line.substr(key.size() + 1);
            return value == "true" || value == "1";
        }
        if (end == config.npos) break;
        config.remove_prefix(end + 1);
    }
    return false;
}

enum class Dependencies { Waiting, Partial, Ready };

// A module can install hooks only once. Give late bindings a short opportunity
// to appear, then keep the independent features that are already usable.
template<class Has>
Dependencies ModuleDependencies(std::string_view name, std::string_view config, const Has& has) {
    using enum Dependencies;
    const auto required = [](bool present) { return present ? Ready : Waiting; };
    if (name == "voice.character")
        return required(has("Audio.Beyond.dll") && has("AK.Wwise.Unity.API.dll") && has("Gameplay.Beyond.dll"));
    if (name == "betterendfieldnext.model") {
        if (!has("Entry.Beyond.dll") || !has("UnityEngine.CoreModule.dll")) return Waiting;
        const bool model = ConfigEnabled(config, "model_replacement_enabled");
        const bool logo = ConfigEnabled(config, "logo_theme_enabled");
        const bool replacement = model && has("Common.Beyond.dll") && has("UnityEngine.AnimationModule.dll");
        const bool theme = logo && has("UnityEngine.UI.dll");
        if (!replacement && !theme) return Waiting;
        return (model && !replacement) || (logo && !theme) ? Partial : Ready;
    }
    if (name == "betterendfieldnext.ui") {
        const bool uid = ConfigEnabled(config, "hide_uid_enabled");
        const bool hud = ConfigEnabled(config, "hide_hud_enabled");
        const bool pc = ConfigEnabled(config, "pc_ui_enabled");
        const bool core = has("UnityEngine.CoreModule.dll");
        const bool layout = pc && has("Common.Beyond.dll");
        const bool hide = hud && (has("Gameplay.Beyond.dll") ||
            (core && (has("UnityEngine.UIModule.dll") || has("UnityEngine.UI.dll"))));
        if (!(uid && core) && !hide && !layout) return Waiting;
        return (uid && !core) || (hud && !hide) || (pc && (!layout || !has("Input.Beyond.dll"))) ? Partial : Ready;
    }
    if (name == "betterendfieldnext.camera") {
        const bool dither = ConfigEnabled(config, "disable_dither_enabled");
        const bool pause = ConfigEnabled(config, "pause_enabled");
        const bool free = ConfigEnabled(config, "free_camera_enabled");
        const bool follow = free && ConfigEnabled(config, "free_camera_follow_character");
        const bool mmd = ConfigEnabled(config, "mmd_enabled");
        const bool fov = ConfigEnabled(config, "global_fov_enabled");
        const bool core = (pause || free || mmd || fov) && has("UnityEngine.CoreModule.dll");
        const bool gameplay = (dither || mmd || follow) && has("Gameplay.Beyond.dll");
        const bool camera = core && (free || fov || mmd) && has("Cinemachine.dll");
        const bool actor = mmd && core && gameplay;
        if (!(dither && gameplay) && !(pause && core) && !camera && !actor) return Waiting;
        return ((dither || follow) && !gameplay) || (pause && !core) ||
            ((free || fov || mmd) && !camera) || (mmd && !actor) ? Partial : Ready;
    }
    if (name == "betterendfieldnext.actions") {
        if (!has("Gameplay.Beyond.dll") || !has("UnityEngine.CoreModule.dll") ||
                !has("UnityEngine.AnimationModule.dll") || !has("UnityEngine.ParticleSystemModule.dll")) return Waiting;
        return has("Audio.Beyond.dll") && has("AK.Wwise.Unity.API.dll") ? Ready : Partial;
    }
    if (name == "betterendfieldnext.weapon_appearance")
        return required(has("Common.Beyond.dll") && has("UnityEngine.CoreModule.dll"));
    if (name == "betterendfieldnext.display") return required(has("UnityEngine.CoreModule.dll"));
    if (name == "betterendfieldnext.media_screen")
        return required(has("UnityEngine.CoreModule.dll") && has("Gameplay.Beyond.dll"));
    return required(has("Gameplay.Beyond.dll"));
}

} // namespace betterendfieldnext
