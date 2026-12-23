#include <doctest/doctest.h>

#include <string>
#include <utility>

#include "core/herd.h"

using namespace e33::core;

namespace {
const std::vector<std::pair<std::string, std::vector<HerdPoint>>> kLevels = {
#include "petank_points.inc"
};

// Two points either side of the middle one; the end is past the right one.
std::vector<HerdPoint> row() {
    return {{{-1000, 0, 0}, {1}}, {{0, 0, 0}, {0, 2}}, {{1000, 0, 0}, {1, 3}}, {{2000, 0, 0}, {2}, true}};
}
}  // namespace

TEST_CASE("a Pétank runs to the point most directly away from the player") {
    const auto p = row();
    CHECK(herd_next(p, 1, {-400, 50, 0}) == 2);
    CHECK(herd_next(p, 1, {400, 50, 0}) == 0);
    CHECK(herd_next(p, 3, {1500, 0, 0}) == -1);  // on its base it stays
    CHECK(herd_next(p, 9, {0, 0, 0}) == -1);
}

TEST_CASE("the side to stand on is away from where it should go") {
    const auto p = row();
    REQUIRE(herd_way(p, 1) == 2);
    const auto s = herd_spots(p, 1, 2, 750);
    REQUIRE(!s.empty());
    CHECK(s.front().at.x < -740);
    CHECK(herd_margin(p, 1, 2, {-700, 0, 0}) > 0);
    CHECK(herd_margin(p, 1, 2, {700, 0, 0}) < 0);
    CHECK(herd_way(p, 3) == -1);
}

TEST_CASE("no way to the end") {
    auto p = row();
    p[2].links = {1};
    CHECK(herd_way(p, 0) == -1);
}

TEST_CASE("standing where told brings every Pétank in the game to its base, from anywhere") {
    REQUIRE(kLevels.size() == 12);
    for (const auto& [level, points] : kLevels) {
        CAPTURE(level);
        for (int start = 0; start < static_cast<int>(points.size()); ++start) {
            CAPTURE(start);
            int cur = start;
            size_t hops = 0;
            while (!points[cur].end && herd_way(points, cur) >= 0 && hops <= points.size()) {
                const int want = herd_way(points, cur);
                const auto spots = herd_spots(points, cur, want, 750);
                REQUIRE(!spots.empty());
                CHECK(spots.front().margin > 0.1);
                for (const auto& s : spots) CHECK(herd_next(points, cur, s.at) == want);
                cur = herd_next(points, cur, spots.front().at);
                ++hops;
            }
            CHECK(points[cur].end);
        }
    }
}
