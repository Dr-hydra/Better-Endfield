#include "logging.h"
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <ctime>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#else
#include <unistd.h>
#if defined(__ANDROID__)
#include <android/log.h>
#endif
#endif

namespace BetterEndfieldNext::Host {
namespace {
using namespace std::literals;
constexpr size_t kFileLimit = 4 * 1024 * 1024;
constexpr size_t kQueueLimit = 1024;
constexpr unsigned kArchives = 3;
constexpr std::array names{"OFF"sv, "ERROR"sv, "WARN"sv, "INFO"sv, "DEBUG"sv, "TRACE"sv};

unsigned long ThreadId() noexcept {
#if defined(_WIN32)
    return GetCurrentThreadId();
#else
    return static_cast<unsigned long>(gettid());
#endif
}

constexpr char Lower(char c) noexcept { return c >= 'A' && c <= 'Z' ? char(c + 'a' - 'A') : c; }
bool Equal(std::string_view a, std::string_view b) noexcept {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
        [](char x, char y) { return Lower(x) == Lower(y); });
}
std::string_view Trim(std::string_view value) noexcept {
    const size_t start = value.find_first_not_of(" \t\r\n");
    return start == value.npos ? std::string_view{} : value.substr(start, value.find_last_not_of(" \t\r\n") + 1 - start);
}
bool IsKey(char c) noexcept {
    return (Lower(c) >= 'a' && Lower(c) <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
}
bool Sensitive(std::string_view key) noexcept {
    constexpr std::array keys{"uid"sv, "account"sv, "account_id"sv, "accountid"sv, "user_id"sv, "userid"sv,
        "username"sv, "phone"sv, "email"sv, "password"sv, "passwd"sv, "secret"sv, "authorization"sv,
        "cookie"sv, "set-cookie"sv, "sessionid"sv, "session_id"sv, "auth"sv, "api_key"sv, "apikey"sv,
        "access_key"sv, "ticket"sv, "signature"sv, "sign"sv, "authkey"sv};
    if (key.size() >= 5 && Equal(key.substr(key.size()-5), "token")) return true;
    for (const auto field : keys) if (Equal(field, key)) return true;
    return false;
}
} // namespace

LogPolicy::LogPolicy() noexcept {
    for (auto& level : levels_) level.store(BE_Log_Info, std::memory_order_relaxed);
}

size_t LogPolicy::Index(std::string_view source) noexcept {
    constexpr auto prefix = "betterendfieldnext."sv;
    if (source.starts_with(prefix)) source.remove_prefix(prefix.size());
    if (source == "host.hooks") source = "hooks";
    source = source.substr(0, source.find('.'));
    if (source == "runtime" || source == "bridge" || source == "command_pump" || source == "host") return 0;
    if (source == "mmd" || source == "eiem") source = "camera";
    if (source == "combat") source = "combat_stats";
    if (source == "login_model") source = "model";
    const auto it = std::find(modules_.begin(), modules_.end(), source);
    return static_cast<size_t>(it - modules_.begin());
}

void LogPolicy::Configure(std::string_view settings) {
    BE_LogLevel base = BE_Log_Info;
    std::array<int, modules_.size()> overrides;
    overrides.fill(-1);
    int64_t clear = 0;
    while (!settings.empty()) {
        const size_t end = settings.find('\n');
        const auto line = Trim(settings.substr(0, end));
        settings = end == settings.npos ? std::string_view{} : settings.substr(end + 1);
        const auto split = line.find('=');
        if (split == line.npos) continue;
        const auto key = Trim(line.substr(0, split));
        const auto value = Trim(line.substr(split + 1));
        if (key == "clear_before") {
            int64_t stamp = 0;
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), stamp);
            if (parsed.ec == std::errc{} && parsed.ptr == value.data()+value.size() && stamp > 0 &&
                stamp <= std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count() + 60000) clear = stamp;
            continue;
        }
        const auto it = std::find_if(names.begin(), names.end(), [&](auto name) { return Equal(value, name); });
        if (it == names.end()) continue;
        const auto level = static_cast<BE_LogLevel>(it - names.begin());
        if (key == "level") base = level;
        else if (key.starts_with("module.")) {
            const size_t i = Index(key.substr(7));
            if (i < modules_.size()) overrides[i] = level;
        }
    }
    for (size_t i = 0; i < levels_.size(); ++i)
        levels_[i].store(i < modules_.size() && overrides[i] >= 0 ? static_cast<BE_LogLevel>(overrides[i]) : base,
            std::memory_order_relaxed);
    if (clear > clear_before_.load()) clear_before_.store(clear);
}

bool LogPolicy::Enabled(std::string_view source, BE_LogLevel level) const noexcept {
    return level > BE_Log_Off && level <= levels_[Index(source)].load(std::memory_order_relaxed);
}

std::string RedactLogText(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        const auto tail = text.substr(i);
        if ((text[i] == '/' || text[i] == '\\') &&
            (Equal(tail.substr(0,7), "\\Users\\") || Equal(tail.substr(0,7), "/Users/") || tail.starts_with("/home/"))) {
            const auto prefix = tail.starts_with("/home/") ? 6u : 7u;
            result.append(tail.substr(0, prefix)).append("***");
            i = text.find_first_of("\\/\r\n", i + prefix);
            continue;
        }
        if (!IsKey(text[i])) {
            const char c = text[i++];
            result.push_back(c == '\r' || c == '\n' || !c ? ' ' : c);
            continue;
        }
        const auto first = i++;
        while (i < text.size() && IsKey(text[i])) ++i;
        const auto key = text.substr(first, i-first);
        result.append(key);
        if (Equal(key, "Bearer") && i < text.size() && text[i] == ' ') {
            result.append(" ***");
            const auto start = text.find_first_not_of(" \t", i);
            i = text.find_first_of(" \t,\r\n\"'&", start);
            continue;
        }
        if (!Sensitive(key)) continue;
        size_t j = i;
        if (j < text.size() && (text[j] == '"' || text[j] == '\'')) ++j;
        j = text.find_first_not_of(" \t", j);
        if (j == text.npos || (text[j] != '=' && text[j] != ':')) continue;
        j = text.find_first_not_of(" \t", j+1);
        if (j == text.npos) break;
        const char quote = text[j] == '"' || text[j] == '\'' ? text[j++] : 0;
        result.append(text.substr(i, j-i)).append("***");
        if (quote) {
            i = j;
            while (i < text.size() && text[i] != quote) {
                if (text[i] == '\\' && i+1 < text.size()) ++i;
                ++i;
            }
        } else if (Equal(key, "cookie") || Equal(key, "set-cookie") || Equal(key, "authorization"))
            i = text.find_first_of("\r\n", j);
        else i = text.find_first_of(" \t\r\n&;,\"'}]", j);
    }
    return result;
}

Logger::~Logger() {
    {
        std::lock_guard lock(pending_mutex_);
        stopping_ = true;
    }
    wake_.notify_one();
    if (worker_.joinable()) worker_.join();
    Flush();
}

void Logger::Initialize(const std::filesystem::path& root, const std::filesystem::path& name) {
    if (!root.empty() && !name.empty()) {
        path_ = root / name;
        std::error_code ec;
        std::filesystem::create_directories(root, ec);
        Prune(false);
    }
    try { worker_ = std::thread(&Logger::Run, this); }
    catch (...) { /* Keep synchronous delivery when thread creation fails. */ }
}

void Logger::Configure(std::string_view settings) {
    const auto previous = policy_.ClearBefore();
    policy_.Configure(settings);
    if (policy_.ClearBefore() == previous || path_.empty()) return;
    std::lock_guard output(output_mutex_);
    {
        std::lock_guard pending(pending_mutex_);
        pending_.clear();
        lost_ = 0;
    }
    repeats_.clear();
    file_.close();
    next_open_ = {};
    Prune(true);
}

void Logger::Write(std::string_view source, BE_LogLevel level, std::string_view message) noexcept {
    if (!Enabled(source, level)) return;
    try {
        Entry entry{Clock::now(), ThreadId(), level, std::string(source.substr(0, 128)),
            std::string(message.substr(0, 16384))};
        const bool immediate = level == BE_Log_Error || !worker_.joinable();
        bool signal;
        {
            std::lock_guard lock(pending_mutex_);
            if (pending_.size() >= kQueueLimit) {
                ++lost_;
                if (!immediate) return;
                pending_.pop_back();
            }
            pending_.push_back(std::move(entry));
            signal = pending_.size() == 1 || pending_.size() == 64;
        }
        if (immediate) Drain(false);
        else if (signal) wake_.notify_one();
    } catch (...) { /* Logs must not interrupt the producer. */ }
}

void Logger::Run() noexcept {
    for (;;) {
        std::unique_lock lock(pending_mutex_);
        wake_.wait(lock, [&] { return stopping_ || !pending_.empty(); });
        if (stopping_) return;
        wake_.wait_for(lock, 150ms, [&] { return stopping_ || pending_.size() >= 64; });
        if (stopping_) return;
        lock.unlock();
        Drain(false);
    }
}

void Logger::Flush() noexcept { Drain(true); }

void Logger::Drain(bool force) noexcept {
    try {
        std::lock_guard lock(output_mutex_);
        std::vector<Entry> batch;
        size_t lost;
        {
            std::lock_guard pending(pending_mutex_);
            pending_.swap(batch);
            lost = lost_;
            lost_ = 0;
        }
        for (auto& entry : batch) Emit(entry);
        if (lost && Enabled("host", BE_Log_Warn)) {
            const Entry entry{Clock::now(), ThreadId(), BE_Log_Warn, "host", {}};
            WriteLine(entry, "Log queue full, omitted " + std::to_string(lost) + " messages");
        }
        if (force) {
            for (const auto& item : repeats_) if (item.count)
                WriteLine(item.entry, item.entry.text + " [repeated " + std::to_string(item.count) + " more times]");
            repeats_.clear();
        }
        if (file_.is_open()) file_.flush();
    } catch (...) {}
}

// Coalesce repeats by full source, level and redacted body. The cache and
// queue are both bounded even when many distinct messages arrive at once.
void Logger::Emit(Entry& entry) {
    entry.text = RedactLogText(entry.text);
    for (auto it = repeats_.begin(); it != repeats_.end();) {
        if (entry.time - it->entry.time >= 2s || entry.time < it->entry.time) {
            if (it->count) WriteLine(it->entry, it->entry.text + " [repeated " + std::to_string(it->count) + " more times]");
            it = repeats_.erase(it);
        } else {
            if (entry.level == it->entry.level && entry.source == it->entry.source && entry.text == it->entry.text) {
                ++it->count;
                return;
            }
            ++it;
        }
    }
    WriteLine(entry, entry.text);
    if (repeats_.size() < 64 && entry.text.size() <= 2048) repeats_.push_back({std::move(entry), 0});
}

std::filesystem::path Logger::Part(unsigned index) const {
    auto path = path_;
    if (index) path += "." + std::to_string(index);
    return path;
}

void Logger::Prune(bool clear) {
    if (path_.empty()) return;
    const auto cutoff = policy_.ClearBefore();
    for (unsigned i = 0; i <= kArchives; ++i) {
        const auto path = Part(i);
        std::error_code ec;
        const auto changed = std::filesystem::last_write_time(path, ec);
        if (ec) continue;
        const auto age = std::filesystem::file_time_type::clock::now() - changed;
        const auto written = std::chrono::duration_cast<std::chrono::milliseconds>(
            Clock::now().time_since_epoch() - age).count();
        if (clear || age >= std::chrono::hours(24 * 7) || (cutoff && written <= cutoff))
            std::filesystem::remove(path, ec);
    }
}

void Logger::Open() {
    if (file_.is_open() || std::chrono::steady_clock::now() < next_open_) return;
    std::error_code ec;
    const auto size = std::filesystem::file_size(path_, ec);
    bytes_ = ec ? 0 : static_cast<size_t>(size);
    file_.clear();
    file_.open(path_, std::ios::binary | std::ios::app);
    if (!file_) next_open_ = std::chrono::steady_clock::now() + 30s;
}

void Logger::WriteLine(const Entry& entry, std::string_view message) {
    const auto time = Clock::to_time_t(entry.time);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(entry.time.time_since_epoch()).count() % 1000;
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &time);
#else
    localtime_r(&time, &local);
#endif
    char stamp[48]{};
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &local);
    char prefix[256]{};
    std::snprintf(prefix, sizeof(prefix), "%s.%03d [%s] [%s] [tid=%lu] ", stamp,
        static_cast<int>(ms), names[entry.level].data(), entry.source.c_str(), entry.thread);
    std::string line(prefix);
    line.append(message);
#if defined(__ANDROID__)
    constexpr int priorities[]{ANDROID_LOG_SILENT, ANDROID_LOG_ERROR, ANDROID_LOG_WARN,
        ANDROID_LOG_INFO, ANDROID_LOG_DEBUG, ANDROID_LOG_VERBOSE};
    __android_log_write(priorities[entry.level], "BetterEndfieldNext", line.c_str());
#endif
    if (path_.empty()) return;
    line.push_back('\n');
    Open();
    if (!file_.is_open()) return;
    if (bytes_ + line.size() > kFileLimit) {
        file_.close();
        std::error_code ec;
        std::filesystem::remove(Part(kArchives), ec);
        for (unsigned i = kArchives; i; --i) {
            const auto from = Part(i-1);
            if (std::filesystem::exists(from, ec)) std::filesystem::rename(from, Part(i), ec);
        }
        Open();
        if (!file_.is_open()) return;
    }
    file_.write(line.data(), static_cast<std::streamsize>(line.size()));
    if (file_) bytes_ += line.size();
    else {
        file_.close();
        next_open_ = std::chrono::steady_clock::now() + 30s;
    }
}
} // namespace BetterEndfieldNext::Host
