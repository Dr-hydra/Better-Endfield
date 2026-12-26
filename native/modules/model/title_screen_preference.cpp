#include "title_screen_preference.h"

#include <algorithm>
#include <fstream>
#include <iterator>

namespace BetterEndfieldNext::Model {
namespace {

constexpr wchar_t kGender[] = L"character_gender_h2796340060";
constexpr wchar_t kState[] = L"Software\\BetterEndfieldNext\\TitleScreen";
constexpr DWORD kAbsent = MAXDWORD;
struct SavedChoice {
    DWORD previous;
    DWORD applied;
};

// Unity writes company and product as two UTF-8 lines. Each must stay a
// single registry component even when a distribution uses localized names.
std::wstring ReadUnityName(std::istream& info) {
    std::string value;
    if (!std::getline(info, value)) return {};
    if (value.starts_with("\xEF\xBB\xBF")) value.erase(0, 3);
    if (value.empty() || value == "." || value == ".." ||
        value.find_first_of("\\/") != std::string::npos ||
        std::any_of(value.begin(), value.end(), [](unsigned char c) { return c < 0x20; })) return {};
    wchar_t name[256]{};
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.c_str(), -1,
            name, static_cast<int>(std::size(name)))) return {};
    return name;
}

std::wstring Channel(const std::filesystem::path& game) {
    std::ifstream info(game.parent_path() / L"Endfield_Data" / L"app.info");
    const auto company = ReadUnityName(info);
    const auto product = ReadUnityName(info);
    if (company.empty() || product.empty()) return {};
    return company + L"\\" + product;
}

DWORD Selection(const std::filesystem::path& settings) {
    constexpr auto section = L"betterendfieldnext.model";
    wchar_t value[16]{};
    GetPrivateProfileStringW(section, L"original_title_enabled", L"", value, 16, settings.c_str());
    if (_wcsicmp(value, L"true") != 0 && wcscmp(value, L"1") != 0) return kAbsent;
    GetPrivateProfileStringW(section, L"original_title_gender", L"", value, 16, settings.c_str());
    return value[0] >= L'0' && value[0] <= L'2' && !value[1]
        ? static_cast<DWORD>(value[0] - L'0') : kAbsent;
}

// A runtime-only launch has no reliable exit callback. Remember just the
// value we replaced and its replacement, separately for each Unity product.
const char* Sync(HKEY user, const std::wstring& channel, DWORD selection,
    DWORD ending_session = kAbsent) {
    if (channel.empty()) return selection == kAbsent ? nullptr : "[title] app.info unavailable";
    SavedChoice last{};
    DWORD size = sizeof(last);
    const auto state = RegGetValueW(user, kState, channel.c_str(), RRF_RT_REG_BINARY,
        nullptr, &last, &size);
    const bool saved = state == ERROR_SUCCESS && size == sizeof(last) &&
        (last.previous <= 2 || last.previous == kAbsent) && last.applied <= 2;
    if (!saved && state != ERROR_FILE_NOT_FOUND) return "[title] unreadable recovery record";
    if (!saved && selection == kAbsent) return nullptr;
    if (ending_session != kAbsent && last.applied != ending_session) return nullptr;

    const auto path = L"Software\\" + channel;
    DWORD current = 0;
    size = sizeof(current);
    const auto result = RegGetValueW(user, path.c_str(), kGender, RRF_RT_REG_DWORD,
        nullptr, &current, &size);
    if (result == ERROR_FILE_NOT_FOUND) current = kAbsent;
    else if (result != ERROR_SUCCESS || current > 2) return "[title] unexpected PlayerPrefs value";

    // If login has already updated the value, prefer the game's newer choice.
    const DWORD previous = saved && last.applied == current ? last.previous : current;
    const DWORD target = selection == kAbsent ? previous : selection;
    if (target != previous && target != current) {
        const SavedChoice next{previous, target};
        if (RegSetKeyValueW(user, kState, channel.c_str(), REG_BINARY, &next, sizeof(next))
                != ERROR_SUCCESS) return "[title] could not save recovery record";
    }
    if (target != current) {
        const auto status = target == kAbsent
            ? RegDeleteKeyValueW(user, path.c_str(), kGender)
            : RegSetKeyValueW(user, path.c_str(), kGender, REG_DWORD, &target, sizeof(target));
        if (status != ERROR_SUCCESS) {
            if (saved) RegSetKeyValueW(user, kState, channel.c_str(), REG_BINARY, &last, sizeof(last));
            else RegDeleteKeyValueW(user, kState, channel.c_str());
            return "[title] PlayerPrefs update failed";
        }
    }
    if (target == previous && saved) RegDeleteKeyValueW(user, kState, channel.c_str());
    if (selection == kAbsent) return target == current
        ? "[title] kept updated PlayerPrefs" : "[title] restored PlayerPrefs";
    static constexpr const char* names[] = {
        "[title] original=unset", "[title] original=male", "[title] original=female"};
    return names[selection];
}

} // namespace

const char* TitleScreenPreference::ApplyAtStartup(const std::filesystem::path& game,
    const std::filesystem::path& settings, HKEY user) noexcept {
    try {
        return Sync(user, Channel(game), Selection(settings));
    } catch (...) {
        return "[title] preference unavailable";
    }
}

TitleScreenPreference::TitleScreenPreference(const std::filesystem::path& game, HKEY user) noexcept
    : user_(user) {
    try {
        wchar_t root[32768]{};
        DWORD size = GetEnvironmentVariableW(L"BE_HUD_SETTINGS_ROOT", root, static_cast<DWORD>(std::size(root)));
        const bool custom_root = size != 0;
        if (!custom_root) size = GetEnvironmentVariableW(L"LOCALAPPDATA", root, static_cast<DWORD>(std::size(root)));
        if (!size || size >= std::size(root)) return;
        std::filesystem::path config(root);
        if (!custom_root) config /= L"BetterEndfieldNext";
        config /= L"BetterEndfieldNext.ini";
        channel_ = Channel(game);
        applied_ = Selection(config);
        Sync(user_, channel_, applied_);
    } catch (...) {
        applied_ = kAbsent;
    }
}

TitleScreenPreference::~TitleScreenPreference() {
    if (applied_ == kAbsent) return;
    try {
        Sync(user_, channel_, kAbsent, applied_);
    } catch (...) {
        // The next module startup can still recover the previous value.
    }
}

} // namespace BetterEndfieldNext::Model
