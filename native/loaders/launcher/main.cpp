#include "../shared/official_launcher.h"
#include "../../modules/model/title_screen_preference.h"

namespace {
DWORD Run(int argc, wchar_t* argv[]) {
    using namespace better_endfield::launch;
    Options options;
    std::wstring error;
    if (!ParseOptions(argc, argv, false, options, error)) { ShowError(error); return 2; }
    ConfigureConsole(options);
    PrepareSteamEnvironment(options);
    PROCESS_INFORMATION game{};
    OfficialParent parent;
    if (options.no_parent) {
        if (!CreateGameProcess(options.game, options.arguments, CREATE_SUSPENDED, game, error)) { ShowError(error); return 4; }
    } else {
        VerifiedLauncher launcher;
        if (!FindOfficialLauncher(options.parent, launcher, error)) { ShowError(error); return 7; }
        if (!parent.Start(launcher, error)) { ShowError(error); return 4; }
        // The selected parent image is now mapped. Allow the official updater
        // normal access to the executable while the game continues running.
        launcher.file.reset();
        if (!parent.CreateGame(options.game, options.arguments, CREATE_SUSPENDED, game, error)) { ShowError(error); return 4; }
    }
    BetterEndfieldNext::Model::TitleScreenPreference title_screen(options.game);
    InjectSteamOverlay(game.hProcess, options);
    Handle process(game.hProcess);
    Handle thread(game.hThread);
    if (!ResumeOwnedGame(process.get(), thread.get(), error)) { ShowError(error); return 5; }
    thread.reset();
    DWORD exit_code = 0;
    if (!WaitForGame(process.get(), exit_code, error)) { ShowError(error); return 8; }
    return exit_code;
}
} // namespace

int wmain(int argc, wchar_t* argv[]) {
    DWORD code = 4;
    try { code = Run(argc, argv); }
    catch (const std::exception&) {
        better_endfield::launch::ShowError(L"启动时发生异常，请检查游戏和官方启动器安装。 / Launch failed; check the game and official launcher installation.");
    }
    ExitProcess(code);
}
