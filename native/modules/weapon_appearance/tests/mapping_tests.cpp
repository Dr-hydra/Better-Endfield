#include "../mapping.h"
#if defined(_WIN32)
#include "../module.cpp"
#endif

#include <cstdio>
#include <cstdlib>
#include <string_view>

using namespace BetterEndfieldNext::WeaponAppearance;

#define CHECK(expression)                                                      \
  do {                                                                         \
    if (!(expression)) {                                                       \
      std::fprintf(stderr, "line %d: %s\n", __LINE__, #expression);            \
      std::exit(1);                                                            \
    }                                                                          \
  } while (false)

namespace {
void CheckConfiguration() {
  const auto defaults = ParseConfiguration("ENABLED=On");
  CHECK(defaults.enabled && defaults.weapon_mode == AppearanceMode::kInk &&
        defaults.character_mode == AppearanceMode::kInk &&
        defaults.effects_mode == AppearanceMode::kInk);
  static int warnings = 0;
  auto warn = [](std::string_view) { ++warnings; };
  const auto typo = ParseConfiguration(
      "enabled=yes\nweapon_MODE=future\ncharacter_mode=UNMASK\neffects_mode=\n", warn);
  CHECK(typo.weapon_mode == AppearanceMode::kDefault &&
        typo.character_mode == AppearanceMode::kUnmasked &&
        typo.effects_mode == AppearanceMode::kDefault && warnings == 2);
  const auto aliases = ParseConfiguration(
      "weapon_mode=1\r\ncharacter_mode=2\neffects_mode=OFF\nREPLACE_WEAPON=No", warn);
  CHECK(!aliases.replace_weapon && aliases.weapon_mode == AppearanceMode::kInk &&
        aliases.character_mode == AppearanceMode::kUnmasked &&
        aliases.effects_mode == AppearanceMode::kDefault && warnings == 2);
  CHECK(ParseConfiguration("character_mode=NoNe").character_mode == AppearanceMode::kDefault);
  CHECK(ParseConfiguration("character_mode=0").character_mode == AppearanceMode::kDefault);
  CHECK(ParseConfiguration("effects_mode=2", warn).effects_mode == AppearanceMode::kDefault);
  CHECK(warnings == 3);
}

void CheckDonors() {
  CHECK(DescribeRenderer("HairShadow_LOD0").part == BodyPart::kHairShadow);
  CHECK(DescribeRenderer("HairShadow_LOD0").priority > DescribeRenderer("HairShadow_LOD2").priority);
  CHECK(DescribeRenderer("Face", "EyEShadOw_lod0").part == BodyPart::kEyeshadow);
  CHECK(DescribeRenderer("HairShadow_LOD0", "shadow").part == BodyPart::kUnknown);
  CHECK(DescribeRenderer("EyeShadowProxy_LOD0").part == BodyPart::kUnknown);
  CHECK(DescribeRenderer("Body_LOD0", "ShadowCaster").part == BodyPart::kUnknown);
  CHECK(DescribeRenderer("hair", "hair_LOD1").part == BodyPart::kHair);
  CHECK(MatchesRequestedPrefab("a/WPN_SWORD_0021_INK.prefab", kWeaponInkRoot));
  CHECK(!MatchesRequestedPrefab(kWeaponInkRoot, kWeaponRefinedRoot));
  CHECK(!MatchesRequestedPrefab(kCharacterMaleInkRoot, kCharacterFemaleInkRoot));
  CHECK(!MatchesRequestedPrefab(kTrailInk, ""));
}

#if defined(_WIN32)
// Exercise the production delivery hook with synthetic GameObjects. No client
// module is loaded. A missing System.Array API disables detail transfers only.
void *delivered = nullptr;
void __fastcall Capture(void*, void *asset, const void*) { delivered = asset; }
void *__fastcall FakeGet(void *asset, void*) { return asset; }
void CheckDelivery() {
  static BE_HostApiV2 host{};
  static uint64_t resolved_id = 42;
  static char wrong[] = "other_game_object";
  static char ink[] = "wpn_sword_0021_ink";
  static char effect[] = "p_fxbat_endminf_skin_ink_attack_trail";
  static char *candidate = wrong;
  static int loads = 0;
  g_host = &host;
  g_game_object_class = {&host, &host, &host};
  g_renderer_class = g_game_object_class;
  g_object_class = [](void*) -> void* { return &host; };
  g_original_finish = Capture;
  host.resolve_method = [](void*, const BE_MethodDescriptorV1 *d, BE_ResolvedMethodV1 *out) {
    if (std::string_view(d->assembly_name) == "mscorlib.dll") return BE_Result_NotFound;
    CHECK(std::string_view(d->assembly_name) != "Gameplay.Beyond.dll");
    *out = {d, reinterpret_cast<void*>(&FakeGet)};
    return BE_Result_Ok;
  };
  host.runtime_invoke = [](void*, const void *method, void *instance, void**, void**) -> void* {
    if (method == Find("object.name")->method) return instance;
    if (method == Find("hash.string")->method) return &resolved_id;
    if (method == Find("asset.load")->method) { ++loads; return candidate; }
    return nullptr;
  };
  host.copy_managed_string = [](void*, const void *p, char *out, size_t count) {
    return std::snprintf(out, count, "%s", static_cast<const char*>(p));
  };
  host.string_new = [](void*, const char *s) -> void* { return const_cast<char*>(s); };
  host.object_unbox = [](void*, void *value) { return value; };
  host.gchandle_new = [](void*, void*, int) -> uint32_t { return 1; };
  host.gchandle_free = [](void*, uint32_t) {};
  CHECK(ResolveContracts() && !DetailAvailable());
  Find("array.get_value")->method = &host;
  Find("array.get_length")->method = &host;
  CHECK(DetailAvailable());
  g_detail_available = false;

  char weapon[] = "wpn_sword_0021";
  char trail[] = "p_endminf_trail";
  char detail[] = "chr_0002_endminm_uimodel";
  CHECK(Configure("enabled=true\nreplace_effects=false") == BE_Result_Ok);
  FinishDetour(nullptr, detail, nullptr);
  CHECK(delivered == detail && loads == 0);
  FinishDetour(nullptr, weapon, nullptr);
  CHECK(delivered == weapon && loads == 1 && !g_ink_weapon.asset);
  g_ink_weapon.next_retry_ms.store(0);
  resolved_id = 0;
  FinishDetour(nullptr, weapon, nullptr);
  CHECK(delivered == weapon && loads == 1);
  g_ink_weapon.next_retry_ms.store(0);
  resolved_id = 77;
  candidate = ink;
  FinishDetour(nullptr, weapon, nullptr);
  CHECK(delivered == ink && loads == 2);
  CHECK(Configure("enabled=true\nweapon_mode=typo\nreplace_character=off\neffects_mode=iNK") == BE_Result_Ok);
  FinishDetour(nullptr, weapon, nullptr);
  CHECK(delivered == weapon);
  candidate = effect;
  FinishDetour(nullptr, trail, nullptr);
  CHECK(delivered == effect && loads == 3);
  Shutdown();
  g_host = nullptr;
}
#endif
} // namespace

int main() {
  CheckConfiguration();
  CheckDonors();
#if defined(_WIN32)
  CheckDelivery();
#endif
  // The delivered object is a GameObject whose name is the prefab stem.
  CHECK(IsWeaponRoot("wpn_sword_0021"));
  CHECK(IsWeaponRoot("WPN_SWORD_0021"));
  CHECK(IsWeaponRoot("wpn_sword_0021.prefab"));
  CHECK(IsWeaponRoot("assets/beyond/dynamicassets/gameplay/prefabs/weapons/"
                     "wpn_sword_0021.prefab"));
  CHECK(
      IsWeaponRoot("assets\\beyond\\dynamicassets\\gameplay\\prefabs\\weapons\\"
                   "wpn_sword_0021"));
  CHECK(!IsWeaponRoot("wpn_sword_0021_ink"));
  CHECK(!IsWeaponRoot("wpn_sword_0021_refined"));
  CHECK(!IsWeaponRoot("wpn_sword_0021_01"));
  CHECK(!IsWeaponRoot(""));
  CHECK(!IsWeaponRoot(".prefab"));

  // Character root identification (both masked and unmasked postmodel stems).
  CHECK(IsCharacterFemaleRoot("chr_0003_endminf_postmodel"));
  CHECK(IsCharacterFemaleRoot("CHR_0003_ENDMINF_POSTMODEL"));
  CHECK(IsCharacterFemaleRoot("chr_0003_endminf_postmodel.prefab"));
  CHECK(IsCharacterFemaleRoot("actors/postmodels/characters/"
                              "chr_0003_endminf_postmodel.prefab"));
  CHECK(IsCharacterFemaleRoot("chr_0003_endminfunmasked_postmodel"));
  CHECK(!IsCharacterFemaleRoot("chr_0003_endminfink_postmodel"));
  CHECK(!IsCharacterFemaleRoot("chr_0002_endminm_postmodel"));
  CHECK(IsCharacterFemaleUiRoot("chr_0003_endminf_uimodel"));
  CHECK(IsCharacterFemaleUiRoot("CHR_0003_ENDMINF_UIMODEL.prefab"));
  CHECK(!IsCharacterFemaleUiRoot("chr_0002_endminm_uimodel"));

  CHECK(IsCharacterMaleRoot("chr_0002_endminm_postmodel"));
  CHECK(IsCharacterMaleRoot("CHR_0002_ENDMINM_POSTMODEL"));
  CHECK(IsCharacterMaleRoot("chr_0002_endminm_postmodel.prefab"));
  CHECK(IsCharacterMaleRoot("chr_0002_endminmunmasked_postmodel"));
  CHECK(!IsCharacterMaleRoot("chr_0002_endminmink_postmodel"));
  CHECK(!IsCharacterMaleRoot("chr_0003_endminf_postmodel"));
  CHECK(IsCharacterMaleUiRoot("chr_0002_endminm_uimodel"));
  CHECK(IsCharacterMaleUiRoot("CHR_0002_ENDMINM_UIMODEL.prefab"));
  CHECK(!IsCharacterMaleUiRoot("chr_0003_endminf_uimodel"));

  // Every audited pair must resolve, case-insensitively and through paths.
  for (const auto &pair : kEffectPairs) {
    const EffectPair *found = FindEffectPair(pair.original);
    CHECK(found == &pair);
    CHECK(found->ink == pair.ink);
  }
  CHECK(FindEffectPair("p_endminf_attack_01_start")->ink ==
        "p_fxbat_endminf_skin_ink_attack_01_start");
  CHECK(FindEffectPair("P_ENDMINF_ATTACK_01_START") != nullptr);
  CHECK(FindEffectPair("effects/prefabs/P_Endminf_Attack_01_Start.prefab") !=
        nullptr);
  CHECK(FindEffectPair("p_endminf_combo_skill_01_trail")->ink == kTrailInk);
  CHECK(FindEffectPair("p_endminf_unknown_effect") == nullptr);
  CHECK(FindEffectPair("") == nullptr);
  CHECK(FindEffectPair("p_endminf_attack_01_start_extra") == nullptr);

  // Original names must be unique: a duplicate would be shadowed by the
  // first match. Ink targets may legitimately be shared, because the skin
  // authors alias differently-prefixed source names onto one prefab.
  for (size_t left = 0; left < sizeof(kEffectPairs) / sizeof(kEffectPairs[0]);
       ++left) {
    for (size_t right = left + 1;
         right < sizeof(kEffectPairs) / sizeof(kEffectPairs[0]); ++right) {
      CHECK(kEffectPairs[left].original != kEffectPairs[right].original);
    }
  }
  CHECK(FindEffectPair("p_endminf_attack_04_start")->ink ==
        FindEffectPair("p_fxbat_endminf_attack_04_start")->ink);
  CHECK(FindEffectPair("p_endminf_attack_05_hit")->ink ==
        FindEffectPair("p_fxbat_endminf_attack_05_hit")->ink);

  std::puts("weapon appearance mapping tests passed");
  return 0;
}