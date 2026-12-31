#pragma once

#include "../include/BetterEndfieldNext/ModuleApi.h"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace BetterEndfieldNext::Host {

// Both platforms use "level=info" and optional "module.camera=debug" entries.
// A single relaxed read is sufficient for a producer to decide whether to log.
class LogPolicy {
public:
    LogPolicy() noexcept;
    void Configure(std::string_view settings);
    bool Enabled(std::string_view source, BE_LogLevel level) const noexcept;
    int64_t ClearBefore() const noexcept { return clear_before_.load(); }

private:
    static constexpr std::array<std::string_view, 15> modules_{
        "host", "manager", "actions", "camera", "combat_stats", "custom_model", "display",
        "gacha", "media_screen", "model", "music", "ui", "voice", "weapon_appearance", "hooks"
    };
    static size_t Index(std::string_view source) noexcept;
    std::array<std::atomic<BE_LogLevel>, modules_.size() + 1> levels_;
    std::atomic<int64_t> clear_before_{0};
};

std::string RedactLogText(std::string_view text);

class Logger {
public:
    ~Logger();
    void Initialize(const std::filesystem::path& root, const std::filesystem::path& name = "BetterEndfieldNext.log");
    void Configure(std::string_view settings);
    bool Enabled(std::string_view source, BE_LogLevel level) const noexcept { return policy_.Enabled(source, level); }
    void Write(std::string_view source, BE_LogLevel level, std::string_view message) noexcept;
    void Flush() noexcept;

private:
    using Clock = std::chrono::system_clock;
    struct Entry {
        Clock::time_point time;
        unsigned long thread;
        BE_LogLevel level;
        std::string source, text;
    };
    struct Repeat {
        Entry entry;
        size_t count;
    };
    void Run() noexcept;
    void Drain(bool force) noexcept;
    void Emit(Entry& entry);
    void WriteLine(const Entry& entry, std::string_view message);
    void Prune(bool clear);
    void Open();
    std::filesystem::path Part(unsigned index) const;
    LogPolicy policy_;
    std::filesystem::path path_;
    std::ofstream file_;
    std::chrono::steady_clock::time_point next_open_{};
    size_t bytes_ = 0;
    std::mutex pending_mutex_, output_mutex_;
    std::condition_variable wake_;
    std::vector<Entry> pending_;
    std::vector<Repeat> repeats_;
    size_t lost_ = 0;
    bool stopping_ = false;
    std::thread worker_;
};
} // namespace BetterEndfieldNext::Host
