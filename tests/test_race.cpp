// The race on Gestral Beach (core/race.h).
#include "core/race.h"

#include <doctest/doctest.h>

using namespace e33::core;

namespace {
RaceSeen counting(int n) { return {true, n, false, 0, false}; }
RaceSeen running(double t) { return {true, 0, true, t, false}; }

std::vector<Waypoint> way(std::initializer_list<P3> at) {
    std::vector<Waypoint> w;
    for (const P3& p : at) {
        w.emplace_back();
        w.back().pos = p;
    }
    return w;
}
}  // namespace

TEST_CASE("a race from its countdown to the line") {
    RaceWatch r;
    r.set_times({38, 41, 45});
    CHECK_FALSE(r.update({}).cancelled);
    CHECK(r.phase() == RacePhase::None);

    auto n = r.update(counting(4));  // before the first number shows
    CHECK(n.began);
    CHECK_FALSE(n.count);
    for (int c : {3, 2, 1}) {
        n = r.update(counting(c));
        CHECK(n.count);
        CHECK_FALSE(n.began);
        CHECK_FALSE(r.update(counting(c)).count);  // once each
    }
    CHECK(r.update(counting(0)).count);  // "Go!"
    CHECK(r.phase() == RacePhase::Countdown);

    n = r.update(running(0.02));
    CHECK(n.started);
    CHECK_FALSE(n.count);
    CHECK(r.phase() == RacePhase::Running);
    CHECK_FALSE(r.update(running(37.9)).past);
    CHECK_FALSE(r.update(running(38)).past);  // still gold: the game's own rule
    n = r.update(running(38.01));
    REQUIRE(n.past);
    CHECK(*n.past == 0);
    CHECK_FALSE(r.update(running(40)).past);
    CHECK(r.update(running(41.1)).past == 1u);
    CHECK(r.elapsed() == doctest::Approx(41.1));

    RaceSeen over;
    over.finished = true;
    n = r.update(over);
    CHECK(n.finished);
    CHECK_FALSE(n.cancelled);
    CHECK(r.phase() == RacePhase::None);
    CHECK_FALSE(r.update(over).finished);
}

TEST_CASE("a race called off, then another") {
    RaceWatch r;
    r.set_times({38, 41, 45});
    r.update(counting(3));
    r.update(running(50));
    CHECK(r.update({}).cancelled);
    CHECK(r.update(counting(3)).began);
    r.update(running(1));
    CHECK(r.update(running(39)).past == 0u);  // from the beginning again
}

TEST_CASE("the countdown's details") {
    RaceWatch r;
    CHECK_FALSE(r.update(counting(0)).count);  // the timer is made with 0 in it
    CHECK(r.update(counting(1)).count);
    CHECK(r.update(running(0.1)).count);        // "Go!" seen only once the clock ran
    CHECK_FALSE(r.update(running(100)).past);   // no times known: none said
    RaceWatch late;                             // the mod came to it late
    const auto n = late.update(running(12));
    CHECK(n.began);
    CHECK(n.started);
    CHECK_FALSE(n.count);
}

TEST_CASE("where the race is sprinted") {
    SUBCASE("a long straight, then a corner") {
        const auto w = way({{0, 0, 0}, {1000, 0, 0}, {1000, 1000, 0}});
        CHECK(sprint_ahead({0, 0, 0}, w, 1, false));
        CHECK_FALSE(sprint_ahead({800, 0, 0}, w, 1, false));  // too short to start one
        CHECK(sprint_ahead({800, 0, 0}, w, 1, true));         // but one goes on
        CHECK_FALSE(sprint_ahead({900, 0, 0}, w, 1, true));   // slows before the corner
        CHECK(sprint_ahead({990, 0, 0}, w, 2, false));        // and on after it
    }
    SUBCASE("a bend is taken at a sprint") {
        const auto w = way({{0, 0, 0}, {500, 0, 0}, {1000, 150, 0}});
        CHECK(sprint_ahead({400, 0, 0}, w, 1, false));
    }
    SUBCASE("before moves") {
        auto w = way({{0, 0, 0}, {500, 0, 0}, {900, 0, 0}});
        w[2].move = Move::SprintJump;
        CHECK(sprint_ahead({450, 0, 0}, w, 1, false));
        w[2].runup = 150;  // it goes back for its run-up first
        CHECK_FALSE(sprint_ahead({450, 0, 0}, w, 1, true));
        w[2].runup = 0;
        for (Move m : {Move::Jump, Move::Mantle, Move::Climb, Move::Drop}) {
            w[2].move = m;
            CHECK(sprint_ahead({0, 0, 0}, w, 1, false));
            CHECK_FALSE(sprint_ahead({450, 0, 0}, w, 1, true));
        }
        CHECK_FALSE(sprint_ahead({500, 0, 0}, w, 2, true));  // not a walking leg
    }
    SUBCASE("up to the finish and over it") {
        const auto w = way({{0, 0, 0}, {500, 0, 0}});
        CHECK(sprint_ahead({450, 0, 0}, w, 1, false));
    }
}
