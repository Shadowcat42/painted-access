#include <doctest/doctest.h>

#include "core/play_state.h"

using namespace e33::core;

TEST_CASE("which commands apply: walking freely, held, in battle") {
    CHECK(context_now({}) == CommandContext::World);
    CHECK(context_now({.held = true}) == CommandContext::Menu);
    // A battle holds the player as well.
    CHECK(context_now({.battle = true, .held = true}) == CommandContext::Battle);
}

TEST_CASE("which commands apply: a page with buffers comes before the battle behind it") {
    CHECK(context_now({.buffers = true, .battle = true, .held = true}) == CommandContext::Menu);
    CHECK(context_now({.buffers = true}) == CommandContext::Menu);
}

TEST_CASE("which commands apply: the map screen keeps the world's") {
    CHECK(context_now({.map_screen = true, .held = true}) == CommandContext::World);
}

TEST_CASE("quiet gate: quiet at once, back after a while free") {
    QuietGate g(300);
    CHECK_FALSE(g.update(0, false));  // never held: nothing to wait for
    CHECK(g.update(1000, true));
    CHECK(g.update(1010, false));
    CHECK(g.update(1300, false));
    CHECK_FALSE(g.update(1310, false));
    CHECK_FALSE(g.update(5000, false));
}

TEST_CASE("quiet gate: a short gap between two holds stays quiet") {
    QuietGate g(300);
    CHECK(g.update(0, true));
    CHECK(g.update(100, false));
    CHECK(g.update(200, true));
    CHECK(g.update(450, false));  // the wait starts again
    CHECK(g.update(700, false));
    CHECK_FALSE(g.update(750, false));
}
