#include "mapping.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace BetterEndfieldNext::WeaponAppearance {
namespace {

bool EqualFold(std::string_view a, std::string_view b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); ++i) {
    const auto ca = static_cast<unsigned char>(a[i]);
    const auto cb = static_cast<unsigned char>(b[i]);
    if (std::tolower(ca) != std::tolower(cb))
      return false;
  }
  return true;
}

std::string_view Trim(std::string_view text) {
  const size_t first = text.find_first_not_of(" \t\r\n");
  if (first == std::string_view::npos) return {};
  return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

BodyPart ClassifyPart(std::string_view text) {
  if (text.find("hairshadow") != std::string_view::npos)
    return BodyPart::kHairShadow;
  if (text.find("hair") != std::string_view::npos)
    return BodyPart::kHair;
  if (text.find("eyeshadow") != std::string_view::npos)
    return BodyPart::kEyeshadow;
  if (text.find("eyebrow") != std::string_view::npos ||
      text.find("brow") != std::string_view::npos)
    return BodyPart::kEyebrow;
  if (text.find("iris") != std::string_view::npos)
    return BodyPart::kIris;
  if (text.find("face") != std::string_view::npos)
    return BodyPart::kFace;
  if (text.find("cloth_01") != std::string_view::npos ||
      text.find("cloth01") != std::string_view::npos ||
      text.find("cloth_1") != std::string_view::npos)
    return BodyPart::kCloth01;
  if (text.find("cloth_02") != std::string_view::npos ||
      text.find("cloth02") != std::string_view::npos ||
      text.find("cloth_2") != std::string_view::npos)
    return BodyPart::kCloth02;
  if (text.find("cloth_03") != std::string_view::npos ||
      text.find("cloth03") != std::string_view::npos ||
      text.find("cloth_3") != std::string_view::npos)
    return BodyPart::kCloth03;
  if (text.find("cloth_04") != std::string_view::npos ||
      text.find("cloth04") != std::string_view::npos ||
      text.find("cloth_4") != std::string_view::npos)
    return BodyPart::kCloth04;
  if (text.find("cloth_05") != std::string_view::npos ||
      text.find("cloth05") != std::string_view::npos ||
      text.find("cloth_5") != std::string_view::npos)
    return BodyPart::kCloth05;
  if (text.find("body") != std::string_view::npos)
    return BodyPart::kBody;
  if (text.find("vfx") != std::string_view::npos)
    return BodyPart::kVfxPart;

  return BodyPart::kUnknown;
}

} // namespace

Configuration ParseConfiguration(std::string_view text,
                                void (*on_unknown)(std::string_view)) {
  Configuration settings;
  while (!text.empty()) {
    const size_t end = text.find_first_of("\r\n");
    const auto line = Trim(text.substr(0, end));
    text = end == std::string_view::npos ? std::string_view{}
                                         : text.substr(end + 1);
    if (line.empty() || line.front() == ';' || line.front() == '#' ||
        line.front() == '[') continue;
    const size_t equals = line.find('=');
    if (equals == std::string_view::npos) continue;
    const auto key = Trim(line.substr(0, equals));
    const auto value = Trim(line.substr(equals + 1));
    const auto flag = [&]() {
      if (value == "1" || EqualFold(value, "true") || EqualFold(value, "yes") ||
          EqualFold(value, "on")) return true;
      if (value != "0" && !EqualFold(value, "false") && !EqualFold(value, "no") &&
          !EqualFold(value, "off") && on_unknown) on_unknown(key);
      return false;
    };
    const auto mode = [&](bool character) {
      if (EqualFold(value, "ink") || value == "1") return AppearanceMode::kInk;
      if (character && (EqualFold(value, "unmasked") ||
                        EqualFold(value, "unmask") || value == "2"))
        return AppearanceMode::kUnmasked;
      if (!EqualFold(value, "default") && !EqualFold(value, "none") &&
          !EqualFold(value, "off") && value != "0" && on_unknown)
        on_unknown(key);
      return AppearanceMode::kDefault;
    };
    if (EqualFold(key, "enabled")) settings.enabled = flag();
    else if (EqualFold(key, "replace_weapon")) settings.replace_weapon = flag();
    else if (EqualFold(key, "weapon_mode")) settings.weapon_mode = mode(false);
    else if (EqualFold(key, "replace_character")) settings.replace_character = flag();
    else if (EqualFold(key, "character_mode")) settings.character_mode = mode(true);
    else if (EqualFold(key, "replace_effects")) settings.replace_effects = flag();
    else if (EqualFold(key, "effects_mode")) settings.effects_mode = mode(false);
  }
  return settings;
}

RendererPart DescribeRenderer(std::string_view name, std::string_view mesh) {
  std::string text(name);
  text += ' ';
  text += mesh;
  for (char &c : text)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

  // HairShadow and EyeShadow are painted parts. A separate shadow marker in
  // either name, or an explicit proxy/caster, still identifies a shadow mesh.
  for (size_t pos = text.find("shadow"); pos != std::string::npos;
       pos = text.find("shadow", pos + 6)) {
    const auto prefix = std::string_view(text).substr(0, pos);
    if ((!prefix.ends_with("hair") && !prefix.ends_with("eye")) ||
        text.find("proxy") != std::string::npos ||
        text.find("caster") != std::string::npos)
      return {};
  }
  int priority = 0;
  if (text.find("_lod0") != std::string::npos) priority = 20;
  else if (text.find("_lod3") != std::string::npos) priority = -3;
  else if (text.find("_lod2") != std::string::npos) priority = -2;
  else if (text.find("_lod1") != std::string::npos) priority = -1;
  return {ClassifyPart(text), priority};
}

bool MatchesRequestedPrefab(std::string_view path, std::string_view delivered) {
  const auto requested = BaseName(path);
  return !requested.empty() && EqualFold(requested, BaseName(delivered));
}

std::string_view BaseName(std::string_view path) {
  const auto slash = path.find_last_of("/\\");
  std::string_view name =
      slash == std::string_view::npos ? path : path.substr(slash + 1);
  constexpr std::string_view kSuffix = ".prefab";
  if (name.size() > kSuffix.size() &&
      EqualFold(name.substr(name.size() - kSuffix.size()), kSuffix)) {
    name.remove_suffix(kSuffix.size());
  }
  return name;
}

bool IsWeaponRoot(std::string_view path) {
  return EqualFold(BaseName(path), kWeaponRoot);
}

bool IsCharacterFemaleRoot(std::string_view path) {
  const auto base = BaseName(path);
  return EqualFold(base, kCharacterFemaleRoot) ||
         EqualFold(base, kCharacterFemaleUnmaskedRoot);
}

bool IsCharacterFemaleUiRoot(std::string_view path) {
  return EqualFold(BaseName(path), kCharacterFemaleUiRoot);
}

bool IsCharacterMaleRoot(std::string_view path) {
  const auto base = BaseName(path);
  return EqualFold(base, kCharacterMaleRoot) ||
         EqualFold(base, kCharacterMaleUnmaskedRoot);
}

bool IsCharacterMaleUiRoot(std::string_view path) {
  return EqualFold(BaseName(path), kCharacterMaleUiRoot);
}

const EffectPair *FindEffectPair(std::string_view name) {
  const std::string_view base = BaseName(name);
  for (const auto &pair : kEffectPairs) {
    if (EqualFold(base, pair.original))
      return &pair;
  }
  return nullptr;
}

} // namespace BetterEndfieldNext::WeaponAppearance