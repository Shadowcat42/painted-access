#include <doctest/doctest.h>

#include <cmath>

#include "core/climb.h"

using namespace e33::core;

namespace {

// Holds up a wall facing +X: a chain linked both ways.
std::vector<Hold> chain(const std::vector<P3>& at) {
    std::vector<Hold> h(at.size());
    for (size_t i = 0; i < at.size(); ++i) {
        h[i].pos = at[i];
        h[i].exit = at[i];
        if (i > 0) h[i].links.push_back(static_cast<int>(i - 1));
        if (i + 1 < at.size()) h[i].links.push_back(static_cast<int>(i + 1));
    }
    return h;
}

}  // namespace

TEST_CASE("a straight wall is climbed both ways, end to end") {
    auto h = chain({{0, 0, 0}, {0, 0, 120}, {0, 0, 240}});
    h[0].bottom = true;
    h[2].top = true;
    const auto p = single_path_climbs(h);
    REQUIRE(p.size() == 2);
    CHECK(p[0].holds.size() == 3);
    CHECK(p[0].holds.front() != p[0].holds.back());
    CHECK(p[1].holds.front() == p[0].holds.back());
    // Got off by pushing up at the top, down at the bottom.
    for (const auto& c : p) CHECK(exits_up(h[c.holds.back()]) == h[c.holds.back()].top);
}

TEST_CASE("Spring Meadows' two-hold wall is a climb") {
    // BP_Holds_Child_Test27/29 (level data): bottom at 931, top at 1171.
    auto h = chain({{8737, -6788, 931}, {8842, -6812, 1171}});
    h[0].bottom = true;
    h[1].top = true;
    CHECK(single_path_climbs(h).size() == 2);
}

TEST_CASE("a crossing between two bottom holds is a climb, got off by pushing down") {
    auto h = chain({{0, 0, 0}, {0, 150, 40}, {0, 300, 0}});
    h[0].bottom = h[2].bottom = true;
    const auto p = single_path_climbs(h);
    REQUIRE(p.size() == 2);
    CHECK_FALSE(exits_up(h[p[0].holds.back()]));
}

TEST_CASE("walls that fork are left to the player") {
    SUBCASE("two ways on from one hold") {
        // 0 bottom - 1 - {2 top, 3 top}
        std::vector<Hold> h(4);
        h[0].links = {1};
        h[1].links = {0, 2, 3};
        h[2].links = {1};
        h[3].links = {1};
        h[0].bottom = h[2].top = h[3].top = true;
        CHECK(single_path_climbs(h).empty());
    }
    SUBCASE("a way off in the middle") {
        auto h = chain({{0, 0, 0}, {0, 0, 120}, {0, 0, 240}});
        h[0].bottom = h[1].top = h[2].top = true;
        CHECK(single_path_climbs(h).empty());
    }
    SUBCASE("a chain whose end isn't a way off") {
        auto h = chain({{0, 0, 0}, {0, 0, 120}, {0, 0, 240}});
        h[0].bottom = h[1].top = true;
        CHECK(single_path_climbs(h).empty());
    }
    SUBCASE("a ring") {
        auto h = chain({{0, 0, 0}, {0, 0, 120}, {0, 100, 120}, {0, 100, 0}});
        h[0].links.push_back(3);
        h[3].links.push_back(0);
        h[0].bottom = h[2].top = true;
        CHECK(single_path_climbs(h).empty());
    }
}

TEST_CASE("a wall got on in the middle, with a top at each end, is two climbs") {
    // The race on Gestral Beach: 0 left top - 1 - 2 bottom - 3 right top.
    auto h = chain({{0, -150, 360}, {0, -100, 200}, {0, 0, 0}, {0, 100, 200}});
    h[0].top = h[2].bottom = h[3].top = true;
    const auto p = single_path_climbs(h);
    REQUIRE(p.size() == 4);
    size_t from_bottom = 0;
    for (const auto& c : p) {
        const bool up = c.holds.front() == 2;
        from_bottom += up;
        CHECK(up != (c.holds.back() == 2));
        CHECK(exits_up(h[c.holds.back()]) == up);
        CHECK(c.holds.size() == (c.holds.front() == 0 || c.holds.back() == 0 ? 3 : 2));
    }
    CHECK(from_bottom == 2);
    // A bottom hold passed on the way up isn't one.
    h[3].pos.z = -200;
    CHECK(single_path_climbs(h).empty());
}

TEST_CASE("separate walls are found separately, and one-way links count both ways") {
    std::vector<Hold> h(4);
    h[0].links = {1};  // only one way in the data
    h[0].bottom = h[1].top = true;
    h[2].links = {3};
    h[3].links = {2};
    h[2].bottom = h[3].bottom = true;
    CHECK(single_path_climbs(h).size() == 4);
}

TEST_CASE("directions on a wall, as the camera sees it") {
    // Camera looking along +X (yaw 0): its right is +Y.
    const P3 at{0, 0, 0};
    CHECK(wall_dir(at, {0, 0, 100}, 0) == WallDir::Up);
    CHECK(wall_dir(at, {0, 100, 0}, 0) == WallDir::Right);
    CHECK(wall_dir(at, {0, -100, 0}, 0) == WallDir::Left);
    CHECK(wall_dir(at, {0, 0, -100}, 0) == WallDir::Down);
    CHECK(wall_dir(at, {0, -100, 100}, 0) == WallDir::UpLeft);
    CHECK(wall_dir(at, {0, 100, -90}, 0) == WallDir::DownRight);
    // Looking along +Y (yaw 90): its right is -X.
    CHECK(wall_dir(at, {-100, 0, 10}, 90) == WallDir::Right);
    // Mostly up, a little across: up.
    CHECK(wall_dir(at, {0, 30, 120}, 0) == WallDir::Up);
}

TEST_CASE("the stick on a wall points at the next hold, full length") {
    const auto [x, y] = climb_stick({0, 0, 0}, {0, 100, 100}, 0);
    CHECK(x == doctest::Approx(0.7071).epsilon(0.001));
    CHECK(y == doctest::Approx(0.7071).epsilon(0.001));
    CHECK(std::hypot(x, y) > 0.8);  // the game moves only past 0.8
    const auto [ux, uy] = climb_stick({0, 0, 0}, {0, 0, 0}, 0);
    CHECK(ux == 0);
    CHECK(uy == 1);
}

TEST_CASE("a climb is a link move") { CHECK(is_link_move(Move::Climb)); }
