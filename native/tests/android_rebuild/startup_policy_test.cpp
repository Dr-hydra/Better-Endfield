#include "core/startup_requirements.h"
#include "modules/display/display_policy.h"
#include "modules/character_voice/voice_policy.h"
#include <algorithm>

#include <array>
#include <cassert>
#include <iostream>
#include <set>
#include <string_view>

using namespace betterendfieldnext;
using namespace std::string_view_literals;

namespace {
void StartupDependencies() {
    using enum Dependencies;
    std::set<std::string_view> assemblies{"UnityEngine.CoreModule.dll", "Audio.Beyond.dll", "AK.Wwise.Unity.API.dll"};
    const auto has = [&](const char* name){ return assemblies.contains(name); };
    const auto camera = [&](std::string_view text){ return ModuleDependencies("betterendfieldnext.camera", text, has); };
    const auto model = [&](std::string_view text){ return ModuleDependencies("betterendfieldnext.model", text, has); };
    const auto ui = [&](std::string_view text){ return ModuleDependencies("betterendfieldnext.ui", text, has); };
    assert(ModuleDependencies("voice.character", "", has) == Waiting);
    assert(camera("pause_enabled=true\n") == Ready);
    assert(camera("disable_dither_enabled=true\n") == Waiting);
    assert(ui("hide_uid_enabled=true\n") == Ready);
    assert(ui("hide_hud_enabled=true\n") == Waiting);
    const auto logo = "model_replacement_enabled=false\nlogo_theme_enabled=true\n"sv;
    const auto both = "model_replacement_enabled=true\nlogo_theme_enabled=true\n"sv;
    assert(model(logo) == Waiting);
    assemblies.insert("Entry.Beyond.dll");
    assert(model(logo) == Waiting);
    assemblies.insert("UnityEngine.UI.dll");
    assert(model(logo) == Ready);
    assert(model(both) == Partial);
    assert(ui("hide_hud_enabled=true\n") == Ready);
    assert(model("model_replacement_enabled=true\n") == Waiting);
    assemblies.insert("Common.Beyond.dll");
    assert(ModuleDependencies("betterendfieldnext.weapon_appearance", "", has) == Ready);
    assert(ui("pc_ui_enabled=true\n") == Partial);
    assemblies.insert("Input.Beyond.dll");
    assert(ui("pc_ui_enabled=true\n") == Ready);
    assemblies.insert("UnityEngine.AnimationModule.dll");
    assert(model(both) == Ready);
    assemblies.insert("Gameplay.Beyond.dll");
    assert(ModuleDependencies("voice.character", "", has) == Ready);
    assert(camera("disable_dither_enabled=true\n") == Ready);
    assert(camera("pause_enabled=true\nglobal_fov_enabled=true\n") == Partial);
    assert(camera("free_camera_enabled=true\n") == Waiting);
    assert(camera("mmd_enabled=true\n") == Partial);
    assemblies.insert("Cinemachine.dll");
    assert(camera("free_camera_enabled=true\n") == Ready);
    assert(camera("mmd_enabled=true\n") == Ready);
    assert(camera("pause_enabled=true\nglobal_fov_enabled=true\n") == Ready);
    assemblies.erase("Gameplay.Beyond.dll");
    assert(camera("free_camera_enabled=true\n") == Ready);
    assert(camera("free_camera_enabled=true\nfree_camera_follow_character=true\n") == Partial);
    assert(camera("mmd_enabled=true\n") == Partial);
}

void VoiceRules() {
    using namespace voice;
    std::vector<Rule> rules{{"*", 0}, {"chr_0001_foo", 1}, {"chr_0002_foobar", 2}, {"chr_0003_bar", -1}};
    for (int pass = 0; pass < 2; ++pass) {
        assert(Select(rules, "", true, "foo").language == 1);
        assert(Select(rules, "unknown", true, "post_chr_0002_foobar_idle").language == 2);
        assert(Select(rules, "voice/foobar/idle", true).language == 2);
        assert(Select(rules, "voice/foobar2/idle", true).language == 0);
        assert(Select(rules, "voice/chr_9999_foobar/idle", true).language == 0);
        assert(Select(rules, "voice/foo/idle", true, "chr_0002_foobar").language == 2);
        assert(Select(rules, "unrelated", true, "bar").language == -1);
        assert(Select(rules, "bar", false).Explicit());
        assert(!Select(rules, "", false).Explicit());
        assert(Select(rules, "foobar", false).language == 2);
        assert(Select(rules, "voice/foo/other/foobar", true).language == -1);
        std::reverse(rules.begin(), rules.end());
    }
    rules.pop_back();
    rules.erase(rules.begin());
    assert(Select(rules, "unknown", true).rank == 0);
    assert(Prepared("voice.one.becat;voice.two.becat", "voice.two.becat"));
    assert(!Prepared("voice.one.becat;voice.two.becat", "voice.custom.becat"));
    assert(!Prepared("voice.one.becat", "one.becat"));
    assert(!Prepared("", "voice.one.becat"));

    std::vector<std::byte> blob(sizeof(CatalogHeader) + sizeof(CatalogEntry) + 2);
    auto& header = *reinterpret_cast<CatalogHeader*>(blob.data());
    std::memcpy(header.magic, "BEVCAT01", 8);
    header.version = 3; header.language = 2; header.entry_count = 1;
    header.entry_offset = sizeof(CatalogHeader);
    header.data_offset = header.entry_offset + sizeof(CatalogEntry);
    header.reserved = static_cast<uint32_t>(blob.size());
    auto& entry = *reinterpret_cast<CatalogEntry*>(blob.data() + header.entry_offset);
    entry = {1, 2, header.data_offset, 2, 0xffffffffu};
    assert(ValidCatalog(blob, 2) && !ValidCatalog(blob, 1));
    entry.data_size = 3;
    assert(!ValidCatalog(blob, 2));
    entry.data_size = 2;
    header.entry_offset = 0;
    assert(!ValidCatalog(blob, 2));
    assert(!ValidCatalog({}, 2));
}

void VoiceRegistration() {
    for (size_t failure = 0; failure < 4; ++failure) {
        voice::Registration registration;
        registration.Reset(4);
        std::array<int, 4> calls{};
        std::vector<size_t> releases;
        assert(!registration.Apply([&](size_t i){ ++calls[i]; return i != failure; },
            [&](size_t i){ releases.push_back(i); return i != 0; }));
        assert(releases.size() == failure);
        for (size_t i = 0; i < failure; ++i) assert(releases[i] == failure - i - 1);
        assert(registration.Pending() == (failure == 0 ? 4 : 3));
        assert(registration.Apply([&](size_t i){ ++calls[i]; return true; }, [](size_t){return true;}));
        assert(calls[0] == (failure == 0 ? 2 : 1) && registration.Pending() == 0);
        registration.Missing(2);
        registration.Missing(2);
        assert(registration.Pending() == 1);
        assert(registration.Apply([](size_t i){assert(i == 2);return true;}, [](size_t){return true;}));
        assert(registration.Pending() == 0);
    }
}

void Display() {
    display::Request request{{1920,1080},1.5};
    int queries = 0;
    auto get_size = [&] { return ++queries == 1 ? display::Resolution{} : display::Resolution{1280,720}; };
    assert((request.Resolve(get_size) == display::Resolution{1920,1080}) && queries == 0);
    request.pixels = {};
    assert(!request.Resolve(get_size).Valid());
    assert((request.Resolve(get_size) == display::Resolution{1920,1080}) && queries == 2);
    request.scale = 1.e100;
    assert(!request.Resolve(get_size).Valid());
    display::Setting<int> rate;
    int value = 60, writes = 0;
    auto write = [&](int next){ value = next; ++writes; };
    rate.Apply(value, 120, true, write);
    assert(value == 120);
    rate.Restore(value, write);
    assert(value == 60);
    rate.Apply(value, 120, true, write);
    value = 90;
    rate.Restore(value, write);
    assert(value == 90);
    rate.Apply(value, 90, true, write);
    assert(writes == 3);
}

void Batch() {
    for (int failure = -1; failure <= 5; ++failure) {
        const std::array old{1080,1080,80};
        auto data = old;
        int restored = 0, refreshes = 0;
        const auto result = display::ApplyBatch(data.size(), [&](size_t i) {
            if (failure == 0 && i == 1) return false;
            data[i] += 20;
            return failure != 5 || i != 1;
        }, [&](size_t i) { return restored || i != 1 || (failure != 1 && failure != 4); },
        [&] { return ++refreshes > 1 || failure != 2; },
        [&](size_t i, bool previous) {
            return (previous || failure != 3) && data[i] == old[i] + (previous ? 0 : 20);
        }, [&](size_t i) {
            ++restored;
            if (failure == 4 && i == 1) return false;
            data[i] = old[i]; return true;
        });
        if (failure == -1) {
            assert(!result.failure && restored == 0 && refreshes == 1);
        } else {
            assert(result.failure && refreshes > 0);
            assert(restored == (failure == 0 ? 1 : (failure == 1 || failure == 4 || failure == 5) ? 2 : 3));
            assert(result.restored == (failure != 4));
            if (result.restored) assert(data == old);
        }
    }
}
}

int main() {
    StartupDependencies();
    VoiceRules();
    VoiceRegistration();
    Display();
    Batch();
    std::cout << "PASS Android metadata dependencies, voice selection/registration and display apply/verify/rollback\n";
}
