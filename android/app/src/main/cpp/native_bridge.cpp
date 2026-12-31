#include "core/log.h"
#include "core/jni_binding.h"
#include "core/runtime_status.h"
#include "android_frame.h"
#include "android_pc_mouse.h"
#include "android_camera.h"
#include "core/local_music_android.h"
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#include <exception>
#include "core/runtime.h"
#include "core/command_pump.h"
#include "modules/module.h"
#include "modules/character_voice/character_voice_module.h"
#include "modules/display/display_module.h"
#include "modules/desktop/desktop_module.h"
#include "modules/login_model/login_model_module.h"
#include "modules/custom_model/resource_probe.h"
#include "modules/custom_model/custom_model_module.h"

#include "android_virtual_keys.h"

#include <jni.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#include <string>

namespace BetterEndfieldNext::CustomModel {
// Defined in driver_audio_android.cpp (same shared library).
bool InitializeAndroidDriverAudio(void* vm, void* env, void* bridge_class);
}

namespace betterendfieldnext {
bool AndroidGlobalFov(bool enabled, float fov);
bool AndroidRequestModelSceneProbe();
std::string AndroidModelDrivers(const char* generation, const char* id, int state, int speed_millis);
}

// Each desktop feature module keeps its own entry point; the Android CMake build
// renames the shared BetterEndfieldNext_GetModuleApiV1 symbol per translation unit so
// all of them can live in this one shared library.
extern "C" const BE_ModuleApiV1* BetterEndfieldNext_GetUiModuleApiV1();
extern "C" const BE_ModuleApiV1* BetterEndfieldNext_GetCameraModuleApiV1();
extern "C" const BE_ModuleApiV1* BetterEndfieldNext_GetActionsModuleApiV1();
extern "C" const BE_ModuleApiV1* BetterEndfieldNext_GetMediaScreenModuleApiV1();
extern "C" const BE_ModuleApiV1* BetterEndfieldNext_GetWeaponAppearanceModuleApiV1();
extern "C" int BetterEndfieldNext_MediaScreenCommandV1(unsigned action, double value);
extern "C" int BetterEndfieldNext_MediaScreenStatusV1(char* destination, size_t capacity);
extern "C" void BetterEndfieldNext_MediaScreenForegroundV1(int visible);

namespace betterendfieldnext {
namespace {

constexpr auto kPollInterval = std::chrono::milliseconds(100);

constexpr int kMaximumAttempts = 1200;
struct Session {
    std::atomic_bool started{false};
    std::atomic_bool connected{false};
    RuntimeStatus status;
    std::mutex scene_probe_mutex;
    Il2CppRuntime runtime;
    std::vector<std::unique_ptr<Module>> modules;
    int lock_fd = -1;
};
// One session lives for the process lifetime. Detached bootstrap and installed
// hooks must never race static destruction / dlclose at application shutdown.
Session& State() { static auto* state = new Session; return *state; }

const char* Configured(const char* variable) {
    const char* value = std::getenv(variable);
    return value != nullptr && value[0] != '\0' ? value : nullptr;
}

void RunModules() {
    auto& state = State();
    auto& runtime = state.runtime;
    state.status.Set("runtime", "waiting_il2cpp");
    for (int attempt = 0; attempt < kMaximumAttempts; ++attempt) {
        if (runtime.Connect() && runtime.HasAssembly("mscorlib.dll") && betterendfieldnext::HasAndroidFrameBridge()) break;
        if (attempt + 1 == kMaximumAttempts) {
            state.status.Set("runtime", "failed_il2cpp_timeout");
            LogError("runtime", "IL2CPP exports/domain/loaded images did not become ready");
            return;
        }
        std::this_thread::sleep_for(kPollInterval);
    }
    state.connected.store(true, std::memory_order_release);
    Il2CppThreadScope thread(runtime);
    if (!thread.attached()) {
        state.status.Set("runtime", "failed_thread_attach");
        return;
    }
    state.status.Set("runtime", "starting_modules");
    const char* custom_probe = std::getenv("BETTER_ENDFIELD_NEXT_CUSTOM_MODEL_PROBE");
    if (Configured("BETTER_ENDFIELD_NEXT_CUSTOM_MODEL_CONFIG") != nullptr) {
        state.modules.emplace_back(std::make_unique<CustomModelModule>());
    }
    if (custom_probe != nullptr && std::string(custom_probe) == "1") {
        state.modules.emplace_back(std::make_unique<CustomModelResourceProbe>());
    }
    if (Configured("BETTER_ENDFIELD_NEXT_VOICE_RULES") != nullptr) {
        state.modules.emplace_back(std::make_unique<CharacterVoiceModule>());
    }
    if (Configured("BETTER_ENDFIELD_NEXT_MODEL_CONFIG") != nullptr) {
        state.modules.emplace_back(std::make_unique<LoginModelModule>());
    }
    if (Configured("BETTER_ENDFIELD_NEXT_DISPLAY_CONFIG") != nullptr) {
        state.modules.emplace_back(std::make_unique<DisplayModule>());
    }
    // The three ported desktop modules. Their configurations are independent, so
    // a user who only wants one of them never has the others in the process.
    if (Configured("BETTER_ENDFIELD_NEXT_UI_CONFIG") != nullptr) {
        state.modules.emplace_back(std::make_unique<DesktopModule>(
            "betterendfieldnext.ui",
            "BETTER_ENDFIELD_NEXT_UI_CONFIG",
            &BetterEndfieldNext_GetUiModuleApiV1,
            "same-source desktop UI module active (hide UID/watermark, all-HUD toggle)"));
    }
    if (Configured("BETTER_ENDFIELD_NEXT_CAMERA_CONFIG") != nullptr) {
        state.modules.emplace_back(std::make_unique<DesktopModule>(
            "betterendfieldnext.camera",
            "BETTER_ENDFIELD_NEXT_CAMERA_CONFIG",
            &BetterEndfieldNext_GetCameraModuleApiV1,
            "same-source desktop camera module active (free camera, world pause, "
            "near-camera dither)"));
    }
    if (Configured("BETTER_ENDFIELD_NEXT_ACTIONS_CONFIG") != nullptr) {
        state.modules.emplace_back(std::make_unique<DesktopModule>(
            "betterendfieldnext.actions",
            "BETTER_ENDFIELD_NEXT_ACTIONS_CONFIG",
            &BetterEndfieldNext_GetActionsModuleApiV1,
            "same-source desktop sustained-dash module active"));
    }
    if (Configured("BETTER_ENDFIELD_NEXT_MEDIA_SCREEN_CONFIG") != nullptr) {
        state.modules.emplace_back(std::make_unique<DesktopModule>(
            "betterendfieldnext.media_screen", "BETTER_ENDFIELD_NEXT_MEDIA_SCREEN_CONFIG",
            &BetterEndfieldNext_GetMediaScreenModuleApiV1, "manual guest-room media screen active"));
    }
    if (Configured("BETTER_ENDFIELD_NEXT_APPEARANCE_CONFIG") != nullptr) {
        state.modules.emplace_back(std::make_unique<DesktopModule>(
            "betterendfieldnext.weapon_appearance", "BETTER_ENDFIELD_NEXT_APPEARANCE_CONFIG",
            &BetterEndfieldNext_GetWeaponAppearanceModuleApiV1,
            "same-source desktop appearance module active (administrator ink skins)"));
    }

    // Missing hot-update metadata delays only the affected module. The actual
    // Start calls remain serialized; abandoning a timed-out C++ thread is unsafe
    // and parallel Dobby patches are not a substitute for fixing JNI/ABI errors.
    std::vector<bool> finished(state.modules.size(), false);
    for (const auto& module : state.modules) state.status.Set(module->Id(), "waiting_metadata");
    auto dependencies_ready = [&runtime](const char* id) {
        const std::string name(id);
        if (name == "voice.character") return runtime.HasAssembly("Audio.Beyond.dll") &&
            runtime.HasAssembly("AK.Wwise.Unity.API.dll");
        if (name == "betterendfieldnext.ui") return runtime.HasAssembly("Common.Beyond.dll") &&
            runtime.HasAssembly("UI.Beyond.dll") && runtime.HasAssembly("Gameplay.Beyond.dll") &&
            runtime.HasAssembly("UnityEngine.UI.dll");
        if (name == "betterendfieldnext.camera") return runtime.HasAssembly("Gameplay.Beyond.dll") &&
            runtime.HasAssembly("Cinemachine.dll");
        if (name == "betterendfieldnext.actions") return runtime.HasAssembly("Gameplay.Beyond.dll") &&
            runtime.HasAssembly("Audio.Beyond.dll");
        if (name == "betterendfieldnext.weapon_appearance") return runtime.HasAssembly("Common.Beyond.dll") &&
            runtime.HasAssembly("Gameplay.Beyond.dll");
        if (name == "betterendfieldnext.display") return runtime.HasAssembly("UnityEngine.CoreModule.dll");
        return runtime.HasAssembly("Gameplay.Beyond.dll");
    };
    size_t remaining = state.modules.size();
    for (int attempt = 0; remaining && attempt < kMaximumAttempts; ++attempt) {
        for (size_t i = 0; i < state.modules.size(); ++i) {
            if (finished[i] || !dependencies_ready(state.modules[i]->Id())) continue;
            Module& module = *state.modules[i];
            state.status.Set(module.Id(), "starting");
            LogInfo(module.Id(), "startup entered");
            try {
                const auto result = module.Start(runtime);
                state.status.Set(module.Id(), result.active ? "ready" : "failed");
                LogInfo(module.Id(), result.message.c_str());
            } catch (const std::exception& error) {
                state.status.Set(module.Id(), "failed_exception");
                LogError(module.Id(), error.what());
            } catch (...) {
                state.status.Set(module.Id(), "failed_exception");
                LogError(module.Id(), "unknown startup exception");
            }
            finished[i] = true;
            --remaining;
        }
        if (remaining) std::this_thread::sleep_for(kPollInterval);
    }
    for (size_t i = 0; i < finished.size(); ++i) {
        if (!finished[i]) state.status.Set(state.modules[i]->Id(), "failed_metadata_timeout");
    }
    state.status.Set("runtime", "startup_complete");
}

bool AnyModuleRequested() {
    static constexpr const char* kVariables[]{
        "BETTER_ENDFIELD_NEXT_VOICE_RULES",
        "BETTER_ENDFIELD_NEXT_MODEL_CONFIG",
        "BETTER_ENDFIELD_NEXT_UI_CONFIG",
        "BETTER_ENDFIELD_NEXT_CAMERA_CONFIG",
        "BETTER_ENDFIELD_NEXT_ACTIONS_CONFIG",
        "BETTER_ENDFIELD_NEXT_CUSTOM_MODEL_CONFIG",
        "BETTER_ENDFIELD_NEXT_MEDIA_SCREEN_CONFIG",
        "BETTER_ENDFIELD_NEXT_APPEARANCE_CONFIG",
        "BETTER_ENDFIELD_NEXT_DISPLAY_CONFIG",
    };
    for (const char* variable : kVariables) {
        if (Configured(variable) != nullptr) return true;
    }
    const char* custom_probe = std::getenv("BETTER_ENDFIELD_NEXT_CUSTOM_MODEL_PROBE");
    return custom_probe != nullptr && std::string(custom_probe) == "1";
}

}  // namespace
}  // namespace betterendfieldnext

extern "C" JNIEXPORT jboolean JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_submit(
        JNIEnv* environment, jclass, jstring payload) {
    if (!environment || !payload) return JNI_FALSE;
    const char* text = environment->GetStringUTFChars(payload, nullptr);
    if (!text) return JNI_FALSE;
    const bool accepted = betterendfieldnext::SubmitRuntimeCommand(text, std::strlen(text));
    environment->ReleaseStringUTFChars(payload, text);
    return accepted ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jstring JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_status(
        JNIEnv* environment, jclass) {
    if (!environment) return nullptr;
    const std::string status = betterendfieldnext::CopyRuntimeCommandStatus();
    return environment->NewStringUTF(status.c_str());
}

// The in-game panel's controls. This deliberately bypasses the runtime command
// pump: the pump is a single-slot, generation-checked queue drained on a Unity
// hook, which is right for configuration but would drop the release event of a
// press-and-hold control such as the free-camera movement pad. The latch is a
// plain atomic, so a press is visible to the desktop polling code immediately.
extern "C" JNIEXPORT jboolean JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_key(
        JNIEnv*, jclass, jint virtual_key, jint action) {
    return betterendfieldnext::SetVirtualKey(
        static_cast<int>(virtual_key),
        static_cast<betterendfieldnext::VirtualKeyAction>(action)) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_releaseKeys(JNIEnv*, jclass) {
    betterendfieldnext::ReleaseAllVirtualKeys();
}

extern "C" JNIEXPORT jint JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_protocolVersion(JNIEnv*, jclass) { return 1; }
extern "C" JNIEXPORT jint JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_pcMouseCursorMode(JNIEnv*, jclass) {
    return betterendfieldnext::AndroidPcCursorMode();
}
extern "C" JNIEXPORT void JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_pcMouseAbsolute(JNIEnv*, jclass, jfloat x, jfloat y) {
    betterendfieldnext::AddAndroidPcMouseAbsolute(x, y);
}
extern "C" JNIEXPORT void JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_pcMouseDirectTouch(JNIEnv*, jclass, jboolean active) {
    betterendfieldnext::SetAndroidPcDirectTouch(active == JNI_TRUE);
}
// Publish the queued state before even a very fast writer can report a result.
// The overlay already reads this snapshot while open. Never call Java from
// the file writer and never scan the game directory for an assumed new file.
extern "C" void BetterEndfieldNext_AndroidSceneProbeFinished(const char* filename) noexcept {
    try {
        auto& session = betterendfieldnext::State();
        std::lock_guard lock(session.scene_probe_mutex);
        session.status.Set("model.scene_probe", filename ? filename : "error");
    } catch (...) { /* Reporting must not affect model delivery. */ }
}
extern "C" JNIEXPORT jboolean JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_requestModelSceneProbe(JNIEnv*, jclass) {
    try {
        auto& session = betterendfieldnext::State();
        std::lock_guard lock(session.scene_probe_mutex);
        if (!betterendfieldnext::AndroidRequestModelSceneProbe()) return JNI_FALSE;
        session.status.Set("model.scene_probe", "pending");
        return JNI_TRUE;
    } catch (...) { return JNI_FALSE; }
}

extern "C" JNIEXPORT jstring JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_modelDrivers(
        JNIEnv* env, jclass, jstring generation, jstring driverId, jint state, jint speedMillis) {
    if (!generation) return nullptr;
    const char* owner = env->GetStringUTFChars(generation, nullptr);
    if (!owner) return nullptr;
    const char* id = driverId ? env->GetStringUTFChars(driverId, nullptr) : nullptr;
    std::string result;
    if (!driverId || id) {
        try { result = betterendfieldnext::AndroidModelDrivers(owner, id, state, speedMillis); }
        catch (...) { result.clear(); }
    }
    if (id) env->ReleaseStringUTFChars(driverId, id);
    env->ReleaseStringUTFChars(generation, owner);
    return result.empty() ? nullptr : env->NewStringUTF(result.c_str());
}

extern "C" JNIEXPORT jboolean JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_updateCustomModelConfig(JNIEnv* env,jclass,jstring configuration) {
    if (!env || !configuration || env->GetStringUTFLength(configuration)>1024*1024) return JNI_FALSE;
    const char* text=env->GetStringUTFChars(configuration,nullptr); if (!text) return JNI_FALSE;
    const bool queued=betterendfieldnext::CustomModelModule::QueueConfiguration(text);
    env->ReleaseStringUTFChars(configuration,text);
    return queued?JNI_TRUE:JNI_FALSE;
}
extern "C" JNIEXPORT void JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_frame(JNIEnv*, jclass) {
    auto& state = betterendfieldnext::State();
    try {
        if (state.connected.load(std::memory_order_acquire)) {
            betterendfieldnext::Il2CppThreadScope thread(state.runtime);
            if (!thread.attached()) return;
            betterendfieldnext::CustomModelModule::ApplyPendingConfiguration();
            betterendfieldnext::DispatchAndroidFrame();
        } else {
            // Publish the render-thread identity before the worker starts.
            // No module callback can be installed before connected is published.
            betterendfieldnext::DispatchAndroidFrame();
        }
    } catch (const std::exception& error) {
        betterendfieldnext::LogError("runtime.frame", error.what());
    } catch (...) {
        betterendfieldnext::LogError("runtime.frame", "frame callback failed");
    }
}

extern "C" JNIEXPORT jboolean JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_mediaScreen(JNIEnv*, jclass, jint action, jdouble value) {
    return BetterEndfieldNext_MediaScreenCommandV1(static_cast<unsigned>(action), value) ? JNI_TRUE : JNI_FALSE;
}
extern "C" JNIEXPORT jstring JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_mediaScreenStatus(JNIEnv* env, jclass) {
    char status[512]{}; BetterEndfieldNext_MediaScreenStatusV1(status, sizeof(status));
    return env->NewStringUTF(status);
}
extern "C" JNIEXPORT void JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_foreground(JNIEnv*, jclass, jboolean visible) {
    betterendfieldnext::SetAndroidForeground(visible == JNI_TRUE);
    BetterEndfieldNext_MediaScreenForegroundV1(visible == JNI_TRUE ? 1 : 0);
}
extern "C" JNIEXPORT jstring JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_runtimeStatus(JNIEnv* env, jclass) {
    const auto status = betterendfieldnext::State().status.Copy() + betterendfieldnext::AndroidCameraValuesStatus() +
        "camera.capabilities=" + std::to_string(betterendfieldnext::AndroidCameraCapabilities()) + "\n" +
        "camera.active=" + std::to_string(betterendfieldnext::AndroidCameraActive()) + "\n" +
        "ui.hud_hidden=" + (betterendfieldnext::AndroidHudHidden() ? "1\n" : "0\n");
    return env->NewStringUTF(status.c_str());
}
extern "C" JNIEXPORT void JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_look(JNIEnv*, jclass, jint dx, jint dy) {
    betterendfieldnext::AddAndroidLook(dx, dy);
}
extern "C" JNIEXPORT jboolean JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_pcMouseCaptureRequested(JNIEnv*, jclass) {
    return betterendfieldnext::AndroidPcMouseCaptureRequested() ? JNI_TRUE : JNI_FALSE;
}
extern "C" JNIEXPORT void JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_pcMouseCaptured(JNIEnv*, jclass, jboolean captured) {
    betterendfieldnext::SetAndroidPcMouseCaptured(captured == JNI_TRUE);
}
extern "C" JNIEXPORT void JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_pcMouseMotion(JNIEnv*, jclass, jfloat dx, jfloat dy) {
    betterendfieldnext::AddAndroidPcMouseMotion(dx, dy);
}
extern "C" JNIEXPORT void JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_cameraValues(JNIEnv*, jclass, jfloat speed, jfloat fov) {
    betterendfieldnext::AndroidCameraValues(speed, fov);
}
extern "C" JNIEXPORT jboolean JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_globalFov(JNIEnv*, jclass, jboolean enabled, jfloat fov) {
    return betterendfieldnext::AndroidGlobalFov(enabled == JNI_TRUE, fov) ? JNI_TRUE : JNI_FALSE;
}
extern "C" JNIEXPORT jstring JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_mmdStatus(JNIEnv* env, jclass) {
    return env->NewStringUTF(betterendfieldnext::AndroidMmdStatus().c_str());
}
extern "C" JNIEXPORT jboolean JNICALL
Java_dev_betterendfield_next_NativeCommandBridge_mmd(JNIEnv* env, jclass, jint type,
        jint argument, jdouble value, jstring text) {
    if (!text || env->GetStringUTFLength(text) >= 256) return JNI_FALSE;
    const char* utf8 = env->GetStringUTFChars(text, nullptr);
    if (!utf8) return JNI_FALSE;
    const std::string command_text(utf8);
    env->ReleaseStringUTFChars(text, utf8);
    try { return betterendfieldnext::AndroidMmdCommand(type, argument, value, command_text) ? JNI_TRUE : JNI_FALSE; }
    catch (...) { return JNI_FALSE; }
}
extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    JNIEnv* env = nullptr;
    if (!vm || vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) return JNI_ERR;
    auto& state = betterendfieldnext::State();
    // flock is shared across library copies/namespaces, unlike a C++ static.
    // The private game cache path is set before nativeLoad. Keep the descriptor
    // open for the process lifetime; the kernel releases it on process death.
    const char* lock_path = std::getenv("BETTER_ENDFIELD_NEXT_RUNTIME_LOCK");
    if (!lock_path || !*lock_path) return JNI_ERR;
    int fd = open(lock_path, O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return JNI_ERR;
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) { close(fd); return JNI_ERR; }
#define BE_NATIVE(name, signature) {const_cast<char*>(#name), const_cast<char*>(signature), \
    reinterpret_cast<void*>(&Java_dev_betterendfield_next_NativeCommandBridge_##name)}
    const JNINativeMethod methods[]{
        BE_NATIVE(submit, "(Ljava/lang/String;)Z"), BE_NATIVE(status, "()Ljava/lang/String;"),
        BE_NATIVE(key, "(II)Z"), BE_NATIVE(releaseKeys, "()V"), BE_NATIVE(protocolVersion, "()I"),
        BE_NATIVE(frame, "()V"), BE_NATIVE(foreground, "(Z)V"), BE_NATIVE(look, "(II)V"), BE_NATIVE(runtimeStatus, "()Ljava/lang/String;"),
        BE_NATIVE(pcMouseCaptureRequested, "()Z"), BE_NATIVE(pcMouseCaptured, "(Z)V"), BE_NATIVE(pcMouseMotion, "(FF)V"),
        BE_NATIVE(pcMouseCursorMode, "()I"), BE_NATIVE(pcMouseAbsolute, "(FF)V"), BE_NATIVE(pcMouseDirectTouch, "(Z)V"),
        BE_NATIVE(cameraValues, "(FF)V"), BE_NATIVE(mmdStatus, "()Ljava/lang/String;"),
        BE_NATIVE(globalFov, "(ZF)Z"),
        BE_NATIVE(mediaScreen, "(ID)Z"), BE_NATIVE(mediaScreenStatus, "()Ljava/lang/String;"),
        BE_NATIVE(updateCustomModelConfig, "(Ljava/lang/String;)Z"),
        BE_NATIVE(requestModelSceneProbe, "()Z"),
        BE_NATIVE(modelDrivers, "(Ljava/lang/String;Ljava/lang/String;II)Ljava/lang/String;"),
        BE_NATIVE(mmd, "(IIDLjava/lang/String;)Z")
    };
#undef BE_NATIVE
    jclass bridge_class = nullptr;
    if (!betterendfieldnext::BindContextLoaderNatives(env, "dev.betterendfield.next.NativeCommandBridge",
            methods, static_cast<jint>(sizeof(methods) / sizeof(methods[0])), &bridge_class)) {
        close(fd);
        return JNI_ERR;
    }
    if (!betterendfieldnext::InitializeAndroidMusic(vm, env, bridge_class))
        betterendfieldnext::LogError("mmd.music", "Java media API unavailable; body and camera remain usable");
    if (!BetterEndfieldNext::CustomModel::InitializeAndroidDriverAudio(vm, env, bridge_class))
        betterendfieldnext::LogError("custom_model.audio",
            "driver sound effects unavailable; animation stays silent");
    state.lock_fd = fd;
    state.status.Set("runtime", "loaded");
    if (betterendfieldnext::AnyModuleRequested() && !state.started.exchange(true)) {
        // Once registered, do not unload the library on worker creation failure:
        // published JNI pointers must remain valid so status can report it.
        try {
            std::thread([] {
                try { betterendfieldnext::RunModules(); }
                catch (const std::exception& e) {
                    betterendfieldnext::State().status.Set("runtime", "failed_exception");
                    betterendfieldnext::LogError("runtime", e.what());
                }
                catch (...) { betterendfieldnext::State().status.Set("runtime", "failed_exception"); }
            }).detach();
        } catch (...) { state.status.Set("runtime", "failed_worker_creation"); }
    }
    return JNI_VERSION_1_6;
}
