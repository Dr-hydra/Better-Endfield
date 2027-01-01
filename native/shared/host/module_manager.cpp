#include "module_manager.h"

#include "host_runtime.h"
#include "logging.h"
#include "settings_store.h"
#include "../config_bool.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <string_view>
#include <vector>

namespace BetterEndfieldNext::Host {
namespace {

std::string ToUtf8(const std::wstring& value) {
    if (value.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, value.data(),
        static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    std::string output(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
        output.data(), size, nullptr, nullptr);
    return output;
}

std::wstring ReadManifestValue(const std::filesystem::path& path, const wchar_t* key) {
    std::array<wchar_t, 1024> value{};
    GetPrivateProfileStringW(L"Module", key, L"", value.data(),
        static_cast<DWORD>(value.size()), path.c_str());
    return value.data();
}

bool ReadManifestBool(const std::filesystem::path& path, const wchar_t* key,
    bool default_value) {
    const wchar_t* default_text = default_value ? L"true" : L"false";
    std::array<wchar_t, 32> value{};
    GetPrivateProfileStringW(L"Module", key, default_text, value.data(),
        static_cast<DWORD>(value.size()), path.c_str());
    return Config::Boolean(std::wstring_view(value.data())).value_or(false);
}

std::vector<std::string> SplitRequirements(const std::wstring& value) {
    const std::string utf8 = ToUtf8(value);
    std::vector<std::string> result;
    std::string_view remaining(utf8);
    while (!remaining.empty()) {
        const size_t separator = remaining.find('|');
        std::string_view item = remaining.substr(0, separator);
        while (!item.empty() && std::isspace(static_cast<unsigned char>(item.front()))) {
            item.remove_prefix(1);
        }
        while (!item.empty() && std::isspace(static_cast<unsigned char>(item.back()))) {
            item.remove_suffix(1);
        }
        if (!item.empty()) {
            result.emplace_back(item);
        }
        if (separator == std::string_view::npos) {
            break;
        }
        remaining.remove_prefix(separator + 1);
    }
    return result;
}

} // namespace

ModuleManager::ModuleManager(HostRuntime& runtime, Logger& logger,
    SettingsStore& settings)
    : runtime_(runtime), logger_(logger), settings_(settings) {}

ModuleManager::~ModuleManager() {
    Shutdown();
}

void ModuleManager::LoadAll(Phase phase) {
    const auto modules_root = settings_.ModulesRoot();
    std::error_code error;
    if (!std::filesystem::is_directory(modules_root, error)) {
        logger_.Write("host.modules", BE_Log_Error, "Module directory is missing: " +
            modules_root.string());
        return;
    }

    std::vector<std::filesystem::path> manifests;
    for (const auto& entry : std::filesystem::directory_iterator(modules_root, error)) {
        if (error) {
            logger_.Write("host.modules", BE_Log_Error, "Unable to enumerate module directory.");
            return;
        }
        if (!entry.is_regular_file() || entry.path().extension() != ".ini" ||
            entry.path().filename().wstring().find(L".module") == std::wstring::npos) {
            continue;
        }
        manifests.push_back(entry.path());
    }
    std::sort(manifests.begin(), manifests.end(),
        [](const auto& left, const auto& right) {
            return left.filename().wstring() < right.filename().wstring();
        });

    if (phase == Phase::Startup) {
        for (const auto& manifest : manifests) LoadManifest(manifest, phase);
        return;
    }
    const auto now = PendingManifests::Clock::now();
    pending_ = {std::move(manifests), now + std::chrono::seconds(90)};
    ProbePending(now);
}

bool ModuleManager::IsLoaded(const std::string& module_id) const {
    return std::any_of(modules_.begin(), modules_.end(),
        [&module_id](const LoadedModule& module) {
            return module.module_id == module_id;
        });
}

bool ModuleManager::DependenciesReady(const std::filesystem::path& manifest_path,
    const std::string& module_id) {
    const auto requirements = SplitRequirements(
        ReadManifestValue(manifest_path, L"requires"));
    std::vector<std::string> missing;
    for (const auto& assembly : requirements) {
        if (!runtime_.HasAssembly(assembly)) {
            missing.push_back(assembly);
        }
    }
    const auto alternatives = SplitRequirements(ReadManifestValue(manifest_path, L"requires_any"));
    if (!alternatives.empty() && std::none_of(alternatives.begin(), alternatives.end(),
        [this](const auto& name) { return runtime_.HasAssembly(name); })) {
        missing.push_back("one of " + ToUtf8(ReadManifestValue(manifest_path, L"requires_any")));
    }
    if (missing.empty()) {
        deferred_log_once_.erase(module_id);
        return true;
    }
    if (deferred_log_once_.insert(module_id).second) {
        std::string message = "Module waiting for IL2CPP assemblies: " + module_id + " [";
        for (size_t index = 0; index < missing.size(); ++index) {
            if (index != 0) {
                message += ", ";
            }
            message += missing[index];
        }
        message += "]";
        logger_.Write("host.modules", BE_Log_Debug, message);
    }
    return false;
}

ModuleManager::LoadResult ModuleManager::LoadManifest(
    const std::filesystem::path& manifest_path, Phase phase) {
    const bool startup = phase == Phase::Startup;
    if (startup && !ReadManifestBool(manifest_path, L"startup", false)) {
        return LoadResult::Disabled;
    }
    const std::wstring module_id_wide = ReadManifestValue(manifest_path, L"id");
    const std::wstring library_name = ReadManifestValue(manifest_path, L"library");
    const std::wstring api_name_wide = ReadManifestValue(manifest_path, L"api");
    const std::wstring contract = ReadManifestValue(manifest_path, L"contract");
    const std::wstring contract_version =
        ReadManifestValue(manifest_path, L"contract_version");
    const std::string module_id = ToUtf8(module_id_wide);
    const std::string api_name = ToUtf8(api_name_wide);
    const std::filesystem::path library_file(library_name);
    if (module_id.empty() || library_name.empty() || api_name.empty() ||
        _wcsicmp(contract.c_str(), L"il2cpp-metadata") != 0 ||
        contract_version != L"1" || library_file.has_root_path() ||
        library_file.has_parent_path() ||
        _wcsicmp(library_file.extension().c_str(), L".dll") != 0) {
        logger_.Write("host.modules", BE_Log_Warn, "Ignoring invalid module manifest: " +
            manifest_path.string());
        return LoadResult::Rejected;
    }
    const bool manifest_enabled = ReadManifestBool(manifest_path, L"enabled", true);
    // A startup task can also restore state left by a previous run. It is
    // independent of whether the managed runtime features are enabled.
    if (startup && !manifest_enabled) return LoadResult::Disabled;
    if (!startup && !settings_.IsModuleEnabled(module_id, manifest_enabled)) {
        const auto section = settings_.CopyModuleSection(module_id);
        if (!section.valid && !dormant_.contains(module_id)) {
            logger_.Write("host.modules", BE_Log_Warn, "Invalid or oversized section " + module_id +
                " chars=" + std::to_string(section.length));
        }
        dormant_.try_emplace(module_id, Dormant{manifest_path, manifest_enabled,
            ReadManifestBool(manifest_path, L"late_start", false)});
        return LoadResult::Disabled;
    }
    if (IsLoaded(module_id)) {
        return LoadResult::AlreadyLoaded;
    }
    if (rejected_modules_.contains(module_id)) {
        return LoadResult::Rejected;
    }
    if (!startup && !DependenciesReady(manifest_path, module_id)) {
        return LoadResult::Deferred;
    }

    const auto library_path = manifest_path.parent_path() / library_name;
    HMODULE library = LoadLibraryExW(library_path.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!library) {
        logger_.Write("host.modules", BE_Log_Error, "Unable to load module " + module_id + ".");
        if (!startup) rejected_modules_.insert(module_id);
        return LoadResult::Rejected;
    }

    const auto get_api = reinterpret_cast<BE_GetModuleApiV2Fn>(
        GetProcAddress(library, api_name.c_str()));
    const BE_ModuleApiV2* api = get_api ? get_api() : nullptr;
    if (!api || api->descriptor.abi_version != BETTER_ENDFIELD_NEXT_MODULE_ABI_V2 ||
        !api->descriptor.module_id || module_id != api->descriptor.module_id ||
        !api->initialize || !api->shutdown) {
        logger_.Write("host.modules", BE_Log_Error, "Module ABI validation failed: " + module_id);
        FreeLibrary(library);
        if (!startup) rejected_modules_.insert(module_id);
        return LoadResult::Rejected;
    }

    if (startup) {
        const auto run = reinterpret_cast<BE_ModuleStartupV1Fn>(
            GetProcAddress(library, "BetterEndfieldNext_ModuleStartupV1"));
        if (run) {
            const char* message = run(settings_.Paths().settings_file.c_str());
            if (message && *message) logger_.Write(module_id, BE_Log_Info, message);
        } else {
            logger_.Write("host.modules", BE_Log_Warn, "Startup entry unavailable: " + module_id);
        }
        FreeLibrary(library);
        return run ? LoadResult::Loaded : LoadResult::Rejected;
    }

    // Only offer a reduced table to built-ins which check optional capabilities.
    const auto& host = runtime_.Api();
    const bool reduced_table_safe = module_id == "betterendfieldnext.gacha" ||
        (module_id == "betterendfieldnext.media_screen" && host.object_new) ||
        module_id == "betterendfieldnext.ui" || module_id == "betterendfieldnext.camera" ||
        module_id == "betterendfieldnext.combat_stats" || module_id == "betterendfieldnext.music" ||
        module_id == "betterendfieldnext.weapon_appearance" || module_id == "betterendfieldnext.model" ||
        module_id == "betterendfieldnext.actions" || module_id == "betterendfieldnext.voice";
    if ((!host.object_new || !host.field_get_value_object) && !reduced_table_safe) {
        logger_.Write("host.modules", BE_Log_Error, "Required runtime capability unavailable: " + module_id);
        rejected_modules_.insert(module_id);
        FreeLibrary(library);
        return LoadResult::Rejected;
    }
    const BE_Result result = api->initialize(&host);
    if (result != BE_Result_Ok) {
        logger_.Write("host.modules", BE_Log_Error, "Module contract was rejected: " + module_id);
        // A partially initialized module may have hooked targets shared with
        // other modules; its nodes must become pass-throughs before unload.
        runtime_.ReleaseHooks(module_id);
        FreeLibrary(library);
        rejected_modules_.insert(module_id);
        return LoadResult::Rejected;
    }

    LoadedModule module{library, api, module_id};
    if (api->configuration_changed) {
        auto section = settings_.CopyModuleSection(module_id);
        module.configuration.Apply(std::move(section.text), api->configuration_changed);
        const auto status = module.configuration.status;
        if ((status == BE_Result_InvalidArgument || status == BE_Result_NotReady) &&
            (module_id == "betterendfieldnext.model" || module_id == "betterendfieldnext.voice" ||
             module_id == "betterendfieldnext.media_screen")) {
            // These parsers reject invalid input before enabling anything. Keep
            // the initialized, idle instance instead of re-registering callbacks.
            logger_.Write("host.modules", BE_Log_Warn, "Awaiting corrected settings: " + module_id);
        } else if (status != BE_Result_Ok) {
            logger_.Write("host.modules", BE_Log_Error, "Configuration rejected; restart after correction: " + module_id);
            api->shutdown();
            runtime_.ReleaseHooks(module_id);
            FreeLibrary(library);
            rejected_modules_.insert(module_id);
            return LoadResult::Rejected;
        }
    }
    modules_.push_back(std::move(module));
    dormant_.erase(module_id);
    logger_.Write("host.modules", BE_Log_Info, "Module started: " + module_id);
    return LoadResult::Loaded;
}

void ModuleManager::ProbePending(PendingManifests::Clock::time_point now) {
    pending_.Probe(now, [this](const auto& manifest) {
        return LoadManifest(manifest, Phase::Runtime) == LoadResult::Deferred;
    });
}

size_t ModuleManager::LoadedCount() const {
    return modules_.size();
}

bool ModuleManager::ReloadConfigurations() {
    bool delivered = true;
    std::vector<std::filesystem::path> enable;
    for (auto& [id, entry] : dormant_) {
        if (!settings_.IsModuleEnabled(id, entry.default_enabled)) {
            entry.notified = false;
        } else if (entry.late_start) {
            enable.push_back(entry.manifest);
        } else if (!entry.notified) {
            logger_.Write("host.modules", BE_Log_Info, "Saved; enable on next game start: " + id);
            entry.notified = true;
        }
    }
    for (const auto& manifest : enable)
        if (LoadManifest(manifest, Phase::Runtime) == LoadResult::Deferred) delivered = false;
    for (auto& module : modules_) {
        if (!module.api->configuration_changed) continue;
        auto section = settings_.CopyModuleSection(module.module_id);
        if (!section.valid) {
            logger_.Write("host.modules", BE_Log_Warn, "Ignoring invalid or oversized section " + module.module_id +
                " chars=" + std::to_string(section.length));
            continue;
        }
        if (!module.configuration.Apply(std::move(section.text), module.api->configuration_changed)) continue;
        if (module.configuration.status == BE_Result_Ok) {
            logger_.Write("host.modules", BE_Log_Info, "Module configuration reloaded: " + module.module_id);
        } else if (module.configuration.status == BE_Result_NotReady) {
            delivered = false;
        } else {
            logger_.Write("host.modules", BE_Log_Warn, "Module rejected a configuration update: " + module.module_id);
        }
    }
    return delivered;
}

void ModuleManager::Shutdown() {
    for (auto iterator = modules_.rbegin(); iterator != modules_.rend(); ++iterator) {
        iterator->api->shutdown();
        runtime_.ReleaseHooks(iterator->module_id);
        FreeLibrary(iterator->library);
    }
    modules_.clear();
    dormant_.clear();
    rejected_modules_.clear();
    deferred_log_once_.clear();
    pending_ = {};
}

} // namespace BetterEndfieldNext::Host
