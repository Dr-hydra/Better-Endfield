#pragma once
#include "BetterEndfieldNext/ModuleApi.h"

namespace betterendfieldnext {
void ConfigureLogging(const char* settings);
int RuntimeLogEnabled(void*, const char* component, BE_LogLevel level);
void RuntimeLog(void*, const char* component, BE_LogLevel level, const char* message);
void LogInfo(const char* component, const char* message);
void LogError(const char* component, const char* message);
} // namespace betterendfieldnext

// In particular, never build a hot-path message before checking its source.
#define BE_ANDROID_LOG(level, component, ...) do { \
    const char* const be_component = (component); \
    if (::betterendfieldnext::RuntimeLogEnabled(nullptr, be_component, BE_Log_##level)) { \
        try { ::betterendfieldnext::RuntimeLog(nullptr, be_component, BE_Log_##level, (__VA_ARGS__)); } \
        catch (...) {} \
    } \
} while (false)
