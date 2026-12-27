#pragma once
#include "../modules/custom_model/bem_preview.h"
#include <map>
#include <stdexcept>

namespace BetterEndfieldNext::CustomModel {
inline bool PreviewCommand(const std::map<std::string,std::string>& args,
                           const std::function<void()>& checkpoint,
                           nlohmann::json& result, std::string& error,
                           bool creator = false) {
    using namespace std::filesystem;
    auto arg = [&](const std::string& key) {
        auto it = args.find(key);
        return it == args.end() ? std::string{} : it->second;
    };
    BemPreviewGpu gpu;
    if (args.contains("--gpu")) {
        const auto& json = args.at("--gpu");
        if (json.size() > kMaxPreviewCapabilitiesBytes) throw std::runtime_error("Invalid preview capabilities");
        const auto caps = nlohmann::json::parse(json);
        gpu.bc7 = caps.value("bc7", false);
        gpu.astc = caps.value("astc", false);
        gpu.max_texture_size = caps.value("maxTextureSize", 0u);
        if (gpu.max_texture_size > 32768) throw std::runtime_error("Invalid preview texture size");
        gpu.desktop = caps.value("desktop", false);
        gpu.native_assets = u8path(caps.value("nativeAssets", std::string{}));
        gpu.texture_cache = u8path(caps.value("textureCache", std::string{}));
        gpu.game_root = u8path(caps.value("gameRoot", std::string{}));
        gpu.local_assets = u8path(caps.value("localAssets", std::string{}));
        gpu.game_assets = u8path(caps.value("gameAssets", std::string{}));
        gpu.composition_draft = creator && caps.value("compositionDraft", false);
    }
    return ExportBemPreview(u8path(args.at("--package")), u8path(args.at("--output-dir")),
        arg("--options"), arg("--parameters"), arg("--resource"), checkpoint, result, error, gpu);
}
}
