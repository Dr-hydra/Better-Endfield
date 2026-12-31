#pragma once

#include <filesystem>
#include <string>
#include <atomic>
#include <memory>
#include <optional>
#include <unordered_map>

namespace BetterEndfieldNext::Host {

struct HostPaths {
    std::filesystem::path install_root;
    std::filesystem::path settings_root;
    std::filesystem::path catalog_root;
    std::filesystem::path log_root;
    std::filesystem::path modules_root;
    std::filesystem::path settings_file;
    bool bootstrap_install_root = false;
};

class SettingsStore {
public:
    bool Initialize(HostPaths paths, std::string& error);

    const HostPaths& Paths() const;
    // Read one complete version for the entire dispatch. An absent section
    // means deletion. An invalid section must not be delivered as empty.
    struct Section {
        std::string text;
        size_t length = 0;
        bool valid = true;
        bool present = false;
    };
    bool Refresh(std::string& error);
    Section CopyModuleSection(const std::string& module_id) const;
    Section LoggingSection() const;
    bool DiagnosticsEnabled() const;
    bool IsModuleEnabled(const std::string& module_id, bool default_value) const;
    std::filesystem::path ModulesRoot() const;
    std::optional<uint64_t> ChangeToken() const;

    static HostPaths DiscoverPaths(void* host_module, const void* bootstrap_data);

private:
    HostPaths paths_;
    using Sections = std::unordered_map<std::string, Section>;
    std::atomic<std::shared_ptr<const Sections>> sections_;
};

} // namespace BetterEndfieldNext::Host
