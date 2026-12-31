#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <ostream>
#include <string_view>

#include "core/navgrid.h"
#include "core/ready_map.h"

using namespace e33::core;

namespace {

// Ground with a pit across it, a ledge past that, and walls that can be put up and taken down. Counts what it's asked.
struct Level final : WorldOracle {
    struct Wall {
        double x0, y0, x1, y1;
    };
    std::vector<Wall> walls;
    int asked = 0;
    bool rough = false;  // blocks of all heights instead, some sloping, with holes and a widening gap between

    double height(double x, double y) const {
        if (std::fabs(y) > 1500 || x < -1000 || x > 3000) return -1e9;
        if (rough && std::hypot(x, y) > 150) {
            if (x > 1000 && x < 1550 + y * 0.12) return -1e9;  // 3.7 to 7.3 m: only the longest jumps cross it
            if (std::fabs(x - 1000) < 400) return 0;
            const int i = static_cast<int>(std::floor(x / 170)), j = static_cast<int>(std::floor(y / 170));
            const uint32_t h = (static_cast<uint32_t>(i + 100) * 73856093u ^ static_cast<uint32_t>(j + 100) * 19349663u) * 2654435761u >> 16;
            if (h % 11 == 0) return -1e9;
            return static_cast<double>(h % 7 * 13 + h / 7 % 5 * 47 + (h / 35 % 13 == 0 ? 160 : 0)) + (h / 455 % 3 == 0 ? (x - i * 170.0) * 0.45 : 0);
        }
        if (x > 1000 && x < 1220) return -1e9;       // a gap to jump
        if (x >= 1800 && y > 0) return 120;          // a ledge to climb
        return 0;
    }
    bool blocked(const P3& a, const P3& b, double r) const {
        const int n = static_cast<int>(std::hypot(b.x - a.x, b.y - a.y) / 10) + 1;
        for (int i = 0; i <= n; ++i) {
            const double t = static_cast<double>(i) / n, x = a.x + (b.x - a.x) * t, y = a.y + (b.y - a.y) * t, z = a.z + (b.z - a.z) * t;
            if (z > 0 && z < height(x, y)) return true;
            for (const auto& w : walls) {
                if (z > 0 && z < 400 && x > w.x0 - r && x < w.x1 + r && y > w.y0 - r && y < w.y1 + r) return true;
            }
        }
        return false;
    }
    std::vector<Floor> floors(double x, double y, double top, double bottom) override {
        ++asked;
        const double z = height(x, y);
        if (z > top || z < bottom || blocked({x, y, z + 90}, {x, y, z + 90}, 32)) return {};
        return {{z}};
    }
    std::optional<double> ground(double x, double y, double top, double bottom) override {
        if (!rough) return WorldOracle::ground(x, y, top, bottom);
        const double z = height(x, y);
        return ++asked, z > top || z < bottom ? std::nullopt : std::optional(z);
    }
    bool clear(const P3& a, const P3& b) override { return ++asked, !blocked(a, b, 0); }
    bool sweep(const P3& a, const P3& b, double r, double) override { return ++asked, !blocked(a, b, r); }
    bool climbable(const P3&, const P3&) override { return ++asked, true; }
    bool out_of_time() override { return false; }
};

NavSettings settings() {
    NavSettings s;
    s.limits.falls_reset = false;
    s.limits.kill_fall = 0;
    return s;
}

PlanRequest everywhere() {
    PlanRequest r;
    r.survey = true;
    r.max_range = 1e5;
    return r;
}

struct Seen {
    size_t places;
    double cost;
    bool there;
};
Seen survey(NavGrid& g, Level& l, const P3& to) {
    Planner p;
    auto q = everywhere();
    if (l.rough) q.last_resorts = 1000000;
    p.start(g, q);
    REQUIRE(p.run(l) == PlanStatus::Found);
    const auto r = p.reached(to, 60, 60);
    return {p.expansions(), r ? r->cost : -1, r.has_value()};
}

// As the tool makes one: over the ground once, and again to write down what else that asks.
ReadyMap make(Level l) {
    NavGrid g(settings());
    survey(g, l, {});
    g.note_facts(true);
    survey(g, l, {});
    ReadyMap m;
    m.level = "Test";
    m.limits = settings().limits;
    g.fill(m);
    m.settle();
    return m;
}

const P3 kLedge{2525, 525, 120}, kFlat{2525, -725, 0};

}  // namespace

TEST_CASE("ready map: under the live one, the same places and ways with nothing asked of the game") {
    Level l;
    NavGrid fresh(settings());
    const Seen want = survey(fresh, l, kLedge);
    REQUIRE(want.there);
    const auto packed = make(l).pack();
    const auto m = ReadyMap::read(packed);
    REQUIRE(m);
    CHECK(m->level == "Test");
    CHECK(m->pack() == packed);
    NavGrid g(settings());
    g.set_ready(&*m);
    l.asked = 0;
    const Seen got = survey(g, l, kLedge);
    CHECK(got.places == want.places);
    CHECK(got.cost == doctest::Approx(want.cost).epsilon(1e-4));
    CHECK(l.asked == 0);
}

TEST_CASE("ready map: held to a walk, the ground is known and the jumps are worked out for that speed") {
    Level l;
    auto slow = settings();
    slow.limits.run_speed = 175;
    slow.limits.sprint_speed = 200;  // so the gap is only jumped at the speed the map was made for
    NavGrid fresh(slow);
    const Seen want = survey(fresh, l, kLedge);
    const int all = l.asked;
    auto m = make(l);
    m.limits.sprint_speed = 200;
    NavGrid g(slow);
    g.set_ready(&m);
    l.asked = 0;
    const Seen got = survey(g, l, kLedge);
    CHECK(got.there == want.there);
    CHECK(got.places == want.places);
    CHECK(l.asked < all / 2);
}

TEST_CASE("ready map: something new or gone gives what a fresh map would, once that ground is forgotten") {
    Level open, shut;
    shut.walls.push_back({1500, -1600, 1540, 1600});  // right across
    const auto columns = [](const NavGrid& g) {
        std::vector<uint64_t> c;
        for (double x = 1425; x < 1650; x += 50) {
            for (double y = -1625; y < 1650; y += 50) c.push_back(g.column_at({x, y, 0}));
        }
        return c;
    };
    for (const bool closing : {true, false}) {
        CAPTURE(closing);
        const Level& before = closing ? open : shut;
        Level now = closing ? shut : open;
        NavGrid fresh(settings());
        const Seen want = survey(fresh, now, kFlat);
        CHECK(want.there == !closing);
        const ReadyMap m = make(before);
        NavGrid g(settings());
        g.set_ready(&m);
        CHECK(survey(g, now, kFlat).there == closing);  // as it was made
        g.forget_columns(columns(g));
        const Seen got = survey(g, now, kFlat);
        CHECK(got.there == want.there);
        CHECK(got.places == want.places);
        CHECK(got.cost == doctest::Approx(want.cost).epsilon(1e-4));
        CHECK_FALSE(g.made(g.column_at({1525, 25, 0})));
        CHECK(g.made(g.column_at({25, 25, 0})));
        // Taken away or cleared: nothing of it is left.
        g.set_ready(nullptr);
        CHECK(survey(g, now, kFlat).places == want.places);
    }
}

TEST_CASE("ready map: a damaged file is turned away, whatever is wrong with it") {
    const std::string good = make({}).pack();
    REQUIRE(ReadyMap::read(good));
    CHECK_FALSE(ReadyMap::read(""));
    CHECK_FALSE(ReadyMap::read("PAMAP000" + good.substr(8)));
    for (size_t n = 0; n < good.size(); n += good.size() / 97 + 1) CHECK_FALSE(ReadyMap::read(std::string_view(good).substr(0, n)));
    for (size_t at = 8; at < good.size(); at += good.size() / 211 + 1) {  // must not crash; what it reads may be anything
        std::string bad = good;
        for (size_t i = at; i < std::min(at + 4, bad.size()); ++i) bad[i] = '\xff';
        (void)ReadyMap::read(bad);
    }
}

TEST_CASE("ready map: the rules it was made under") {
    Level l;
    l.rough = true;
    ReadyMap m = make(l);
    CHECK(m.rules == kMapRules);
    CHECK(m.edge_count() > 10000);
    CHECK(m.try_count() > 100);
    m.rules = kMapRules + 1;
    const auto other = ReadyMap::read(m.pack());
    REQUIRE(other);
    CHECK(other->rules == kMapRules + 1);
    // The same level gives the same map. If this fails and the file format is as it was, the rules changed: maps already made
    // are out of date. Raise kMapRules (ready_map.h), put the new sum here, and make the maps again.
    m.rules = 0;
    uint64_t sum;
    std::memcpy(&sum, m.pack().data() + 8, 8);
    CHECK(sum == 14698023548309208113u);
}

TEST_CASE("ready map: whom it was made for, and names") {
    ReadyMap m;
    m.limits = settings().limits;
    MoveLimits l = m.limits;
    CHECK(m.fits(l));
    l.run_speed *= 1.01;
    CHECK(m.fits(l));
    CHECK(m.same_speed(l));
    l.run_speed = 175;  // held to a walk as Flying Waters started (2026-12-29): the map was turned away for the whole visit
    CHECK(m.fits(l));
    CHECK_FALSE(m.same_speed(l));
    l.capsule_radius *= 1.1;
    CHECK_FALSE(m.fits(l));
    CHECK(thing_id("Rock_1", "Mesh0") == thing_id("rock_1", "mesh0"));
    CHECK(thing_id("Rock_1", "Mesh0") != thing_id("Rock_", "1Mesh0"));
    CHECK(ReadyMap::patch_xy(ReadyMap::patch_at(-1, 1601)) == std::pair{-1, 1});
}

TEST_CASE("ready map: ways the game has unloaded, and the empty edges") {
    ReadyMap m = make({});
    m.ways.push_back({"BP_GPE_Rope_C_1", Move::Rope, {1, 2, 3}, {4, 5, 600}, 100, true});
    m.ways.push_back({"BP_GrapplePoint_C_2", Move::Grapple, {-1, 2, 3}, {4, -5, 6}, 438, false});
    m.bare = {-5020, 2010};
    m.add_border(NavGrid(settings()).column_at({-300, 75, 0}), 340.4);
    m.add_border(NavGrid(settings()).column_at({-300, 75, 0}), -200);
    m.add_border(NavGrid(settings()).column_at({100, 0, 0}), 120);
    m.settle();
    const auto r = ReadyMap::read(m.pack());
    REQUIRE(r);
    REQUIRE(r->ways.size() == 2);
    CHECK(r->ways[0].actor == "BP_GPE_Rope_C_1");
    CHECK(r->ways[0].move == Move::Rope);
    CHECK(r->ways[0].to.z == 600);
    CHECK(r->ways[0].unsure);
    CHECK(r->ways[1].radius == 438);
    CHECK_FALSE(r->ways[1].unsure);
    NavGrid g(settings());
    const uint64_t known = g.column_at({0, 0, 0}), unknown = g.column_at({900000, 0, 0});
    CHECK(r->left_out(unknown, -5020.4));
    CHECK(r->left_out(unknown, 2010));
    CHECK(r->left_out(g.column_at({-300, 75, 0}), 340));  // where it ends though the ground goes on
    CHECK(r->left_out(g.column_at({-300, 75, 0}), -200));
    CHECK_FALSE(r->left_out(g.column_at({-300, 75, 0}), 100));
    CHECK_FALSE(r->left_out(g.column_at({-250, 75, 0}), 340));
    CHECK_FALSE(r->left_out(unknown, -5000));  // ground of its own out there: looked at
    CHECK_FALSE(r->left_out(known, -5020));
    CHECK_FALSE(make({}).left_out(unknown, 0));
}

TEST_CASE("a rope that may be rolled up is only taken when other ways are far longer") {
    Level l;
    const auto cost = [&](bool unsure) {
        NavGrid g(settings());
        Link a;
        a.from = {0, 0, 0}, a.to = {900, 1200, 0}, a.move = Move::Rope, a.unsure = unsure;
        g.set_links({a});
        return survey(g, l, {900, 1200, 0}).cost;
    };
    const double walked = std::hypot(900.0, 1200.0);
    CHECK(cost(true) >= walked * 0.95);
    CHECK(cost(true) < 10000);  // walked, not the rope
}

TEST_CASE("Ready map: a level the story rebuilds has one for each state") {
    const auto state_of = [](std::string_view level, std::vector<std::string_view> on) {
        const auto* s = map_state(level, [&](std::string_view l) { return std::find(on.begin(), on.end(), l) != on.end(); });
        return s ? s->name : std::string_view("none");
    };
    const auto state = [&](std::vector<std::string_view> on) { return state_of("Level_Lumiere_Main_V2", std::move(on)); };
    CHECK(map_by_state("Level_Lumiere_Main_V2"));
    CHECK_FALSE(map_by_state("Level_SeaCliff_Main_V2"));
    CHECK(state({"DL_Lumiere_Act01_00SetDressing", "DL_Lumiere_ACT01_NPCs_WalkInLumiere"}) == "act1");         // by day
    CHECK(state({"DL_Lumiere_Act01_00SetDressing", "DL_Lumiere_Act01_ExpFestival_SetDressing"}) == "act1");    // the festival
    CHECK(state({"DL_Lumiere_Act01_00SetDressing", "DL_Lumiere_Act03_00SetDressing", "DL_Lumiere_ACT03_OperaBroken"}) == "none");
    CHECK(state({"DL_Lumiere_Act01_00SetDressing", "DL_Lumiere_ACT03_OperaClean"}) == "none");
    CHECK(state({"DL_Lumiere_LumiereQuests"}) == "none");  // nothing switched on yet
    CHECK(state({}) == "none");
    CHECK(state({"DL_Lumiere_Act01_00SetDressing", "DL_Lumiere_Act03_00SetDressing", "DL_Lumiere_ACT03_Enemies", "DL_Lumiere_ACT03_OperaBroken"}) == "act3");
    CHECK(state({"DL_Lumiere_Act01_00SetDressing", "DL_Lumiere_Act03_00SetDressing", "DL_Lumiere_ACT03_Enemies", "DL_Lumiere_ACT03_OperaClean"}) == "act3");
    CHECK(state_of("Manor_Main_WP", {"DL_Manor_ToDeactivateInEpilogueAct3", "DL_Manor_CuratorTuto"}) == "normal");
    CHECK(state_of("Manor_Main_WP", {"DL_Manor_ToActivateInEpilogueAct3"}) == "epilogue");
    CHECK(state_of("Level_GestralBeach_Day", {"DL_GestralWipeout"}) == "wipeout");
    CHECK(state_of("Level_GestralBeach_Day", {"DL_GestralRace"}) == "race");
    CHECK(state_of("Level_GestralBeach_Day", {"DL_GestralVolleyBall_V2"}) == "none");
    CHECK_FALSE(map_by_state("Level_OldLumiere_Main"));  // one map for all of its states
}
