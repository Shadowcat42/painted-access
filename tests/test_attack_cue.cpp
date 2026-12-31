#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <ostream>

#include "core/attack_cue.h"

using namespace e33::core;

TEST_CASE("attack table: sorted, ordered, sane") {
    const auto all = all_attacks();
    REQUIRE(all.size() > 100);
    for (size_t i = 1; i < all.size(); ++i) CHECK(all[i - 1].name < all[i].name);
    for (const auto& a : all) {
        REQUIRE_FALSE(a.hits.empty());
        CHECK(std::is_sorted(a.hits.begin(), a.hits.end(), [](auto& x, auto& y) { return x.time < y.time; }));
        CHECK(std::is_sorted(a.speeds.begin(), a.speeds.end(), [](auto& x, auto& y) { return x.time < y.time; }));
        for (const auto& s : a.speeds) CHECK(s.speed > 0);
    }
    const Attack* fast = find_attack("SEQ_Lancelier_AttackFast");
    REQUIRE(fast);
    REQUIRE(fast->hits.size() == 1);
    CHECK(fast->hits[0].time == doctest::Approx(2.3333));
    CHECK(find_attack("SEQ_Nothing") == nullptr);
}

TEST_CASE("attack table: hits from battle keyframes") {
    // The enemy's handler answers keyframes 0, 1 and 2 of three (BP_EnemyBattle_YellowForest_Sapling).
    const Attack* three = find_attack("SEQ_SaplingSkill2");
    REQUIRE(three);
    CHECK(three->hits.size() == 3);
    // The Monolith's Renoir hits more often with the sequence his copies share.
    const Attack* shared = find_attack("SEQ_MirrorRenoir_Skill_6");
    REQUIRE(shared);
    const Attack* copy = find_attack("SEQ_MirrorRenoir_Skill_6 BP_EnemyBattle_MM_MirrorRenoir_C");
    const Attack* monolith = find_attack("SEQ_MirrorRenoir_Skill_6 BP_EnemyBattle_MM_MirrorRenoir_Monolith_C");
    CHECK((copy ? copy : shared)->hits.size() == 4);
    CHECK((monolith ? monolith : shared)->hits.size() == 7);
}

TEST_CASE("attack table: the Mime, whose files sit with the Gestrals") {
    // Hits seen in play on 2026-12-20 came at 2.53, 3.10, 4.00 and 5.04 s.
    const Attack* punches = find_attack("SEQ_Mime_Skill4_PunchCombo");
    REQUIRE(punches);
    REQUIRE(punches->hits.size() == 4);
    CHECK(punches->hits[0].time == doctest::Approx(2.5005).epsilon(0.001));
    // Golgra's sequence starts before zero, like its first hit: the player's clock does too.
    const Attack* golgra = find_attack("SEQ_Golgra_Skill7_Combo2ExtendedP2");
    REQUIRE(golgra);
    CHECK(golgra->hits[0].time < 0);
}

TEST_CASE("real seconds: slow motion stretches the wait") {
    const SpeedPoint half[] = {{1.0f, 0.5f}};
    CHECK(real_seconds({}, 1, 1.5) == doctest::Approx(0.5));
    CHECK(real_seconds(half, 1, 1.5) == doctest::Approx(1.0));
    CHECK(real_seconds(half, 2, 1) == 0);
    // SEQ_Lancelier_AttackFast in play (log of 2026-12-19): 0.300 s from 2.10 to its hit at 2.33.
    const Attack* fast = find_attack("SEQ_Lancelier_AttackFast");
    REQUIRE(fast);
    CHECK(real_seconds(fast->speeds, 2.10, 2.3333) == doctest::Approx(0.300).epsilon(0.12));
}

TEST_CASE("script-timed attack: Volester's slow shot") {
    const Attack* slow = find_attack("ENM_Volester_AttackSlow_Montage");
    REQUIRE(slow);
    REQUIRE(slow->hits.size() == 1);
    CHECK(slow->hits[0].time == doctest::Approx(2.72));
    // The script drops the game to a tenth of its speed for 0.02 s just before the hit. In play
    // (log of 2026-12-19) the hit came 2.935 s after the start.
    CHECK(real_seconds(slow->speeds, 0, 2.72) == doctest::Approx(2.90).epsilon(0.02));
}

TEST_CASE("attack table: markers with odd names") {
    // The Glaise's earthquakes are marked "Hit x1", "Hit x1,2" and "Hit x1,5". In play (log of
    // 2026-12-28) they landed at 1.608, 2.952 and 5.260 s.
    const Attack* quakes = find_attack("SEQ_Glaise_MultiAOE");
    REQUIRE(quakes);
    REQUIRE(quakes->hits.size() == 3);
    CHECK(quakes->hits[1].time == doctest::Approx(2.95).epsilon(0.002));
    CHECK(quakes->hits[2].time == doctest::Approx(5.2333).epsilon(0.002));
    // Marked "HitNormal+fx", and from a director named "... (Director BP)".
    const Attack* hammer = find_attack("SEQ_MM_BlackSmith_HammerCombo");
    REQUIRE(hammer);
    CHECK(hammer->hits.size() == 3);
    CHECK(find_attack("SEQ_Lancelier_SpearCombo"));
}

TEST_CASE("attack table: hits through projectiles") {
    // The Reaper Cultist's dark projectiles. In play (two logged fights) they landed at 3.500, 5.033 and 7.333 s.
    const Attack* dark = find_attack("SEQ_CultistFlying_Skill1");
    REQUIRE(dark);
    REQUIRE(dark->hits.size() == 3);
    CHECK(dark->hits[0].time == doctest::Approx(3.4668));
    CHECK(dark->hits[1].time == doctest::Approx(5.0));
    CHECK(dark->hits[2].time == doctest::Approx(7.3));
    // A projectile to jump, then the enemy's own blow.
    const Attack* spear = find_attack("SEQ_Lancelier_SpearJumpCombo");
    REQUIRE(spear);
    REQUIRE(spear->hits.size() == 2);
    CHECK(spear->hits[0].kind == HitKind::Jump);
    CHECK(spear->hits[1].kind == HitKind::Normal);
    // Each slash slows the game to 0.4 for a tenth of its second, so the next takes 0.15 s longer.
    const Attack* slashes = find_attack("SEQ_ChromaVerso_ChromaBlitz");
    REQUIRE(slashes);
    REQUIRE(slashes->hits.size() == 3);
    CHECK(real_seconds(slashes->speeds, slashes->hits[0].time, slashes->hits[1].time) == doctest::Approx(0.483).epsilon(0.03));
    // A branch wired to "true" skips a wait of 1.37 s that the table once counted.
    const Attack* punch = find_attack("SEQ_PotatobagBoss_ShieldPunch");
    REQUIRE(punch);
    CHECK(punch->hits[0].time == doctest::Approx(3.1));
    // Some of these are meant to hit: no cue.
    CHECK(find_attack("SEQ_Troubadour_QuestSkill1") == nullptr);
}

TEST_CASE("timeline attacks: the Potier's pots and the Braseleur's trail") {
    const auto names = timeline_attacks();
    REQUIRE(names.size() == 3);
    for (const auto name : names) CHECK(find_attack(name));
    // In play (log of 2026-12-28) the hits came 1.50 and 2.21 s after the timeline was first seen.
    const Attack* pots = find_attack("Timeline_TurretRotationWhenShooting");
    REQUIRE(pots);
    REQUIRE(pots->hits.size() == 2);
    CHECK(pots->hits[0].time == doctest::Approx(1.55));
    CHECK(pots->hits[0].needs == "TurretRight");
    CHECK(pots->hits[1].time == doctest::Approx(2.25));
    CHECK(pots->hits[1].needs == "TurretLeft");
    HitCues both(*pots);
    CHECK_FALSE(both.due(1.1, 0.4));
    CHECK(both.due(1.16, 0.4) == 0u);
    CHECK_FALSE(both.due(1.8, 0.4));
    CHECK(both.due(1.86, 0.4) == 1u);
    // The trail plays at 1.666 times its speed: 0.63 on it is 0.38 s, so its cue comes at once.
    const Attack* trail = find_attack("MoveTrailOnGround");
    REQUIRE(trail);
    REQUIRE(trail->hits.size() == 1);
    CHECK(trail->hits[0].kind == HitKind::Jump);
    CHECK(real_seconds(trail->speeds, 0, trail->hits[0].time) == doctest::Approx(0.378).epsilon(0.01));
    HitCues jump(*trail);
    CHECK(jump.due(0.02, 0.4) == 0u);
}

TEST_CASE("Simon's following swords") {
    // In play (log of 2026-12-30, phase 2) each hit of the long combo came again 0.37 to 0.43 s later.
    const Attack* combo = find_attack("SEQ_Simon_Skill_1_LongCombo");
    REQUIRE(combo);
    CHECK(with_following_swords(*combo, 1).empty());
    const auto two = with_following_swords(*combo, 2);
    REQUIRE(two.size() == 12);
    const double seen[] = {3.278, 3.648, 4.214, 4.584, 5.114, 5.492, 5.892, 6.262, 6.568, 6.968, 7.544, 7.944};
    for (size_t i = 0; i < 12; ++i) CHECK(std::abs(seen[i] - two[i].time) < 0.06);
    // Every one of them gets its cue.
    HitCues cues(Attack{combo->name, two, combo->speeds});
    size_t cued = 0;
    for (double t = 0; t < 9; t += 1 / 60.0) cued += cues.due(t, 0.4).has_value();
    CHECK(cued == 12);
    CHECK(two[0].sword == 0);
    CHECK(two[1].sword == 1);

    // The sequences of later phases leave room for the longer chains.
    struct { const char* name; int phase; size_t hits; } const rows[] = {
        {"SEQ_Simon_Skill_1_LongComboP3", 3, 18},  {"SEQ_Simon_Skill_1_LongComboP4", 4, 24},     {"SEQ_Simon_Skill_2_ShortCombo", 2, 7},
        {"SEQ_Simon_Skill_2_ShortComboP3", 3, 10}, {"SEQ_Simon_Skill_2_ShortComboP4", 5, 13},    {"SEQ_Simon_Skill_4_SpeedCombo", 2, 6},
        {"SEQ_Simon_Skill_4_SpeedComboP3", 3, 9},  {"SEQ_Simon_Skill_3_UltimateSword_P3", 4, 11}, {"SEQ_Simon_Skill_7_LightSpeedP4", 4, 19},
    };
    for (const auto& r : rows) {
        const Attack* a = find_attack(r.name);
        REQUIRE(a);
        const auto hits = with_following_swords(*a, r.phase);
        CAPTURE(r.name);
        CHECK(hits.size() == r.hits);
        for (size_t i = 1; i < hits.size(); ++i) CHECK(hits[i].time - hits[i - 1].time > 0.25f);
    }
    for (const char* name : {"SEQ_Simon_Skill_6_FullContact", "SEQ_Simon_Skill_7_LightSpeed", "SEQ_Simon_Skill_3_UltimateSword"}) {
        const Attack* a = find_attack(name);
        REQUIRE(a);
        CHECK(with_following_swords(*a, 3).empty());
    }
    CHECK(with_following_swords(*find_attack("SEQ_Lancelier_AttackFast"), 5).empty());
}

TEST_CASE("hit cues: one each, at the lead time") {
    const TimedHit hits[] = {{1.0f, HitKind::Normal}, {2.0f, HitKind::Jump}, {2.05f, HitKind::Normal}, {3.0f, HitKind::Gradient}};
    const Attack a{"test", hits, {}};
    HitCues c(a);
    CHECK(c.gradient_ahead());
    CHECK_FALSE(c.due(0.5, 0.3));
    CHECK(c.due(0.71, 0.3) == 0u);
    CHECK_FALSE(c.due(0.72, 0.3));
    CHECK(c.due(1.71, 0.3) == 1u);
    CHECK_FALSE(c.due(1.80, 0.3));  // 50 ms after the last one's hit: no cue of its own
    CHECK(c.gradient_ahead());
    CHECK(c.due(2.75, 0.3) == 3u);
    CHECK_FALSE(c.gradient_ahead());
    CHECK_FALSE(c.due(2.99, 0.3));

    HitCues late(a);
    CHECK_FALSE(late.due(0.9, 0.3));  // first seen 100 ms before the hit: too late
    CHECK(late.due(1.7001, 0.3) == 1u);
}
