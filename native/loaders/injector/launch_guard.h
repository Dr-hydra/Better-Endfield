#pragma once
#include <Windows.h>
#include <filesystem>

namespace better_endfield {
enum class ProxyStatus { Missing, Present, Unreadable };

inline ProxyStatus LocalXInputProxy(const std::filesystem::path& game_path, std::error_code& error) {
    error.clear();
    const auto proxy = game_path.parent_path() / L"xinput1_4.dll";
    if (GetFileAttributesW(proxy.c_str()) != INVALID_FILE_ATTRIBUTES) return ProxyStatus::Present;
    const auto status = GetLastError();
    if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) return ProxyStatus::Missing;
    error.assign(static_cast<int>(status), std::system_category());
    return ProxyStatus::Unreadable;
}
}
