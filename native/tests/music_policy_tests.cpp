#include "../modules/music/module.cpp"

#include <fstream>
#include <iostream>
#include <stdexcept>

#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

static void TestConfiguration() {
    g_input_available.store(true);
    const std::string on = "enabled=on\nclient_id=local\nbackend_exe=C:\\test\\backend.exe\n";
    CHECK(ConfigurationChanged(on.c_str()) == BE_Result_Ok);
    const auto before = CopyConfiguration();
    CHECK(before.enabled && before.fallback_to_native);
    CHECK(ParseConfiguration("fallback_to_native=mistyped\n").fallback_to_native);
    CHECK(!ParseConfiguration("fallback_to_native=off\n").fallback_to_native);
    CHECK(!ParseConfiguration("enabled=mistyped\nmusic_replacement_enabled=true\n").enabled);
    ConfigurationChanged((on + "diagnostics=yes\nreplace_gameplay=false\nprebuffer_ms=300\n").c_str());
    ConfigurationChanged("backend_exe=c:\\test\\BACKEND.exe\nenabled=1\nclient_id=local\n");
    CHECK(CopyConfiguration().connection_generation == before.connection_generation);
    ConfigurationChanged((on + "client_id=other\n").c_str());
    CHECK(CopyConfiguration().connection_generation == before.connection_generation + 1);
    CHECK(PrebufferFrames(48000, 150) == 7200);
    CHECK(PrebufferFrames(192000, 1000) == kRingCapacityFrames - kWorkerFreeFrames);

    OmniSession session;
    session.client = session.pcm = &session;
    session.instance_id = "fake";
    CHECK(ConnectOmniSession(session, before)); // missing optional latency control
    static int updates = 0;
    session.api.client_set_target_latency = [](void*, const char*, float) { ++updates; return -1; };
    auto changed = before;
    changed.target_latency += 0.25;
    CHECK(ConnectOmniSession(session,changed) && ConnectOmniSession(session,changed));
    CHECK(updates == 1 && session.pcm == &session && session.client == &session);
}

static void TestPauseOnly() {
    BE_HostApiV2 host{};
    host.abi_version = BETTER_ENDFIELD_NEXT_MODULE_ABI_V2;
    host.log = [](void*, const char*, BE_LogLevel, const char*) {};
    host.resolve_method = [](void*, const BE_MethodDescriptorV1*, BE_ResolvedMethodV1* out) {
        out->method_info = out->method_pointer = out;
        return BE_Result_Ok;
    };
    host.resolve_field = [](void*, const BE_FieldDescriptorV1*, BE_ResolvedFieldV1* out) {
        out->offset = 16;
        return BE_Result_Ok;
    };
    host.create_hook = [](void*,const char*,void*,void*,void**){return BE_Result_Ok;};
    host.release_module_hooks = [](void*,const char*){return BE_Result_Ok;};
    g_host = &host;
    CHECK(ResolveContractsAndInstallHooks() && !InstallAudioInput());
    g_input_available = false;
    g_bgm_pause_requests.Start();
    auto token = AcquireBgmPause("fixture");
    CHECK(token && g_bgm_pause_requests.Active());
    ReleaseBgmPause(token);
    CHECK(!g_bgm_pause_requests.Active() && !BetterEndfieldNext_GetLocalMusicApiV1());
    g_bgm_pause_requests.Stop();
    g_host = nullptr;
    g_ak_execute_action.resolved = {};
}

static void TestPlayback(const wchar_t* silence) {
    using namespace LocalTrack;
    CHECK(g_ring.Initialize(kRingCapacityFrames));
    current_token = 7;
    Decoder decoder;
    Command command;
    command.kind = Command::Kind::Open;
    command.token = 7;
    command.path = silence;
    Process(decoder,command,false); // MFStartup failed
    CHECK(decoder.IsOpen() && state.load() == BE_LocalMusic_Ready && g_local_owns_ring.load());
    command.kind = Command::Kind::Play;
    command.position = 0;
    Process(decoder,command,false);
    CHECK(playing && state.load() == BE_LocalMusic_Playing);
    std::string message;
    decoder.Pump(message);
    CHECK(message.empty() && g_ring.AvailableRead() > 0);
    g_native_playing_ids[0] = 42;
    g_input_available = false;
    CHECK(PumpLocalMusicPolicy() && !output_active && !g_policy_paused_ids[0]);
    g_output_wait_since = GetTickCount64() - 5100;
    CHECK(PumpLocalMusicPolicy() && output_failed_token == 7);
    command.kind = Command::Kind::Close;
    command.token = 6;
    Process(decoder,command,false);
    CHECK(decoder.IsOpen() && current_token == 7);
    command.token = 7;
    Process(decoder,command,false);
    CHECK(!decoder.IsOpen() && !g_local_owns_ring && !current_token && state.load() == BE_LocalMusic_Idle);
}

int wmain(int argc, wchar_t* argv[]) {
    try {
        TestConfiguration();
        TestPauseOnly();
        if (argc == 2) TestPlayback(argv[1]);
        else if (argc != 1) return 2;
        std::cout << "Music policy passed" << (argc == 2 ? " including independent Vorbis playback" : "") << "\n";
        return 0;
    } catch (const std::exception& ex) { std::cerr << ex.what() << '\n'; return 1; }
}
