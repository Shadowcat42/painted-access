#include <doctest/doctest.h>

#include <vector>

#include "core/class_index.h"

using namespace e33::core;

namespace {
constexpr auto kGood = [](int) { return true; };
constexpr auto kGone = [](int) { return false; };
auto named(const char* n) {
    return [n] { return std::string(n); };
}
}  // namespace

TEST_CASE("class index: found by name, and the one known stays while it's there") {
    ClassIndex<int> ix;
    CHECK_FALSE(ix.find("Rope"));
    ix.add(7, 100, named("Rope"), kGood);
    CHECK(ix.find("Rope") == 100);
    ix.add(7, 200, named("Rope"), kGood);  // another of that name
    CHECK(ix.find("Rope") == 100);
    ix.add(7, 200, named("Rope"), kGone);  // the first unloaded with its level
    CHECK(ix.find("Rope") == 200);
    CHECK(ix.size() == 1);
}

TEST_CASE("class index: a missing class is walked for once, not every minute") {
    ClassIndex<int> ix;
    CHECK(ix.walk_for("Rope", 5000));
    ix.walked(5000);
    CHECK_FALSE(ix.walk_for("Ladder", 5001));  // that walk would have seen it
    CHECK_FALSE(ix.walk_for("Rope", 70000));
    CHECK_FALSE(ix.walk_for("Ladder", 70000));
    CHECK(ix.walk_for("Lift", 70000));  // new to it
    ix.walked(70000);
    ix.gone("Rope");
    CHECK(ix.walk_for("Rope", 80000));
}

TEST_CASE("class walk: every object once, then a rest") {
    ClassWalk w;
    uint64_t now = 1000;
    std::vector<int> seen(2500);
    CHECK(w.turn(now));
    CHECK_FALSE(w.turn(now + 5));  // the game ticks every 5 ms
    bool last = false;
    for (int i = 0; i < 3; ++i) {
        const auto s = w.next(2500, now);
        for (int k = s.first; k < s.end; ++k) ++seen[k];
        last = s.last;
        CHECK(last == (i == 2));
    }
    for (int n : seen) CHECK(n == 1);
    CHECK_FALSE(w.turn(now + 1000));
    CHECK(w.turn(now + 2000));
    CHECK(w.next(2500, now + 2000).first == 0);
}

TEST_CASE("class walk: the array gets shorter on the way") {
    ClassWalk w;
    w.next(5000, 0);
    w.next(5000, 0);
    const auto s = w.next(1500, 0);
    CHECK(s.first == s.end);
    CHECK(s.last);
    CHECK(w.next(1500, 0).first == 0);
}
