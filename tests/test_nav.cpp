#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>

#include "core/ledge_guard.h"
#include "core/nav_math.h"
#include "core/navgrid.h"
#include "core/traversal.h"

using namespace e33::core;

namespace {

struct Box {
    double x0, y0, z0, x1, y1, z1;
};

// Does the segment a-b pass through the box? (slab test)
bool hits(const Box& b, const P3& p, const P3& q) {
    double t0 = 0, t1 = 1;
    const double o[3] = {p.x, p.y, p.z}, d[3] = {q.x - p.x, q.y - p.y, q.z - p.z};
    const double lo[3] = {b.x0, b.y0, b.z0}, hi[3] = {b.x1, b.y1, b.z1};
    for (int i = 0; i < 3; ++i) {
        if (std::fabs(d[i]) < 1e-9) {
            if (o[i] < lo[i] || o[i] > hi[i]) return false;
            continue;
        }
        double a = (lo[i] - o[i]) / d[i], c = (hi[i] - o[i]) / d[i];
        if (a > c) std::swap(a, c);
        t0 = std::max(t0, a);
        t1 = std::min(t1, c);
        if (t0 > t1) return false;
    }
    return true;
}

// A synthetic world: floor heights by position, solid boxes for line checks, and an optional
// per-tick query budget to exercise resuming.
struct TestWorld : WorldOracle {
    std::function<std::vector<double>(double, double)> floors_at = [](double, double) { return std::vector<double>{0}; };
    std::vector<Box> solids;
    int tick_budget = -1;
    int used = 0;
    int total = 0;
    int narrow = 0;
    std::vector<CrouchZone> crouch;
    double crouched_half = 60;

    double crouch_half_height(const P3& feet) override {
        return std::any_of(crouch.begin(), crouch.end(), [&](const CrouchZone& z) { return inside(z, feet); }) ? crouched_half : 0;
    }

    std::vector<Floor> floors(double x, double y, double top, double bottom) override {
        ++used;
        ++total;
        std::vector<Floor> out;
        // As the game's floor check does: the standing capsule (from a step up to head height, 0.9 x
        // the radius) at the column's centre, or moved 20 cm along an axis; no room anywhere, no floor.
        const MoveLimits L;
        const double r = L.capsule_radius * 0.9;
        for (double f : floors_at(x, y)) {
            if (f > top || f < bottom) continue;
            const double ch = crouch_half_height({x, y, f});
            const auto [lift, half] = body_check(L, ch, r);
            const double cz = f + lift;
            for (const auto& [dx, dy] : {std::pair{0.0, 0.0}, {20.0, 0.0}, {-20.0, 0.0}, {0.0, 20.0}, {0.0, -20.0}}) {
                const P3 c{x + dx, y + dy, cz};
                if (fits(c, r, half)) {
                    out.push_back({f, dx, dy});
                    break;
                }
            }
        }
        return out;
    }
    void too_narrow(const P3&, const P3&) override { ++narrow; }
    bool fits(const P3& c, double radius, double half_height) const {
        return std::none_of(solids.begin(), solids.end(), [&](const Box& s) {
            const Box g{s.x0 - radius, s.y0 - radius, s.z0 - half_height, s.x1 + radius, s.y1 + radius, s.z1 + half_height};
            return hits(g, c, c);
        });
    }
    bool clear(const P3& a, const P3& b) override {
        ++used;
        ++total;
        return std::none_of(solids.begin(), solids.end(), [&](const Box& s) { return hits(s, a, b); });
    }
    std::function<bool(const P3&)> climbable_at = [](const P3&) { return true; };
    bool climbable(const P3& a, const P3& b) override {
        ++used;
        ++total;
        return climbable_at({(a.x + b.x) / 2, (a.y + b.y) / 2, (a.z + b.z) / 2});
    }
    bool sweep(const P3& a, const P3& b, double radius, double half_height) override {
        ++used;
        ++total;
        // The capsule's centre against each box grown by the capsule (a box approximation).
        return std::none_of(solids.begin(), solids.end(), [&](const Box& s) {
            const Box g{s.x0 - radius, s.y0 - radius, s.z0 - half_height, s.x1 + radius, s.y1 + radius, s.z1 + half_height};
            return hits(g, a, b);
        });
    }
    bool out_of_time() override { return tick_budget >= 0 && used >= tick_budget; }
};

PlanStatus plan(TestWorld& w, NavGrid& g, Planner& p, P3 start, P3 goal, int* ticks = nullptr) {
    PlanRequest r;
    r.start = start;
    r.goal = goal;
    r.max_range = 4000;
    p.start(g, r);
    int n = 0;
    PlanStatus s;
    do {
        w.used = 0;
        s = p.run(w);
        ++n;
    } while (s == PlanStatus::Searching && n < 100000);
    if (ticks) *ticks = n;
    return s;
}

bool has_move(const std::vector<Waypoint>& r, Move m) {
    return std::any_of(r.begin(), r.end(), [&](const Waypoint& w) { return w.move == m; });
}

}  // namespace

TEST_CASE("what isn't known to be reachable yet is listed by height too") {
    CHECK(unsettled_order(1000, 0) == 1000);
    CHECK(unsettled_order(1000, -300) == 1000);  // steps and slopes don't count
    CHECK(unsettled_order(1000, -500) == unsettled_order(1000, 500));
    // Lumiere's rooftops: a grapple point 22 m off and 3 m down, before someone 20 m off in the street 21 m below.
    CHECK(unsettled_order(2200, -300) < unsettled_order(2000, -2100));
    // And one 20 m off and 7 m up, before someone straight below.
    CHECK(unsettled_order(2000, 700) < unsettled_order(0, -2200));
}

TEST_CASE("jump physics from the movement values") {
    MoveLimits m;  // stock: JumpZVelocity 420, gravity 980
    CHECK(jump_apex(m) == doctest::Approx(90).epsilon(0.01));
    const auto flat = jump_reach(m, m.run_speed, 0);
    REQUIRE(flat);
    CHECK(*flat == doctest::Approx(375 * (2 * 420.0 / 980) * 0.85).epsilon(0.001));
    CHECK(*jump_reach(m, m.run_speed, -200) > *flat);  // landing lower carries further
    CHECK_FALSE(jump_reach(m, m.run_speed, 150));      // above the apex
}

TEST_CASE("drops are classified by the fall detector's reset distance") {
    MoveLimits m;  // the detector's defaults: 18 m, 5 s
    CHECK(classify_drop(m, 50, 100) == Drop::None);
    CHECK(classify_drop(m, 300, 100) == Drop::Ledge);
    CHECK(classify_drop(m, -1, 100) == Drop::Reset);  // no floor below at all
    CHECK(classify_drop(m, 1200, 100) == Drop::Ledge);
    // 15 m straight down is short of 18 m, but sideways travel at sprint speed takes it past.
    CHECK(classify_drop(m, 1500, 100) == Drop::Reset);
    m.kill_fall = 1000;
    CHECK(classify_drop(m, 500, 100) == Drop::Ledge);
    CHECK(classify_drop(m, 800, 100) == Drop::Reset);
    m.kill_fall = 0;  // detection off: only the timer
    CHECK(classify_drop(m, 5000, 100) == Drop::Ledge);
}

TEST_CASE("open ground: one straight leg") {
    TestWorld w;
    NavGrid g;
    Planner p;
    REQUIRE(plan(w, g, p, {10, 10, 0}, {1010, 10, 0}) == PlanStatus::Found);
    const auto& r = p.route();
    CHECK(r.size() == 2);
    CHECK(std::all_of(r.begin(), r.end(), [](const Waypoint& x) { return x.move == Move::Walk; }));
    CHECK(flat_distance(r.back().pos, {1010, 10, 0}) <= 150);
}

TEST_CASE("keeps its distance from a Pétank where there's room, and forgets it after") {
    TestWorld w;
    NavGrid g;
    Planner p;
    g.set_keep_away({510, 10, 90}, 300);
    REQUIRE(plan(w, g, p, {-490, 10, 0}, {1510, 10, 0}) == PlanStatus::Found);
    const auto& r = p.route();
    for (size_t i = 1; i < r.size(); ++i) {
        for (int k = 0; k <= 20; ++k) {
            const double t = k / 20.0;
            const P3 at{r[i - 1].pos.x + (r[i].pos.x - r[i - 1].pos.x) * t, r[i - 1].pos.y + (r[i].pos.y - r[i - 1].pos.y) * t, 0};
            CHECK(flat_distance(at, {510, 10, 0}) > 250);
        }
    }
    g.set_keep_away({}, 0);
    REQUIRE(plan(w, g, p, {-490, 10, 0}, {1510, 10, 0}) == PlanStatus::Found);
    CHECK(p.route().size() == 2);
}

TEST_CASE("goes round someone standing in the way, and through a crowd with no way round") {
    TestWorld w;
    NavGrid g;
    Planner p;
    g.set_people({{510, 10, 0}}, 75);
    REQUIRE(plan(w, g, p, {10, 10, 0}, {1010, 10, 0}) == PlanStatus::Found);
    const auto& r = p.route();
    for (size_t i = 1; i < r.size(); ++i) {
        for (int k = 0; k <= 20; ++k) {
            const double t = k / 20.0;
            const P3 at{r[i - 1].pos.x + (r[i].pos.x - r[i - 1].pos.x) * t, r[i - 1].pos.y + (r[i].pos.y - r[i - 1].pos.y) * t, 0};
            CHECK(flat_distance(at, {510, 10, 0}) > 50);
        }
    }
    // A corridor two cells wide, filled across by people: still a route, through them.
    TestWorld c;
    c.floors_at = [](double, double y) { return y >= 0 && y < 100 ? std::vector<double>{0} : std::vector<double>{}; };
    NavGrid g2;
    Planner p2;
    g2.set_people({{500, 25, 0}, {500, 75, 0}}, 75);
    CHECK(plan(c, g2, p2, {25, 25, 0}, {1000, 25, 0}) == PlanStatus::Found);
}

// Stuck recovery marks where auto-walk stalled. Smoothing used to pull the route straight back
// through it (a gap by a crate, Lumière festival, 2026-12-14: three tries the same way).
TEST_CASE("a spot marked stuck stays out of the smoothed route") {
    TestWorld w;
    NavGrid g;
    Planner p;
    g.penalize({510, 10, 0}, 75);
    REQUIRE(plan(w, g, p, {10, 10, 0}, {1010, 10, 0}) == PlanStatus::Found);
    const auto& r = p.route();
    for (size_t i = 1; i < r.size(); ++i) {
        for (int k = 0; k <= 20; ++k) {
            const double t = k / 20.0;
            const P3 at{r[i - 1].pos.x + (r[i].pos.x - r[i - 1].pos.x) * t, r[i - 1].pos.y + (r[i].pos.y - r[i - 1].pos.y) * t, 0};
            CHECK(flat_distance(at, {510, 10, 0}) > 75);
        }
    }
}

// The first time autowalk is stuck it may only have caught on something: round it, but not a long way round. Never shut: with no
// other way, through it again.
TEST_CASE("a spot marked lightly is only gone round when that isn't far") {
    const auto through = [](double wall, double cost) {
        TestWorld w;
        const Box below{480, -wall, -100, 520, 0, 1000}, above{480, 100, -100, 520, wall, 1000};
        w.solids = {below, above};
        w.floors_at = [&](double x, double y) {
            for (const Box& b : {below, above}) {
                if (x >= b.x0 && x <= b.x1 && y >= b.y0 && y <= b.y1) return std::vector<double>{};
            }
            return std::fabs(y) < 5000 ? std::vector<double>{0} : std::vector<double>{};
        };
        NavGrid g;
        Planner p;
        if (cost > 0) g.penalize({500, 50, 0}, 150, cost);
        REQUIRE(plan(w, g, p, {25, 25, 0}, {1025, 25, 0}) == PlanStatus::Found);
        return std::none_of(p.route().begin(), p.route().end(), [&](const auto& s) { return std::fabs(s.pos.y) > wall; });
    };
    CHECK(through(1000, 0));
    CHECK_FALSE(through(1000, NavGrid::kSlightPenalty));  // 13 m longer
    CHECK(through(3000, NavGrid::kSlightPenalty));        // 50 m longer
    CHECK_FALSE(through(3000, NavGrid::kPenalty));
    CHECK(through(6000, NavGrid::kPenalty));  // no way round at all
}

// A crate beside a low wall at the Lumière festival left a gap the thin lines passed and the body
// didn't (2026-12-14). Here a wall with a 50 cm slot, the body 70 cm wide: the route goes round.
TEST_CASE("doesn't route through a gap narrower than the body") {
    TestWorld w;
    const Box below{480, -1000, -100, 520, 0, 1000}, above{480, 50, -100, 520, 1000, 1000};
    w.solids = {below, above};
    w.floors_at = [&](double x, double y) {
        for (const Box& b : {below, above}) {
            if (x >= b.x0 && x <= b.x1 && y >= b.y0 && y <= b.y1) return std::vector<double>{};
        }
        return std::vector<double>{0};
    };
    NavGrid g;
    Planner p;
    REQUIRE(plan(w, g, p, {10, 25, 0}, {1010, 25, 0}) == PlanStatus::Found);
    const auto& r = p.route();
    bool went_round = false;
    for (size_t i = 0; i < r.size(); ++i) {
        if (std::fabs(r[i].pos.y) > 1000) went_round = true;
        if (i == 0) continue;
        CHECK_FALSE(hits(Box{480, 0, -100, 520, 50, 1000}, {r[i - 1].pos.x, r[i - 1].pos.y, 50}, {r[i].pos.x, r[i].pos.y, 50}));
    }
    CHECK(went_round);
    CHECK(w.narrow > 0);  // and the log hears of it
}

// A corridor 1 m wide: at a 50 cm cell's centre the body (70 cm) touches a wall; it fits moved
// 20 cm away from it, which is where the floor check says it stands. Walking it must still work.
TEST_CASE("walks a corridor where the body fits only beside the walls") {
    TestWorld w;
    const Box left{-100, -100, -100, 2000, 0, 1000}, right{-100, 100, -100, 2000, 200, 1000};
    w.solids = {left, right};
    w.floors_at = [](double, double y) { return y >= 0 && y < 100 ? std::vector<double>{0} : std::vector<double>{}; };
    NavGrid g;
    Planner p;
    CHECK(plan(w, g, p, {25, 25, 0}, {1500, 25, 0}) == PlanStatus::Found);
    CHECK(w.narrow == 0);
}

TEST_CASE("walks around a wall instead of into it") {
    TestWorld w;
    const Box wall{400, -500, -100, 450, 500, 1000};
    w.solids = {wall};
    w.floors_at = [&](double x, double y) {
        if (x >= wall.x0 && x <= wall.x1 && y >= wall.y0 && y <= wall.y1) return std::vector<double>{};
        return std::vector<double>{0};
    };
    NavGrid g;
    Planner p;
    REQUIRE(plan(w, g, p, {10, 10, 0}, {1010, 10, 0}) == PlanStatus::Found);
    const auto& r = p.route();
    bool went_round = false;
    for (size_t i = 0; i < r.size(); ++i) {
        if (std::fabs(r[i].pos.y) > 500) went_round = true;
        if (i == 0) continue;
        const P3 a{r[i - 1].pos.x, r[i - 1].pos.y, 50}, b{r[i].pos.x, r[i].pos.y, 50};
        CHECK_FALSE(hits(wall, a, b));
    }
    CHECK(went_round);
    CHECK(r.size() <= 6);  // smoothed into a few legs, not one per cell
}

TEST_CASE("jumps a short gap, sprint-jumps a wider one, and gives up on one too wide") {
    auto gap_world = [](double from, double to) {
        TestWorld w;
        w.floors_at = [=](double x, double) { return x >= from && x < to ? std::vector<double>{} : std::vector<double>{0}; };
        return w;
    };
    {
        TestWorld w = gap_world(300, 450);
        NavGrid g;
        Planner p;
        REQUIRE(plan(w, g, p, {10, 10, 0}, {1010, 10, 0}) == PlanStatus::Found);
        CHECK(has_move(p.route(), Move::Jump));
        CHECK_FALSE(has_move(p.route(), Move::SprintJump));
    }
    {
        TestWorld w = gap_world(300, 600);
        NavGrid g;
        Planner p;
        REQUIRE(plan(w, g, p, {10, 10, 0}, {1010, 10, 0}) == PlanStatus::Found);
        CHECK(has_move(p.route(), Move::SprintJump));
    }
    {
        TestWorld w = gap_world(300, 900);
        NavGrid g;
        Planner p;
        CHECK(plan(w, g, p, {10, 10, 0}, {1510, 10, 0}) == PlanStatus::Partial);
        CHECK(p.route().back().pos.x < 300);  // as close as it gets: the near edge
    }
}

TEST_CASE("climbs a ledge and drops off one") {
    {
        TestWorld w;
        w.floors_at = [](double x, double) { return std::vector<double>{x < 500 ? 0.0 : 150.0}; };
        NavGrid g;
        Planner p;
        REQUIRE(plan(w, g, p, {10, 10, 0}, {1010, 10, 150}) == PlanStatus::Found);
        CHECK(has_move(p.route(), Move::Mantle));
    }
    {
        TestWorld w;
        w.floors_at = [](double x, double) { return std::vector<double>{x < 500 ? 0.0 : -300.0}; };
        NavGrid g;
        Planner p;
        REQUIRE(plan(w, g, p, {10, 10, 0}, {1010, 10, -300}) == PlanStatus::Found);
        const auto& r = p.route();
        auto it = std::find_if(r.begin(), r.end(), [](const Waypoint& x) { return x.move == Move::Drop; });
        REQUIRE(it != r.end());
        CHECK(it->drop == doctest::Approx(300));
    }
}

TEST_CASE("a partial route stops on the goal's level, not under it") {
    // A ledge (the goal) across a gap too wide to jump, with lower ground below the gap and the
    // ledge 15 m down, reachable by a drop. Closest by the flat distance alone is under the ledge.
    TestWorld w;
    w.floors_at = [](double x, double) {
        if (x < 500) return std::vector<double>{0};
        if (x < 1300) return std::vector<double>{-1500};  // a long drop, but not a fatal one
        return std::vector<double>{0, -1500};
    };
    NavGrid g;
    Planner p;
    CHECK(plan(w, g, p, {10, 10, 0}, {1400, 10, 0}) == PlanStatus::Partial);
    CHECK(p.route().back().pos.z > -100);  // stays up, at the near edge
    CHECK_FALSE(has_move(p.route(), Move::Drop));
}

TEST_CASE("never takes a drop that resets to a checkpoint") {
    TestWorld w;
    w.floors_at = [](double x, double) { return std::vector<double>{x < 500 ? 0.0 : -1500.0}; };
    NavSettings s;
    s.limits.kill_fall = 1000;
    NavGrid g(s);
    Planner p;
    CHECK(plan(w, g, p, {10, 10, 0}, {1010, 10, -1500}) == PlanStatus::Partial);
    CHECK_FALSE(has_move(p.route(), Move::Drop));
}

TEST_CASE("takes the game's own traversal link to an island") {
    TestWorld w;
    w.floors_at = [](double x, double) { return x >= 300 && x < 1500 ? std::vector<double>{} : std::vector<double>{0}; };
    NavGrid g;
    g.set_links({Link{{250, 10, 0}, {1600, 10, 0}, Move::Grapple, 7}});
    Planner p;
    REQUIRE(plan(w, g, p, {10, 10, 0}, {2000, 10, 0}) == PlanStatus::Found);
    const auto& r = p.route();
    auto it = std::find_if(r.begin(), r.end(), [](const Waypoint& x) { return x.move == Move::Grapple; });
    REQUIRE(it != r.end());
    CHECK(it->link == 7);
}

TEST_CASE("a level exit is a way out, not a way through") {
    // A corridor with an exit across it at x 1000-1400, turned a quarter: its long side is across.
    TestWorld w;
    w.floors_at = [](double x, double y) {
        return x >= 0 && x < 3000 && y >= 0 && y < 600 ? std::vector<double>{0} : std::vector<double>{};
    };
    NavGrid g;
    g.set_exits({{{1200, 300, 200}, 90, {400, 200, 200}}});
    Planner p;
    // Beyond it: no way, and the route that gets closest stops short of the box.
    CHECK(plan(w, g, p, {100, 300, 0}, {2500, 300, 0}) == PlanStatus::Partial);
    REQUIRE(!p.route().empty());
    for (const auto& wp : p.route()) CHECK(wp.pos.x < 1000 - 35);
    // To the exit itself.
    CHECK(plan(w, g, p, {100, 300, 0}, {1200, 300, 0}) == PlanStatus::Found);
    // Standing in it (arrived there), out either way.
    CHECK(plan(w, g, p, {1100, 300, 0}, {2500, 300, 0}) == PlanStatus::Found);
    // Beside it, in the margin routes keep: back away.
    CHECK(plan(w, g, p, {950, 300, 0}, {200, 300, 0}) == PlanStatus::Found);
    PlanRequest r;
    r.start = {100, 300, 0};
    r.survey = true;
    p.start(g, r);
    while (p.run(w) == PlanStatus::Searching) {
    }
    CHECK(p.exhausted());
    CHECK(p.reached({1200, 300, 0}, 150, 150));
    CHECK(!p.reached({2500, 300, 0}, 150, 150));
    // One round the side of a wider hall is walked round, not cut through.
    w.floors_at = [](double x, double y) {
        return x >= 0 && x < 3000 && y >= 0 && y < 1600 ? std::vector<double>{0} : std::vector<double>{};
    };
    NavGrid h;
    h.set_exits({{{1200, 300, 200}, 90, {400, 200, 200}}});
    REQUIRE(plan(w, h, p, {100, 300, 0}, {2500, 300, 0}) == PlanStatus::Found);
    double most = 0;
    for (const auto& wp : p.route()) most = std::max(most, wp.pos.y);
    CHECK(most > 735);
}

TEST_CASE("finds a way that goes out past the goal and comes back") {
    // A platform at x 3000-3400, 10 m up; the only way in is a link from 6000, beyond the 4 km
    // range round the start but within it of the goal.
    TestWorld w;
    w.floors_at = [](double x, double y) {
        if (y < 0 || y >= 600) return std::vector<double>{};
        if (x >= 3000 && x < 3400) return std::vector<double>{1000};
        if (x >= 0 && x < 7000) return std::vector<double>{0};
        return std::vector<double>{};
    };
    NavGrid g;
    Link l;
    l.from = {6100, 300, 0};
    l.to = {3200, 300, 1000};
    l.move = Move::Grapple;
    l.id = 0;
    l.radius = 150;
    g.set_links({l});
    Planner p;
    REQUIRE(plan(w, g, p, {100, 300, 0}, {3200, 300, 1000}) == PlanStatus::Found);
    CHECK(has_move(p.route(), Move::Grapple));
}

// Lumière's first grapple (log, 2026-12-28): the last square in its range lay against a ledge too high to step onto, where
// the body stops short of the range.
TEST_CASE("a grapple is started from well inside its range, or its rim if nothing else is there") {
    for (const bool ledge : {true, false}) {
        TestWorld w;
        w.floors_at = [ledge](double x, double y) {
            if (y < 0 || y >= 300) return std::vector<double>{};
            if (x >= 0 && x < 900) return std::vector<double>{0};
            if (ledge && x >= 900 && x < 1300) return std::vector<double>{49};
            if (x >= 3000 && x < 3400) return std::vector<double>{600};
            return std::vector<double>{};
        };
        NavGrid g;
        Link l;
        l.from = {1312, 125, 0};
        l.to = {3200, 125, 600};
        l.move = Move::Grapple;
        l.id = 0;
        l.radius = 438;  // 437 cm from the last low square's middle
        g.set_links({l});
        Planner p;
        REQUIRE(plan(w, g, p, {125, 125, 0}, {3200, 125, 600}) == PlanStatus::Found);
        const auto& r = p.route();
        const auto it = std::find_if(r.begin(), r.end(), [](const Waypoint& x) { return x.move == Move::Grapple; });
        REQUIRE(it != r.end());
        CHECK((flat_distance(std::prev(it)->pos, l.from) <= 398) == ledge);
    }
}

TEST_CASE("stays on its own floor under a bridge") {
    TestWorld w;
    w.floors_at = [](double x, double) {
        return x > 300 && x < 700 ? std::vector<double>{0, 500} : std::vector<double>{0};
    };
    NavGrid g;
    Planner p;
    REQUIRE(plan(w, g, p, {10, 10, 0}, {1010, 10, 0}) == PlanStatus::Found);
    for (const auto& x : p.route()) CHECK(x.pos.z == doctest::Approx(0));
}

TEST_CASE("a search spread over many ticks finds the same route") {
    TestWorld w;
    const Box wall{400, -500, -100, 450, 500, 1000};
    w.solids = {wall};
    w.floors_at = [&](double x, double y) {
        if (x >= wall.x0 && x <= wall.x1 && y >= wall.y0 && y <= wall.y1) return std::vector<double>{};
        return std::vector<double>{0};
    };
    NavGrid g1, g2;
    Planner p1, p2;
    REQUIRE(plan(w, g1, p1, {10, 10, 0}, {1010, 10, 0}) == PlanStatus::Found);
    w.tick_budget = 5;
    int ticks = 0;
    REQUIRE(plan(w, g2, p2, {10, 10, 0}, {1010, 10, 0}, &ticks) == PlanStatus::Found);
    CHECK(ticks > 10);
    REQUIRE(p1.route().size() == p2.route().size());
    for (size_t i = 0; i < p1.route().size(); ++i) {
        CHECK(p1.route()[i].pos.x == doctest::Approx(p2.route()[i].pos.x));
        CHECK(p1.route()[i].pos.y == doctest::Approx(p2.route()[i].pos.y));
    }
}

TEST_CASE("a cached map makes a replan cheap") {
    TestWorld w;
    NavGrid g;
    Planner p;
    REQUIRE(plan(w, g, p, {10, 10, 0}, {2010, 10, 0}) == PlanStatus::Found);
    const int first = w.total;
    REQUIRE(plan(w, g, p, {10, 10, 0}, {2010, 10, 0}) == PlanStatus::Found);
    CHECK(w.total - first < first / 4);
}

TEST_CASE("ledge guard: warns, holds for the delay, then lets go") {
    LedgeGuard lg;
    auto o = lg.update(1000, true, 2000);
    CHECK(o.warn);
    CHECK(o.block);
    o = lg.update(2000, true, 2000);
    CHECK_FALSE(o.warn);
    CHECK(o.block);
    o = lg.update(3000, true, 2000);  // pushed for the whole delay: the drop is wanted
    CHECK_FALSE(o.block);
    o = lg.update(3500, true, 2000);
    CHECK_FALSE(o.block);
    // Let go long enough, and it re-arms.
    lg.update(3600, false, 2000);
    o = lg.update(4200, false, 2000);
    o = lg.update(4300, true, 2000);
    CHECK(o.warn);
    CHECK(o.block);
}

TEST_CASE("ledge guard: letting go during the hold re-arms it") {
    LedgeGuard lg;
    lg.update(0, true, 2000);
    lg.update(1500, false, 2000);
    lg.update(1900, false, 2000);  // let go for more than the jitter allowance
    auto o = lg.update(2100, true, 2000);
    CHECK(o.warn);  // a fresh warning, and a fresh 2 seconds
    o = lg.update(3500, true, 2000);
    CHECK(o.block);
}

TEST_CASE("stick filter removes only the push towards the edge") {
    float x = 0.6f, y = 0.8f;
    remove_stick_component(x, y, 0, 1);  // edge straight ahead
    CHECK(x == doctest::Approx(0.6f));
    CHECK(y == doctest::Approx(0));
    x = 0.3f;
    y = -0.5f;  // moving away from it: untouched
    remove_stick_component(x, y, 0, 1);
    CHECK(y == doctest::Approx(-0.5f));
}

TEST_CASE("held jump: this game's values match the measured air time") {
    MoveLimits m;
    m.jump_z_velocity = 400;
    m.gravity = 2450;  // GravityScale 2.5
    m.jump_hold_time = 0.2;
    m.gravity_while_jumping = false;
    CHECK(jump_apex(m) == doctest::Approx(80 + 400.0 * 400 / (2 * 2450)).epsilon(0.001));
    // Air time on flat ground: 0.2 s held, then up and down. Measured in play: 0.63-0.67 s.
    const double t = 0.2 + (400 + std::sqrt(400.0 * 400 + 2 * 2450 * 80)) / 2450;
    CHECK(t == doctest::Approx(0.667).epsilon(0.01));
    CHECK(*jump_reach(m, 375, 0) == doctest::Approx(375 * t * 0.85).epsilon(0.001));
    m.gravity_while_jumping = true;  // the hold doesn't count when gravity applies throughout
    CHECK(jump_apex(m) == doctest::Approx(400.0 * 400 / (2 * 2450)).epsilon(0.001));
}

TEST_CASE("starts from a neighbouring column when the player's own has no floor") {
    TestWorld w;
    // The player's column is taken by a prop they stand beside.
    w.floors_at = [](double x, double y) {
        return x >= 0 && x < 50 && y >= 0 && y < 50 ? std::vector<double>{} : std::vector<double>{0};
    };
    NavGrid g;
    Planner p;
    CHECK(plan(w, g, p, {10, 10, 0}, {1000, 10, 0}) == PlanStatus::Found);
}

TEST_CASE("giving up returns the best route so far") {
    TestWorld w;
    w.solids.push_back({500, -10000, -100, 550, 10000, 1000});  // an endless wall
    NavGrid g;
    Planner p;
    PlanRequest r;
    r.start = {10, 10, 0};
    r.goal = {1000, 10, 0};
    r.max_range = 4000;
    p.start(g, r);
    w.tick_budget = 50;
    w.used = 0;
    CHECK(p.run(w) == PlanStatus::Searching);
    p.give_up();
    PlanStatus s;
    int n = 0;
    do {
        w.used = 0;
        s = p.run(w);
    } while (s == PlanStatus::Searching && ++n < 100000);
    CHECK(s == PlanStatus::Partial);
    CHECK(p.route().size() >= 2);
}

TEST_CASE("the floor under a ledge isn't a way to what's on it") {
    TestWorld w;
    // A ledge 215 cm up (Spring Meadows' Chest Regular8 over the tree root), reached by a ramp 10 m off
    // to the side. The chest's origin is 24 cm above the ledge.
    w.floors_at = [](double x, double y) -> std::vector<double> {
        if (x < 500) return {0};
        if (y < 1000) return {215};
        return {std::min(215.0, (x - 500) * 0.5)};
    };
    w.solids.push_back({500, -10000, -100, 505, 1000, 210});
    NavGrid g;
    Planner p;
    PlanRequest r;
    r.start = {400, 10, 0};
    r.set_target({560, 10, 239});
    p.start(g, r);
    PlanStatus s;
    do {
        w.used = 0;
        s = p.run(w);
    } while (s == PlanStatus::Searching);
    CHECK(s == PlanStatus::Found);
    const double rise = 239 - p.route().back().pos.z;
    CHECK(rise < kReachAbove);
    CHECK(rise > -kReachBelow);
}

TEST_CASE("a search that ran out of time can go on beside its partial route") {
    TestWorld w;
    w.solids.push_back({500, -10000, -100, 550, 1500, 1000});  // a wall, open at one far end
    NavGrid g;
    Planner p;
    PlanRequest r;
    r.start = {10, 10, 0};
    r.goal = {1000, 10, 0};
    p.start(g, r);
    w.tick_budget = 200;
    w.used = 0;
    CHECK(p.run(w) == PlanStatus::Searching);
    Planner more = p;
    const P3 best = p.best_spot();
    p.give_up();
    auto finish = [&](Planner& q) {
        PlanStatus s;
        int n = 0;
        do {
            w.used = 0;
            s = q.run(w);
        } while (s == PlanStatus::Searching && ++n < 100000);
        return s;
    };
    CHECK(finish(p) == PlanStatus::Partial);
    CHECK(flat_distance(p.route().back().pos, best) < 1);
    CHECK(finish(more) == PlanStatus::Found);
}

TEST_CASE("doesn't jump through a railing whose bars a line slips between") {
    TestWorld w;
    // A railing: no floor where it stands, bars 5 cm thick every 40 cm, 1 m tall. The route's line
    // checks run at the columns' middles (y = 25), between two bars.
    w.floors_at = [](double x, double) { return x >= 200 && x < 300 ? std::vector<double>{} : std::vector<double>{0}; };
    for (int k = -150; k <= 150; ++k) w.solids.push_back({240, k * 40 - 2.5, 0, 250, k * 40 + 2.5, 100});  // the whole width of the map
    NavGrid g;
    Planner p;
    CHECK(plan(w, g, p, {10, 10, 0}, {600, 10, 0}) != PlanStatus::Found);
    CHECK_FALSE(has_move(p.route(), Move::Jump));
    CHECK_FALSE(has_move(p.route(), Move::SprintJump));
}

TEST_CASE("climbs above jump height only onto climbable ledges") {
    // A 1.6 m block: higher than a jump lands (apex 90 cm with the stock values), within the mantle.
    auto world = [](bool climbable) {
        TestWorld w;
        w.floors_at = [](double x, double) { return x >= 300 ? std::vector<double>{160} : std::vector<double>{0}; };
        w.solids.push_back({300, -10000, -100, 10000, 10000, 160});
        w.climbable_at = [climbable](const P3&) { return climbable; };
        return w;
    };
    {
        TestWorld w = world(false);
        NavGrid g;
        Planner p;
        CHECK(plan(w, g, p, {10, 10, 0}, {600, 10, 160}) != PlanStatus::Found);
    }
    {
        TestWorld w = world(true);
        NavGrid g;
        Planner p;
        CHECK(plan(w, g, p, {10, 10, 0}, {600, 10, 160}) == PlanStatus::Found);
        CHECK(has_move(p.route(), Move::Mantle));
    }
}

TEST_CASE("a ledge a jump lands on needs no climbable surface") {
    TestWorld w;
    w.floors_at = [](double x, double) { return x >= 300 ? std::vector<double>{70} : std::vector<double>{0}; };
    w.solids.push_back({300, -10000, -100, 10000, 10000, 70});
    w.climbable_at = [](const P3&) { return false; };
    NavGrid g;
    Planner p;
    CHECK(plan(w, g, p, {10, 10, 0}, {600, 10, 70}) == PlanStatus::Found);
}

TEST_CASE("walks round a row of pots rather than jumping over them") {
    TestWorld w;
    // Pots 40 cm tall, 1 m deep along x, from y -300 to 300. No standing on them, nor within the
    // capsule's radius of them (as the game's capsule fit finds).
    auto pot = [](double x, double y) { return x >= 150 && x < 350 && y >= -350 && y < 350; };
    w.floors_at = [pot](double x, double y) { return pot(x, y) ? std::vector<double>{} : std::vector<double>{0}; };
    w.solids.push_back({200, -300, 0, 300, 300, 40});
    NavGrid g;
    Planner p;
    CHECK(plan(w, g, p, {10, 10, 0}, {600, 10, 0}) == PlanStatus::Found);
    CHECK_FALSE(has_move(p.route(), Move::Jump));
    CHECK_FALSE(has_move(p.route(), Move::SprintJump));
}

TEST_CASE("jumps over things in the way only when there's no way round, and says so") {
    TestWorld w;
    auto pot = [](double x, double) { return x >= 150 && x < 300; };  // across the whole map, with the capsule's margin
    w.floors_at = [pot](double x, double y) { return pot(x, y) ? std::vector<double>{} : std::vector<double>{0}; };
    w.solids.push_back({200, -10000, 0, 250, 10000, 40});
    NavGrid g;
    Planner p;
    CHECK(plan(w, g, p, {10, 10, 0}, {600, 10, 0}) == PlanStatus::Found);
    const auto& r = p.route();
    const auto j = std::find_if(r.begin(), r.end(), [](const Waypoint& x) { return x.move == Move::Jump || x.move == Move::SprintJump; });
    REQUIRE(j != r.end());
    CHECK(j->over);
}

TEST_CASE("the lumber stacks: a climb onto 2.5 m, then a running jump to the higher stack") {
    // Lumière's harbour chest (2026-12-09): a climbable stack 2.6 m tall by the map, climbed from ground where it's 2.49, ground for a column, a
    // slope (no floor), then a climbable stack 3.23 m tall with the chest on it. This game's values.
    auto limits = [](double air_max) {
        NavSettings s;
        auto& l = s.limits;
        l.jump_z_velocity = 400;
        l.gravity = 2450;
        l.jump_hold_time = 0.2;
        l.gravity_while_jumping = false;
        l.run_speed = 375;
        l.sprint_speed = 600;
        l.mantle_max = 250;
        l.air_mantle_max = air_max;
        return s;
    };
    auto world = [](double top = 249) {
        TestWorld w;
        w.floors_at = [top](double x, double) {
            if (x >= 300 && x < 500) return std::vector<double>{top};
            if (x >= 550 && x < 600) return std::vector<double>{};  // the sloped edge
            if (x >= 600) return std::vector<double>{323};
            return std::vector<double>{0};
        };
        w.solids.push_back({300, -10000, -100, 500, 10000, top});
        w.solids.push_back({550, -10000, -100, 10000, 10000, 323});
        return w;
    };
    {
        TestWorld w = world();
        NavGrid g(limits(150));
        Planner p;
        CHECK(plan(w, g, p, {10, 10, 0}, {800, 10, 323}) == PlanStatus::Found);
        CHECK(has_move(p.route(), Move::Mantle));
    }
    {
        TestWorld w = world(260);  // 2.6 m was never climbed in play (2026-12-30)
        NavGrid g(limits(150));
        Planner p;
        CHECK(plan(w, g, p, {10, 10, 0}, {800, 10, 323}) != PlanStatus::Found);
    }
}

TEST_CASE("doesn't jump onto a ledge too short to stop on") {
    // A 1 m gap, then a ledge only 50 cm deep with a deep drop behind: a run jump would carry past it.
    TestWorld w;
    w.floors_at = [](double x, double) {
        if (x < 200) return std::vector<double>{0};
        if (x >= 300 && x < 350) return std::vector<double>{0};
        return std::vector<double>{-3000};
    };
    NavGrid g;
    Planner p;
    plan(w, g, p, {10, 10, 0}, {325, 10, 0});
    CHECK_FALSE(has_move(p.route(), Move::Jump));
    CHECK_FALSE(has_move(p.route(), Move::SprintJump));
}

namespace {
MoveLimits game_limits(double run = 350) {
    MoveLimits l;
    l.jump_z_velocity = 400;
    l.gravity = 2450;
    l.jump_hold_time = 0.2;
    l.gravity_while_jumping = false;
    l.run_speed = run;
    l.sprint_speed = 720;
    l.air_accel = 600;
    l.mantle_max = 250;
    l.air_mantle_max = 150;
    return l;
}
}  // namespace

TEST_CASE("a long fall ends in a roll: the jump isn't in line with a hole beyond the landing") {
    // Wipeout's last wheel (2026-12-29): 4 m down and some 4 m out from a platform, with a hole in its middle.
    TestWorld w;
    w.floors_at = [](double x, double y) {
        if (x < 400 && std::fabs(y) < 350) return std::vector<double>{0};
        if (std::hypot(x - 1170, y) < 420 && std::hypot(x - 1170, y) > 55) return std::vector<double>{-400};
        return std::vector<double>{};
    };
    NavSettings s;
    s.limits = game_limits();
    NavGrid g(s);
    Planner p;
    plan(w, g, p, {110, 10, 0}, {1500, 10, -400});
    REQUIRE(p.status() == PlanStatus::Found);
    REQUIRE(has_move(p.route(), Move::SprintJump));
    for (size_t i = 1; i < p.route().size(); ++i) {
        if (p.route()[i].move != Move::SprintJump) continue;
        const P3 &a = p.route()[i - 1].pos, &b = p.route()[i].pos;
        const double l = std::hypot(b.x - a.x, b.y - a.y);
        CHECK(std::fabs((1170 - a.x) * (b.y - a.y) - (0 - a.y) * (b.x - a.x)) / l > 85);  // the line's distance from the hole's middle
    }
}

TEST_CASE("air control: the measured jumps") {
    const MoveLimits l = game_limits();
    const double t = *jump_time(l, 0);
    // Standing still, stick forward as it leaves the ground: measured 126 and 128 cm.
    CHECK(*stand_jump_carry(l, 0) == doctest::Approx(131).epsilon(0.03));
    // Sprinting at 720: no gain (already above the air top speed): measured 456-488 cm.
    CHECK(jump_carry(l, 720, 350, t) == doctest::Approx(480).epsilon(0.01));
    // Held to a walk (175): the standing jump tops out sooner.
    CHECK(*stand_jump_carry(game_limits(175), 0) == doctest::Approx(91).epsilon(0.03));
    MoveLimits none = l;
    none.air_accel = 0;
    CHECK_FALSE(stand_jump_carry(none, 0));
}

TEST_CASE("a short gap is a standing jump, a wider one a running jump") {
    auto gap_world = [](double gap) {
        TestWorld w;
        w.floors_at = [gap](double x, double) {
            return x >= 200 && x < 200 + gap ? std::vector<double>{-3000} : std::vector<double>{0};
        };
        return w;
    };
    auto first_jump = [](const Planner& p) {
        const auto& r = p.route();
        return std::find_if(r.begin(), r.end(), [](const Waypoint& x) { return x.move == Move::Jump || x.move == Move::SprintJump; });
    };
    {
        TestWorld w = gap_world(50);
        NavSettings s;
        s.limits = game_limits();
        NavGrid g(s);
        Planner p;
        CHECK(plan(w, g, p, {10, 10, 0}, {600, 10, 0}) == PlanStatus::Found);
        const auto j = first_jump(p);
        REQUIRE(j != p.route().end());
        CHECK(j->move == Move::Jump);
        CHECK(j->standing);
    }
    {
        TestWorld w = gap_world(150);
        NavSettings s;
        s.limits = game_limits();
        NavGrid g(s);
        Planner p;
        CHECK(plan(w, g, p, {10, 10, 0}, {600, 10, 0}) == PlanStatus::Found);
        const auto j = first_jump(p);
        REQUIRE(j != p.route().end());
        CHECK_FALSE(j->standing);
    }
}

TEST_CASE("standing, the route starts at the feet, not on a floor far below") {
    // The column under the player is missing its floor (the map missed it); a level 6 m down is there.
    TestWorld w;
    w.floors_at = [](double x, double y) {
        if (x >= 0 && x < 50 && y >= 0 && y < 50) return std::vector<double>{-600};
        return std::vector<double>{0, -600};
    };
    NavGrid g;
    Planner p;
    CHECK(plan(w, g, p, {10, 10, 0}, {400, 10, 0}) == PlanStatus::Found);
    CHECK(p.start_guessed());
    for (const auto& wp : p.route()) CHECK(wp.pos.z > -100);
}

TEST_CASE("no drop through a wall standing just past the edge") {
    // An upper floor ends at x 100; below it a lower one at -400. A wall stands 25 cm past the
    // first lower cell's centre, from 150 cm above the lower floor up: thin lines between the cell
    // centres miss it, the character's body doesn't.
    auto world = [](bool wall) {
        TestWorld w;
        w.floors_at = [](double x, double) { return x < 100 ? std::vector<double>{0} : std::vector<double>{-400}; };
        if (wall) w.solids.push_back({150, -5000, -150, 250, 5000, 1000});
        return w;
    };
    auto has_drop = [](const Planner& p) {
        return std::any_of(p.route().begin(), p.route().end(), [](const Waypoint& x) { return x.move == Move::Drop; });
    };
    {
        TestWorld w = world(false);
        NavGrid g;
        Planner p;
        CHECK(plan(w, g, p, {10, 10, 0}, {400, 10, -400}) == PlanStatus::Found);
        CHECK(has_drop(p));
    }
    {
        TestWorld w = world(true);
        NavGrid g;
        Planner p;
        CHECK(plan(w, g, p, {10, 10, 0}, {400, 10, -400}) != PlanStatus::Found);
        CHECK_FALSE(has_drop(p));
    }
}

TEST_CASE("a zone hanging above the floor is reached from the floor under it") {
    // A trigger zone's centre 350 cm up (box half height 200): the old 250 cm window never matched
    // the floor, and the search ran through everything.
    auto run = [](double goal_z, double goal_height) {
        TestWorld w;
        NavGrid g;
        Planner p;
        PlanRequest r;
        r.start = {10, 10, 0};
        r.goal = {300, 10, goal_z};
        r.goal_height = goal_height;
        r.max_range = 1500;
        p.start(g, r);
        PlanStatus s;
        do s = p.run(w); while (s == PlanStatus::Searching);
        return s;
    };
    CHECK(run(350, 250) != PlanStatus::Found);            // the zone's centre as a point
    CHECK(run(350 - 90, 200 + 90) == PlanStatus::Found);  // as the mod now asks: body touching the box
}

TEST_CASE("no drop onto a floor below when something is under the edge first") {
    // The map has only the lower floor past x 100 (the upper one there wasn't counted), but a slab
    // stands at the upper floor's height: a fall from the edge lands on it, not 4 m down.
    TestWorld w;
    w.floors_at = [](double x, double) { return x < 100 ? std::vector<double>{0} : std::vector<double>{-400}; };
    w.solids.push_back({100, -5000, -30, 300, 5000, 0});
    NavGrid g;
    Planner p;
    plan(w, g, p, {10, 10, 0}, {400, 10, -400});
    CHECK(std::none_of(p.route().begin(), p.route().end(), [](const Waypoint& x) { return x.move == Move::Drop; }));
}

// The stall at the crate gap (Lumière festival, 2026-12-14): the player at 10271 1542, the detour
// 10275 1525 -> 10225 1525 -> 10225 1375 -> 10825 1425. The third waypoint is 1.7 m away and the
// player is a little "beyond" it towards the fourth, but not on that leg: it must still be walked to.
TEST_CASE("how far off a jump's line the way to its take-off comes in") {
    // Onto Wipeout's finish (2026-12-29): the way as planned, from where the roll ended.
    std::vector<Waypoint> w(4);
    w[0].pos = {11175, 4225, 1740};
    w[1].pos = {10825, 3975, 1740};
    w[2].pos = {10575, 4025, 1732};
    w[3].pos = {10225, 3675, 1682};
    w[3].move = Move::SprintJump;
    CHECK(approach_off({10825, 3975, 1740}, w, 2, 3) == doctest::Approx(56).epsilon(0.02));
    CHECK(approach_off({11175, 4225, 1740}, w, 1, 3) == doctest::Approx(56).epsilon(0.02));
    // In line with it, from as far as one likes.
    CHECK(approach_off({10875, 4325, 1740}, w, 2, 3) == doctest::Approx(0).epsilon(0.01));
    // A corner 1 m before the take-off counts by what it leaves of the last 2 m.
    w[1].pos = {10645.7, 4095.7, 1740};
    const double off = approach_off({10825, 3975, 1740}, w, 1, 3);
    CHECK(off > 20);
    CHECK(off < 56);
    // All but there: too late to judge.
    CHECK(approach_off({10600, 4025, 1740}, w, 2, 3) == 0);
}

TEST_CASE("a waypoint counts as passed only from the leg after it") {
    const P3 feet{10271, 1542, 3443};
    CHECK_FALSE(on_next_leg(feet, {10225, 1375, 3450}, {10825, 1425, 3444}));
    // Cutting a corner: already on the next leg, a little past the waypoint.
    CHECK(on_next_leg({160, 30, 0}, {100, 0, 0}, {600, 0, 0}));
    // Not yet at it, on the near side.
    CHECK_FALSE(on_next_leg({40, 0, 0}, {100, 0, 0}, {600, 0, 0}));
    // Too far from it.
    CHECK_FALSE(on_next_leg({400, 0, 0}, {100, 0, 0}, {600, 0, 0}));
}

TEST_CASE("crouch zones: inside a turned box") {
    const CrouchZone z{{100, 100, 50}, 90, {200, 50, 100}};  // turned 90: long along y
    CHECK(inside(z, {100, 280, 0}));
    CHECK_FALSE(inside(z, {280, 100, 0}));
    CHECK_FALSE(inside(z, {100, 100, 200}));
}

TEST_CASE("walks under a low ceiling only where the game crouches the player") {
    TestWorld w;
    w.solids.push_back({400, -10000, 140, 600, 10000, 1000});  // a ceiling 1.4 m up, endless across
    NavGrid g;
    Planner p;
    CHECK(plan(w, g, p, {10, 10, 0}, {1000, 10, 0}) != PlanStatus::Found);
    TestWorld crouched;
    crouched.solids = w.solids;
    crouched.crouch.push_back({{500, 0, 100}, 0, {150, 11000, 150}});
    NavGrid g2;
    Planner p2;
    CHECK(plan(crouched, g2, p2, {10, 10, 0}, {1000, 10, 0}) == PlanStatus::Found);
}

// The rock before Spring Meadows' second expedition flag (2026-12-19), with the mod's real route and
// the rock's edge as rebuilt from the level (y, x of the edge, height of the step up): low enough to
// walk up (45 cm) only between y 7912 and 7980.
TEST_CASE("milestones: turns and finished moves, not every point") {
    const auto at = [](double x, double y, Move move = Move::Walk) {
        Waypoint p;
        p.pos = {x, y, 0};
        p.move = move;
        return p;
    };
    const std::vector<Waypoint> turn{at(0, 0), at(500, 0), at(1000, 50), at(1000, 800), at(1000, 1500)};
    CHECK_FALSE(milestone(turn, 0));
    CHECK_FALSE(milestone(turn, 1));  // all but straight on
    CHECK(milestone(turn, 2));
    CHECK_FALSE(milestone(turn, 3));
    CHECK_FALSE(milestone(turn, 4));  // the end: arriving has its own sound
    // A right angle in three short bends of 30 degrees.
    const std::vector<Waypoint> bend{at(0, 0), at(600, 0), at(687, 50), at(737, 137), at(737, 800)};
    CHECK(milestone(bend, 2));
    // A jump: not its take-off, which guide names, but its landing.
    const std::vector<Waypoint> jump{at(0, 0), at(0, 500), at(400, 500, Move::Jump), at(900, 500), at(1500, 500)};
    CHECK_FALSE(milestone(jump, 1));
    CHECK(milestone(jump, 2));
    CHECK_FALSE(milestone(jump, 3));
    // Two points on one spot.
    const std::vector<Waypoint> twice{at(0, 0), at(500, 0), at(500, 0), at(1000, 0)};
    CHECK_FALSE(milestone(twice, 1));
    CHECK_FALSE(milestone(twice, 2));
}

TEST_CASE("a tight corner on a step is walked as planned, not cut") {
    const auto at = [](double x, double y, double z) {
        Waypoint p;
        p.pos = {x, y, z};
        return p;
    };
    const std::vector<Waypoint> r{at(-49675, 8025, 2109), at(-49725, 7975, 2135), at(-49775, 7975, 2154), at(-49875, 8175, 2236), at(-50075, 8375, 2314)};
    CHECK(tight_corner(r, 1));
    CHECK(tight_corner(r, 2));
    CHECK_FALSE(tight_corner(r, 3));  // a slight turn between long legs
    const double edge[][3] = {{7960, -49766, 37}, {7972, -49748, 38}, {7984, -49734, 49}, {7996, -49724, 52}, {8008, -49722, 57}, {8020, -49720, 63}, {8044, -49720, 81}};
    // Walks the route in 6 cm frames and returns the height of the step where it meets the edge.
    const auto step_met = [&](auto reached, auto aim) {
        P3 f = r[0].pos;
        size_t next = 1;
        for (int k = 0; k < 500; ++k) {
            while (next + 1 < r.size() && reached(f, next)) ++next;
            const P3 t = aim(f, next);
            const double d = std::max(1.0, flat_distance(f, t));
            f = {f.x + (t.x - f.x) / d * 6, f.y + (t.y - f.y) / d * 6, t.z};
            const auto* e = &edge[0];
            for (const auto& c : edge) {
                if (std::fabs(c[0] - f.y) < std::fabs((*e)[0] - f.y)) e = &c;
            }
            if (f.x <= (*e)[1]) return (*e)[2];
        }
        return 0.0;
    };
    CHECK(step_met([&](const P3& f, size_t i) { return flat_distance(f, r[i].pos) < 75 || on_next_leg(f, r[i].pos, r[i + 1].pos); },
                   [&](const P3&, size_t i) { return r[i].pos; }) > 45);  // before
    const double met = step_met([&](const P3& f, size_t i) { return walk_reached(f, r, i, 12); },
                                [&](const P3& f, size_t i) { return walk_aim(f, r, i); });
    CHECK(met > 0);
    CHECK(met <= 45);
}

TEST_CASE("a talking character's name: the subtitles' where that's surely theirs") {
    CHECK(talker_name("Gestral", {"Gestral Gambler"}) == "Gestral Gambler");
    CHECK(talker_name("", {"Gestral Worker"}) == "Gestral Worker");  // no name set: the scanner had only the class's
    CHECK(talker_name("Gestral Kid", {"Gestral"}) == "Gestral Kid");
    CHECK(talker_name("Gestral Elder", {"Gestral Merchant", "Gestral Elder"}) == "Gestral Elder");
    CHECK(talker_name("", {"Gestral Merchant", "Gestral Elder"}).empty());
    CHECK(talker_name("Jujubree", {}) == "Jujubree");
}

TEST_CASE("ground buried under a low rock is no floor") {
    CHECK(buried(1508, 1464, 45));  // the rock below Stone Wave Cliffs
    CHECK_FALSE(buried(1700, 1464, 45));  // a floor below another
    CHECK_FALSE(buried(std::numeric_limits<double>::max(), 1464, 45));  // nothing above
}

TEST_CASE("a warp is told from walking, and from a moment on a battle's stage") {
    WarpWatch w;
    CHECK_FALSE(w.update({172, 9032, 359}, 1000));  // the first look is no warp
    for (int i = 1; i <= 100; ++i) CHECK_FALSE(w.update({172, 9032.0 - i * 60, 359}, 1000 + i * 100));  // 60 m on foot
    CHECK_FALSE(w.update({949, -3000, -594}, 11100));
    CHECK_FALSE(w.update({949, -3010, -594}, 11300));
    CHECK(w.update({949, -3020, -594}, 11600));
    CHECK_FALSE(w.update({949, -3030, -594}, 11700));  // once
    CHECK_FALSE(w.update({949, -3030, -594}, 12700));
    CHECK_FALSE(w.update({90000, 0, 0}, 13000));  // there and back
    CHECK_FALSE(w.update({949, -3030, -594}, 13100));
    CHECK_FALSE(w.update({949, -3030, -594}, 14000));
}

TEST_CASE("someone behind a counter is reached from where the game offers to talk") {
    CHECK(reach_radius(0, 35) == 150);   // not a character
    CHECK(reach_radius(42, 35) == 150);  // most people
    CHECK(reach_radius(160, 35) == 255);
    CHECK(talk_radius(200, 35) == 225);
    // Limonsol, where the game has them, and the near face of the invisible wall in front (yaw 35.5), less the
    // player's radius: nobody gets nearer than 199 cm.
    TestWorld world;
    world.floors_at = [](double x, double y) {
        return (x + 957) * 0.581 - (y - 1539) * 0.814 < 199 ? std::vector<double>{} : std::vector<double>{-592};
    };
    const auto look = [&](double radius) {
        NavSettings s;
        NavGrid grid(s);
        PlanRequest r;
        r.start = {-1021, 834, -592};  // where guide was asked for
        r.set_target({-957, 1539, -496});
        r.goal_radius = radius;
        r.max_range = 1500;
        Planner p;
        p.start(grid, r);
        return p.run(world);
    };
    CHECK_FALSE(look(150) == PlanStatus::Found);  // as it was
    CHECK(look(talk_radius(200, 35)) == PlanStatus::Found);
}

// Auto-walk under the chest in Gestral Village (log, 2026-12-25): the corner's middle was 18 cm further than the wall let
// the body go, and it pushed there until it gave up.
TEST_CASE("a tight corner the body can't quite get to is reached once it's pinned") {
    std::vector<Waypoint> w(4);
    w[0].pos = {-4075, 13875, 727};
    w[1].pos = {-4125, 13825, 746};
    w[2].pos = {-4125, 13725, 777};
    w[3].pos = {-4025, 13575, 820};
    const P3 feet{-4107, 13729, 781};
    REQUIRE(tight_corner(w, 2));
    CHECK_FALSE(walk_reached(feet, w, 2, 12));
    CHECK(walk_reached(feet, w, 2, Pinned::kPinnedTight));

    Pinned p;
    CHECK_FALSE(p.update(1000, feet));
    CHECK_FALSE(p.update(1600, {-4104, 13731, 781}));
    CHECK(p.update(1700, feet));
    CHECK_FALSE(p.update(1750, {-4080, 13700, 781}));  // moving again
}

TEST_CASE("corners on level ground and long legs are still cut") {
    const auto at = [](double x, double y, double z) {
        Waypoint p;
        p.pos = {x, y, z};
        return p;
    };
    const std::vector<Waypoint> flat{at(0, 0, 0), at(100, 0, 0), at(100, 100, 0)};
    CHECK_FALSE(tight_corner(flat, 1));
    CHECK(walk_reached({40, 0, 0}, flat, 1, 12));
    const std::vector<Waypoint> hill{at(0, 0, 0), at(800, 0, 100), at(800, 800, 200)};
    CHECK_FALSE(tight_corner(hill, 1));
    // Overshot a tight corner a little: passed, not walked back to.
    const std::vector<Waypoint> step{at(0, 0, 0), at(100, 0, 20), at(100, 100, 40)};
    CHECK_FALSE(walk_reached({60, 0, 10}, step, 1, 12));
    CHECK(walk_reached({115, 5, 20}, step, 1, 12));
    CHECK_FALSE(walk_reached({115, 60, 20}, step, 1, 12));
}

// Esquie's Nest, 2026-12-27: all three were "reached" from the ground, no jump made.
TEST_CASE("a ledge isn't climbed while the feet are still under it") {
    const P3 pool{26075, -2475, 40}, ledge{26125, -2525, 142};
    CHECK_FALSE(climbed({26070, -2480, 42}, pool, ledge, 45));
    CHECK(climbed({26120, -2520, 140}, pool, ledge, 45));
    CHECK_FALSE(climbed({24900, -2110, 119}, {24925, -2025, 139}, {24975, -2025, 220}, 45));
    // The lower of two ledges: up on it, but not yet on the upper one.
    const P3 ground{25725, -2025, 40}, lower{25675, -2025, 125}, upper{25625, -2025, 223};
    CHECK_FALSE(climbed({25675, -1975, 42}, ground, lower, 45));
    CHECK(climbed({25680, -2025, 120}, ground, lower, 45));
    CHECK_FALSE(climbed({25680, -2025, 125}, lower, upper, 45));
    // Level jumps, small steps and drops: height says nothing.
    CHECK(climbed({0, 0, 0}, {0, 0, 0}, {200, 0, 30}, 45));
    CHECK(climbed({200, 0, -100}, {0, 0, 0}, {200, 0, -100}, 45));
}

// The world map's character can't jump (JumpMaxCount 0): routes must not count on it.
TEST_CASE("a character that can't jump gets no jumps or climbs, but still drops") {
    NavSettings s;
    s.limits.can_jump = false;
    TestWorld gap;  // a 1.5 m gap all the way across
    gap.floors_at = [](double x, double) { return x >= 500 && x < 650 ? std::vector<double>{} : std::vector<double>{0}; };
    TestWorld ledge;  // a 1.6 m ledge all the way across
    ledge.floors_at = [](double x, double) { return std::vector<double>{x >= 500 ? 160.0 : 0.0}; };
    for (TestWorld* w : {&gap, &ledge}) {
        const P3 goal{1010, 10, w == &ledge ? 160.0 : 0.0};
        NavGrid can, cannot(s);
        Planner p;
        CHECK(plan(*w, can, p, {10, 10, 0}, goal) == PlanStatus::Found);
        CHECK(plan(*w, cannot, p, {10, 10, 0}, goal) != PlanStatus::Found);
    }
    NavGrid down(s);
    Planner p;
    REQUIRE(plan(ledge, down, p, {1010, 10, 160}, {10, 10, 0}) == PlanStatus::Found);
    CHECK(has_move(p.route(), Move::Drop));
}

// A bridge switched on: the remembered gap has to go before the way over it is found.
TEST_CASE("ground that appears is found once the map is cleared") {
    bool bridge = false;
    TestWorld w;
    w.floors_at = [&](double x, double y) {
        const bool chasm = x >= 500 && x < 2000;
        return chasm && !(bridge && y >= 0 && y < 200) ? std::vector<double>{} : std::vector<double>{0};
    };
    NavGrid g;
    Planner p;
    CHECK(plan(w, g, p, {10, 110, 0}, {2500, 110, 0}) != PlanStatus::Found);
    bridge = true;
    CHECK(plan(w, g, p, {10, 110, 0}, {2500, 110, 0}) != PlanStatus::Found);
    g.clear();
    CHECK(plan(w, g, p, {10, 110, 0}, {2500, 110, 0}) == PlanStatus::Found);
}

namespace {
PlanStatus survey(TestWorld& w, NavGrid& g, Planner& p, P3 start, double range = 4000) {
    PlanRequest r;
    r.start = start;
    r.survey = true;
    r.max_range = range;
    p.start(g, r);
    PlanStatus s;
    do {
        w.used = 0;
        s = p.run(w);
    } while (s == PlanStatus::Searching);
    return s;
}

// Two rooms, x 0-1000 and 1000-2000, with a wall between them.
TestWorld two_rooms() {
    TestWorld w;
    w.floors_at = [](double x, double y) {
        return x >= 0 && x < 2000 && y >= 0 && y < 1000 ? std::vector<double>{0} : std::vector<double>{};
    };
    w.solids = {{990, -10, -10, 1010, 1010, 400}};
    return w;
}
}  // namespace

TEST_CASE("a survey knows what can be walked to, how far, and when it has seen it all") {
    TestWorld w = two_rooms();
    NavGrid g;
    Planner p;
    REQUIRE(survey(w, g, p, {100, 500, 0}) == PlanStatus::Found);
    CHECK(p.exhausted());
    const auto near = p.reached({300, 500, 0}, 100, 140), far = p.reached({900, 500, 0}, 100, 140);
    REQUIRE(near);
    REQUIRE(far);
    CHECK(near->cost < far->cost);
    CHECK_FALSE(p.reached({1500, 500, 0}, 150, 140));
    CHECK_FALSE(p.reached({300, 500, 900}, 150, 140));
}

TEST_CASE("a survey that stops at its range doesn't claim to have seen everything") {
    TestWorld w;
    NavGrid g;
    Planner p;
    survey(w, g, p, {0, 0, 0}, 1000);
    CHECK_FALSE(p.exhausted());
    CHECK(p.reached({500, 0, 0}, 100, 140));
}

TEST_CASE("a shut door: the survey sees past it, a route doesn't go through it") {
    TestWorld w = two_rooms();
    NavGrid g;
    Link shut;
    shut.from = {880, 500, 0};
    shut.to = {1120, 500, 0};
    shut.move = Move::Door;
    shut.id = 7;
    shut.shut = true;
    g.set_links({shut});
    Planner p;
    REQUIRE(survey(w, g, p, {100, 500, 0}) == PlanStatus::Found);
    const auto behind = p.reached({1500, 500, 0}, 150, 140), here = p.reached({700, 500, 0}, 150, 140);
    REQUIRE(behind);
    REQUIRE(here);
    CHECK(behind->shut == 7);
    CHECK(here->shut == -1);
    CHECK(plan(w, g, p, {100, 500, 0}, {1500, 500, 0}) == PlanStatus::Partial);
}

TEST_CASE("something to smash in the only way: a map without it finds the way, and the route ends before it") {
    TestWorld shut = two_rooms(), open = two_rooms();
    // The wall between the rooms gets a gap; a crate fills it.
    std::vector<Box> wall;
    for (const auto& s : shut.solids) {
        if (s.x0 > 100 && s.x1 < 1900 && s.y1 - s.y0 > 600) {
            wall.push_back({s.x0, s.y0, s.z0, s.x1, 400, s.z1});
            wall.push_back({s.x0, 600, s.z0, s.x1, s.y1, s.z1});
        } else wall.push_back(s);
    }
    REQUIRE(wall.size() == shut.solids.size() + 1);
    open.solids = shut.solids = wall;
    const Box crate{950, 400, 0, 1050, 600, 150};
    shut.solids.push_back(crate);
    NavGrid g;
    Planner p;
    REQUIRE(plan(shut, g, p, {100, 500, 0}, {1500, 500, 0}) == PlanStatus::Partial);
    std::vector<uint64_t> under;
    for (double x = 850; x <= 1150; x += 50) {
        for (double y = 350; y <= 650; y += 50) under.push_back(g.column_at({x, y, 0}));
    }
    NavGrid past;
    past.over(g, under);
    const int before = open.total;
    REQUIRE(plan(open, past, p, {100, 500, 0}, {1500, 500, 0}) == PlanStatus::Found);
    CHECK(open.total - before < shut.total);
    const auto b = blocked_by(p.route(), {{{1000, 5000, 75}, {50, 100, 75}}, {{1000, 500, 75}, {50, 100, 75}}}, 35, 180, 45, 150);
    REQUIRE(b);
    CHECK(b->block == 1);
    CHECK(b->at.x > 890);
    CHECK(b->at.x < 950);
    REQUIRE(b->route.size() >= 2);
    CHECK(b->route.back().pos.x == doctest::Approx(b->at.x - 150).epsilon(0.03));
    CHECK_FALSE(blocked_by(p.route(), {{{1000, 500, 400}, {50, 100, 50}}}, 35, 180, 45, 150));  // overhead
    CHECK_FALSE(blocked_by(p.route(), {{{1000, 500, 10}, {50, 100, 10}}}, 35, 180, 45, 150));   // stepped onto
    // The map it was made from still has it.
    CHECK(plan(shut, g, p, {100, 500, 0}, {1500, 500, 0}) == PlanStatus::Partial);
}

TEST_CASE("a route that meets something after a jump ends at the jump's take-off") {
    const std::vector<Waypoint> route{{{0, 0, 0}}, {{500, 0, 0}}, {{800, 0, 0}, Move::Jump}, {{1000, 0, 0}}};
    const auto b = blocked_by(route, {{{960, 0, 75}, {50, 50, 75}}}, 35, 180, 45, 150);
    REQUIRE(b);
    REQUIRE(b->route.size() == 2);
    CHECK(b->route.back().pos.x == doctest::Approx(500));
}

TEST_CASE("a ride is taken to its other end, even where the ground isn't loaded") {
    CHECK(is_link_move(Move::Ride));
    CHECK((move_id(Move::Ride) == "ride"));
    TestWorld w = two_rooms();
    NavGrid g;
    Link ride;
    ride.from = {700, 500, 80};  // the middle of its interaction range, over the floor
    ride.to = {1500, 500, 80};
    ride.move = Move::Ride;
    ride.radius = 115;
    ride.id = 5;
    g.set_links({ride});
    Planner p;
    REQUIRE(plan(w, g, p, {100, 500, 0}, {1300, 500, 0}) == PlanStatus::Found);
    CHECK(has_move(p.route(), Move::Ride));
    // 400 m off, with nothing there to stand on yet: the way to a target there is the ride.
    ride.to = {40000, 500, 9080};
    g.set_links({ride});
    PlanRequest r;
    r.start = {100, 500, 0};
    r.set_target({41000, 500, 9000});
    p.start(g, r);
    while (p.run(w) == PlanStatus::Searching) {}
    CHECK(p.run(w) == PlanStatus::Partial);
    REQUIRE(has_move(p.route(), Move::Ride));
    CHECK(p.route().back().link == 5);
}

TEST_CASE("a door that opens from one side only is used from that side") {
    TestWorld w = two_rooms();
    NavGrid g;
    Link open;
    open.from = {880, 500, 0};
    open.to = {1120, 500, 0};
    open.move = Move::Door;
    open.id = 3;
    Link back = open;
    std::swap(back.from, back.to);
    back.id = 4;
    back.shut = true;
    g.set_links({open, back});
    Planner p;
    REQUIRE(plan(w, g, p, {100, 500, 0}, {1500, 500, 0}) == PlanStatus::Found);
    CHECK(has_move(p.route(), Move::Door));
    CHECK(plan(w, g, p, {1500, 500, 0}, {100, 500, 0}) == PlanStatus::Partial);
}

TEST_CASE("where the player has walked can be walked again, both ways, whatever the traces say") {
    TestWorld w = two_rooms();
    NavGrid g;
    Planner p;
    CHECK(plan(w, g, p, {100, 500, 0}, {1500, 500, 0}) == PlanStatus::Partial);
    for (double x = 825; x < 1200; x += 15) g.add_trail({x, 510, 0}, {x + 15, 510, 0});
    CHECK(plan(w, g, p, {100, 500, 0}, {1500, 500, 0}) == PlanStatus::Found);
    CHECK(plan(w, g, p, {1500, 500, 0}, {100, 500, 0}) == PlanStatus::Found);
    g.clear();  // the map is sampled afresh; the proof stays
    CHECK(plan(w, g, p, {100, 500, 0}, {1500, 500, 0}) == PlanStatus::Found);
    g.forget_trail_near({1000, 500, 0}, 100);  // a gate fell shut there
    CHECK(plan(w, g, p, {100, 500, 0}, {1500, 500, 0}) == PlanStatus::Partial);
}

// The manor's crawl passage: 106 cm of crouched body under a lintel that left the old check 3 cm.
TEST_CASE("a crouched body needs its own height, not a standing margin") {
    TestWorld w;
    w.floors_at = [](double, double y) { return y >= 0 && y < 300 ? std::vector<double>{0} : std::vector<double>{}; };
    w.crouched_half = 53;
    w.crouch = {{{600, 150, 80}, 0, {200, 300, 120}}};
    NavGrid g;
    Planner p;
    w.solids = {{500, -10, 107, 700, 310, 400}};
    CHECK(plan(w, g, p, {100, 150, 0}, {1200, 150, 0}) == PlanStatus::Found);
    w.solids = {{500, -10, 90, 700, 310, 400}};
    g.clear();
    CHECK(plan(w, g, p, {100, 150, 0}, {1200, 150, 0}) != PlanStatus::Found);
}

TEST_CASE("only the ground near a change is mapped again, and the way through is found") {
    TestWorld w = two_rooms();
    NavGrid g;
    Planner p;
    survey(w, g, p, {100, 500, 0});
    CHECK_FALSE(p.reached({1500, 500, 0}, 100, 140));
    const int whole = w.total;
    w.solids.clear();
    w.solids = {{990, -10, -10, 1010, 400, 400}, {990, 600, -10, 1010, 1010, 400}};  // a wall between them went
    w.total = 0;
    std::vector<uint64_t> cols;
    for (double y = 400; y <= 600; y += 50) {
        for (double x : {925.0, 975.0, 1025.0, 1075.0}) cols.push_back(g.column_at({x, y, 0}));
    }
    g.forget_columns(cols);
    survey(w, g, p, {100, 500, 0});
    CHECK(p.reached({1500, 500, 0}, 100, 140));
    g.clear();
    w.total = 0;
    survey(w, g, p, {100, 500, 0});
    const int again = w.total;
    // The same, mapped bit by bit: the second room is new ground, the first one isn't.
    CHECK(whole < again);
    w.total = 0;
    g.forget_near({1000, 500, 0}, 200);
    survey(w, g, p, {100, 500, 0});
    CHECK(w.total < again / 2);
    CHECK(p.reached({1500, 500, 0}, 100, 140));
}

TEST_CASE("a survey says when everything open is seen, before it's done behind the doors") {
    TestWorld w = two_rooms();
    NavGrid g;
    Link shut;
    shut.from = {880, 500, 0};
    shut.to = {1120, 500, 0};
    shut.move = Move::Door;
    shut.id = 7;
    shut.shut = true;
    g.set_links({shut});
    Planner p;
    PlanRequest r;
    r.start = {100, 500, 0};
    r.survey = true;
    p.start(g, r);
    w.tick_budget = 50;
    bool early = false;
    PlanStatus s;
    do {
        w.used = 0;
        s = p.run(w);
        if (s == PlanStatus::Searching && p.open_seen()) {
            early = true;
            CHECK(p.reached({700, 500, 0}, 100, 140));
        }
    } while (s == PlanStatus::Searching);
    CHECK(early);
    CHECK(p.exhausted());
}

namespace {
NavSettings this_game() {
    // Flying Waters' values from the log (2026-12-20).
    NavSettings s;
    auto& l = s.limits;
    l.jump_z_velocity = 400;
    l.gravity = 2450;
    l.jump_hold_time = 0.2;
    l.gravity_while_jumping = false;
    l.run_speed = 350;
    l.sprint_speed = 720;
    l.air_accel = 600;
    l.ground_accel = {{0, 2500}, {350, 2500}, {387, 1969}, {424, 1541}, {461, 1206}, {498, 952}, {535, 767},
                      {572, 641}, {609, 563}, {646, 520}, {683, 503}, {720, 500}};
    l.ground_brake = {{0,2000}, {175,3750}, {350,5500}, {387,5562}, {424,5547}, {461,5454}, {498,5290}, {535,5073}, {572,4828}, {609,4591}, {646,4404}, {683,4320}, {720,4400}};
    l.mantle_max = 250;
    l.air_mantle_min = 50;
    l.air_mantle_max = 150;
    return s;
}
}  // namespace

TEST_CASE("jumps across a gap onto a ledge higher than a jump rises, if the game climbs it") {
    // Flying Waters' second climbing wall: a pillar 1.4 m up across a 1.5 m pit, whose bottom is 1.5 m
    // below the take-off: too high to climb from there, and above what a jump lands on.
    auto world = [](bool climbable) {
        TestWorld w;
        w.floors_at = [](double x, double) {
            if (x < 300) return std::vector<double>{0};
            if (x < 450) return std::vector<double>{-150};
            return std::vector<double>{140};
        };
        w.solids.push_back({450, -10000, -200, 10000, 10000, 140});
        w.climbable_at = [climbable](const P3&) { return climbable; };
        return w;
    };
    {
        TestWorld w = world(true);
        NavGrid g(this_game());
        Planner p;
        REQUIRE(plan(w, g, p, {10, 10, 0}, {700, 10, 140}) == PlanStatus::Found);
        const auto& r = p.route();
        CHECK(std::any_of(r.begin(), r.end(), [](const Waypoint& x) { return x.climb && (x.move == Move::Jump || x.move == Move::SprintJump); }));
    }
    {
        TestWorld w = world(false);
        NavGrid g(this_game());
        Planner p;
        CHECK(plan(w, g, p, {10, 10, 0}, {700, 10, 140}) != PlanStatus::Found);
    }
}

TEST_CASE("grabs a ledge a jump could land on, but falls short of") {
    // The way to the caged chest in the Ancient Sanctuary: a ledge 90 cm up, 2.5 m on, with little room
    // to run. The jump doesn't carry onto it, but the hands reach it.
    TestWorld w;
    w.floors_at = [](double x, double y) {
        if (x >= 0 && x < 100 && y >= -100 && y < 50) return std::vector<double>{0};
        if (x >= 0 && x < 100 && y >= 300 && y < 700) return std::vector<double>{90};
        return std::vector<double>{-400};
    };
    w.solids.push_back({0, -100, -400, 100, 50, 0});
    w.solids.push_back({0, 300, -400, 100, 700, 90});
    bool grabs = true;
    w.climbable_at = [&](const P3&) { return grabs; };
    {
        NavGrid g(this_game());
        Planner p;
        REQUIRE(plan(w, g, p, {60, 0, 0}, {60, 600, 90}) == PlanStatus::Found);
        const auto& r = p.route();
        CHECK(std::any_of(r.begin(), r.end(), [](const Waypoint& x) { return x.climb; }));
    }
    grabs = false;  // nothing to hold on to
    NavGrid g(this_game());
    Planner p;
    CHECK(plan(w, g, p, {60, 0, 0}, {60, 600, 90}) == PlanStatus::Partial);
}

TEST_CASE("with fall resets off, a drop of any height is taken") {
    TestWorld w;
    w.floors_at = [](double x, double) { return std::vector<double>{x < 500 ? 0.0 : -1500.0}; };
    {
        NavSettings s;
        s.limits.kill_fall = 0;  // not known: drops stay short
        NavGrid g(s);
        Planner p;
        CHECK(plan(w, g, p, {10, 10, 0}, {1010, 10, -1500}) == PlanStatus::Partial);
    }
    {
        NavSettings s;
        s.limits.kill_fall = 1000;
        s.limits.falls_reset = false;  // EnableKillDetection off
        NavGrid g(s);
        Planner p;
        REQUIRE(plan(w, g, p, {10, 10, 0}, {1010, 10, -1500}) == PlanStatus::Found);
        CHECK(has_move(p.route(), Move::Drop));
    }
}

// The shaft to the Chromatic Orphelins in Yellow Harvest: 62 m down, its rim too steep to stand on.
TEST_CASE("a deep shaft is dropped into where falls reset nobody, also past a rim that can't be stood on") {
    for (const double rim : {0.0, 150.0, 600.0}) {
        for (const bool resets : {false, true}) {
            CAPTURE(rim);
            CAPTURE(resets);
            TestWorld w;
            w.floors_at = [rim](double x, double) {
                return x < 500 ? std::vector<double>{0.0} : x < 500 + rim ? std::vector<double>{} : std::vector<double>{-6200.0};
            };
            NavSettings s;
            s.limits.kill_fall = resets ? 1800 : 0;
            s.limits.falls_reset = resets;
            NavGrid g(s);
            Planner p;
            const auto got = plan(w, g, p, {10, 10, 0}, {1510, 10, -6200});
            CHECK((got == PlanStatus::Found) == (!resets && rim < 600));
            if (got == PlanStatus::Found) CHECK(has_move(p.route(), Move::Drop));
        }
    }
}

TEST_CASE("a seam in the floor the body doesn't fit through is no shaft") {
    for (const double under : {6200.0, 2700.0, 600.0}) {  // the second a crack at Stone Wave Cliffs
        CAPTURE(under);
        TestWorld w;  // floor at 0 with one column open in it, the cave under it
        w.floors_at = [=](double x, double) { return std::vector<double>{x > 500 && x < 550 ? -under : 0.0}; };
        w.solids = {{-9000, -9000, -300, 505, 9000, -10}, {545, -9000, -300, 9000, 9000, -10}};
        NavSettings s;
        s.limits.kill_fall = 0;
        s.limits.falls_reset = false;
        NavGrid g(s);
        Planner p;
        CHECK(plan(w, g, p, {10, 10, 0}, {525, 10, -under}) != PlanStatus::Found);
        CHECK_FALSE(has_move(p.route(), Move::Drop));
    }
}

TEST_CASE("steps down off rubble it can stand on") {
    // The sill of the ruined house in Spring Meadows: lumps lower than a step at the edge, and no height to jump in.
    TestWorld w;
    w.floors_at = [](double x, double) { return std::vector<double>{x < 150 ? 0.0 : -90.0}; };
    w.solids = {{60, -9000, 15, 140, 9000, 40}, {-9000, -9000, 200, 9000, 9000, 300}};
    NavGrid g;
    Planner p;
    REQUIRE(plan(w, g, p, {10, 10, 0}, {525, 10, -90}) == PlanStatus::Found);
    CHECK(has_move(p.route(), Move::Drop));
    // Lumps higher than a step are a wall.
    w.solids[0].z1 = 80;
    NavGrid h;
    CHECK(plan(w, h, p, {10, 10, 0}, {525, 10, -90}) != PlanStatus::Found);
}

TEST_CASE("a rope answers from the nearest square its trigger reaches") {
    for (const double off : {104.0, 115.0}) {
        CAPTURE(off);
        TestWorld w;  // the rope's foot behind the wall's face, the ground above it out of reach any other way
        w.floors_at = [](double x, double) { return x < 150 ? std::vector<double>{0} : std::vector<double>{800}; };
        NavGrid g;
        Link l;
        l.from = {125 + off, 25, 100};
        l.to = {425, 25, 800};
        l.move = Move::Rope;
        l.radius = kRopeReach;
        g.set_links({l});
        Planner p;
        CHECK((plan(w, g, p, {25, 25, 0}, {625, 25, 800}) == PlanStatus::Found) == (off < kRopeReach));
    }
}

TEST_CASE("a survey stopped by its range rules out only what's well inside it") {
    TestWorld w;  // open ground everywhere: the survey stops at its range
    NavGrid g;
    Planner p;
    survey(w, g, p, {0, 0, 0}, 4000);
    CHECK_FALSE(p.exhausted());
    CHECK(p.rules_out({500, 0, 600}));    // 6 m up, 5 m off: nothing reaches it
    CHECK_FALSE(p.rules_out({3500, 0, 600}));  // near the range: a way round may leave it and come back
}

TEST_CASE("a sprint jump down onto a ledge 4.2 m off, edge to edge, is found") {
    // Flying Waters' columns to the rocks by the Intact Mine: about 1 m down, 4.2 m across; 5 m by the
    // cells' centres, and past what was looked at (the reach on level ground).
    TestWorld w;
    w.floors_at = [](double x, double) {
        if (x < 290) return std::vector<double>{0};
        if (x < 710) return std::vector<double>{-700};
        return std::vector<double>{-90};
    };
    NavGrid g(this_game());
    Planner p;
    REQUIRE(plan(w, g, p, {10, 10, 0}, {900, 10, -90}) == PlanStatus::Found);
    CHECK(has_move(p.route(), Move::SprintJump));
}

TEST_CASE("speeding up on the ground follows the game's curve") {
    const auto l = this_game().limits;
    CHECK(runup_for(l, 0) == doctest::Approx(0));
    CHECK(runup_for(l, 350) == doctest::Approx(350.0 * 350 / (2 * 2500)).epsilon(0.02));  // 24.5 cm at 2500
    const double full = runup_for(l, 720);
    CHECK(full > 250);
    CHECK(full < 320);
    CHECK(speed_after(l, full + 100) == doctest::Approx(720));
    CHECK(speed_after(l, runup_for(l, 530)) == doctest::Approx(530).epsilon(0.02));
    const auto v = jump_speed_for(l, 300, 0);
    REQUIRE(v);
    CHECK(*jump_reach(l, *v, 0) == doctest::Approx(300));
}

TEST_CASE("sprint-jumps from a column's top with the run-up there is, and says to back up for it") {
    // Flying Waters' columns by the Intact Mine: tops 2.7 m across, a 3.5 m gap, the next 1 m lower. A
    // fixed 2 m of run-up behind the take-off ruled every hop out; the top gives enough to reach about
    // 600 cm/s from standing, and the jump needs about 520.
    auto columns = [](double width) {
        TestWorld w;
        w.floors_at = [=](double x, double y) {
            if (std::fabs(y) > 200) return std::vector<double>{};
            if (x >= 0 && x < width) return std::vector<double>{0};
            if (x >= width + 350 && x < width + 350 + 270) return std::vector<double>{-100};
            return std::vector<double>{};
        };
        return w;
    };
    {
        TestWorld w = columns(270);
        NavGrid g(this_game());
        Planner p;
        REQUIRE(plan(w, g, p, {30, 10, 0}, {270 + 350 + 135, 10, -100}) == PlanStatus::Found);
        const auto& r = p.route();
        const auto j = std::find_if(r.begin(), r.end(), [](const Waypoint& x) { return x.move == Move::SprintJump; });
        REQUIRE(j != r.end());
        CHECK(j->runup > 50);  // back up, though not necessarily to the far edge
        CHECK(j->runup < 300);
    }
    {
        // A top 1 m across leaves too little room.
        TestWorld w = columns(100);
        NavGrid g(this_game());
        Planner p;
        CHECK(plan(w, g, p, {30, 10, 0}, {100 + 350 + 135, 10, -100}) != PlanStatus::Found);
    }
}

TEST_CASE("a gap at the limit of a sprint jump is caught by the arms, at any angle, and only when nothing else goes") {
    // Two bridges, the second 4.6 m off the first's end and out of line with the grid.
    TestWorld w;
    double gap = 460;
    w.floors_at = [&](double x, double y) -> std::vector<double> {
        const double a = 28 * std::numbers::pi / 180, u = x * std::cos(a) + y * std::sin(a), v = -x * std::sin(a) + y * std::cos(a);
        if (std::fabs(v) > 200) return {};
        return u > -900 && u < 0 ? std::vector<double>{0} : u > gap && u < gap + 900 ? std::vector<double>{0} : std::vector<double>{};
    };
    NavSettings s;
    s.limits.air_mantle_max = 150;
    auto route = [&](double reach) {
        s.limits.air_mantle_reach = reach;
        NavGrid g(s);
        Planner p;
        const double a = 28 * std::numbers::pi / 180;
        const auto st = plan(w, g, p, {-700 * std::cos(a), -700 * std::sin(a), 0}, {1000 * std::cos(a), 1000 * std::sin(a), 0});
        return std::pair{st, p.route()};
    };
    const auto [far, way] = route(70);
    CHECK((far == PlanStatus::Found));
    const auto j = std::find_if(way.begin(), way.end(), [](const Waypoint& p) { return p.move == Move::SprintJump; });
    REQUIRE(j != way.end());
    CHECK(j->climb);
    CHECK((route(0).first == PlanStatus::Partial));  // the arms' reach isn't known: not guessed at
    w.climbable_at = [](const P3&) { return false; };
    CHECK((route(70).first == PlanStatus::Partial));  // nothing to hold on to
    w.climbable_at = [](const P3&) { return true; };
    gap = 800;
    CHECK((route(70).first == PlanStatus::Partial));  // too far
}

TEST_CASE("a pillar's top near by is jumped to with a short run-up, onto its middle, not sprinted over") {
    // Stone Wave Cliffs: tops 1.2 m across, the first 2.8 m from the ledge and 60 cm lower. A full sprint, counting on
    // the arms, passed 1.7 m above it and fell 14 m.
    auto route = [](double size) {
        TestWorld w;
        w.floors_at = [=](double x, double y) -> std::vector<double> {
            if (x < 0) return {0};
            return x > 280 && x < 280 + size && std::fabs(y - 25) < size / 2 ? std::vector<double>{-60} : std::vector<double>{};
        };
        auto s = this_game();
        s.limits.air_mantle_reach = 70;
        NavGrid g(s);
        Planner p;
        const auto st = plan(w, g, p, {-500, 25, 0}, {325, 25, -60});
        return std::pair{st, p.route()};
    };
    const auto [st, r] = route(120);
    REQUIRE((st == PlanStatus::Found));
    const auto j = std::find_if(r.begin(), r.end(), [](const Waypoint& p) { return is_jump(p.move); });
    REQUIRE(j != r.end());
    CHECK_FALSE(j->climb);
    CHECK(j->runup < 120);
    const double lands = std::prev(j)->pos.x + j->middle;
    CHECK(lands > 320);
    CHECK(lands < 360);
    CHECK((route(30).first != PlanStatus::Found));  // no room to stop on it
}

TEST_CASE("from a pillar's top the way on is a level hop, not a jump down and climbs") {
    // The last pillar by Stone Wave Cliffs' chest: its rock is level with it 1.6 m off, with ledges 2.3 m down between.
    TestWorld w;
    w.floors_at = [](double x, double y) -> std::vector<double> {
        if (std::fabs(y - 25) > 60) return {};
        if (x > -60 && x < 60) return {0};
        if (x > 140 && x < 220) return {-230};  // too far out to step down onto
        return x >= 220 && x < 340 ? std::vector<double>{5} : std::vector<double>{};
    };
    auto s = this_game();
    s.limits.air_mantle_reach = 70;
    NavGrid g(s);
    Planner p;
    REQUIRE((plan(w, g, p, {-25, 25, 0}, {275, 25, 5}) == PlanStatus::Found));
    const auto& r = p.route();
    const auto j = std::find_if(r.begin(), r.end(), [](const Waypoint& q) { return is_jump(q.move); });
    REQUIRE(j != r.end());
    CHECK(j->middle > 0);
    CHECK(j->pos.z == doctest::Approx(5));
    CHECK_FALSE(has_move(r, Move::Mantle));
}

TEST_CASE("a second survey remembers the jumps at the limit, and forgets them where something changed") {
    // A ledge, a pillar to hop to, and ground past it; `far` is whether that ground is there.
    bool far = true;
    TestWorld w;
    w.floors_at = [&](double x, double y) -> std::vector<double> {
        if (y < -400 || y > 400) return {};
        if (x < 0) return {0};
        if (x > 280 && x < 400 && std::fabs(y - 25) < 60) return {-60};
        return far && x > 680 && x < 1500 ? std::vector<double>{-60} : std::vector<double>{};
    };
    auto s = this_game();
    s.limits.air_mantle_reach = 70;
    auto survey = [&](NavGrid& g) {
        PlanRequest r;
        r.start = {-500, 25, 0};
        r.survey = true;
        r.max_range = 2000;
        Planner p;
        p.start(g, r);
        const int before = w.total;
        while (p.run(w) == PlanStatus::Searching) {}
        const auto at = p.reached({1000, 25, -60}, 100, 50);
        return std::tuple{w.total - before, p.expansions(), at ? at->cost : -1.0};
    };
    NavGrid g(s);
    const auto [checks, places, cost] = survey(g);
    REQUIRE(cost > 0);
    const auto [checks2, places2, cost2] = survey(g);
    CHECK(checks2 * 10 < checks);
    CHECK(places2 == places);
    CHECK(cost2 == cost);

    // The far ground goes: only its columns are named, and the jumps onto it go with them.
    far = false;
    std::vector<uint64_t> gone;
    for (double x = 650; x <= 1550; x += 50) {
        for (double y = -425; y <= 425; y += 50) gone.push_back(g.column_at({x, y, 0}));
    }
    g.forget_columns(gone);
    CHECK(std::get<2>(survey(g)) < 0);
    // It loads again: the empty columns are asked again, and the jumps that failed over them too.
    far = true;
    g.forget_empty();
    CHECK(std::get<2>(survey(g)) == cost);
}

TEST_CASE("steering in the air brings a jump down on the middle of a small landing") {
    const auto l = this_game().limits;
    for (const double fps : {30.0, 60.0}) {
        for (const double v0 : {380.0, 460.0, 560.0}) {
            double x = 0, z = 0, v = v0, vz = 400, t = 0;
            const double dt = 1 / fps;
            while (vz > 0 || z > -60) {
                const auto p = air_push(335 - x, 0, v, 0, fall_time(l, vz, vz > 380 ? 0.2 - t : 0, -60 - z));
                v += p.x * kAirBrake * dt;
                x += v * dt;
                z += vz * dt;
                t += dt;
                if (t > 0.2) vz -= 2450 * dt;
            }
            CHECK(std::fabs(x - 335) < 30);
        }
    }
    CHECK((air_push(100, 0, 200, 0, 0.5).x == 0));  // coming down there already
}

TEST_CASE("a platform that goes to and fro is a link of its own") {
    CHECK(is_link_move(Move::Platform));
    CHECK((move_id(Move::Platform) == "platform"));
    CHECK(is_jump(Move::SprintJump));
    CHECK_FALSE(is_jump(Move::Mantle));
}

TEST_CASE("a column looked at far apart in height still finds the floor between, once") {
    TestWorld w;
    w.floors_at = [](double, double) { return std::vector<double>{100, 10000, 20000}; };
    NavGrid g(NavSettings{});
    auto has = [&](double ref) {
        const auto& f = g.column(w, 0, 0, ref);
        return std::find(f.begin(), f.end(), ref) != f.end();
    };
    CHECK(has(100));
    CHECK(has(20000));
    CHECK(has(10000));
    const int before = w.total;
    CHECK((has(100) && has(10000) && has(20000)));
    CHECK(w.total == before);
    CHECK(g.column(w, 0, 0, 10000).size() == 3);
}

TEST_CASE("a landing too short to stop on is fine when something stands behind it") {
    TestWorld w;
    w.climbable_at = [](const P3&) { return false; };
    w.floors_at = [](double x, double y) -> std::vector<double> {
        if (std::fabs(y) > 100) return {};
        return x < 0 || (x > 200 && x < 250) ? std::vector<double>{0} : std::vector<double>{};
    };
    auto route = [&] {
        NavGrid g(NavSettings{});
        Planner p;
        return plan(w, g, p, {-500, 25, 0}, {225, 25, 0});
    };
    CHECK((route() == PlanStatus::Partial));
    w.solids.push_back({265, -400, -100, 300, 400, 400});
    CHECK((route() == PlanStatus::Found));
}

TEST_CASE("a narrow ledge a run would go over is still climbed by a jump that only just gets there") {
    TestWorld w;
    w.climbable_at = [](const P3&) { return true; };
    double high = 70;
    const double depth = 100;
    w.floors_at = [&](double x, double y) -> std::vector<double> {
        if (std::fabs(y) > 100) return {};
        if (x < 0) return {0};
        return x > 250 && x < 250 + depth ? std::vector<double>{high} : std::vector<double>{};
    };
    NavSettings s;
    s.limits.air_mantle_max = 150;
    auto route = [&] {
        w.solids = {{250, -100, -500, 250 + depth, 100, high}};
        NavGrid g(s);
        Planner p;
        const auto st = plan(w, g, p, {-500, 25, 0}, {275, 25, high});
        return std::pair{st, !p.route().empty() && p.route().back().climb};
    };
    CHECK((route() == std::pair{PlanStatus::Found, true}));
    // Something at the ledge's foot: the hands get there higher up the arc.
    high = 140;
    CHECK((route() == std::pair{PlanStatus::Found, true}));
    auto with_foot = [&] {
        w.solids = {{250, -100, -500, 250 + depth, 100, high}, {205, -100, -500, 250, 100, 40}};
        NavGrid g(s);
        Planner p;
        return plan(w, g, p, {-500, 25, 0}, {275, 25, high});
    };
    CHECK((with_foot() == PlanStatus::Found));
}

// Esquie's Nest (log, 2026-12-27): fallen from a high path, the way back up began further off than the search looked, and
// it ended at the foot of the shelf the target was on.
TEST_CASE("a search that leaves ground out past its range says so, and a wider one finds the way back up") {
    TestWorld w;
    w.floors_at = [](double x, double y) {
        if (std::fabs(y) > 200 || x < -200 || x > 6000) return std::vector<double>{};
        return x < 5000 ? std::vector<double>{0, 1200} : std::vector<double>{0};
    };
    NavGrid g;
    Link up;
    up.from = {5500, 25, 0};
    up.to = {4500, 25, 1200};
    up.move = Move::Climb;
    g.set_links({up});
    const auto look = [&](double range, Planner& p) {
        PlanRequest r;
        r.start = {1000, 25, 0};
        r.set_target({25, 25, 1200});
        r.max_range = range;
        p.start(g, r);
        PlanStatus s;
        do s = p.run(w); while (s == PlanStatus::Searching);
        return s;
    };
    Planner near, wide;
    CHECK(look(3000, near) == PlanStatus::Partial);
    CHECK(near.clipped());
    CHECK(look(9000, wide) == PlanStatus::Found);
    CHECK_FALSE(wide.clipped());
    CHECK(has_move(wide.route(), Move::Climb));
}

// Riding Esquie (log, 2026-12-27): 50 cm squares for a body 5.6 m wide took most of a minute to look round the world map.
TEST_CASE("wide squares: the ground is followed from one to the next") {
    const auto look = [](TestWorld& w, double cell, P3 start, P3 goal, Planner& p) {
        NavSettings s;
        s.cell = cell;
        s.limits.can_jump = false;
        NavGrid g(s);
        PlanRequest r;
        r.start = start;
        r.set_target(goal);
        r.max_range = 6000;
        w.total = 0;
        p.start(g, r);
        PlanStatus st;
        do st = p.run(w); while (st == PlanStatus::Searching);
        return st;
    };
    Planner p;
    SUBCASE("up a slope that rises more than a step from square to square") {
        TestWorld w;
        w.floors_at = [](double x, double) { return std::vector<double>{std::clamp(x * 0.5, 0.0, 1000.0)}; };
        CHECK(look(w, 150, {-500, 25, 0}, {2500, 25, 1000}, p) == PlanStatus::Found);
    }
    SUBCASE("not up a ledge as high as such a slope, nor over a pit between two centres") {
        TestWorld w;
        w.floors_at = [](double x, double) { return std::vector<double>{x < 1000 ? 0.0 : 120.0}; };
        CHECK(look(w, 150, {0, 25, 0}, {2000, 25, 120}, p) != PlanStatus::Found);
        w.floors_at = [](double x, double) { return x > 1000 && x < 1040 ? std::vector<double>{} : std::vector<double>{0}; };
        CHECK(look(w, 150, {0, 25, 0}, {2000, 25, 0}, p) != PlanStatus::Found);
    }
    SUBCASE("round a wall, and with far fewer looks at the world") {
        TestWorld w;
        w.solids = {{1000, -1500, 0, 1040, 1500, 400}};
        REQUIRE(look(w, 50, {0, 25, 0}, {2000, 25, 0}, p) == PlanStatus::Found);
        const int small = w.total;
        REQUIRE(look(w, 150, {0, 25, 0}, {2000, 25, 0}, p) == PlanStatus::Found);
        CHECK(w.total * 3 < small);
        bool round = false;
        for (const auto& q : p.route()) round = round || std::fabs(q.pos.y) > 1500;
        CHECK(round);
    }
    SUBCASE("a start halfway up a slope, far from its square's middle") {
        TestWorld w;
        w.floors_at = [](double x, double) { return std::vector<double>{x * 0.8}; };
        CHECK(look(w, 150, {148, 2, 148 * 0.8}, {1500, 25, 1200}, p) == PlanStatus::Found);
        CHECK_FALSE(p.start_guessed());
    }
}

// The edge of a ridge on the world map (log, 2026-12-28): the search was over after one place.
TEST_CASE("wide squares: a loose start leaves a square whose middle is shut in") {
    TestWorld w;
    // A pen round the middle of the player's own square, who stands outside it.
    w.solids = {{30, 30, 0, 38, 120, 300}, {112, 30, 0, 120, 120, 300}, {30, 30, 0, 120, 38, 300}, {30, 112, 0, 120, 120, 300}};
    const auto look = [&](bool loose, bool survey, Planner& p) {
        static NavGrid g;
        NavSettings s;
        s.cell = 150;
        s.limits.can_jump = false;
        g = NavGrid(s);
        PlanRequest r;
        r.start = {5, 5, 0};
        r.set_target({2000, 75, 0});
        r.max_range = 4000;
        r.loose_start = loose;
        r.survey = survey;
        p.start(g, r);
        PlanStatus st;
        do st = p.run(w); while (st == PlanStatus::Searching);
        return st;
    };
    Planner p;
    CHECK(look(false, false, p) != PlanStatus::Found);
    CHECK(p.expansions() < 5);
    CHECK(look(true, false, p) == PlanStatus::Found);
    look(true, true, p);
    CHECK(p.reached({2000, 75, 0}, 150, 150));
    CHECK(p.way_to({2000, 75, 0}, 150, 150).size() > 5);
}

TEST_CASE("survey: the way it went to a place") {
    TestWorld w;
    w.floors_at = [](double x, double y) {
        return x >= 0 && x < 2000 && y >= 0 && y < 600 ? std::vector<double>{0} : std::vector<double>{};
    };
    NavGrid g;
    Planner p;
    REQUIRE(survey(w, g, p, {125, 325, 0}) == PlanStatus::Found);
    const auto way = p.way_to({1800, 300, 0}, 100, 100);
    REQUIRE(way.size() > 2);
    CHECK(flat_distance(way.front(), {125, 325, 0}) < 60);
    CHECK(flat_distance(way.back(), {1800, 300, 0}) <= 100);
    for (size_t i = 1; i < way.size(); ++i) CHECK(flat_distance(way[i - 1], way[i]) < 200);
    CHECK(p.way_to({3000, 300, 0}, 100, 100).empty());
}

// Yellow Harvest (log, 2026-12-28): the checked steps were all thrown away at a limit, and a route planned again in 1 s took 27 s.
TEST_CASE("checked steps past the limit: the far ones go, the near ones stay") {
    TestWorld w;
    NavSettings s;
    s.max_edges = 6000;
    NavGrid g(s);
    const auto look = [&](P3 start, P3 goal) {
        PlanRequest r;
        r.start = start;
        r.set_target(goal);
        Planner p;
        p.start(g, r);
        PlanStatus st;
        do st = p.run(w); while (st == PlanStatus::Searching);
        return st;
    };
    REQUIRE(look({0, 0, 0}, {1500, 0, 0}) == PlanStatus::Found);
    REQUIRE(g.edge_count() > 0);
    // Ground far from the player, until the limit has been passed many times over.
    const auto far_key = [&](int i) { return node_key(1000 + i % 300, i / 300, 0); };
    const size_t before = g.edge_count();
    for (int i = 0; i < 30000; ++i) g.set_edge(far_key(i), far_key(i + 1), 0, true);
    CHECK(g.edge_count() <= s.max_edges + 1);
    CHECK(g.edge_count() > before);
    w.total = 0;
    REQUIRE(look({0, 0, 0}, {1500, 0, 0}) == PlanStatus::Found);
    const int again = w.total;
    NavGrid fresh(s);
    g = fresh;
    w.total = 0;
    REQUIRE(look({0, 0, 0}, {1500, 0, 0}) == PlanStatus::Found);
    CHECK(again * 5 < w.total);
}

// Yellow Harvest (log, 2026-12-28): "drop down, about 2 metres", and the player fell 8, three times over: the ledges
// under the edge are a metre or so wide.
TEST_CASE("a drop onto a ledge too short to land on at the usual pace goes on down") {
    MoveLimits l;
    l.gravity = 2450;
    l.run_speed = 350;
    const auto drop = [](double x, double y, double z, double h) {
        Waypoint w{{x, y, z}, Move::Drop};
        w.drop = h;
        return w;
    };
    std::vector<Waypoint> r{{{36125, -25275, 1352}}, {{36325, -25225, 1291}}, drop(36375, -25175, 1044, 247), {{36425, -25125, 1017}},
                            {{36375, -25075, 975}}, drop(36425, -25025, 735, 240), drop(36475, -24975, 549, 186), {{36575, -24925, 492}},
                            {{36675, -24875, 422}}, drop(36725, -24825, 226, 196)};
    CHECK(run_off(r, 2, l, 50) == doctest::Approx(742));  // fell 795, 797, and 313 + 645
    CHECK(run_off(r, 9, l, 50) == doctest::Approx(196));  // the last one: only what it is
    CHECK(run_off(r, 1, l, 50) == 0);                     // not a drop
    // Room to land: the next edge is 6 m on.
    std::vector<Waypoint> wide{{{0, 0, 500}}, drop(50, 0, 250, 250), {{600, 0, 250}}, drop(650, 0, 0, 250)};
    CHECK(run_off(wide, 1, l, 50) == doctest::Approx(250));
    // The next edge is back the other way: not where a run off this one goes.
    std::vector<Waypoint> back{{{0, 0, 500}}, drop(50, 0, 250, 250), {{-100, 0, 250}}, drop(-150, 0, 0, 250)};
    CHECK(run_off(back, 1, l, 50) == doctest::Approx(250));
}

// Yellow Harvest (log, 2026-12-28): guide pointed from beside its route through rocks to a point on it.
TEST_CASE("guide's straight way: not through a wall, up a high step or over a hole") {
    struct Land final : WorldOracle {
        double wall = 1e9, step_at = 1e9, step = 0, hole = 1e9;
        std::vector<Floor> floors(double, double, double, double) override { return {}; }
        std::optional<double> ground(double x, double, double top, double bottom) override {
            if (x > hole && x < hole + 100) return std::nullopt;
            const double z = x >= step_at ? step : 0;
            return z <= top && z >= bottom ? std::optional(z) : std::nullopt;
        }
        bool clear(const P3&, const P3&) override { return true; }
        bool sweep(const P3& a, const P3& b, double r, double) override { return !(std::min(a.x, b.x) - r < wall && std::max(a.x, b.x) + r > wall); }
        bool climbable(const P3&, const P3&) override { return false; }
        bool out_of_time() override { return false; }
    };
    const MoveLimits l;
    Land open;
    CHECK(straight_way(open, l, {0, 0, 0}, {500, 0, 0}));
    Land wall;
    wall.wall = 250;
    CHECK_FALSE(straight_way(wall, l, {0, 0, 0}, {500, 0, 0}));
    CHECK(straight_way(wall, l, {0, 0, 0}, {150, 0, 0}));
    Land low, high, hole;
    low.step_at = high.step_at = 200;
    low.step = l.step_height - 10;
    high.step = l.step_height + 10;
    hole.hole = 200;
    CHECK(straight_way(low, l, {0, 0, 0}, {500, 0, low.step}));
    CHECK_FALSE(straight_way(high, l, {0, 0, 0}, {500, 0, high.step}));
    CHECK_FALSE(straight_way(hole, l, {0, 0, 0}, {500, 0, 0}));
}

TEST_CASE("taking up a route again ahead: at a walking point, with enough of it left") {
    std::vector<Waypoint> r{{{0, 0, 0}}, {{1000, 0, 0}}, {{1600, 0, 0}, Move::Jump}, {{1800, 0, 0}}, {{4000, 0, 0}}};
    CHECK(rejoin_at(r, 1, {0, 0, 0}, 1500, 1000) == std::optional<size_t>(3));  // not the jump's landing
    CHECK(rejoin_at(r, 1, {0, 0, 0}, 900, 1000) == std::optional<size_t>(1));
    CHECK_FALSE(rejoin_at(r, 1, {0, 0, 0}, 3000, 1000));                        // only its end is that far on
    CHECK_FALSE(rejoin_at(r, 5, {0, 0, 0}, 100, 100));
    CHECK_FALSE(rejoin_at({}, 0, {0, 0, 0}, 100, 100));
}

TEST_CASE("ledge guard: which movement keys it holds back") {
    const e33::core::MoveKey w{'W', 0, 1}, a{'A', -1, 0}, s{'S', 0, -1}, d{'D', 1, 0}, unknown{'Q', 0, 0};
    // Straight at the edge: only that key, so going along it or back still works.
    CHECK(e33::core::pushes_along(w, 0, 1));
    CHECK_FALSE(e33::core::pushes_along(a, 0, 1));
    CHECK_FALSE(e33::core::pushes_along(d, 0, 1));
    CHECK_FALSE(e33::core::pushes_along(s, 0, 1));
    // Slantwise: both that make it up.
    CHECK(e33::core::pushes_along(w, 0.707f, 0.707f));
    CHECK(e33::core::pushes_along(d, 0.707f, 0.707f));
    CHECK_FALSE(e33::core::pushes_along(a, 0.707f, 0.707f));
    CHECK_FALSE(e33::core::pushes_along(unknown, 0, 1));
}
