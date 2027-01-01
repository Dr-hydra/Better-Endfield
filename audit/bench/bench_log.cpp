// Manual Windows microbenchmark. No pass/fail threshold. See audit/bem15-performance-2026-10-25.md.
#include "logging.h"
#include <charconv>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string_view>

namespace fs = std::filesystem;
using BetterEndfieldNext::Host::Logger;

int main(int argc, char** argv) try {
    if (argc < 2 || argc > 3) throw std::runtime_error("Usage: bench_log <new directory> [line count]");
    int lines = 256;
    if (argc == 3) {
        std::string_view text(argv[2]);
        auto result = std::from_chars(text.data(), text.data() + text.size(), lines);
        if (result.ec != std::errc{} || result.ptr != text.data() + text.size() || lines < 1)
            throw std::runtime_error("Expected a positive line count");
    }
    const fs::path root(argv[1]);
    if (!fs::create_directories(root)) throw std::runtime_error("Choose an unused test directory");
    const std::string message = "Model upload transaction resource=packed.assets mode=synchronous published=true";
    const std::string line = "2026-10-25 19:00:00 [bench] " + message + '\n';
    for (int preload : {0, 2000}) {
        auto measure = [&](const std::string& label, auto run) {
            const auto dir = root / (std::to_string(preload) + "-" + label);
            fs::create_directory(dir);
            const auto file = dir / "BetterEndfieldNext.log";
            if (preload) {
                std::ofstream out(file);
                for (int i = 0; i < preload; ++i) out << line;
                out.close();
                if (!out) throw std::runtime_error("Preload failed");
            }
            const auto start = std::chrono::steady_clock::now();
            run(file);
            const auto elapsed = std::chrono::steady_clock::now() - start;
            std::ifstream input(file);
            int count = 0;
            for (std::string row; std::getline(input, row);) ++count;
            if (count != preload + lines) throw std::runtime_error("Incomplete output: " + label);
            std::cout << "preload=" << preload << ' ' << label << ' '
                      << std::chrono::duration<double, std::micro>(elapsed).count() / lines << " us/line\n";
        };
        measure("reopen", [&](const fs::path& path) {
            for (int i = 0; i < lines; ++i) std::ofstream(path, std::ios::app) << line;
        });
        for (int interval : {1, 64, 0}) {
            measure("flush-" + std::to_string(interval), [&](const fs::path& path) {
                std::ofstream stream(path, std::ios::app);
                for (int i = 0; i < lines; ++i) {
                    stream << line;
                    if (interval && (i + 1) % interval == 0) stream.flush();
                }
            });
        }
        measure("logger-unique", [&](const fs::path& path) {
            Logger logger;
            logger.Initialize(path.parent_path());
            for (int i = 0; i < lines; ++i) {
                // Measure delivered messages, not duplicate coalescing or
                // overflow of the bounded producer queue.
                logger.Write("bench", BE_Log_Info, message + " index=" + std::to_string(i));
                if ((i + 1) % 512 == 0) logger.Flush();
            }
            logger.Flush();
        });
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
