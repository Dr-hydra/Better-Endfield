#include "settings_store.h"
#include "../config_bool.h"

#include "BetterEndfieldNext/BootstrapConfig.h"

#include <Windows.h>

#include <array>
#include <cstring>
#include <algorithm>
#include <vector>

namespace BetterEndfieldNext::Host {
namespace {

std::filesystem::path GetLocalAppDataRoot() {
    std::array<wchar_t, 32768> buffer{};
    const DWORD size = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer.data(),
        static_cast<DWORD>(buffer.size()));
    if (size == 0 || size >= buffer.size()) {
        return {};
    }
    return std::filesystem::path(buffer.data()) / L"BetterEndfieldNext";
}

std::filesystem::path ModulePathFromHandle(void* host_module) {
    std::array<wchar_t, 32768> buffer{};
    const DWORD size = GetModuleFileNameW(static_cast<HMODULE>(host_module),
        buffer.data(), static_cast<DWORD>(buffer.size()));
    if (size == 0 || size >= buffer.size()) {
        return {};
    }
    return std::filesystem::path(buffer.data());
}

std::string ToUtf8(const wchar_t* value, int length) {
    if (!value || length <= 0) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, length, nullptr, 0,
        nullptr, nullptr);
    if (size <= 0) {
        return {};
    }
    std::string output(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, length, output.data(), size, nullptr,
        nullptr);
    return output;
}

std::string Lower(std::string value) {
    for (char& c : value) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return value;
}

std::wstring_view Trim(std::wstring_view value) {
    const auto start = value.find_first_not_of(L" \t\r");
    if (start == value.npos) return {};
    return value.substr(start, value.find_last_not_of(L" \t\r") + 1 - start);
}

bool ReadFileText(const std::filesystem::path& path, std::wstring& text,
    bool first_read, std::string& error) {
    // The manager publishes by replacing the file. Holding one handle avoids
    // combining sections from two different revisions. Do not read through
    // an in-place writer or use the legacy 32K per-section profile buffer.
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const auto status = GetLastError();
        if (first_read && status == ERROR_FILE_NOT_FOUND) return true;
        error = "Cannot open settings (" + std::to_string(status) + ").";
        return false;
    }
    struct Close { HANDLE file; ~Close() { CloseHandle(file); } } close{file};
    LARGE_INTEGER size{};
    // A corrupt length must not turn into an unbounded allocation in the game.
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || size.QuadPart > 64 * 1024 * 1024) {
        error = "Cannot determine settings size or file exceeds 64 MiB.";
        return false;
    }
    std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
    DWORD read = 0;
    if (!ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) ||
        read != bytes.size()) {
        error = "Settings read incomplete.";
        return false;
    }
    if (bytes.starts_with("\xff\xfe") || bytes.starts_with("\xfe\xff")) {
        if (bytes.size() % 2 != 0) {
            error = "Truncated UTF-16 settings.";
            return false;
        }
        text.resize((bytes.size() - 2) / 2);
        std::memcpy(text.data(), bytes.data() + 2, bytes.size() - 2);
        if (bytes.starts_with("\xfe\xff"))
            for (auto& c : text) c = static_cast<wchar_t>((c >> 8) | (c << 8));
    } else {
        std::string_view utf8(bytes);
        if (utf8.starts_with("\xef\xbb\xbf")) utf8.remove_prefix(3);
        if (!utf8.empty()) {
            text.resize(utf8.size());
            const int chars = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                static_cast<int>(utf8.size()), text.data(), static_cast<int>(text.size()));
            if (!chars) { error = "Invalid UTF-8 settings."; return false; }
            text.resize(chars);
        }
    }
    if (text.find(L'\0') != text.npos || (text.empty() && !first_read)) {
        error = "Settings file is empty or contains invalid characters.";
        return false;
    }
    return true;
}

bool Option(const SettingsStore::Section& section, std::string_view key, bool fallback) {
    if (!section.valid) return false;
    std::string_view lines(section.text);
    bool result = fallback;
    while (!lines.empty()) {
        const auto end = lines.find('\n');
        const auto line = lines.substr(0, end);
        const auto equal = line.find('=');
        if (equal != line.npos && Lower(std::string(line.substr(0, equal))) == key)
            result = Config::Boolean(line.substr(equal + 1)).value_or(false);
        if (end == lines.npos) break;
        lines.remove_prefix(end + 1);
    }
    return result;
}

} // namespace

HostPaths SettingsStore::DiscoverPaths(void* host_module, const void* bootstrap_data) {
    HostPaths paths{};
    const auto module_path = ModulePathFromHandle(host_module);
    if (!module_path.empty()) {
        const auto runtime_root = module_path.parent_path();
        paths.install_root = runtime_root.parent_path();
    }

    if (bootstrap_data) {
        const auto* bootstrap = static_cast<const BE_BootstrapConfigV1*>(bootstrap_data);
        if (bootstrap->size == sizeof(BE_BootstrapConfigV1) &&
            std::memcmp(bootstrap->magic, BETTER_ENDFIELD_NEXT_BOOTSTRAP_MAGIC, 9) == 0) {
            if (bootstrap->install_root[0] != L'\0') {
                paths.install_root = bootstrap->install_root;
                paths.bootstrap_install_root = true;
            }
            if (bootstrap->settings_root[0] != L'\0') {
                paths.settings_root = bootstrap->settings_root;
            }
            if (bootstrap->catalog_root[0] != L'\0') {
                paths.catalog_root = bootstrap->catalog_root;
            }
            if (bootstrap->log_root[0] != L'\0') {
                paths.log_root = bootstrap->log_root;
            }
        }
    }

    if (paths.settings_root.empty()) {
        paths.settings_root = GetLocalAppDataRoot();
    }
    if (paths.catalog_root.empty()) {
        paths.catalog_root = paths.settings_root / L"catalog";
    }
    if (paths.log_root.empty()) {
        paths.log_root = paths.settings_root / L"logs";
    }
    paths.modules_root = paths.install_root / L"modules";
    paths.settings_file = paths.settings_root / L"BetterEndfieldNext.ini";
    return paths;
}

bool SettingsStore::Initialize(HostPaths paths, std::string& error) {
    if (paths.install_root.empty()) {
        error = "Host install root could not be determined.";
        return false;
    }

    if (paths.settings_root.empty() || !paths.settings_root.is_absolute()) {
        error = "Host settings root could not be determined.";
        return false;
    }
    error.clear();
    const auto ensure = [](const std::filesystem::path& path) {
        std::error_code ec;
        return std::filesystem::is_directory(path, ec) ||
            std::filesystem::create_directories(path, ec) || !ec;
    };
    if (!ensure(paths.settings_root)) {
        error = "Settings root is unavailable.";
        return false;
    }
    if (!ensure(paths.catalog_root)) {
        error += "Catalog directory unavailable. ";
        paths.catalog_root.clear();
    }
    if (!ensure(paths.log_root)) {
        error += "File logging unavailable.";
        paths.log_root.clear();
    }

    std::array<wchar_t, 32768> configured_modules{};
    GetPrivateProfileStringW(L"Host", L"modules_root", L"", configured_modules.data(),
        static_cast<DWORD>(configured_modules.size()), paths.settings_file.c_str());
    if (!paths.bootstrap_install_root && configured_modules[0] != L'\0') {
        paths.modules_root = configured_modules.data();
    }

    paths_ = std::move(paths);
    return true;
}

const HostPaths& SettingsStore::Paths() const {
    return paths_;
}

bool SettingsStore::Refresh(std::string& error) {
    std::wstring text;
    if (!ReadFileText(paths_.settings_file, text, !sections_.load(), error)) return false;
    auto next = std::make_shared<Sections>();
    Section* current = nullptr;
    std::wstring_view lines(text);
    while (!lines.empty()) {
        const auto end = lines.find(L'\n');
        auto line = Trim(lines.substr(0, end));
        lines = end == lines.npos ? std::wstring_view{} : lines.substr(end + 1);
        if (line.empty() || line.front() == L';' || line.front() == L'#') continue;
        if (line.front() == L'[') {
            const auto close = line.find(L']');
            if (close == line.npos) { error = "Unterminated settings section."; return false; }
            const auto name = Trim(line.substr(1, close - 1));
            auto id = Lower(ToUtf8(name.data(), static_cast<int>(name.size())));
            if (id.empty()) { error = "Invalid settings section name."; return false; }
            current = &(*next)[id];
            current->present = true;
            continue;
        }
        if (!current) { error = "Settings data outside a section."; return false; }
        current->length += line.size() + 1;
        const auto equal = line.find(L'=');
        const auto name = Trim(line.substr(0, equal));
        if (!current->valid || current->length > 1024 * 1024 ||
            equal == line.npos || name.empty()) {
            current->valid = false;
            current->text.clear();
            continue;
        }
        const auto value = Trim(line.substr(equal + 1));
        const auto key = ToUtf8(name.data(), static_cast<int>(name.size()));
        auto utf8 = ToUtf8(value.data(), static_cast<int>(value.size()));
        if (key.empty() || (utf8.empty() && !value.empty())) {
            current->valid = false;
            current->text.clear();
            continue;
        }
        current->text += key + "=" + utf8 + "\n";
    }
    sections_.store(std::move(next));
    return true;
}

SettingsStore::Section SettingsStore::CopyModuleSection(const std::string& module_id) const {
    auto snapshot = sections_.load();
    if (!snapshot) return {{}, 0, false, false};
    auto it = snapshot->find(Lower(module_id));
    return it == snapshot->end() ? Section{} : it->second;
}

bool SettingsStore::IsModuleEnabled(const std::string& module_id,
    bool default_value) const {
    return Option(CopyModuleSection(module_id), "enabled", default_value);
}

SettingsStore::Section SettingsStore::LoggingSection() const {
    auto section = CopyModuleSection("Logging");
    if (section.present) return section;
    // Preserve opt-in detail before the first manager save. Generated
    // diagnostics=true defaults must not turn on every module.
    if (Option(CopyModuleSection("betterendfieldnext.music"), "diagnostics", false))
        section.text += "module.music=debug\n";
    if (Option(CopyModuleSection("betterendfieldnext.voice"), "voice_diagnostics", false))
        section.text += "module.voice=debug\n";
    if (Option(CopyModuleSection("betterendfieldnext.actions"), "verbose", false))
        section.text += "module.actions=trace\n";
    return section;
}

bool SettingsStore::DiagnosticsEnabled() const {
    return Option(CopyModuleSection("Host"), "hook_diagnostics", false);
}

std::filesystem::path SettingsStore::ModulesRoot() const {
    return paths_.modules_root;
}

std::optional<uint64_t> SettingsStore::ChangeToken() const {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(paths_.settings_file.c_str(), GetFileExInfoStandard, &data)) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND) return 0;
        return std::nullopt;
    }
    const uint64_t time = (static_cast<uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32)
        | data.ftLastWriteTime.dwLowDateTime;
    return time ^ (data.nFileSizeLow + 0x9E3779B97F4A7C15ull);
}

} // namespace BetterEndfieldNext::Host
