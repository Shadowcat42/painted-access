#include <algorithm>
#include <cmath>
#include <vector>

#include "core/scout.h"
#include <doctest/doctest.h>

using namespace e33::core;

namespace {
struct Box {
    double x0, x1, y0, y1;
};
// Flat ground with walls standing on it, and holes in it.
struct Yard final : WorldOracle {
    std::vector<Box> walls, holes;
    int asked = 0;
    static bool in(const Box& b, double x, double y, double r) { return x > b.x0 - r && x < b.x1 + r && y > b.y0 - r && y < b.y1 + r; }
    bool hits(const P3& a, const P3& b, double r) {
        const int n = std::max(1, static_cast<int>(flat_distance(a, b) / 10));
        for (int i = 0; i <= n; ++i) {
            const double t = static_cast<double>(i) / n, x = a.x + (b.x - a.x) * t, y = a.y + (b.y - a.y) * t;
            if (std::any_of(walls.begin(), walls.end(), [&](const Box& w) { return in(w, x, y, r); })) return true;
        }
        return false;
    }
    bool hole(double x, double y) const {
        return std::any_of(holes.begin(), holes.end(), [&](const Box& h) { return in(h, x, y, 0); });
    }
    std::vector<Floor> floors(double x, double y, double top, double bottom) override {
        ++asked;
        if (top < 0 || bottom > 0 || hole(x, y) || hits({x, y, 0}, {x, y, 0}, 31)) return {};
        return {{0}};
    }
    std::optional<double> ground(double x, double y, double top, double bottom) override {
        ++asked;
        return top >= 0 && bottom <= 0 && !hole(x, y) ? std::optional(0.0) : std::nullopt;
    }
    bool clear(const P3& a, const P3& b) override { return ++asked, !hits(a, b, 0); }
    bool sweep(const P3& a, const P3& b, double r, double) override { return ++asked, !hits(a, b, r); }
    bool climbable(const P3&, const P3&) override { return false; }
    bool out_of_time() override { return false; }
};

PlanRequest to(double x, double y) {
    PlanRequest r;
    r.start = {25, 25, 0};
    r.set_target({x, y, 0});
    r.max_range = 9000;
    return r;
}

PlanStatus zoomed(Scout& s, NavGrid& fine, WorldOracle& o, const P3& from) {
    s.zoom(fine, from);
    auto st = PlanStatus::Searching;
    for (int i = 0; i < 100000 && st == PlanStatus::Searching; ++i) st = s.run(o);
    return st;
}
}  // namespace

TEST_CASE("quick way: a stretch at a time to the goal, round a wall") {
    Yard yard;
    yard.walls = {{2000, 2100, -1500, 1500}};
    NavGrid fine{NavSettings{}};
    Scout s;
    s.start(to(6000, 0));
    while (s.sweep(yard) == Scout::Stage::Sweep) {}
    REQUIRE(s.stage() == Scout::Stage::Line);
    CHECK(s.length() > 6000);
    P3 at{25, 25, 0};
    int parts = 0;
    double before = 1e18;
    for (; parts < 10; ++parts) {
        // What's to come stays the same while a stretch is looked at: guide's distance went up and down with it (2026-12-28).
        if (parts) {
            struct Hurried final : WorldOracle {
                Yard& y;
                int left = 1;
                explicit Hurried(Yard& yard) : y(yard) {}
                std::vector<Floor> floors(double a, double b, double c, double d) override { return y.floors(a, b, c, d); }
                std::optional<double> ground(double a, double b, double c, double d) override { return y.ground(a, b, c, d); }
                bool clear(const P3& a, const P3& b) override { return y.clear(a, b); }
                bool sweep(const P3& a, const P3& b, double r, double h) override { return y.sweep(a, b, r, h); }
                bool climbable(const P3&, const P3&) override { return false; }
                bool out_of_time() override { return left-- <= 0; }
            } hurried(yard);
            s.zoom(fine, at);
            REQUIRE(s.run(hurried) == PlanStatus::Searching);
            CHECK(s.left() == doctest::Approx(before));
            CHECK_FALSE(s.to_goal());
        }
        REQUIRE(zoomed(s, fine, yard, at) == PlanStatus::Found);
        const auto& w = s.route();
        CHECK(flat_distance(w.front().pos, at) < 60);
        for (size_t i = 1; i < w.size(); ++i) CHECK_FALSE(yard.hits(w[i - 1].pos, w[i].pos, 20));
        CHECK(s.left() < before);
        before = s.left();
        at = w.back().pos;
        if (s.to_goal()) break;
    }
    CHECK(parts >= 2);
    CHECK(s.left() == 0);
    CHECK(flat_distance(at, {6000, 0, 0}) <= 150);
}

TEST_CASE("quick way: the first stretch asks far less than the whole search") {
    Yard yard, whole;
    yard.walls = whole.walls = {{3000, 3100, -3000, 1500}};
    NavGrid fine{NavSettings{}}, all{NavSettings{}};
    Scout s;
    s.start(to(6000, 0));
    while (s.sweep(yard) == Scout::Stage::Sweep) {}
    REQUIRE(zoomed(s, fine, yard, {25, 25, 0}) == PlanStatus::Found);
    Planner p;
    p.start(all, to(6000, 0));
    REQUIRE(p.run(whole) == PlanStatus::Found);
    CHECK(yard.asked * 2 < whole.asked);
}

TEST_CASE("quick way: taken up again from beside the line") {
    Yard yard;
    NavGrid fine{NavSettings{}};
    Scout s;
    s.start(to(6000, 0));
    while (s.sweep(yard) == Scout::Stage::Sweep) {}
    REQUIRE(zoomed(s, fine, yard, {3025, 425, 0}) == PlanStatus::Found);
    CHECK(flat_distance(s.route().front().pos, {3025, 425, 0}) < 60);
    CHECK(s.route().back().pos.x > 4500);
}

TEST_CASE("quick way: no way in big squares is no answer, and a goal shut in ends it") {
    Yard yard;
    yard.walls = {{2000, 2100, -20000, 20000}};
    NavGrid fine{NavSettings{}};
    Scout s;
    s.start(to(4000, 0));
    while (s.sweep(yard) == Scout::Stage::Sweep) {}
    CHECK(s.stage() == Scout::Stage::None);
    CHECK(zoomed(s, fine, yard, {25, 25, 0}) == PlanStatus::Failed);
}

// Something the big squares didn't meet (come since) shuts the line in small ones: it looks for another way round.
TEST_CASE("quick way: shut in small squares, it goes round") {
    Yard yard;
    NavGrid fine{NavSettings{}};
    Scout s;
    s.start(to(6000, 0));
    while (s.sweep(yard) == Scout::Stage::Sweep) {}
    yard.walls = {{1000, 1100, -1200, 1200}};
    s.map().forget_near({1000, 0, 0}, 2000);
    REQUIRE(zoomed(s, fine, yard, {25, 25, 0}) == PlanStatus::Found);
    const auto& w = s.route();
    for (size_t i = 1; i < w.size(); ++i) CHECK_FALSE(yard.hits(w[i - 1].pos, w[i].pos, 20));
}

// Stone Wave Cliffs (log, 2026-12-28): the chest across the chasm is 90 m off, the way to it over 200 m out and back.
TEST_CASE("quick way: a long way round, past the range of the whole search") {
    Yard yard;
    yard.walls = {{2000, 2100, -1000, 20000}, {-600, -500, -1100, 21600}, {8000, 8100, -1100, 21600}, {-600, 8100, -1100, -1000}, {-600, 8100, 21500, 21600}};
    Scout s;
    s.start(to(6000, 0));  // range 90 m
    while (s.sweep(yard) == Scout::Stage::Sweep) {}
    CHECK(s.stage() == Scout::Stage::Line);
    CHECK(s.length() > 40000);
}

// The same level: the top of a rolled-up rope lies past a crawl half a metre wide, slantwise through its crouch box.
TEST_CASE("quick way: through a crouch box too narrow for the big squares") {
    Yard yard;
    yard.walls = {{2000, 2600, -40000, 230}, {2000, 2600, 320, 40000}};
    NavGrid fine{NavSettings{}};
    const auto look = [&](std::vector<Link> links) {
        Scout s;
        s.map().set_links(std::move(links));
        s.start(to(6000, 0));
        while (s.sweep(yard) == Scout::Stage::Sweep) {}
        return s;
    };
    CHECK(look({}).stage() == Scout::Stage::None);
    Scout s = look(crawl_links({{{2300, 275, 80}, 0, {350, 240, 90}}}));
    REQUIRE(s.stage() == Scout::Stage::Line);
    P3 at{25, 25, 0};
    for (int i = 0; i < 10 && !s.to_goal(); ++i) {
        REQUIRE(zoomed(s, fine, yard, at) == PlanStatus::Found);
        at = s.route().back().pos;
    }
    CHECK(s.to_goal());
}
