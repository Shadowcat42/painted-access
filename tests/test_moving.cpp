// Floors that move (core/moving.h), and the jumps at the limit of the game's reach (core/navgrid.h).
#include <cmath>
#include <functional>
#include <numbers>

#include "core/moving.h"
#include <doctest/doctest.h>

using namespace e33::core;

namespace {
// Wipeout's wheels: 7.2 s a turn, a hole in the middle.
const Disc kWheel{{1000, 2000, 1872}, 82, 480, 50};

double from_middle(const Disc& d, const P3& p) { return std::hypot(p.x - d.centre.x, p.y - d.centre.y); }

// Walks over a wheel the way it says, carried round by it, 50 looks a second. Seconds until within 25 cm of the
// exit, or -1; the closest it got to the middle in `closest`.
double cross(const Disc& d, P3 p, const P3& exit, double* closest = nullptr) {
    const double v = 350, dt = 0.02;
    double near = 1e9;
    for (double t = 0; t < 10; t += dt) {
        near = std::min(near, from_middle(d, p));
        if (closest) *closest = near;
        if (flat_distance(p, exit) < 25) return t;
        const P3 aim = disc_walk(d, p, exit, v).aim;
        const double l = std::max(1.0, flat_distance(p, aim));
        p = carried(d, {p.x + (aim.x - p.x) / l * v * dt, p.y + (aim.y - p.y) / l * v * dt, p.z}, dt);
    }
    return -1;
}
}  // namespace

TEST_CASE("a wheel's floor is a ring") {
    CHECK(floor_at(kWheel, 1300, 2000).value() == doctest::Approx(1872));
    CHECK_FALSE(floor_at(kWheel, 1000, 2000));
    CHECK_FALSE(floor_at(kWheel, 1490, 2000));
    CHECK_FALSE(floor_at(kWheel, 1470, 2000, 20));
}

TEST_CASE("a wheel carries what stands on it round, positive to the right") {
    const P3 p = carried(kWheel, {1300, 2000, 1872}, 1.8);  // a quarter turn; +y is right of +x
    CHECK(p.x == doctest::Approx(1000));
    CHECK(p.y == doctest::Approx(2300));
}

TEST_CASE("crossing a turning wheel comes out at the exit, either way it turns, round the hole") {
    for (double rate : {50.0, -50.0, 20.0, 0.0}) {
        Disc d = kWheel;
        d.rate = rate;
        for (int in = 0; in < 360; in += 45) {
            for (int out = 0; out < 360; out += 45) {
                auto at = [&](int deg) {
                    const double a = deg * std::numbers::pi / 180;
                    return P3{1000 + std::cos(a) * 440, 2000 + std::sin(a) * 440, 1872};
                };
                CAPTURE(rate);
                CAPTURE(in);
                CAPTURE(out);
                double closest = 0;
                const double t = cross(d, at(in), at(out), &closest);
                CHECK(t >= 0);
                CHECK(t < 4.5);
                CHECK(closest > d.inner + 35);
            }
        }
    }
}

TEST_CASE("a wheel's shape is read from what lines down meet, posts or not") {
    std::vector<std::vector<std::optional<double>>> rings;
    for (int r = 20; r <= 520; r += 20) {
        auto& ring = rings.emplace_back();
        for (int i = 0; i < 20; ++i) {
            if (r < 90 || r > 480) ring.push_back(std::nullopt);
            else ring.push_back(r > 390 && r < 470 && i % 5 < 2 ? 2056.0 : 1872.0 + (i % 3));
        }
    }
    const auto d = disc_shape(rings, 20);
    REQUIRE(d);
    CHECK(d->centre.z == doctest::Approx(1873).epsilon(0.001));
    CHECK(d->inner == doctest::Approx(100));
    CHECK(d->outer == doctest::Approx(480));
    for (auto& ring : rings) std::fill(ring.begin(), ring.end(), std::nullopt);
    CHECK_FALSE(disc_shape(rings, 20));
}

TEST_CASE("a tilted platform's floor, and the spot of it nearest") {
    const Slab s{{13990, 6233, 2026}, {-176, 331, 38}, {321, 173.5, -26.5}};
    CHECK(floor_at(s, 13990, 6233).value() == doctest::Approx(2026));
    CHECK(floor_at(s, 13990 - 88, 6233 + 165.5).value() == doctest::Approx(2045));
    CHECK_FALSE(floor_at(s, 13990 - 190, 6233 + 360));
    CHECK_FALSE(floor_at(s, 13990 - 170, 6233 + 320, 40));
    const P3 p = nearest(s, {13990 + 642, 6233 + 347, 0});
    CHECK(p.x == doctest::Approx(13990 + 321).epsilon(0.001));
    CHECK(p.z == doctest::Approx(1999.5).epsilon(0.001));
    CHECK(moved(s, {10, 0, 5}).centre.z == doctest::Approx(2031));
}

TEST_CASE("narrow ground: a drop on both sides, going on one way at least") {
    auto ring = [](std::function<bool(double)> missing) {
        std::array<bool, kRing> out{};
        for (size_t i = 0; i < kRing; ++i) out[i] = missing(360.0 * static_cast<double>(i) / kRing);
        return out;
    };
    // A beam along x: ground within 30 degrees of 0 and 180.
    auto off = [](double a, double axis) { return std::fabs(std::remainder(a - axis, 180.0)); };
    const auto a = across_narrow(ring([&](double d) { return off(d, 0) > 30; }));
    REQUIRE(a);
    CHECK(*a == doctest::Approx(std::numbers::pi / 2));
    const auto b = across_narrow(ring([&](double d) { return off(d, 45) > 30; }));
    REQUIRE(b);
    CHECK(*b == doctest::Approx(3 * std::numbers::pi / 4));
    // Its end: nothing ahead either.
    CHECK(across_narrow(ring([&](double d) { return !(std::fabs(d - 180) < 30); })));
    CHECK_FALSE(across_narrow(ring([](double) { return false; })));             // open ground
    CHECK_FALSE(across_narrow(ring([](double) { return true; })));              // a small top
    CHECK_FALSE(across_narrow(ring([](double d) { return d > 20 && d < 160; })));  // a ledge: one side only
}

TEST_CASE("the balance tone: silent in the middle, louder and higher towards the edge") {
    CHECK(off_middle(-36, 36) == doctest::Approx(0));
    CHECK(off_middle(-60, 12) == doctest::Approx(0.667).epsilon(0.01));
    CHECK(off_middle(-12, 60) == doctest::Approx(-0.667).epsilon(0.01));
    CHECK(off_middle(10, 82) == doctest::Approx(-1));  // off the part that holds
    CHECK(balance_tone(0.2).gain == 0);
    CHECK(balance_tone(-0.5).gain > 0);
    CHECK(balance_tone(0.9).gain > balance_tone(0.5).gain);
    CHECK(balance_tone(0.9).pitch > balance_tone(0.5).pitch);
}

TEST_CASE("a push through the dead zone goes the way it was meant to") {
    auto game = [](double v, double dead) { return std::copysign(std::max(0.0, std::fabs(v) - dead) / (1 - dead), v); };
    for (double dead : {0.0, 0.2, 0.5}) {
        for (int deg = -180; deg < 180; deg += 3) {
            const double a = deg * std::numbers::pi / 180;
            const auto p = through_dead_zone(std::sin(a), std::cos(a), dead);
            const double x = game(p.x, dead), y = game(p.y, dead);
            CHECK(std::hypot(x, y) == doctest::Approx(1).epsilon(0.01));
            CHECK(std::fabs(std::remainder(std::atan2(x, y) - a, 2 * std::numbers::pi)) < 0.005);
            CHECK(std::max(std::fabs(p.x), std::fabs(p.y)) <= 1.0001);
        }
    }
    // A light push stays as light as straight ahead, and one inside the dead zone stays nothing.
    CHECK(through_dead_zone(0, 0.5, 0.2).y == doctest::Approx(0.5));
    CHECK(through_dead_zone(0.1, 0.1, 0.2).x == 0);
    CHECK(through_dead_zone(0, 0, 0.2).y == 0);
}

TEST_CASE("walking a beam comes back to its middle") {
    // Wipeout's third beam: middle at y 0, 35 cm to either side holds, the landing near its edge.
    P3 p{0, -34, 0};
    for (int i = 0; i < 90; ++i) {  // 3 s at 30 a second
        const P3 at = along_middle(p, 0, -p.y, {2000, -20, 0});
        const double a = std::atan2(at.y - p.y, at.x - p.x);
        p = {p.x + std::cos(a) * 350 / 30, p.y + std::sin(a) * 350 / 30, 0};
        CHECK(std::fabs(p.y) < 34);
    }
    CHECK(std::fabs(p.y) < 5);
    CHECK(along_middle({0, 0, 0}, 0, 30, {90, 0, 0}).x == 90);    // nearly there: straight to it
    CHECK(along_middle({0, 0, 0}, 30, 5, {500, 0, 0}).y == 0);    // the strip lies across the way
    CHECK(along_middle({0, 0, 0}, 30, 0, {0, 500, 0}).x == doctest::Approx(30));
}

TEST_CASE("a run that starts askew comes onto the jump's line, and one along it isn't touched") {
    CHECK(push_to({0, 0, 0}, 720, 0, {500, 0, 0}) == doctest::Approx(0));
    CHECK(push_to({0, 0, 0}, 0, 0, {0, 500, 0}) == doctest::Approx(std::numbers::pi / 2));
    CHECK(push_to({0, 0, 0}, 700, 60, {500, 0, 0}) < 0);  // drifting to +y: pushed to -y
    // The run that missed Wipeout's fourth beam: in the air at 720, 5 degrees off, with the game's air control.
    auto beside = [](bool steady) {
        P3 p{0, 0, 0};
        double vx = 720 * std::cos(0.09), vy = 720 * std::sin(0.09);
        const P3 aim{560, 0, 0};
        for (int i = 0; i < 38; ++i) {
            const double a = steady ? push_to(p, vx, vy, aim) : std::atan2(aim.y - p.y, aim.x - p.x), dt = 1 / 60.0;
            vx += std::cos(a) * 600 * dt;
            vy += std::sin(a) * 600 * dt;
            const double v = std::hypot(vx, vy);
            if (v > 720) { vx *= 720 / v; vy *= 720 / v; }
            p = {p.x + vx * dt, p.y + vy * dt, 0};
        }
        return std::fabs(p.y);
    };
    CHECK(beside(true) < 36);  // what holds on a beam, either side of its middle
    CHECK(beside(true) < beside(false));
}
