#include "../shared/host/settings_store.h"
#include "../shared/host/logging.h"
#include "../shared/host/module_manager.h"
#include "../shared/game_resources.h"
#include "../shared/input/discrete_hotkey.h"
#include "../modules/gacha/module.cpp"

#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace BetterEndfieldNext;
namespace fs = std::filesystem;

#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

static void TestLogging(const fs::path& root) {
    Host::Logger logger;
    CHECK(logger.Enabled("voice", BE_Log_Info) && !logger.Enabled("voice", BE_Log_Debug));
    logger.Configure("level=warn\nmodule.camera=debug\nmodule.music=off\nmodule.hooks=trace\n");
    CHECK(logger.Enabled("betterendfieldnext.camera", BE_Log_Debug) && !logger.Enabled("camera", BE_Log_Trace));
    CHECK(logger.Enabled("host.hooks", BE_Log_Trace) && !logger.Enabled("host", BE_Log_Info));
    CHECK(!logger.Enabled("betterendfieldnext.music", BE_Log_Error));
    const auto logs = root / "log-test";
    fs::create_directories(logs);
    const auto file = logs / "BetterEndfieldNext.log";
    std::ofstream(logs / "BetterEndfieldNext.log.2") << "expired";
    fs::last_write_time(logs / "BetterEndfieldNext.log.2", fs::file_time_type::clock::now()-std::chrono::hours(200));
    std::ofstream(logs / "other.log") << "keep";
    std::ofstream(file).seekp(4*1024*1024) << 'x';
    logger.Initialize(logs);
    CHECK(!fs::exists(logs / "BetterEndfieldNext.log.2"));
    BE_HostApiV2 host{};
    host.context = &logger;
    host.log_enabled = [](void* context, const char* source, BE_LogLevel level) -> int {
        return static_cast<Host::Logger*>(context)->Enabled(source, level);
    };
    host.log = [](void* context, const char* source, BE_LogLevel level, const char* message) {
        static_cast<Host::Logger*>(context)->Write(source, level, message);
    };
    int calls = 0;
    BE_MODULE_LOG(&host, "music", Error, std::to_string(++calls));
    CHECK(calls == 0);
    for (int i=0;i<4;++i)
        BE_MODULE_LOG(&host, "camera", Debug, R"(C:\Users\Example\game?access_token=hidden&uid=12345)");
    BE_MODULE_LOG(&host, "voice", Error, R"({"password":"secret value","ok":true})");
    const auto data = [&] { std::ifstream in(file);return std::string(std::istreambuf_iterator<char>(in),{}); };
    CHECK(data().find("[ERROR] [voice] [tid=") != std::string::npos);
    logger.Flush();
    const auto text=data();
    CHECK(fs::exists(logs / "BetterEndfieldNext.log.1"));
    CHECK(text.find("repeated 3 more")!=text.npos && text.find("[DEBUG] [camera]")!=text.npos);
    CHECK(text.find("hidden")==text.npos && text.find("uid=12345")==text.npos &&
          text.find("Example")==text.npos && text.find("secret value")==text.npos);
    CHECK(Host::RedactLogText("Authorization: Bearer abcdef")=="Authorization: ***");
    logger.Configure("level=off\nmodule.music=info\nclear_before=1\n");
    CHECK(!fs::exists(file) && !fs::exists(logs / "BetterEndfieldNext.log.1") && fs::exists(logs / "other.log"));
    CHECK(!logger.Enabled("camera", BE_Log_Error) && logger.Enabled("music", BE_Log_Info));
    logger.Configure("level=error\n");
    CHECK(!logger.Enabled("music", BE_Log_Info) && logger.Enabled("music", BE_Log_Error));
}

static void TestStore(const fs::path& root) {
    using namespace Host;
    HostPaths paths;
    paths.install_root = root;
    paths.settings_root = root / L"设置";
    paths.catalog_root = paths.settings_root / "catalog";
    paths.log_root = paths.settings_root / "logs";
    paths.settings_file = paths.settings_root / "test.ini";
    std::string error;
    SettingsStore store;
    std::ofstream(paths.settings_root) << "obstacle";
    CHECK(!store.Initialize(paths, error));
    fs::remove(paths.settings_root);
    fs::create_directory(paths.settings_root);
    std::ofstream(paths.log_root) << "obstacle";
    CHECK(store.Initialize(paths, error) && store.Paths().log_root.empty());
    CHECK(!store.Paths().catalog_root.empty() && !error.empty());
    fs::remove(paths.log_root);
    fs::remove(paths.catalog_root);
    std::ofstream(paths.catalog_root) << "obstacle";
    CHECK(store.Initialize(paths, error) && store.Paths().catalog_root.empty());
    CHECK(!store.Paths().log_root.empty() && !error.empty());
    CHECK(store.Refresh(error) && !store.CopyModuleSection("test").present);
    const auto baseline = store.ChangeToken();
    auto publish = [&](const std::wstring& text) {
        std::ofstream out(paths.settings_file, std::ios::binary);
        out.write("\xff\xfe", 2);
        out.write(reinterpret_cast<const char*>(text.data()), text.size() * sizeof(wchar_t));
        CHECK(out.good());
    };
    for (size_t length : {32765,32766,32767,65536}) {
        publish(L"[Test]\r\nenabled = YeS\r\nkey=\r\nfiles=" + std::wstring(length, L'图') + L".png\r\n");
        CHECK(store.ChangeToken() != baseline);
        CHECK(store.Refresh(error) && store.IsModuleEnabled("test", false));
        const auto section = store.CopyModuleSection("TEST");
        CHECK(section.valid && section.present && section.text.ends_with("图.png\n"));
        CHECK(section.text.starts_with("enabled=YeS\nkey=\nfiles="));
        CHECK(section.text.size() == std::string("enabled=YeS\nkey=\nfiles=.png\n").size() + length*3);
    }
    const auto old = store.CopyModuleSection("test").text;
    std::ofstream(paths.settings_file, std::ios::binary) << "[test]\ninvalid=\xff";
    CHECK(!store.Refresh(error) && store.CopyModuleSection("test").text == old);
    publish(L"[test]\nfiles=" + std::wstring(1024*1024, L'a') +
        L"\n[other]\nenabled=on\n[empty]\n[unsafe]\nenabled=mistyped\n");
    CHECK(store.Refresh(error) && !store.CopyModuleSection("test").valid);
    CHECK(store.IsModuleEnabled("other", false) && !store.IsModuleEnabled("unsafe", true));
    CHECK(store.CopyModuleSection("empty").present && store.CopyModuleSection("empty").text.empty());
    CHECK(!store.CopyModuleSection("missing").present);
    std::ofstream(paths.settings_file, std::ios::binary) << "[other]\nenabled=0\n[Host]\nhook_diagnostics=TRUE\n";
    CHECK(store.Refresh(error) && !store.IsModuleEnabled("other", true) && store.DiagnosticsEnabled());
    std::ofstream(paths.settings_file) << "[betterendfieldnext.music]\ndiagnostics=true\n"
        "[betterendfieldnext.voice]\nvoice_diagnostics=true\n[betterendfieldnext.actions]\nverbose=true\n";
    CHECK(store.Refresh(error));
    LogPolicy policy;
    policy.Configure(store.LoggingSection().text);
    CHECK(policy.Enabled("music", BE_Log_Debug) && policy.Enabled("voice", BE_Log_Debug));
    CHECK(policy.Enabled("actions", BE_Log_Trace) && !policy.Enabled("camera", BE_Log_Debug));
    std::ofstream(paths.settings_file, std::ios::app) << "[Logging]\nlevel=error\nmodule.actions=inherit\n";
    CHECK(store.Refresh(error));
    policy.Configure(store.LoggingSection().text);
    CHECK(!policy.Enabled("music", BE_Log_Info) && !policy.Enabled("actions", BE_Log_Trace));

    // Two delayed assemblies straddle the initial wait. An unavailable
    // contract leaves the work list permanently, even after a settings edit.
    using namespace std::chrono_literals;
    const auto start = PendingManifests::Clock::time_point{};
    PendingManifests pending{{"early", "late", "rejected"}, start + 90s};
    int early = 0, late = 0, rejected = 0;
    const auto probe = [&](auto elapsed) {
        pending.Probe(start + elapsed, [&](const fs::path& path) {
            if (path == "early") { ++early; return elapsed < 89s; }
            if (path == "late") { ++late; return elapsed < 91s; }
            ++rejected;
            return false;
        });
    };
    probe(0ms);
    probe(5ms);
    CHECK(early == 1 && late == 1 && rejected == 1);
    probe(89s);
    CHECK(early == 2 && late == 2 && pending.Fast(start + 89s));
    probe(90s);
    probe(91s);
    CHECK(!pending.Fast(start + 91s) && late == 3 && !pending.Due(start + 94s));
    probe(95s);
    probe(110s);
    CHECK(pending.paths.empty() && late == 4 && early == 2 && rejected == 1);

    SectionDelivery delivery;
    int calls = 0;
    const auto apply = [&](const char* section) {
        ++calls;
        if (calls == 1) return BE_Result_NotReady;
        return std::string_view(section) == "bad" ? BE_Result_InvalidArgument : BE_Result_Ok;
    };
    CHECK(delivery.Apply(old, apply) && delivery.status == BE_Result_NotReady);
    CHECK(delivery.Apply(old, apply) && delivery.status == BE_Result_Ok);
    CHECK(!delivery.Apply(old, apply) && calls == 2);
    CHECK(delivery.Apply("bad", apply) && !delivery.Apply("bad", apply) && calls == 3);
    CHECK(delivery.Apply("", apply) && calls == 4);
}

static void TestResources(const fs::path& root) {
    const auto core = root / "resources/core/windows";
    const auto older = core / "1.0.0.0", newer = core / "1.0.0.1";
    auto fill = [](const fs::path& dir) {
        fs::create_directories(dir);
        std::ofstream(dir / "manifest.json") << nlohmann::json{
            {"schemaVersion",1},{"packageType","core"},{"kind","betterendfield-resource-pack"},
            {"platform","windows"},{"version",dir.filename().string()},{"files",{{"item",1},{"other",1}}}};
        std::ofstream(dir / "item") << "a";
        std::ofstream(dir / "other") << "b";
    };
    fill(older);
    fill(newer);
    auto item = [&] { return Resources::CoreFile(root / "modules", "item"); };
    CHECK(item() == newer / "item");
    fs::remove(newer / "other");
    CHECK(item() == older / "item");
    std::ofstream(newer / "manifest.json") << "broken";
    CHECK(item() == older / "item");
    std::ofstream(root / "resources/state.json") << R"({"core.windows":"1.0.0.1"})";
    CHECK(item().empty());
    std::ofstream(core / ".bundled") << "1.0.0.0\nlocal\n";
    CHECK(item() == older / "item");
    CHECK(Resources::CoreFile(root / "modules", "../item").empty());
}

// Never resolve game methods or serve a session. Simulate the two lifecycle
// boundaries with no managed host, so no real login data or IPC is involved.
static void TestGachaLifecycle() {
    using namespace Gacha;
    g_enabled.store(true);
    g_worker = std::jthread([] {
        std::stop_source cancelled;
        cancelled.request_stop();
        WorkerMain(cancelled.get_token());
    });
    CHECK(WaitForSingleObject(g_worker.native_handle(), 3000) == WAIT_OBJECT_0);
    CHECK(!g_enabled.load() && g_worker.joinable());

    static std::atomic<int> attached{}, detached{};
    g_domain_get = []() -> void* { return &attached; };
    g_thread_attach = [](void* domain) -> void* { ++attached; return domain; };
    g_thread_detach = [](void*) { ++detached; };
    CHECK(ConfigurationChanged("enabled=YES") == BE_Result_Ok);
    const auto deadline = GetTickCount64() + 3000;
    while (!attached.load() && GetTickCount64() < deadline) Sleep(1);
    CHECK(attached.load() == 1 && g_enabled.load());
    CHECK(ConfigurationChanged("enabled=on") == BE_Result_Ok);
    CHECK(ConfigurationChanged("enabled=invalid") == BE_Result_Ok);
    CHECK(!g_enabled.load() && !g_worker.joinable() && attached.load() == 1 && detached.load() == 1);
    Shutdown();
}

int main() {
    const auto root = fs::temp_directory_path() / ("be-settings-" + std::to_string(GetCurrentProcessId()) +
        "-" + std::to_string(GetTickCount64()));
    if (!fs::create_directory(root)) return 2;
    struct Cleanup {
        fs::path root;
        ~Cleanup() { std::error_code ec; fs::remove_all(root, ec); }
    } cleanup{root};
    try {
        TestLogging(root);
        TestStore(root);
        TestResources(root);
        TestGachaLifecycle();
        CHECK(Input::ParseKey("F12bad", -1) == -1 && Input::ParseKey("Ctrl", -1) == -1);
        CHECK(Input::ParseKey("Ctrl+K", 0) == ('K' | Input::kCtrl));
        CHECK(Input::ParseKey("NUMPAD_ENTER", 0) != Input::ParseKey("ENTER", 0));
        Input::HotkeyLatch key;
        CHECK(!key.Update(false,true,true) && !key.Update(true,true,true));
        CHECK(!key.Update(true,false,false) && key.Update(true,true,true) && !key.Update(true,true,true));
        CHECK(!key.Update(true,false,false) && !key.Update(true,true,false) && !key.Update(true,true,true));
        std::cout << "Host settings, resource selection, session lifecycle and discrete hotkeys passed\n";
        return 0;
    } catch (const std::exception& ex) { std::cerr << ex.what() << '\n'; return 1; }
}
