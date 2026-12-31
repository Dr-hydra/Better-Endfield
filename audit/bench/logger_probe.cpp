// Verifies the two behavioural claims of the held-handle Logger change:
//  1. the log is readable from another handle while the Logger is alive and
//     still writing (native/tests/hook_chain/hook_chain_tests.cpp:195 does this);
//  2. the tail survives a hard exit with no destructors (flush per line).
// Build and run instructions: audit/bem15-performance-2026-10-25.md.
#include "logging.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;
using BetterEndfieldNext::Host::Logger;

static std::string Slurp(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

int main(int argc, char** argv) {
    const bool crash_mode = argc > 1 && std::strcmp(argv[1], "crash") == 0;
    if (argc != (crash_mode ? 3 : 2)) {
        std::fprintf(stderr, "Usage: logger_probe [crash] <disposable directory>\n");
        return 2;
    }
    const fs::path root = fs::path(argv[crash_mode ? 2 : 1]);
    const fs::path file = root / "BetterEndfieldNext.log";

    const auto initial = Slurp(file);
    Logger logger;
    logger.Initialize(root);
    logger.Write("probe", "line one");
    logger.Write("probe", "line two");

    // Claim 1: a second handle sees the flushed tail immediately.
    const std::string mid = Slurp(file);
    const bool saw_one = mid.find("line one", initial.size()) != std::string::npos;
    const bool saw_two = mid.find("line two", initial.size()) != std::string::npos;

    logger.Write("probe", "line three");
    const std::string late = Slurp(file);
    const bool saw_three = late.find("line three", mid.size()) != std::string::npos;

    if (crash_mode) {
        logger.Write("probe", "tail before hard exit");
        std::_Exit(saw_one && saw_two && saw_three ? 0 : 1); // no destructors: the tail must already be on disk
    }

    std::printf("readable_while_alive=%s\n", (saw_one && saw_two) ? "yes" : "no");
    std::printf("sees_new_line_while_alive=%s\n", saw_three ? "yes" : "no");
    std::printf("line_count=%d\n", [&] {
        int n = 0;
        std::istringstream in(late.substr(initial.size()));
        for (std::string l; std::getline(in, l);) ++n;
        return n;
    }());
    return (saw_one && saw_two && saw_three) ? 0 : 1;
}
