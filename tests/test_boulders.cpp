#include <doctest/doctest.h>

#include <cmath>

#include "core/boulders.h"

using namespace e33::core;

namespace {

// Like the climb's own paths: 2.5 m up over the edge at z 6276, then straight down to 1513, a point every metre or so.
BoulderPath lane() {
    BoulderPath p;
    for (int i = 0; i <= 5; ++i) p.points.push_back({i * 80.0, 0, 6177 + i * 19.8});
    for (int i = 1; i <= 50; ++i) p.points.push_back({400, 0, 6276 - i * 95.26});
    return p;
}

}  // namespace

TEST_CASE("a boulder's curve is the game's: slow over the edge, then faster and faster") {
    CHECK(boulder_covered(0) == doctest::Approx(0));
    CHECK(boulder_covered(0.13373145) == doctest::Approx(0.01875).epsilon(0.001));
    CHECK(boulder_covered(2.6137226) == doctest::Approx(0.21675).epsilon(0.001));
    CHECK(boulder_covered(5) == doctest::Approx(1));
    CHECK(boulder_covered(9) == doctest::Approx(1));
    // Its keys make it rock back a little in the first 0.36 s; from there it only goes on.
    double last = -1;
    for (int i = 37; i <= 500; ++i) {
        const double v = boulder_covered(i / 100.0);
        CHECK(v >= last);
        last = v;
    }
    for (double t : {0.5, 1.7, 3.0, 4.4, 4.95}) CHECK(boulder_time(boulder_covered(t)) == doctest::Approx(t).epsilon(0.001));
}

TEST_CASE("when a boulder meets a climber, and when it's past") {
    const auto l = lane();
    const auto low = boulder_pass(l, 1900, 2080, 0, 1.45), high = boulder_pass(l, 5700, 5880, 0, 1.45);
    REQUIRE(low);
    REQUIRE(high);
    CHECK(high->reaches < low->reaches);  // sooner the higher the climber is
    CHECK(low->reaches < low->clear);
    CHECK(low->clear - low->reaches < 0.15);  // very fast near the ground
    CHECK(low->reaches > 2.8);
    CHECK(low->reaches < 3.5);
    CHECK(low->at.x == doctest::Approx(400));
    CHECK(low->at.z == doctest::Approx(1990));
    // The faster ones come sooner, and time gone by counts at the boulder's own rate.
    CHECK(boulder_pass(l, 1900, 2080, 0, 1.7)->reaches == doctest::Approx(low->reaches * 1.45 / 1.7));
    CHECK(boulder_pass(l, 1900, 2080, 1.45, 1.45)->reaches == doctest::Approx(low->reaches - 1));
    CHECK(boulder_pass(l, 1900, 2080, 4.99, 1.45)->clear < 0);
}

TEST_CASE("the ends of the path: a climber above its top, one at its foot, one below it") {
    const auto l = lane();
    const auto top = boulder_pass(l, 6200, 6380, 0, 1.2);
    REQUIRE(top);
    CHECK(top->reaches > 0);
    CHECK(top->clear > top->reaches);
    const auto foot = boulder_pass(l, 1500, 1680, 0, 1);
    REQUIRE(foot);
    CHECK(foot->clear == doctest::Approx(kBoulderEnd));
    CHECK_FALSE(boulder_pass(l, 1000, 1180, 0, 1));
    CHECK_FALSE(boulder_pass({}, 1900, 2080, 0, 1));
    CHECK_FALSE(boulder_pass(l, 1900, 2080, 0, 0));
}

TEST_CASE("how far along its path a boulder is, from where it is") {
    const auto l = lane();
    CHECK(covered_at(l, {400, 0, 6276 - 25 * 95.26}) == doctest::Approx(30.0 / 55));
    CHECK(covered_at(l, {0, 0, 6177}) == doctest::Approx(0));
    CHECK(covered_at(l, {400, 0, 0}) == doctest::Approx(1));
}

TEST_CASE("the boulder's sound falls until it's there, and its side is its lane's") {
    const auto far_ = boulder_tone(4, 0), mid = boulder_tone(2, 0), now = boulder_tone(0, 0);
    CHECK(far_.pitch == doctest::Approx(4));
    CHECK(mid.pitch == doctest::Approx(2));
    CHECK(now.pitch == doctest::Approx(1));
    CHECK(far_.gain < mid.gain);
    CHECK(mid.gain < now.gain);
    CHECK(boulder_tone(-0.05, 0).pitch == doctest::Approx(1));  // while it goes past
    CHECK(now.pan == 0);
    // The wall's lanes: 302 cm to the left of the middle one, 267 to the right.
    CHECK(boulder_tone(1, -302).pan == doctest::Approx(-1));
    CHECK(boulder_tone(1, 267).pan == doctest::Approx(1));
    CHECK(boulder_tone(1, 267).gain < boulder_tone(1, 0).gain);
    CHECK(boulder_tone(1, 267).gain > 0);
    CHECK(boulder_tone(1, 590).gain == 0);  // from one outer lane to the other
    CHECK(in_my_lane(-18));
    CHECK_FALSE(in_my_lane(-267));
}
