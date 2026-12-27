// Included inside bem_preview.cpp. Resolve loose, readable glTF 2 assets for the
// BEM target. The host revalidates every file at open. Web content sees only
// opaque names, never file paths, the private manifest or the library root.
#pragma once
namespace LocalPreview {
namespace fs = std::filesystem;
constexpr uint64_t MiB = 1024 * 1024;
constexpr size_t MaxFiles = 8192;

std::string Generic(const fs::path& path) {
    const auto text = path.generic_u8string();
    return {text.begin(), text.end()};
}
bool ValidRelative(const std::string& text) {
    if (text.empty() || text.size() > 1024 || text.front() == '/' ||
        text.find_first_of("\\:*?\"<>|") != std::string::npos ||
        std::any_of(text.begin(), text.end(), [](unsigned char c) {return c < 32;})) return false;
    for (const auto& part : fs::u8path(text)) {
        auto s = Generic(part);
        if (s.empty() || s.back() == '.' || s.back() == ' ') return false;
    }
    return true;
}

struct Root {
    fs::path base;
    std::string name;

    // A component label, alias, clip URI, or stale symlink must not turn the
    // viewer into a general purpose file reader.
    fs::path Resolve(const fs::path& rel, bool directory = false) const {
        if (!ValidRelative(Generic(rel))) return {};
        std::error_code ec;
        const auto path = fs::canonical(base / rel, ec);
        if (ec || path.empty()) return {};
        auto [a,b] = std::mismatch(base.begin(),base.end(),path.begin(),path.end());
        if (a != base.end() || b == path.end()) return {};
        if (directory ? !fs::is_directory(path,ec) : !fs::is_regular_file(path,ec)) return {};
        return path;
    }

    J Json(const fs::path& rel) const {
        if (rel.extension() != ".json") return {};
        const auto path = Resolve(rel);
        std::error_code ec;
        if (path.empty() || fs::file_size(path,ec) > 8 * MiB) return {};
        std::ifstream stream(path,std::ios::binary);
        if (!stream) return {};
        auto value = J::parse(stream,nullptr,false);
        return value.is_discarded() ? J{} : value;
    }
};

J ModelHeader(const fs::path& path) {
    std::error_code ec;
    const auto size = fs::file_size(path,ec);
    if (ec || size < 24 || size > 256 * MiB) return {};
    std::ifstream file(path,std::ios::binary);
    uint32_t header[5]{};
    if (!file.read(reinterpret_cast<char*>(header),sizeof(header)) ||
        header[0] != 0x46546c67 || header[1] != 2 || header[2] != size ||
        !header[3] || header[3] > 16 * MiB || header[3] > size - sizeof(header) ||
        header[4] != 0x4e4f534a) return {};
    std::string json(header[3],'\0');
    if (!file.read(json.data(),header[3])) return {};
    auto doc = J::parse(json,nullptr,false);
    if (!doc.is_object() || !doc.contains("meshes") || !doc["meshes"].is_array() ||
        doc["meshes"].empty() || !doc.contains("nodes") || !doc["nodes"].is_array() ||
        doc["nodes"].size() > 16384) return {};
    return doc;
}

std::string Text(const J& item, const char* key) {
    const auto it = item.find(key);
    if (it == item.end() || !it->is_string()) return {};
    return it->get<std::string>();
}
bool Leaf(const std::string& name) {
    return ValidRelative(name) && name.find('/') == std::string::npos;
}

// Only files from a host-selected root can appear in this table. It is written
// separately so that it is never serialized into scene.json or sent to JS.
struct Library {
    J files = J::object();
    J item = {{"model",nullptr},{"clips",J::array()}};
    std::set<fs::path> clips;
    size_t game = 0, motion = 0;

    std::string Map(const Root& root, const fs::path& rel, bool clip = false, uint64_t expected = 0) {
        const auto extension = rel.extension();
        if (extension != ".bin" && extension != ".glb" &&
            (clip || (extension != ".webp" && extension != ".png" &&
                      extension != ".jpg" && extension != ".jpeg"))) return {};
        if (files.size() >= MaxFiles) return {};
        auto path = root.Resolve(rel);
        if (path.empty()) return {};
        std::error_code ec;
        const auto size = fs::file_size(path,ec);
        if (ec || !size || size > 256 * MiB || (expected && size != expected)) return {};
        if (clip && !clips.insert(path).second) return {};
        const auto key = (clip ? "motion-" + std::to_string(motion++) : "game-" + std::to_string(game++)) + ".bin";
        files[key] = {{"root",root.name},{"path",Generic(rel)},{"size",size}};
        return key;
    }

    void Model(const Root& root, const fs::path& rel) {
        if (!item.at("model").is_null() || (rel.extension() != ".glb" && rel.extension() != ".bin")) return;
        auto path = root.Resolve(rel);
        if (path.empty()) return;
        const auto doc = ModelHeader(path);
        if (doc.is_null()) return;
        const auto blob = Map(root,rel);
        if (blob.empty()) return;
        J model = {{"blob",blob},{"buffers",J::object()},{"images",J::object()}};
        // Warfarin v8 uses extension-less names relative to models/. Resolve
        // this one form explicitly, never resolve a URI supplied by the page.
        for (const auto* key : {"buffers","images"}) {
            auto it = doc.find(key);
            if (it == doc.end() || !it->is_array()) continue;
            for (size_t i = 0; i < it->size() && i < 4096; ++i) {
                const auto& entry = it->at(i);
                const auto uri = Text(entry,"uri");
                if (uri.empty()) continue;
                fs::path file;
                if (uri.starts_with("../textures/") && rel.parent_path().filename() == "models" &&
                    Leaf(uri.substr(12))) {
                    file = rel.parent_path().parent_path()/"textures"/fs::u8path(uri.substr(12));
                    if (!file.has_extension()) file += ".bin";
                } else if (ValidRelative(uri)) file = rel.parent_path() / fs::u8path(uri);
                else continue;
                const auto length = entry.contains("byteLength") && entry.at("byteLength").is_number_unsigned()
                    ? entry.at("byteLength").get<uint64_t>() : 0;
                auto label = Map(root,file,false,length);
                if (!label.empty()) model[key][std::to_string(i)] = std::move(label);
            }
        }
        item["model"] = std::move(model);
    }

    void Clip(const Root& root, const fs::path& file, const J& meta) {
        const auto blob = Map(root,file,true);
        if (blob.empty()) return;
        auto name = Text(meta,"name");
        if (name.empty()) name = Generic(file.stem());
        if (name.size() > 512) name = blob;
        J clip = {{"blob",blob},{"name",name}};
        if (meta.contains("loop") && meta.at("loop").is_boolean()) clip["loop"] = meta.at("loop");
        if (meta.contains("duration") && meta.at("duration").is_number()) clip["duration"] = meta.at("duration");
        if (meta.contains("animation") && meta.at("animation").is_number_unsigned()) clip["animation"] = meta.at("animation");
        item["clips"].push_back(std::move(clip));
    }

    void ClipList(const Root& root, const fs::path& prefix, const J& list) {
        if (!list.is_array()) return;
        for (const auto& clip : list) {
            if (files.size() >= MaxFiles) break;
            auto name = Text(clip,"file");
            if (ValidRelative(name)) Clip(root,prefix/"clips"/fs::u8path(name),clip);
        }
    }

    void Find(const Root& root, const fs::path& prefix, const J& target, const std::vector<std::string>& keys) {
        const auto asset = Text(target,"assetPath");
        if (ValidRelative(asset)) {
            auto rel = fs::u8path(asset);
            rel.replace_extension(".glb");
            Model(root,prefix/rel);
        }
        for (const auto& key : keys) {
            auto name = fs::u8path(key + ".glb");
            Model(root,prefix/"models"/name);
            Model(root,prefix/name);
        }
        const auto catalog = root.Json(prefix/"data"/"catalog-v8.json");
        if (catalog.contains("models") && catalog.at("models").is_object()) {
            for (const auto& key : keys) {
                const auto& entries = catalog.at("models");
                auto it = entries.find(key);
                if (it == entries.end() || !it->is_object()) continue;
                if (it->contains("model")) {
                    const auto glb = Text(it->at("model"),"glb");
                    if (Leaf(glb)) Model(root,prefix/"models"/fs::u8path(glb));
                }
                const auto index = Text(*it,"clips");
                if (Leaf(index)) ClipList(root,prefix,root.Json(prefix/"data"/fs::u8path(index)));
                break;
            }
        }
        for (const auto& key : keys) {
            if (files.size() >= MaxFiles) break;
            const auto dir = prefix/"clips"/fs::u8path(key);
            auto index = dir;
            index += ".json";
            ClipList(root,prefix,root.Json(index));
            const auto location = root.Resolve(dir,true);
            if (location.empty()) continue;
            std::vector<fs::path> names;
            std::error_code ec;
            for (fs::directory_iterator i(location,ec),end; !ec && i!=end && names.size()<MaxFiles; i.increment(ec)) {
                if (i->path().extension() == ".glb") names.push_back(i->path().filename());
            }
            std::sort(names.begin(),names.end());
            for (const auto& name : names) Clip(root,dir/name,J{});
        }
    }
};
}

void CompleteLocalPreview(J& scene, const std::filesystem::path& output, const BemPreviewGpu& gpu,
                          const std::function<void()>& checkpoint) {
    if (gpu.game_root.empty() && gpu.local_assets.empty() && gpu.game_assets.empty()) return;
    using namespace LocalPreview;
    const auto& target = scene.at("bem");
    std::vector<std::string> keys;
    auto key = [&](const std::string& name) {
        if (Leaf(name) && std::find(keys.begin(),keys.end(),name) == keys.end()) keys.push_back(name);
    };
    auto asset = Text(target,"assetPath");
    if (ValidRelative(asset)) key(Generic(fs::u8path(asset).stem()));
    // A generic explicit resource ID such as "body" or "weapon" is not an
    // asset identity. Never borrow another actor or a similarly named weapon.
    const auto id = Text(target,"targetId");
    const auto character = Text(target,"characterId");
    const auto resource = Text(target,"resourceName");
    if (asset.empty() || resource == id || resource == character ||
        (!id.empty() && resource.starts_with(id + "_"))) key(resource);
    if (asset.empty() || scene.at("resources").size() < 2 || resource == id ||
        (!id.empty() && resource.starts_with(id + "_"))) {
        key(id);
        key(character);
    }
    if (keys.empty()) return;
    Library library;
    for (const auto& [base,name] : {std::pair{gpu.game_assets,"gameAssets"}, {gpu.game_root,"gameRoot"}, {gpu.local_assets,"localAssets"}}) {
        if (base.empty()) continue;
        std::error_code ec;
        Root root{fs::canonical(base,ec),name};
        if (ec || !fs::is_directory(root.base,ec)) continue;
        for (const auto* prefix : {"","assets","Endfield_Data/Persistent","Endfield_Data/StreamingAssets","Persistent","StreamingAssets"}) {
            checkpoint();
            if (*prefix && root.Resolve(prefix,true).empty()) continue;
            try {
                library.Find(root,fs::path(prefix),target,keys);
            } catch (const std::exception&) {
                // A damaged optional library must never invalidate the BEM itself.
                scene["warnings"].push_back("Some local preview resources were skipped");
            }
            if (!library.item["model"].is_null() && !library.clips.empty()) break;
        }
        if (!library.item["model"].is_null() && !library.clips.empty()) break;
    }
    checkpoint();
    if (library.files.empty()) return;
    std::ofstream index(output/"local-files.json",std::ios::binary);
    index << library.files.dump();
    index.close();
    if (!index) {
        scene["warnings"].push_back("Cannot prepare local preview resources");
        return;
    }
    scene["local"] = std::move(library.item);
}
