#include <doctest/doctest.h>

#include <cmath>
#include <functional>

#include "core/places.h"
#include "core/strings.h"
#include "core/ways.h"

using namespace e33::core;

namespace {

// Flat or stepped ground given as "what height is the floor at (x, y), if any", metres.
struct Ground : WorldOracle {
    std::function<bool(double, double)> open;
    std::function<double(double, double)> height = [](double, double) { return 0.0; };
    std::vector<Floor> floors(double x, double y, double, double) override {
        if (!open(x / 100, y / 100)) return {};
        return {{height(x / 100, y / 100) * 100}};
    }
    bool clear(const P3&, const P3&) override { return true; }
    bool sweep(const P3&, const P3&, double, double) override { return true; }
    bool climbable(const P3&, const P3&) override { return false; }
    bool out_of_time() override { return false; }
};

bool in(double x, double y, double x0, double y0, double x1, double y1) { return x >= x0 && x < x1 && y >= y0 && y < y1; }

std::vector<Way> ways(Ground& g, std::function<bool(const P3&)> visible = [](const P3&) { return true; }) {
    NavGrid grid;
    PlanRequest r;
    r.start = {25, 25, g.height(0, 0) * 100};
    r.survey = true;
    r.ground_only = true;
    r.max_range = 3500;
    r.max_cost = 3600;
    Planner p;
    p.start(grid, r);
    p.run(g);
    std::vector<std::pair<int, int>> joined;
    const auto spots = p.spots(joined);
    return find_ways(spots, joined, {}, visible);
}

// Whether one of them lies within 30 degrees of a direction (0: +x, 90: +y).
bool towards(const std::vector<Way>& w, double yaw) {
    for (const auto& a : w) {
        double d = std::atan2(a.mouth.y - 25, a.mouth.x - 25) * 57.29578 - yaw;
        while (d > 180) d -= 360;
        while (d < -180) d += 360;
        if (std::fabs(d) < 30) return true;
    }
    return false;
}

}  // namespace

TEST_CASE("ways: a corridor has two") {
    Ground g;
    g.open = [](double, double y) { return std::fabs(y) < 2; };
    const auto w = ways(g);
    CHECK(w.size() == 2);
    CHECK(towards(w, 0));
    CHECK(towards(w, 180));
    CHECK(w[0].width == doctest::Approx(4).epsilon(0.3));
}

TEST_CASE("ways: a T-junction has three, a crossroads four") {
    Ground g;
    g.open = [](double x, double y) { return std::fabs(y) < 2 || (std::fabs(x) < 2 && y > 0); };
    auto w = ways(g);
    CHECK(w.size() == 3);
    CHECK(towards(w, 90));
    CHECK_FALSE(towards(w, -90));
    g.open = [](double x, double y) { return std::fabs(y) < 2 || std::fabs(x) < 2; };
    CHECK(ways(g).size() == 4);
}

TEST_CASE("ways: a pillar in a corridor or a field isn't a fork") {
    Ground g;
    g.open = [](double x, double y) { return std::fabs(y) < 4 && std::hypot(x - 8, y) > 2; };
    CHECK(ways(g).size() == 2);
    g.open = [](double x, double y) { return std::hypot(x - 8, y) > 2; };
    CHECK(ways(g).size() == 1);
}

TEST_CASE("ways: a niche isn't one, a short side passage is") {
    Ground g;
    g.open = [](double x, double y) { return std::fabs(y) < 2 || in(x, y, -1, 0, 1, 5); };
    CHECK(ways(g).size() == 2);
    g.open = [](double x, double y) { return std::fabs(y) < 2 || in(x, y, -1, 0, 1, 12); };
    const auto w = ways(g);
    CHECK(w.size() == 3);
    CHECK(towards(w, 90));
}

TEST_CASE("ways: a room's exits, not its corners, and only those in sight") {
    Ground g;
    g.open = [](double x, double y) {
        return in(x, y, -10, -10, 10, 10) || in(x, y, 10, -1, 60, 1) || in(x, y, -1, 10, 1, 60) || in(x, y, -60, 6, -10, 8);
    };
    const auto w = ways(g);
    CHECK(w.size() == 3);
    CHECK(towards(w, 0));
    CHECK(towards(w, 90));
    CHECK(towards(w, 145));
    CHECK(ways(g, [](const P3& p) { return p.x > -500; }).size() == 2);
}

TEST_CASE("ways: a dead end has the way back") {
    Ground g;
    g.open = [](double x, double y) { return std::fabs(y) < 2 && x < 3; };
    const auto w = ways(g);
    CHECK(w.size() == 1);
    CHECK(towards(w, 180));
}

TEST_CASE("ways: stairs up and a drop down") {
    Ground g;
    g.open = [](double, double y) { return std::fabs(y) < 2; };
    // Up a flight ahead; behind, off a ledge 3 m high.
    g.height = [](double x, double) { return x > 4 ? std::min(4.0, (x - 4) * 0.5) : x < -4 ? -3.0 : 0.0; };
    const auto w = ways(g);
    REQUIRE(w.size() == 2);
    const Way& up = w[0].mouth.x > 0 ? w[0] : w[1];
    const Way& down = w[0].mouth.x > 0 ? w[1] : w[0];
    CHECK(up.rise > 80);
    CHECK(up.drop == 0);
    CHECK(down.rise < -200);
}

TEST_CASE("ways: two that meet again further on are two") {
    Ground g;
    // A ring 30 m across, stood on.
    g.open = [](double x, double y) { const double r = std::hypot(x - 15, y); return r > 13.5 && r < 16.5; };
    CHECK(ways(g).size() == 2);
}

TEST_CASE("ways: a gap one body wide is one, if it leads somewhere") {
    Ground g;
    g.open = [](double x, double y) { return in(x, y, -12, -12, 12, 12) || in(x, y, 12, 0, 60, 0.5) || in(x, y, -60, -2, -12, 2); };
    const auto w = ways(g);
    CHECK(w.size() == 2);
    CHECK(towards(w, 0));
}

TEST_CASE("ways: rocks in a field leave no ways behind them") {
    Ground g;
    g.open = [](double x, double y) { return std::hypot(x - 9, y) > 4 && std::hypot(x - 14, y - 7) > 3 && std::hypot(x + 6, y + 12) > 5; };
    CHECK(ways(g).size() == 1);
}

TEST_CASE("ways: how one is said") {
    Way w;
    w.width = 5;
    CHECK(describe_way(w, {"ahead"}) == "ahead");
    w.width = 9;
    CHECK(describe_way(w, {"ahead"}) == "ahead, wide");
    w.width = 1;
    w.rise = 200;
    CHECK(describe_way(w, {.direction = "left", .walked = true}) == "left, narrow, going up, walked");
    w.rise = -400;
    CHECK(describe_way(w, {.direction = "right", .low = true}) == "right, low, going down");
    w.drop = 250;
    CHECK(describe_way(w, {.direction = "behind", .walked = true, .came_from = true}) == "behind, narrow, down a ledge, where you came from");
    CHECK(e33::strings::ways_on({"ahead, wide", "left"}) == "Ways on: ahead, wide; left");
    CHECK(e33::strings::ways_on({}).empty());
    CHECK(e33::strings::sentences({"Ancient Sanctuary", "", "Ways on: left"}) == "Ancient Sanctuary. Ways on: left");
}

TEST_CASE("forks: told once, and again after going away") {
    ForkWatch f;
    std::vector<Way> two(2), three(3);
    for (Way& w : three) w.distance = 10;
    CHECK_FALSE(f.reached({0, 0, 0}, two));
    CHECK(f.reached({0, 0, 0}, three));
    CHECK_FALSE(f.reached({300, 0, 0}, three));
    CHECK_FALSE(f.reached({1400, 0, 0}, three));
    CHECK(f.reached({1600, 0, 0}, three));  // another fork
    CHECK_FALSE(f.reached({300, 0, 0}, three));
    CHECK_FALSE(f.reached({6000, 0, 0}, two));
    CHECK(f.reached({0, 0, 0}, three));
    three[1].distance = 24;  // not there yet
    f.reset();
    CHECK_FALSE(f.reached({0, 0, 0}, three));
}

TEST_CASE("places: near another one, with a margin") {
    NearestPlace n;
    CHECK(n.update({}).empty());
    CHECK(n.update({{"Entrance", 6000}}).empty());  // the first isn't news
    CHECK(n.current() == "Entrance");
    CHECK(n.update({{"Entrance", 6000}, {"Maze", 5000}}).empty());  // not by enough
    CHECK(n.update({{"Entrance", 7000}, {"Maze", 5000}}) == "Maze");
    CHECK(n.update({{"Entrance", 7000}, {"Maze", 5000}}).empty());
    CHECK(n.update({{"Entrance", 5000}, {"Maze", 6000}}).empty());  // turning back a little
    CHECK(n.update({{"Entrance", 4000}, {"Maze", 6000}}) == "Entrance");
    CHECK(n.update({{"Entrance", 20000}, {"Maze", 12000}}).empty());  // nearer, but not near
    CHECK(n.update({{"Entrance", 21000}, {"Maze", 9000}}) == "Maze");
    CHECK(n.update({{"Maze", 9000}, {"Alley", 200}}).empty());  // standing at the flag, just used
    CHECK(n.current() == "Alley");
}

TEST_CASE("an exit is looked for above its foot too") {
    const auto tall = exit_sight_heights(9400, 9797);  // Flying Waters' entrance
    REQUIRE(tall.size() == 3);
    CHECK(tall[0] == 9400);
    CHECK(tall[1] == 9550);
    CHECK(tall[2] == 9797);
    CHECK(exit_sight_heights(0, 100).size() == 2);
    CHECK(exit_sight_heights(0, 0).size() == 1);  // no box known
}

TEST_CASE("an exit is used by arriving in front of it or going into it") {
    CHECK(exit_used(1260, 160, 397, 397, true));         // Flying Waters, 2026-12-30
    CHECK(exit_used(1260, -160, 397, 397, true));
    CHECK_FALSE(exit_used(1260, 160, 397, 397, false));  // later, it has to be seen
    CHECK_FALSE(exit_used(2500, 0, 397, 397, true));     // arrived elsewhere
    CHECK_FALSE(exit_used(500, 1500, 397, 397, true));   // on another floor
    CHECK(exit_used(600, 0, 397, 397, false));           // going in
}
