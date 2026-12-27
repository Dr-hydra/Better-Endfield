// Included inside bem_preview.cpp. Only the exact character GLB produced by
// the host can be mapped. The host checks the file again when serving it.
#pragma once
void CompleteLocalPreview(J& scene, const std::filesystem::path& output, const BemPreviewGpu& gpu,
                          const std::function<void()>& checkpoint) {
    namespace fs = std::filesystem;
    if (gpu.game_assets.empty()) return;
    const auto& target = scene.at("bem");
    if (target.at("kind") != "character") return;
    const auto id = target.at("targetId").get<std::string>();
    if (!id.starts_with("chr_") || id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") != std::string::npos) return;
    // An extra skill/prop resource must not inherit the main character.
    const auto name = target.at("resourceName").get<std::string>();
    if (target.at("assetPath") != "" && scene.at("resources").size() > 1 &&
        name != id && !name.starts_with(id + "_")) return;
    checkpoint();
    std::error_code ec;
    const auto root = fs::canonical(gpu.game_assets,ec);
    if (ec) return;
    const auto relative = "models/" + id + ".glb";
    const auto path = root / relative;
    if (fs::canonical(path,ec) != path || ec || !fs::is_regular_file(path,ec)) return;
    const auto size = fs::file_size(path,ec);
    constexpr uint64_t MiB = 1024 * 1024;
    if (ec || size < 24 || size > 256 * MiB) return;
    std::ifstream file(path,std::ios::binary);
    uint32_t header[5]{};
    if (!file.read(reinterpret_cast<char*>(header),sizeof(header)) ||
        header[0] != 0x46546c67 || header[1] != 2 || header[2] != size ||
        !header[3] || header[3] > 16 * MiB || header[3] > size - sizeof(header) ||
        header[4] != 0x4e4f534a) return;

    // No need to parse megabytes of animation JSON here. The WebView validates
    // the embedded scene, and falls back to the BEM if the model is invalid.
    const J files = {{"game-0.bin",{{"root","gameAssets"},{"path",relative},{"size",size}}}};
    std::ofstream index(output/"local-files.json",std::ios::binary);
    index << files.dump();
    index.close();
    if (!index) {
        scene["warnings"].push_back("Cannot prepare game model");
        return;
    }
    scene["local"] = {{"model",{{"blob","game-0.bin"}}}};
}
