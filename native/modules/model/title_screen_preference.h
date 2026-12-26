#pragma once

#include <Windows.h>
#include <filesystem>
#include <string>

namespace BetterEndfieldNext::Model {

// The module handles launches from any source. The plain launch helpers can
// also prepare the same preference before Unity starts, even without a Host.
class TitleScreenPreference {
public:
    static const char* ApplyAtStartup(const std::filesystem::path& game,
        const std::filesystem::path& settings, HKEY user = HKEY_CURRENT_USER) noexcept;

    explicit TitleScreenPreference(const std::filesystem::path& game, HKEY user = HKEY_CURRENT_USER) noexcept;
    ~TitleScreenPreference();
    TitleScreenPreference(const TitleScreenPreference&) = delete;
    TitleScreenPreference& operator=(const TitleScreenPreference&) = delete;

private:
    HKEY user_;
    std::wstring channel_;
    DWORD applied_ = MAXDWORD;
};

} // namespace BetterEndfieldNext::Model
