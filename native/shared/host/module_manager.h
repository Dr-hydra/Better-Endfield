#pragma once

#include "BetterEndfieldNext/ModuleApi.h"

#include <Windows.h>

#include <filesystem>
#include <string>
#include <optional>
#include <unordered_set>
#include <unordered_map>
#include <vector>

namespace BetterEndfieldNext::Host {

class HostRuntime;
class Logger;
class SettingsStore;

// Remember the last attempted section, including permanent rejections. A
// temporary failure is retried even when the file timestamp has not changed.
struct SectionDelivery {
    std::optional<std::string> attempted;
    BE_Result status = BE_Result_NotReady;
    template<typename Callback>
    bool Apply(std::string text, Callback callback) {
        if (attempted && *attempted == text && status != BE_Result_NotReady) return false;
        attempted = std::move(text);
        status = callback(attempted->c_str());
        return true;
    }
};

class ModuleManager {
public:
    ModuleManager(HostRuntime& runtime, Logger& logger, SettingsStore& settings);
    ~ModuleManager();

    enum class Phase { Startup, Runtime };
    void LoadAll(Phase phase = Phase::Runtime);
    bool HasPendingModules() const;
    size_t LoadedCount() const;
    bool ReloadConfigurations();
    void Shutdown();

private:
    struct LoadedModule {
        HMODULE library = nullptr;
        const BE_ModuleApiV2* api = nullptr;
        std::string module_id;
        SectionDelivery configuration;
    };

    enum class LoadResult {
        Loaded,
        AlreadyLoaded,
        Deferred,
        Rejected,
        Disabled,
    };

    LoadResult LoadManifest(const std::filesystem::path& manifest_path, Phase phase);
    bool DependenciesReady(const std::filesystem::path& manifest_path,
        const std::string& module_id);
    bool IsLoaded(const std::string& module_id) const;

    HostRuntime& runtime_;
    Logger& logger_;
    SettingsStore& settings_;
    std::vector<LoadedModule> modules_;
    std::unordered_set<std::string> rejected_modules_;
    std::unordered_set<std::string> deferred_log_once_;
    struct Dormant {
        std::filesystem::path manifest;
        bool default_enabled;
        bool late_start;
        bool notified = false;
    };
    std::unordered_map<std::string, Dormant> dormant_;
    size_t pending_module_count_ = 0;
};

} // namespace BetterEndfieldNext::Host
