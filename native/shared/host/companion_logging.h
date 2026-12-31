#pragma once

#include "logging.h"
#include <Windows.h>

namespace BetterEndfieldNext::Host {
// Overlay and capture executables run outside the game. Reload the small
// logging section on demand, without a separate watcher or a per-frame read.
class CompanionLog {
public:
    CompanionLog(const char* source, const wchar_t* name) : source_(source) {
        wchar_t local[32768]{};
        auto count = GetEnvironmentVariableW(L"BE_HUD_SETTINGS_ROOT", local, 32768);
        std::filesystem::path root;
        if (count && count < 32768) root = local;
        else {
            count = GetEnvironmentVariableW(L"LOCALAPPDATA", local, 32768);
            if (!count || count >= 32768) return;
            root = std::filesystem::path(local) / L"BetterEndfieldNext";
        }
        ini_ = root / L"BetterEndfieldNext.ini";
        Refresh();
        logger_.Initialize(root / L"logs", name);
    }

    bool Enabled(BE_LogLevel level) {
        Refresh();
        return logger_.Enabled(source_, level);
    }

    void Write(BE_LogLevel level, std::string_view message) {
        if (Enabled(level)) logger_.Write(source_, level, message);
    }

private:
    void Refresh() {
        const auto now = GetTickCount64();
        if (ini_.empty() || now < next_) return;
        next_ = now + 500;
        std::error_code error;
        auto changed = std::filesystem::last_write_time(ini_, error);
        if (error || changed == last_) return;
        wchar_t section[4096]{};
        auto length = GetPrivateProfileSectionW(L"Logging", section, 4096, ini_.c_str());
        if (length >= 4094) return;
        std::string text;
        for (DWORD i = 0; i < length; ++i)
            text.push_back(!section[i] ? '\n' : section[i] < 128 ? char(section[i]) : '?');
        logger_.Configure(text);
        last_ = changed;
    }

    Logger logger_;
    std::filesystem::path ini_;
    std::filesystem::file_time_type last_{};
    const char* source_;
    ULONGLONG next_ = 0;
};
} // namespace BetterEndfieldNext::Host
