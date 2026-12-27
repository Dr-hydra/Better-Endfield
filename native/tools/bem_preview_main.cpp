// The installed preview host intentionally has no creator or composition entry points.
#include "bem_preview_command.h"
#include <csignal>
#include <iostream>
#include <set>
using namespace BetterEndfieldNext::CustomModel;
using J = nlohmann::json;
namespace {
volatile std::sig_atomic_t cancelled = 0;
void Cancel(int) { cancelled = 1; }
std::string Utf8(const wchar_t* value) {
    auto text = std::filesystem::path(value).u8string();
    return {text.begin(), text.end()};
}
}

int wmain(int argc, wchar_t** argv) {
    std::signal(SIGINT, Cancel);
    try {
        if (argc < 6 || Utf8(argv[1]) != "preview" || argc % 2)
            throw std::runtime_error("Usage: BemPreview preview --package file.bem --output-dir NEW_DIRECTORY");
        const std::set<std::string> allowed = {
            "--package", "--output-dir", "--resource", "--options", "--parameters", "--gpu", "--cancel-file"
        };
        std::map<std::string, std::string> args;
        for (int i = 2; i < argc; i += 2) {
            const auto key = Utf8(argv[i]);
            if (!allowed.contains(key) || !args.emplace(key, Utf8(argv[i + 1])).second)
                throw std::runtime_error("Invalid or duplicate argument: " + key);
        }
        auto checkpoint = [&] {
            if (cancelled || (args.contains("--cancel-file") &&
                std::filesystem::exists(std::filesystem::u8path(args.at("--cancel-file")))))
                throw std::runtime_error("PREVIEW_CANCELLED");
        };
        checkpoint();
        J result;
        std::string error;
        if (!PreviewCommand(args, checkpoint, result, error)) throw std::runtime_error(error);
        std::cout << J{{"success", true}, {"result", std::move(result)}}.dump() << '\n';
        return 0;
    } catch (const std::exception& e) {
        std::cout << J{{"success", false}, {"error", e.what()}}.dump() << '\n';
        return 2;
    }
}
