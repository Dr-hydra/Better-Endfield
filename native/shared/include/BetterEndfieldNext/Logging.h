#pragma once
#include "ModuleApi.h"
#include <string>

namespace BetterEndfieldNext::Logging {
inline bool Enabled(const BE_HostApiV2* host, const char* module, BE_LogLevel level) noexcept {
    return host && host->log && level != BE_Log_Off &&
        (!host->log_enabled || host->log_enabled(host->context, module, level));
}

inline const char* Text(const char* value) noexcept { return value ? value : ""; }
inline const char* Text(const std::string& value) noexcept { return value.c_str(); }

} // namespace BetterEndfieldNext::Logging

// Keep temporaries (including .c_str() arguments) alive for the entire call.
// Disabled levels never construct a message or run diagnostic-only lookups.
#define BE_MODULE_LOG(host, module, severity, ...) do { \
    const auto* const be_log_host = (host); \
    if (::BetterEndfieldNext::Logging::Enabled(be_log_host, (module), BE_Log_##severity)) { \
        try { be_log_host->log(be_log_host->context, (module), BE_Log_##severity, \
            ::BetterEndfieldNext::Logging::Text((__VA_ARGS__))); } catch (...) {} \
    } \
} while (false)
