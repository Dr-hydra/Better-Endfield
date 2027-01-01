#include "../modules/combat_stats/combat_semantics.h"
#include "../modules/combat_stats/module.cpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <fstream>
#include <string>
#include <vector>

using namespace BetterEndfieldNext::CombatStats;

namespace {

bool NearlyEqual(double left, double right, double epsilon = 1.0e-12) {
    return std::abs(left - right) <= epsilon *
        std::max({1.0, std::abs(left), std::abs(right)});
}

int Fail(const std::string& message) {
    std::cerr << message << '\n';
    return 1;
}

} // namespace

int main(int argc, char** argv) {
    const bool export_fixture = argc == 3 && std::string_view(argv[1]) == "--export-fixture";
    if (argc > 2 && !export_fixture) return Fail("usage: test [combat-semantics.besem | --export-fixture <new.json>]");
    const auto root = std::filesystem::temp_directory_path() /
        ("be-combat-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
    if (!std::filesystem::create_directory(root)) return Fail("scratch directory");
    struct Scratch {
        std::filesystem::path path;
        ~Scratch() { std::error_code ec; std::filesystem::remove_all(path, ec); }
    } scratch{root};
    // A frozen, small subset for historical alias checks. Actual resource
    // packs can be selected independently without pinning the current game.
    const auto dictionary = root / "combat.besem";
    std::ofstream(dictionary, std::ios::binary)
        << "BESEM\t1\r\nM\tgameVersion\t1.4.4\r\n"
        << "E\tbuff_chr_0029_pograni_talent1\tverified\tarts_strength\tall\tphyspell_up\t\teffect\t\t\t\tverified_registry\t\r\n"
        << "B\t1029\tbuff_chr_0016_laevat_ignore_fire_resist\r\n";
    CombatSemanticCatalog catalog;
    std::string error;
    if (!catalog.Load(dictionary, error)) {
        return Fail(error);
    }
    if (catalog.Summary().schema_version != 1 ||
        catalog.Summary().effect_count != 1 ||
        catalog.Summary().game_version != "1.4.4") {
        return Fail("catalogue summary regression");
    }
    const BuffSemantic* arts =
        catalog.FindBuff("buff_chr_0029_pograni_talent1");
    if (!arts || std::none_of(arts->effects.begin(), arts->effects.end(),
        [](const SemanticEffect& effect) {
            return effect.status == SemanticStatus::Verified &&
                effect.zone == SemanticZone::ArtsStrength &&
                effect.value_key == "physpell_up";
        })) {
        return Fail("arts-strength semantic regression");
    }
    if (catalog.ResolveBuffId("1029") !=
        "buff_chr_0016_laevat_ignore_fire_resist") {
        return Fail("numeric Buff alias regression");
    }
    if (!CombatSemanticCatalog::ElementMatches(SemanticElement::Fire, 2) ||
        CombatSemanticCatalog::ElementMatches(SemanticElement::Fire, 3)) {
        return Fail("damage element mapping regression");
    }

    auto map_path = root / "buff-sources.bemap";
    for (int version : {1, 2}) {
        const auto data = "BESOURCE\t" + std::to_string(version) +
            "\r\nM\tsourceSha256\tsource\r\nS\tskill\tbuff\r\nC\tbuff\tweapon\twpn\t\t\r\n";
        std::ofstream(map_path, std::ios::binary) << data;
        if (!catalog.LoadSourceMap(map_path, error) || !catalog.FindBuffSources("buff") ||
            !catalog.HasSkillBuffReference("skill", "buff") || catalog.SourceCandidateCount() != 1)
            return Fail("valid source map " + error);
        std::ofstream(map_path, std::ios::binary) << data << "C\tbad\r\n";
        if (catalog.LoadSourceMap(map_path, error) || catalog.FindBuffSources("buff") ||
            catalog.HasSkillBuffReference("skill", "buff") || catalog.SourceCandidateCount() ||
            !catalog.SourceMapSha256().empty() || catalog.FindBuff("buff_chr_0029_pograni_talent1") != arts)
            return Fail("partial source map leaked or dictionary lost");
    }

    // Simulate a stalled disk by switching twice before the saving worker runs.
    ObserveDungeon("A", "first");
    const auto first_id = g_session.id;
    for (const auto* id : {"chr_main", "chr_assist"}) {
        Session::SquadMember member;
        member.char_id = id;
        member.char_inst_id = g_session.squad.size() + 1;
        g_session.squad.push_back(std::move(member));
    }
    DamageEvent hit{};
    hit.session_id = first_id;
    hit.damage = 150;
    hit.hp_delta = -100;
    strcpy_s(hit.attacker, "chr_main");
    strcpy_s(hit.skill, "chr_test_attack1_ult");
    hit.decorate_mask = DamageCategory::kNormalAttackMask;
    auto share = [&](const char* id, double fraction) {
        MergeRdpsShare(hit.rdps_shares, hit.rdps_share_count, id, fraction, RdpsContributionKind::Attack);
    };
    share("chr_assist", 0.1);
    share("chr_assist", 0.2);
    share("chr_bad", std::numeric_limits<double>::quiet_NaN());
    share("chr_bad", -1);
    if (hit.rdps_share_count != 1) return Fail("duplicate or invalid contribution");
    ++g_attribution_hits_external;
    EnqueueEventLocked(g_session, DamageEvent(hit), 1);
    EnqueueEventLocked(g_session, DamageEvent(hit), 1);
    ObserveDungeon("B", "second");
    if (!g_session.active || g_session.id == first_id || g_session.dungeon_id != "B" ||
        g_completed.size() != 1 || g_completed.front().pending.size() != 1)
        return Fail("session handoff");
    EnqueueEventLocked(g_session, DamageEvent(hit), 1);
    ObserveDungeon("", "");
    if (g_completed.size() != 2 || g_session.active) return Fail("session end");
    Session first = std::move(g_completed.front());
    g_completed.pop_front();
    const auto& second = g_completed.front();
    if (second.queued || second.dropped || second.attribution.hits_external ||
        !second.pending.empty() || second.dungeon_id != "B" || second.mode_id != "second")
        return Fail("empty session inherited counters or metadata");
    ProcessNextEvent(first);
    if (first.queued != 1 || first.dropped != 1 || first.hits != 1 || first.total_damage != 100 ||
        first.dungeon_id != "A" || first.mode_id != "first" || first.attribution.hits_external != 1 ||
        !NearlyEqual(first.rdps_characters["chr_main"].damage, 70) ||
        !NearlyEqual(first.rdps_characters["chr_assist"].damage, 30) ||
        !NearlyEqual(first.characters["chr_main"].damage_by_category[DamageCategory::kUltimate], 100))
        return Fail("tail lost, rDPS not conserved or category drift");
    // Until a team snapshot succeeds, an entity name alone is not attribution.
    auto roster = std::move(first.squad);
    first.squad.clear();
    const auto provisional = OverlayTotals(first);
    if (provisional.characters.contains("chr_main") || provisional.characters.at("<unknown>").damage != 100 ||
        !NearlyEqual(provisional.rdps_characters.at("<unknown>").damage, 70))
        return Fail("overlay credited an unconfirmed actor");
    first.squad = std::move(roster);
    if (OverlayTotals(first).characters.at("chr_main").damage != 100)
        return Fail("late roster did not resolve a previous hit");
    ProcessEvent(first, DamageEvent(hit), 1);
    if (first.raw_events.size() != 1 || first.omitted_damage != 1 || first.total_damage != 200)
        return Fail("detail truncation did not preserve totals");
    first.ended = first.started + std::chrono::seconds(10);
    if (SaveSession(first, dictionary) || !SaveSession(first, root) || SaveSession(first, root))
        return Fail("publish on failure or overwrite");
    size_t results = 0;
    for (const auto& entry : std::filesystem::directory_iterator(root)) {
        if (entry.path().extension() == ".tmp") return Fail("uncommitted file leaked");
        if (entry.path().extension() != ".json") continue;
        ++results;
        std::ifstream input(entry.path());
        const std::string body{std::istreambuf_iterator<char>(input), {}};
        for (const auto token : {"\"schemaVersion\":15", "\"totalDamage\":200",
                "\"category\":\"ultimate\"", "\"omittedDamage\":1", "\"dropped\":1"})
            if (body.find(token) == std::string::npos) return Fail(std::string("missing ") + token);
        if (export_fixture) {
            std::error_code copy_error;
            if (!std::filesystem::copy_file(entry.path(), argv[2], copy_error))
                return Fail("cannot export fixture: " + copy_error.message());
        }
    }
    if (results != 1) return Fail("unexpected number of results");
    const auto recovery = root / L"combat-recovery";
    if (PublishCompleted(first, dictionary, false) || std::filesystem::exists(recovery) ||
        !PublishCompleted(first, dictionary, true) || std::filesystem::is_empty(recovery) ||
        PublishCompleted(first, dictionary, true))
        return Fail("recovery must wait for retry, publish and refuse overwrite");
    if (!PublishCompleted(first, root / L"combat-sessions", true))
        return Fail("a recovered directory could not accept the same session");
    // With a full save backlog, waiting for a slot must not mark a new dungeon
    // as recorded or overwrite the queued sessions.
    ObserveDungeon("C", "third");
    ObserveDungeon("D", "fourth");
    if (g_session.active || g_completed.size() != 2 || g_completed.back().dungeon_id != "C")
        return Fail("backlogged capture overwrote a previous session");
    g_completed.pop_front();
    ObserveDungeon("D", "fourth");
    if (!g_session.active || g_session.dungeon_id != "D") return Fail("missed retry after backlog");
    g_suppressed_dungeon = g_session.dungeon_id;
    StopSession();
    g_completed.clear();
    ObserveDungeon("D", "fourth");
    if (g_session.active) return Fail("manual stop incorrectly restarted capture");
    ObserveDungeon("", "");
    ObserveDungeon("D", "fourth");
    if (!g_session.active) return Fail("re-entered dungeon did not restart");
    StopSession();
    if (!StartSession()) return Fail("manual start");
    ObserveDungeon("C", "other");
    ObserveDungeon("", "");
    if (!g_session.active || g_session.automatic || !g_session.dungeon_id.empty())
        return Fail("automatic polling stole the manual session");
    StopSession();

    if (argc == 2) {
        if (!catalog.Load(argv[1], error)) return Fail(error);
        if (catalog.Summary().schema_version != 1 || !catalog.Summary().effect_count ||
            catalog.Summary().game_version.empty()) return Fail("supplied catalogue metadata");
    }
    std::cout << "combat semantics, session handoff and rDPS passed\n";
    return 0;
}
