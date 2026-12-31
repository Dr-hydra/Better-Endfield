#include "BetterEndfieldNext/BootstrapConfig.h"

#include "host_runtime.h"

#include <Windows.h>

#include <cstring>
#include <new>
#include <string>

namespace {

HMODULE g_host_module = nullptr;
BE_BootstrapConfigV1 g_bootstrap{};
bool g_has_bootstrap = false;
// The Host is pinned and lives until process termination. Keeping this as a
// raw process-lifetime pointer prevents C++ static teardown from invoking
// Wwise, MinHook, or FreeLibrary while Windows holds the loader lock.
BetterEndfieldNext::Host::HostRuntime* g_runtime = nullptr;

DWORD WINAPI HostThread(void*) {
    HMODULE pinned_module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
            GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(g_host_module), &pinned_module)) {
        OutputDebugStringW(L"BetterEndfieldNext: Host pin failed");
        return 0;
    }

    const void* bootstrap = g_has_bootstrap ? &g_bootstrap : nullptr;
    g_runtime = new (std::nothrow) BetterEndfieldNext::Host::HostRuntime(
        g_host_module, bootstrap);
    if (!g_runtime) {
        OutputDebugStringW(L"BetterEndfieldNext: Host runtime allocation failed");
        return 0;
    }
    g_runtime->Run();
    return 0;
}

} // namespace

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_DETACH) {
        // ExitProcess has already terminated the worker threads and holds the
        // loader lock here. Heavy cleanup is both unnecessary and unsafe: the
        // OS will reclaim hooks, Wwise media buffers, and loaded modules with
        // the process address space.
        return TRUE;
    }
    if (reason != DLL_PROCESS_ATTACH) {
        return TRUE;
    }

    DisableThreadLibraryCalls(instance);
    g_host_module = instance;
    if (reserved) {
        __try {
            const auto* candidate = static_cast<const BE_BootstrapConfigV1*>(reserved);
            if (candidate->size == sizeof(BE_BootstrapConfigV1) &&
                std::memcmp(candidate->magic, BETTER_ENDFIELD_NEXT_BOOTSTRAP_MAGIC, 9) == 0) {
                std::memcpy(&g_bootstrap, candidate, sizeof(g_bootstrap));
                g_has_bootstrap = true;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            g_has_bootstrap = false;
        }
    }
    CreateThread(nullptr, 0, HostThread, nullptr, 0, nullptr);
    return TRUE;
}
