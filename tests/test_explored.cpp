#include <doctest/doctest.h>

#include <cmath>
#include <functional>

#include "core/explored.h"

using namespace e33::core;

namespace {

// Flat ground wherever `floor` gives a height, walked over square by square from the start.
Explored::Look ground(const std::function<std::optional<double>(double, double)>& floor, double size = 6000) {
    Explored::Look l;
    const int n = static_cast<int>(size / 50);
    for (int x = -n; x < n; ++x) {
        for (int y = -n; y < n; ++y) {
            const P3 at{x * 50 + 25.0, y * 50 + 25.0, 0};
            const auto z = floor(at.x, at.y);
            if (!z) continue;
            Planner::Ground g;
            g.key = node_key(x, y, *z);
            g.at = {at.x, at.y, *z};
            g.ix = x;
            g.iy = y;
            g.done = true;
            l.ground.push_back(g);
        }
    }
    return l;
}

// A corridor 3 m wide along x, from x = 0.
std::optional<double> corridor(double x, double y, double length) {
    return x > 0 && x < length && std::fabs(y) < 150 ? std::optional(0.0) : std::nullopt;
}

void walk(Explored& e, P3 from, P3 to) {
    const int n = static_cast<int>(std::hypot(to.x - from.x, to.y - from.y) / 25) + 1;
    for (int i = 0; i <= n; ++i) e.walk({from.x + (to.x - from.x) * i / n, from.y + (to.y - from.y) * i / n, from.z + (to.z - from.z) * i / n});
}

// The same with a side way 3 m wide going off at x = 2000, `deep` cm long.
auto with_side(double deep) {
    return [deep](double x, double y) -> std::optional<double> {
        if (corridor(x, y, 4000)) return 0.0;
        return std::fabs(x - 2000) < 150 && y > 0 && y < deep ? std::optional(0.0) : std::nullopt;
    };
}

}  // namespace

TEST_CASE("explored: walked ground is kept as a point for each 5 m square") {
    Explored e;
    walk(e, {10, 10, 0}, {4990, 10, 0});
    CHECK(e.walked().size() == 10);
    walk(e, {4990, 10, 0}, {10, 10, 0});
    CHECK(e.walked().size() == 10);
}

TEST_CASE("explored: a corridor walked to its end leaves nothing") {
    Explored e;
    walk(e, {50, 0, 0}, {3950, 0, 0});
    e.look(ground([](double x, double y) { return corridor(x, y, 4000); }));
    CHECK(e.spots().empty());
}

TEST_CASE("explored: a side way not taken is one spot, gone once walked") {
    Explored e;
    walk(e, {50, 0, 0}, {3950, 0, 0});
    const auto l = ground(with_side(5000));
    e.look(l);
    REQUIRE(e.spots().size() == 1);
    const P3 at = e.spots()[0].at;
    CHECK(std::fabs(at.x - 2000) < 150);
    CHECK(at.y > 1500);  // in the square the player hasn't been in
    CHECK(at.y < 2500);
    e.look(l);
    REQUIRE(e.spots().size() == 1);
    CHECK(e.spots()[0].at.y == at.y);  // stays where it was
    walk(e, {2000, 0, 0}, {2000, 4900, 0});
    CHECK(e.spots().empty());
    e.look(l);
    CHECK(e.spots().empty());
}

TEST_CASE("explored: a nook seen to its end isn't a spot") {
    Explored e;
    walk(e, {50, 0, 0}, {3950, 0, 0});
    e.look(ground(with_side(1000)));
    CHECK(e.spots().empty());
}

TEST_CASE("explored: ground behind a wall isn't joined to the ground this side of it") {
    Explored e;
    walk(e, {50, 0, 0}, {3950, 0, 0});
    // Another corridor side by side with it, a wall's width off, with no way between.
    e.look(ground([](double x, double y) -> std::optional<double> { return corridor(x, y, 4000) || corridor(x, y - 400, 4000) ? std::optional(0.0) : std::nullopt; }));
    CHECK(e.spots().empty());
}

TEST_CASE("explored: ground past a drop is seen, by way of it") {
    Explored e;
    walk(e, {50, 0, 0}, {1950, 0, 0});
    auto l = ground([](double x, double y) -> std::optional<double> {
        if (corridor(x, y, 2000)) return 0.0;
        return x > 2000 && x < 6000 && std::fabs(y) < 150 ? std::optional(-600.0) : std::nullopt;
    });
    e.look(l);
    CHECK(e.spots().empty());  // no way there known
    const Planner::Ground* top = nullptr;
    for (const auto& g : l.ground) {
        if (g.at.z == 0 && g.at.x == 1975 && g.at.y == 25) top = &g;
    }
    REQUIRE(top);
    for (auto& g : l.ground) {
        if (g.at.z < 0 && g.at.x == 2025 && g.at.y == 25) g.from = top->key, g.has_from = true, g.walk = false;
    }
    e.look(l);
    REQUIRE(e.spots().size() == 1);
    CHECK(e.spots()[0].at.z == -600);
}

TEST_CASE("explored: only ground within 35 m of the walk is seen") {
    Explored e;
    e.walk({100, 0, 0});
    e.look(ground([](double x, double y) { return corridor(x, y, 6000); }));
    REQUIRE(e.spots().size() == 1);
    CHECK(e.spots()[0].at.x < 2500);
}

TEST_CASE("explored: a look that doesn't reach a spot leaves it") {
    Explored e;
    walk(e, {50, 0, 0}, {3950, 0, 0});
    e.look(ground(with_side(5000)));
    REQUIRE(e.spots().size() == 1);
    e.look(ground([](double x, double y) { return corridor(x, y, 1000); }));
    CHECK(e.spots().size() == 1);
}

TEST_CASE("explored: ground by an exit isn't a spot") {
    Explored e;
    walk(e, {50, 0, 0}, {3950, 0, 0});
    auto l = ground(with_side(2800));
    l.exits.push_back({2000, 2500, 100});
    e.look(l);
    CHECK(e.spots().empty());
}

TEST_CASE("explored: a hidden spot stays hidden, and can be had back") {
    Explored e;
    walk(e, {50, 0, 0}, {3950, 0, 0});
    const auto l = ground(with_side(5000));
    e.look(l);
    REQUIRE(e.spots().size() == 1);
    const P3 at = e.spots()[0].at;
    CHECK(e.hide(at) == std::optional(true));
    e.look(l);
    REQUIRE(e.spots().size() == 1);
    CHECK(e.spots()[0].hidden);
    CHECK(e.has(at));
    CHECK(e.hide(at) == std::optional(false));
    CHECK(e.has(at));
    CHECK_FALSE(e.has({0, 0, 0}));
    walk(e, {2000, 0, 0}, at);
    CHECK_FALSE(e.has(at));
    CHECK_FALSE(e.hide({0, 0, 0}).has_value());
}

TEST_CASE("explored: what happened while a copy looked isn't lost") {
    Explored e;
    walk(e, {50, 0, 0}, {3950, 0, 0});
    const auto l = ground(with_side(5000));
    Explored copy = e;
    copy.look(l);
    CHECK(e.take(copy));
    REQUIRE(e.spots().size() == 1);
    CHECK_FALSE(e.take(copy));
    copy = e;
    copy.look(l);
    walk(e, {2000, 0, 0}, {2000, 4900, 0});
    e.take(copy);
    CHECK(e.spots().empty());
}

TEST_CASE("explored: boulders are kept until they're gone") {
    Explored e;
    CHECK(e.add_thing("Boulder_1", {100, 200, 300}));
    CHECK_FALSE(e.add_thing("Boulder_1", {100, 200, 300}));
    e.look(ground([](double x, double y) { return corridor(x, y, 4000); }));
    REQUIRE(e.spots().size() == 1);
    CHECK(e.remove_thing("Boulder_1"));
    CHECK(e.spots().empty());
}

TEST_CASE("explored: saved and read back") {
    Explored e;
    walk(e, {50, 0, 0}, {3950, 0, 0});
    e.look(ground(with_side(5000)));
    e.add_thing("Boulder_1", {100, 200, -300});
    const auto r = Explored::parse(e.text());
    REQUIRE(r);
    CHECK(r->walked().size() == e.walked().size());
    REQUIRE(r->spots().size() == 2);
    CHECK(r->text() == e.text());
    CHECK_FALSE(Explored::parse("# Painted Access: explored ground, 2\n").has_value());
    CHECK_FALSE(Explored::parse("").has_value());
}

TEST_CASE("explored: a new game is told from an older save") {
    const Playthrough was{20000, 0};
    CHECK(was.begun_again({5, 0}));
    CHECK(was.begun_again({20100, 1}));
    CHECK_FALSE(was.begun_again({20100, 0}));
    CHECK_FALSE(was.begun_again({15000, 0}));  // a backup
    const auto r = Playthrough::parse(was.text());
    REQUIRE(r);
    CHECK(r->played == 20000);
    CHECK(r->finished == 0);
}

TEST_CASE("explored: a spot is looked at again from where it is, once until more is walked near it") {
    Explored e;
    walk(e, {50, 0, 0}, {3950, 0, 0});
    e.look(ground(with_side(5000)));
    REQUIRE(e.spots().size() == 1);
    const P3 at = e.spots()[0].at;
    CHECK_FALSE(e.to_check({at.x + 9000, at.y, 0}, 8000).has_value());
    const auto first = e.to_check({0, 0, 0}, 8000);
    REQUIRE(first.has_value());
    CHECK(first->x == at.x);
    CHECK_FALSE(e.to_check({0, 0, 0}, 8000).has_value());
    walk(e, {50, -600, 0}, {3950, -600, 0});
    CHECK(e.to_check({0, 0, 0}, 8000).has_value());
}
