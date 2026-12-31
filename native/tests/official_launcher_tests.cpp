#include "../loaders/shared/official_launcher.h"
#include "../modules/model/title_screen_preference.h"
#include <shellapi.h>

#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
int checks = 0;
void Check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
    ++checks;
}
void CheckTitleScreen(const std::filesystem::path& root, const std::filesystem::path& game) {
    using BetterEndfieldNext::Model::TitleScreenPreference;
    const auto sandbox = L"Software\\BetterEndfieldTitleTest-" + std::to_wstring(GetCurrentProcessId());
    HKEY user = nullptr;
    DWORD disposition = 0;
    Check(RegCreateKeyExW(HKEY_CURRENT_USER, sandbox.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS,
        nullptr, &user, &disposition) == ERROR_SUCCESS && disposition == REG_CREATED_NEW_KEY, "Test registry setup failed.");
    struct Cleanup {
        HKEY key;
        const std::wstring& name;
        ~Cleanup() { RegCloseKey(key); RegDeleteTreeW(HKEY_CURRENT_USER, name.c_str()); }
    } cleanup{user, sandbox};

    const auto folder = root / L"Endfield_Data";
    std::filesystem::create_directories(folder);
    { std::ofstream info(folder / L"app.info"); info << "Hypergryph\nEndfield"; }
    Check(SetEnvironmentVariableW(L"BE_HUD_SETTINGS_ROOT", root.c_str()), "Settings sandbox failed.");
    const auto set = [&](const wchar_t* key, const wchar_t* value) {
        Check(WritePrivateProfileStringW(L"betterendfieldnext.model", key, value,
            (root / L"BetterEndfieldNext.ini").c_str()), "Cannot write test setting.");
    };
    const auto path = L"Software\\HyperGryph\\Endfield";
    const auto name = L"character_gender_h2796340060";
    const auto read = [&] {
        DWORD value = 0, bytes = sizeof(value);
        return RegGetValueW(user, path, name, RRF_RT_REG_DWORD, nullptr, &value, &bytes)
            == ERROR_SUCCESS ? static_cast<int>(value) : -1;
    };
    const auto save = [&](DWORD gender) {
        Check(RegSetKeyValueW(user, path, name, REG_DWORD, &gender, sizeof(gender)) == ERROR_SUCCESS,
            "Cannot simulate a game preference.");
    };
    set(L"original_title_enabled", L"true");
    set(L"original_title_gender", L"2");
    { TitleScreenPreference session(game, user); Check(read() == 2, "Female selection missing."); }
    Check(read() == -1, "A previously absent setting was not removed.");
    save(1);
    set(L"original_title_gender", L"0");
    { TitleScreenPreference session(game, user); Check(read() == 0, "Unselected was mistaken for disabled."); }
    Check(read() == 1, "Original title screen not restored.");
    save(2);
    set(L"original_title_gender", L"1");
    { TitleScreenPreference session(game, user); Check(read() == 1, "Male selection missing."); save(0); }
    Check(read() == 0, "Login write was reverted.");
    // A different channel can have a different company AND product name.
    { std::ofstream info(folder / L"app.info"); info << "\xEF\xBB\xBF" "Studio East\nEndfield 海外服"; }
    {
        TitleScreenPreference session(game, user);
        DWORD other = 0, length = sizeof(other);
        Check(RegGetValueW(user, L"Software\\Studio East\\Endfield 海外服", name, RRF_RT_REG_DWORD,
            nullptr, &other, &length) == ERROR_SUCCESS && other == 1 && read() == 0,
            "Distinct channel preferences were not isolated.");
    }
    { std::ofstream info(folder / L"app.info"); info << "Hypergryph\nEndfield"; }
    set(L"original_title_enabled", L"false");
    { TitleScreenPreference session(game, user); Check(read() == 0, "Disabled selection changed preferences."); }

    // External launchers bypass both helpers. The model module runs once per
    // process and must survive a login rewrite or an abrupt process exit.
    const auto startup = [&] {
        TitleScreenPreference::ApplyAtStartup(game, root / L"BetterEndfieldNext.ini", user);
    };
    save(1);
    set(L"original_title_enabled", L"true");
    set(L"original_title_gender", L"0");
    startup();
    Check(read() == 0, "Runtime-only launch skipped the unset selection.");
    startup();
    set(L"original_title_gender", L"2");
    startup();
    Check(read() == 2, "Runtime-only switch did not apply.");
    set(L"original_title_enabled", L"false");
    startup();
    Check(read() == 1, "Changing stock screens lost the original value.");
    set(L"original_title_enabled", L"true");
    startup();
    save(0);
    startup();
    Check(read() == 2, "Login rewrite was not handled on the next launch.");
    set(L"original_title_enabled", L"false");
    startup();
    Check(read() == 0, "The most recent login was not preserved.");
    set(L"original_title_enabled", L"true");
    { TitleScreenPreference session(game, user); startup(); Check(read() == 2, "Double application failed."); }
    Check(read() == 0, "Runtime startup prevented launcher cleanup.");
    startup();
    save(1);
    set(L"original_title_enabled", L"false");
    startup();
    Check(read() == 1, "A disabled runtime overwrote a new login.");
    set(L"original_title_enabled", L"true");
    set(L"original_title_gender", L"3");
    startup();
    Check(read() == 1, "An invalid selection changed the game.");
    set(L"original_title_gender", L"2");
    { std::ofstream info(folder / L"app.info"); info << "Another\\Company\nEndfield"; }
    startup();
    DWORD ignored = 0, length = sizeof(ignored);
    Check(RegGetValueW(user, L"Software\\Another\\Company\\Endfield", name, RRF_RT_REG_DWORD,
        nullptr, &ignored, &length) == ERROR_FILE_NOT_FOUND, "app.info crossed registry components.");
}

bool Parse(std::vector<std::wstring> arguments, bool injection,
    better_endfield::launch::Options& options) {
    std::vector<wchar_t*> pointers;
    for (auto& argument : arguments) pointers.push_back(argument.data());
    std::wstring error;
    return better_endfield::launch::ParseOptions(static_cast<int>(pointers.size()), pointers.data(), injection, options, error);
}
} // namespace

int wmain(int argc, wchar_t* argv[]) {
    using namespace better_endfield::launch;
    if (argc == 2 && (std::wstring(argv[1]) == L"--console-child" ||
        std::wstring(argv[1]) == L"--hidden-console-child")) {
        const HWND original = GetConsoleWindow();
        if (!original) return 10;
        Options options;
        ConfigureConsole(options);
        if (GetConsoleWindow() != original) return 11;
        options.steam_launch = std::wstring(argv[1]) == L"--console-child";
        options.hide_console = !options.steam_launch;
        ConfigureConsole(options);
        if (GetConsoleWindow()) return 12;
        Sleep(100);
        return 37;
    }
    if (argc < 2 || argc > 3) return 2;
    try {
        const auto root = std::filesystem::absolute(argv[1]);
        std::filesystem::create_directories(root);
        const auto game = root / L"Endfield.exe";
        if (std::filesystem::exists(game)) throw std::runtime_error("Use an empty fixture directory.");
        { std::ofstream file(game); file << "Inert test fixture; never executable."; }
        CheckTitleScreen(root, game);
        const std::vector<std::wstring> values{L"", L"with spaces", L"中文", L"quote\"value", L"C:\\trailing \\", L"\\\\server\\share\\", L"two\\\\\"quotes"};
        std::wstring command = L"dummy.exe";
        for (const auto& value : values) command += L" " + QuoteArgument(value);
        int count = 0;
        wchar_t** parsed = CommandLineToArgvW(command.c_str(), &count);
        Check(parsed && count == static_cast<int>(values.size()) + 1, "Quoted argument count changed.");
        for (size_t index = 0; index < values.size(); ++index)
            Check(values[index] == parsed[index + 1], "Quoted argument changed.");
        LocalFree(parsed);
        Options options;
        Check(Parse({L"helper", L"--game", game.wstring(), L"--", L"-force-d3d11", L"", L"--steam-command", L"international.exe", L"--unexpected"}, false, options), "Steam command rejected.");
        Check(options.arguments == std::vector<std::wstring>{L"-force-d3d11", L""}, "Steam residual command reached game arguments.");
        Check(options.steam_launch, "Steam launch did not request console detachment.");
        Check(Parse({L"helper", L"--parent", L"C:\\Official\\Games.exe", L"--game", game.wstring(), L"--steam-command", L"ignored"}, false, options), "Explicit parent rejected.");
        Check(options.parent == L"C:\\Official\\Games.exe" && options.arguments.empty(), "Explicit parent changed.");
        Check(options.steam_launch, "Steam marker before game arguments was lost.");
        Check(!Parse({L"helper", L"--game", game.wstring(), L"--manual-map"}, false, options), "Launcher accepted injection mode.");
        Check(!Parse({L"helper", L"--game", game.wstring(), L"--manual-map", L"--manual-map-late"}, true, options), "Conflicting injection modes accepted.");
        Check(Parse({L"helper", L"--game", game.wstring(), L"--manual-map-late"}, true, options) && options.late_manual_map, "Injector mode was lost.");
        Check(!options.steam_launch, "CLI launch unexpectedly requested console detachment.");
        Check(!options.hide_console, "CLI launch unexpectedly enabled explicit console hiding.");
        Check(Parse({L"helper", L"--hide-console", L"--game", game.wstring(), L"--", L"--hide-console"}, false, options)
            && options.hide_console && !options.steam_launch, "GUI launcher console option was lost.");
        Check(options.arguments == std::vector<std::wstring>{L"--hide-console"}, "Console option after separator was not preserved as a game argument.");
        Check(Parse({L"helper", L"--hide-console", L"--game", game.wstring(), L"--manual-map-late"}, true, options)
            && options.hide_console && options.late_manual_map, "GUI injector console option was lost.");
        Check(Parse({L"helper", L"--game", game.wstring(), L"--manual-map-late", L"--steam-command", L"ignored"}, true, options)
            && options.steam_launch && options.late_manual_map, "Injector Steam launch mode was lost.");

        // Steam overlay injection checks: non-Steam users must remain 100% unaffected.
        Options non_steam_options{};
        SetEnvironmentVariableW(L"SteamOverlayGameId", nullptr);
        SetEnvironmentVariableW(L"SteamAppId", nullptr);
        SetEnvironmentVariableW(L"SteamGameId", nullptr);
        Check(!ShouldInjectSteamOverlay(non_steam_options), "Non-Steam options triggered Steam overlay injection.");

        Options steam_options{};
        steam_options.steam_launch = true;
        Check(ShouldInjectSteamOverlay(steam_options), "Steam options did not trigger Steam overlay injection.");
        PrepareSteamEnvironment(steam_options);
        wchar_t steam_env_buf[64]{};
        Check(GetEnvironmentVariableW(L"SteamOverlayGameId", steam_env_buf, _countof(steam_env_buf)) > 0
            && std::wstring(steam_env_buf) == L"4732690", "SteamOverlayGameId not set correctly.");
        Check(GetEnvironmentVariableW(L"SteamAppId", steam_env_buf, _countof(steam_env_buf)) > 0
            && std::wstring(steam_env_buf) == L"4732690", "SteamAppId not set correctly.");
        Check(GetEnvironmentVariableW(L"SteamGameId", steam_env_buf, _countof(steam_env_buf)) > 0
            && std::wstring(steam_env_buf) == L"4732690", "SteamGameId not set correctly.");

        const auto overlay_dll = FindSteamOverlayDll();
        if (!overlay_dll.empty()) {
            std::error_code overlay_ec;
            Check(std::filesystem::is_regular_file(overlay_dll, overlay_ec), "Found overlay DLL is not a regular file.");
        }

        // Exercise real console detachment and the same wait/exit-code path as
        // the launch helpers, using only this inert test child (never the game).
        wchar_t executable[32768]{};
        Check(GetModuleFileNameW(nullptr, executable, _countof(executable)) != 0, "Test executable path missing.");
        for (const auto* mode : {L"--console-child", L"--hidden-console-child"}) {
            auto child_command = QuoteArgument(executable) + L" " + mode;
            STARTUPINFOW startup{};
            startup.cb = sizeof(startup);
            startup.dwFlags = STARTF_USESHOWWINDOW;
            startup.wShowWindow = SW_HIDE;
            PROCESS_INFORMATION child{};
            Check(CreateProcessW(executable, child_command.data(), nullptr, nullptr, FALSE,
                CREATE_NEW_CONSOLE, nullptr, nullptr, &startup, &child) != FALSE, "Console test child failed to start.");
            Handle child_process(child.hProcess);
            CloseHandle(child.hThread);
            DWORD child_exit_code = 0;
            std::wstring child_error;
            Check(WaitForGame(child_process.get(), child_exit_code, child_error), "Console test child wait failed.");
            Check(child_exit_code == 37, "Console detachment changed CLI behavior, process lifetime, or exit code.");
        }
        const auto invalid_parent = root / L"Games.exe";
        { std::ofstream file(invalid_parent); file << "Text fixture, not a Windows image"; }
        VerifiedLauncher launcher;
        std::wstring error;
        Check(!VerifyOfficialLauncher(invalid_parent, launcher, error), "Non-PE accepted.");
        const auto manual = root / L"Launcher.exe";
        std::filesystem::copy_file(executable, manual);
        Check(FindOfficialLauncher(manual, launcher, error) && launcher.executable == manual,
            "Invalid Games.exe blocked the selected valid image.");
        launcher.file.reset();
        std::filesystem::copy_file(executable, invalid_parent, std::filesystem::copy_options::overwrite_existing);
        Check(FindOfficialLauncher(manual, launcher, error) && launcher.executable == invalid_parent,
            "Selected directory did not resolve Games.exe.");
        launcher.file.reset();
        // A failed resume must terminate just the new, suspended test process.
        STARTUPINFOW suspended_start{sizeof(STARTUPINFOW)};
        PROCESS_INFORMATION suspended{};
        auto suspended_args = QuoteArgument(executable) + L" --console-child";
        Check(CreateProcessW(executable, suspended_args.data(), nullptr, nullptr, FALSE,
            CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr, &suspended_start, &suspended) != FALSE,
            "Cannot create inert suspended child.");
        Handle suspended_process(suspended.hProcess), suspended_thread(suspended.hThread);
        Check(!ResumeOwnedGame(suspended_process.get(), nullptr, error) && !error.empty() &&
            WaitForSingleObject(suspended_process.get(), 0) == WAIT_OBJECT_0, "Failed resume left child running.");
        if (argc == 3 && std::wstring(argv[2]) == L"--verify-installed") {
            Check(FindOfficialLauncher({}, launcher, error), "Installed official launcher discovery/PE validation failed.");
            std::wcout << L"Located launcher image (not started): " << launcher.executable.wstring() << L'\n';
        }
        std::wcout << L"Official launcher: " << checks << L" checks passed; no game or Steam processes started.\n";
        return 0;
    } catch (const std::exception& exception) {
        std::cerr << exception.what() << '\n'; return 1;
    }
}
