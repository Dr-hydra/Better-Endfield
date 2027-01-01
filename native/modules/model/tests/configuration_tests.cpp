// Production parser and capability selection, no game or registry access.
#include "../module.cpp"
#if defined(_WIN32)
#include "../../../shared/host/module_manager.h"
#endif
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
using namespace BetterEndfieldNext::Model;
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " << #x << '\n'; std::exit(1); } } while(false)

namespace {
constexpr char logo[] =
    "schema_version=5\nenabled=true\nmodel_replacement_enabled=false\n"
    "logo_theme_enabled=true\nlogo_theme_color=#102030\n"
    "model_path=\nmodel_path_hash=\nsit_loop_path_hash=\nsit_special_path_hash=\n"
    "sit_to_walk_path_hash=\nfinal_path_hash=\n";
constexpr char replacement[] =
    "enabled=true\nmodel_replacement_enabled=true\nmodel_path=actor\nmodel_path_hash=0x1a\n"
    "sit_loop_path=a\nsit_loop_path_hash=1\nsit_special_path=b\nsit_special_path_hash=2\n"
    "sit_to_walk_path=c\nsit_to_walk_path_hash=3\nfinal_path=d\nfinal_path_hash=4\n";

#if defined(_WIN32)
std::string ReadLegacySection() {
    // Reproduce the profile API used by older Hosts with an actual private INI.
    wchar_t directory[MAX_PATH]{}, filename[MAX_PATH]{};
    CHECK(GetTempPathW(MAX_PATH,directory)>0);
    CHECK(GetTempFileNameW(directory,L"BEL",0,filename)!=0);
    const std::wstring ini=L"\ufeff[betterendfieldnext.model]\r\n"+std::wstring(logo,logo+sizeof(logo)-1);
    {
        std::ofstream output(std::filesystem::path(filename),std::ios::binary);
        output.write(reinterpret_cast<const char*>(ini.data()),ini.size()*sizeof(wchar_t));
        CHECK(output.good());
    }
    wchar_t buffer[4096]{};
    const auto written=GetPrivateProfileSectionW(L"betterendfieldnext.model",buffer,4096,filename);
    CHECK(DeleteFileW(filename));
    CHECK(written && written<4094);
    std::string section;
    for (auto* p=buffer;*p;p+=std::wcslen(p)+1) {
        for (auto* c=p;*c;++c) section.push_back(static_cast<char>(*c));
        section+='\n';
    }
    return section;
}
#endif

void CheckSettings(const char* managed_logo) {
    ModelConfiguration value;
    std::string error;
    const auto parse=[&](const std::string& text){return ParseConfiguration(text.c_str(),value,error);};
    if (managed_logo) {
        CHECK(parse(managed_logo) && value.logo_theme_enabled && !value.model_replacement_enabled);
    }
    CHECK(parse(logo) && value.logo_theme_enabled && !value.model_replacement_enabled);
#if defined(_WIN32)
    const auto old=ReadLegacySection();
    CHECK(old.find("model_path_hash=\n")!=std::string::npos);
    CHECK(parse(old) && value.logo_theme_enabled && !value.model_replacement_enabled);
#endif
    for (int gender : {0,1}) {
        CHECK(parse(std::string(logo)+"original_title_enabled=true\noriginal_title_gender="+std::to_string(gender)));
        CHECK(value.logo_theme_enabled && !value.model_replacement_enabled);
    }
    CHECK(parse(replacement) && value.model_replacement_enabled && value.model_path_hash==26);
    CHECK(parse(std::string(replacement)+"logo_theme_enabled=false\nlogo_theme_color=bad\n"));
    CHECK(!parse(std::string(replacement)+"final_path_hash=invalid\n"));
    CHECK(!parse(std::string(replacement)+"model_path_hash=0\n"));
    CHECK(!parse(std::string(replacement)+"final_speed=nan\n"));
    CHECK(!parse(std::string(replacement)+"scale=11\n"));
    CHECK(parse(std::string(replacement)+"scale=0.05\nmodel_path_hash=08\n") && value.model_path_hash==8);
    CHECK(!parse(std::string(replacement)+"model_path_hash=-1\n"));
    CHECK(parse(std::string("model_path_hash=\nscale=bad\nuse_crossfade=bad\n")+logo));
    CHECK(parse(std::string(replacement)+"loop_start=bad\nloop_end=-5\ncrossfade_duration=\nuse_crossfade=false\n"));
    CHECK(!parse(std::string(replacement)+"loop_start=2\nloop_end=1\nuse_crossfade=true\n"));
    CHECK(parse(std::string(replacement)+"loop_start=1\nloop_end=2\ncrossfade_duration=1\nuse_crossfade=true\n")
        && value.crossfade_duration==0.5f);
    CHECK(parse(std::string(replacement).substr(std::string(replacement).find("model_path="))+"enabled=true\n")
        && value.model_replacement_enabled);
    CHECK(parse(std::string(replacement) + "logo_theme_enabled=true\nenabled=false\n") && !AnyFeatureEnabled(value));
    CHECK(parse("enabled=off\nmodel_replacement_enabled=bad\nlogo_theme_enabled=true\nlogo_theme_color=bad\n") &&
        !AnyFeatureEnabled(value));
    CHECK(parse("model_replacement_enabled=false\nlogo_theme_enabled=true\n") && value.logo_theme_enabled);
    CHECK(!parse("enabled=bad\n"));
    CHECK(!parse("enabled=true\nmodel_replacement_enabled=true\n"));
    CHECK(!parse("enabled=true\nmodel_replacement_enabled=false\nlogo_theme_enabled=true\nlogo_theme_color=bad\n"));
}

struct FakeGame {
    bool animation = false, catalog = false, actor_hook_failure = false;
    bool graphics = false, available = true, no = false;
    int animation_lookups = 0, lookups = 0, logo_queries = 0, assets = 0, ticks = 0;
    int actor_releases = 0, theme_releases = 0, one = 1;
    float length = 1;
    Color color{1, 1, 1, 0.75f};
    std::set<void*> actor_hooks, theme_hooks;
} game;

void __fastcall FakeTick(void*, float, void*) { ++game.ticks; }
void* __fastcall FakeGet(void* handle, void*) { return handle; }

BE_HostApiV2 FakeHost() {
    BE_HostApiV2 host{};
    host.abi_version = BETTER_ENDFIELD_NEXT_MODULE_ABI_V2;
    host.log = [](void*, const char*, BE_LogLevel, const char*) {};
    host.resolve_method = [](void*, const BE_MethodDescriptorV1* d, BE_ResolvedMethodV1* result) {
        if (std::string_view(d->assembly_name) == "UnityEngine.AnimationModule.dll") {
            ++game.animation_lookups;
            if (!game.animation) return BE_Result_NotFound;
        }
        if (!game.available) return BE_Result_NotReady;
        auto key = reinterpret_cast<void*>(static_cast<uintptr_t>(++game.lookups));
        *result = {key, key};
        return BE_Result_Ok;
    };
    host.resolve_class = [](void*, const char*, const char*, const char*, BE_ResolvedClassV1* c) {
        *c = {&game, &game, &game};
        return BE_Result_Ok;
    };
    host.create_hook = [](void*, const char* owner, void* target, void*, void** original) {
        const bool actor = std::string_view(owner) == kActorHookOwner;
        if (actor && game.actor_hook_failure && target == g_methods.anim_release.pointer) {
            // Tick must remain a pass-through while the transaction is incomplete.
            AnimationTickHook(&game, 0.01f, nullptr);
            CHECK(!g_actor.controller && game.ticks == 1);
            return BE_Result_Failed;
        }
        CHECK((actor ? game.actor_hooks : game.theme_hooks).insert(target).second);
        *original = target == g_methods.anim_tick.pointer ? reinterpret_cast<void*>(&FakeTick) : nullptr;
        return BE_Result_Ok;
    };
    host.release_module_hooks = [](void*, const char* owner) {
        if (std::string_view(owner) == kActorHookOwner) {
            ++game.actor_releases;
            game.actor_hooks.clear();
        } else {
            CHECK(std::string_view(owner) == kModuleId);
            ++game.theme_releases;
            game.theme_hooks.clear();
        }
        return BE_Result_Ok;
    };
    host.runtime_invoke = [](void*, const void* method, void*, void** args, void**) -> void* {
        if (method == g_methods.logo_game_object_find.method_info) {
            ++game.logo_queries;
            return game.graphics ? &game : nullptr;
        }
        if (method == g_methods.game_object_get_components.method_info ||
            method == g_methods.array_get_value.method_info) return &game;
        if (method == g_methods.array_get_length.method_info) return &game.one;
        if (method == g_methods.graphic_get_color.method_info) return &game.color;
        if (method == g_methods.graphic_set_color.method_info) game.color = *static_cast<Color*>(args[0]);
        if (method == g_methods.resource_initialized.method_info ||
            method == g_methods.clip_human_motion.method_info) return &game.available;
        if (method == g_methods.resource_async_initing.method_info ||
            method == g_methods.clip_empty.method_info) return &game.no;
        if (method == g_methods.clip_length.method_info) return &game.length;
        if (method == g_methods.i18n_load.method_info) {
            ++game.assets;
            return game.catalog ? &game : nullptr;
        }
        return nullptr;
    };
    host.object_unbox = [](void*, void* value) { return value; };
    host.object_new = [](void*, const void*) -> void* { return nullptr; };
    host.string_new = [](void*, const char*) -> void* { return &game; };
    host.copy_managed_string = [](void*, const void*, char*, size_t) { return 0; };
    host.gchandle_new = [](void*, void*, int) -> uint32_t { return 1; };
    host.gchandle_free = [](void*, uint32_t) {};
    return host;
}

void CheckCapabilities() {
    auto host = FakeHost();
    CHECK(Initialize(&host) == BE_Result_Ok);
    CHECK(ConfigurationChanged(logo) == BE_Result_Ok);
    CHECK(game.animation_lookups == 0 && g_logo_hooks_installed && g_login_band_hook_installed);
    auto theme = game.theme_hooks;
    ModelConfiguration colors = ConfigurationSnapshot();
    for (uint64_t now = 0; now < 5000; now += 10) ApplyLogoTheme(&game, colors, now);
    CHECK(game.logo_queries < 10 && g_logo.graphics.empty());
    const auto queries = game.logo_queries;
    game.graphics = true;
    ApplyLogoTheme(&game, colors, g_logo.discovery.due - 1);
    CHECK(game.logo_queries == queries);
    ApplyLogoTheme(&game, colors, g_logo.discovery.due);
    CHECK(game.logo_queries == queries + 1 && g_logo.graphics.size() == 1);
    CHECK(!RgbDiffer(game.color, colors.logo_theme_color) && game.color.a == 0.75f);
    ApplyLogoTheme(&host, colors, 1); // new scene does not inherit backoff
    CHECK(game.logo_queries == queries + 2);

    const auto both = std::string(replacement) + "logo_theme_enabled=true\n";
#if defined(_WIN32)
    BetterEndfieldNext::Host::SectionDelivery delivery;
    CHECK(delivery.Apply(both, ConfigurationChanged) && delivery.status == BE_Result_NotReady);
    CHECK(g_state.load() == ModuleState::Active && game.theme_hooks == theme && game.actor_hooks.empty());
#endif
    game.animation = true;
    game.actor_hook_failure = true;
#if defined(_WIN32)
    CHECK(delivery.Apply(both, ConfigurationChanged) && delivery.status == BE_Result_NotReady);
#else
    CHECK(ConfigurationChanged(both.c_str()) == BE_Result_Ok);
#endif
    CHECK(!g_model_hooks_installed && game.actor_releases == 1 && game.actor_hooks.empty());
    CHECK(game.theme_releases == 0 && theme == game.theme_hooks && g_login_band_hook_installed);
    game.actor_hook_failure = false;
#if defined(_WIN32)
    CHECK(delivery.Apply(both, ConfigurationChanged) && delivery.status == BE_Result_Ok);
    CHECK(!delivery.Apply(both, ConfigurationChanged));
#else
    CHECK(ConfigurationChanged(both.c_str()) == BE_Result_Ok);
#endif
    CHECK(g_model_hooks_installed && !game.actor_hooks.empty() && game.theme_hooks == theme);

    g_cleanup_requested.store(false);
    g_main_hash_ready.store(false);
    g_initial_hash_ready.store(true);
    CHECK(!LoadConfiguredAssets(0) && game.assets == 0);
    g_main_hash_ready.store(true);
    for (uint64_t now = 0; now < 60000; now += 10) CHECK(!LoadConfiguredAssets(now));
    CHECK(game.assets == 5); // 0, 2, 6, 14 and 30 seconds
    g_actor.controller = &game;
    g_actor.gate_requested = true;
    g_actor.gate_start_tick = GetTickCount64() - kAnimationGateTimeoutMs - 1;
    AnimationTickHook(&game, 0.01f, nullptr);
    CHECK(game.ticks == 2 && g_actor.gate_timed_out && !g_actor.tick_held);
    game.catalog = true;
    g_methods.asset_handle_get.pointer = reinterpret_cast<void*>(&FakeGet);
    CleanupScene("new scene");
    CHECK(LoadConfiguredAssets(1) && g_assets_ready);
    Shutdown();
    CHECK(game.actor_hooks.empty() && game.theme_hooks.empty());
    CHECK(game.actor_releases == 2 && game.theme_releases == 1);

    game.available = false;
    CHECK(Initialize(&host) == BE_Result_Ok);
    for (unsigned i = 0; i < kContractRetryLimit; ++i) {
        CHECK(ConfigurationChanged(replacement) == BE_Result_NotReady);
    }
    CHECK(ConfigurationChanged(replacement) == BE_Result_ContractMismatch);
    CHECK(game.actor_hooks.empty() && game.theme_hooks.empty());
    CHECK(ConfigurationChanged(logo) == BE_Result_NotReady);
    game.available = true;
    CHECK(ConfigurationChanged(logo) == BE_Result_Ok && g_logo_hooks_installed);
    Shutdown();

#if defined(_WIN32)
    // A permanently missing actor capability cannot keep triggering callbacks
    // on unrelated edits, and the already working theme stays live.
    game.animation = false;
    CHECK(Initialize(&host) == BE_Result_Ok);
    delivery = {};
    for (unsigned i = 0; i < kContractRetryLimit; ++i) {
        CHECK(delivery.Apply(both, ConfigurationChanged) && delivery.status == BE_Result_NotReady);
        if (!i) theme = game.theme_hooks;
        CHECK(!theme.empty() && game.theme_hooks == theme && game.actor_hooks.empty());
    }
    CHECK(delivery.Apply(both, ConfigurationChanged) && delivery.status == BE_Result_Ok);
    CHECK(!delivery.Apply(both, ConfigurationChanged) && game.theme_hooks == theme);
    CHECK(delivery.Apply("enabled=false\nlogo_theme_enabled=true\n", ConfigurationChanged));
    CHECK(delivery.status == BE_Result_Ok && g_state.load() == ModuleState::Disabled);
    Shutdown();
#endif

    // A reduced host may only color GameLogoRaw. No actor bind or band value
    // callback exists to signal the beginning of the next decoration scene.
    host.object_new = nullptr;
    host.gchandle_new = nullptr;
    host.gchandle_free = nullptr;
    CHECK(Initialize(&host) == BE_Result_Ok);
    CHECK(ConfigurationChanged(logo) == BE_Result_Ok && g_logo_hooks_installed &&
          !g_model_hooks_installed && !g_login_band_hook_installed);
    LoginDecorateTickHook(&game, 0, nullptr);
    CHECK(g_logo.instance == &game && !g_logo.graphics.empty());
    LoginDecorateReleaseHook(&game, nullptr);
    CHECK(!g_logo.instance && g_logo.graphics.empty());
    LoginDecorateTickHook(&host, 0, nullptr);
    CHECK(g_logo.instance == &host && !g_logo.graphics.empty());
    LoginDecorateReleaseHook(&host, nullptr);
    Shutdown();
}
}

int main(int argc, char** argv) {
    // Optional argument is the raw Logo-only section emitted by ModConfiguration.ToIni.
    CheckSettings(argc > 1 ? argv[1] : nullptr);
    CheckCapabilities();
    std::cout << "PASS login model configuration and independent capabilities\n";
}
