#include "log.h"
#include "logging.h"

#include <cstdlib>
#include <filesystem>

namespace betterendfieldnext {
namespace {
BetterEndfieldNext::Host::Logger& RuntimeLogger() {
    // The Android runtime and its callbacks live for the game process lifetime.
    static auto* logger = [] {
        auto* instance = new BetterEndfieldNext::Host::Logger();
        if (const char* level = std::getenv("BETTER_ENDFIELD_NEXT_LOGGING"))
            instance->Configure(level);
        const char* path = std::getenv("BETTER_ENDFIELD_NEXT_DIAGNOSTICS_PATH");
        const std::filesystem::path file(path ? path : "");
        instance->Initialize(file.parent_path(), file.filename());
        return instance;
    }();
    return *logger;
}
} // namespace

void ConfigureLogging(const char* settings) {
    RuntimeLogger().Configure(settings ? settings : "");
}
int RuntimeLogEnabled(void*, const char* component, BE_LogLevel level) {
    return RuntimeLogger().Enabled(component ? component : "host", level);
}
void RuntimeLog(void*, const char* component, BE_LogLevel level, const char* message) {
    RuntimeLogger().Write(component ? component : "host", level, message ? message : "");
}
void LogInfo(const char* component, const char* message) {
    RuntimeLog(nullptr, component, BE_Log_Info, message);
}
void LogError(const char* component, const char* message) {
    RuntimeLog(nullptr, component, BE_Log_Error, message);
}
} // namespace betterendfieldnext
