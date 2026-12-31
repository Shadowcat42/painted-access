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

TEST_CASE("control cue: one sound when a cutscene starts, one when the controls are back") {
    using C = ControlCue::Change;
    ControlCue c(300);
    CHECK(c.update(0, false, true) == C::None);
    CHECK(c.update(50, false, false) == C::None);  // a flag, a conversation, a menu: not a cutscene
    CHECK(c.update(100, true, false) == C::Lost);
    CHECK(c.lost());
    CHECK(c.update(200, true, false) == C::None);
    CHECK(c.update(1000, false, true) == C::None);
    CHECK(c.update(1299, false, true) == C::None);
    CHECK(c.update(1300, false, true) == C::Back);
    CHECK_FALSE(c.lost());
    CHECK(c.update(5000, false, true) == C::None);
}

TEST_CASE("control cue: cutscenes in a row and a conversation after are one loss") {
    using C = ControlCue::Change;
    ControlCue c(300);
    CHECK(c.update(0, true, false) == C::Lost);
    CHECK(c.update(1000, false, true) == C::None);   // the game lets go for a moment
    CHECK(c.update(1100, true, false) == C::None);   // the next cutscene
    CHECK(c.update(2000, false, false) == C::None);  // a conversation
    CHECK(c.update(9000, false, true) == C::None);
    CHECK(c.update(9300, false, true) == C::Back);
}

TEST_CASE("control cue: leaving for the title forgets it") {
    using C = ControlCue::Change;
    ControlCue c(300);
    CHECK(c.update(0, true, false) == C::Lost);
    c.reset();
    CHECK(c.update(1000, false, true) == C::None);
    CHECK(c.update(2000, false, true) == C::None);
    CHECK(c.update(3000, true, false) == C::Lost);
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

TEST_CASE("own switch: the press and the change count in either order, once") {
    OwnSwitch s(1000);
    CHECK_FALSE(s.update(0, 1));  // who it is to begin with
    s.pressed(100);
    CHECK(s.update(110, 2));
    CHECK_FALSE(s.update(120, 2));
    // The change seen while the game was still busy with the press.
    CHECK_FALSE(s.update(500, 3));
    s.pressed(510);
    CHECK(s.update(515, 3));
    CHECK_FALSE(s.update(520, 3));
    // Quick presses, one of each.
    CHECK_FALSE(s.update(700, 6));
    s.pressed(701);
    CHECK(s.update(706, 6));
    s.pressed(900);
    CHECK(s.update(905, 1));
}

TEST_CASE("own switch: a change or a press alone says nothing") {
    OwnSwitch s(1000);
    CHECK_FALSE(s.update(0, 1));
    CHECK_FALSE(s.update(5000, 2));  // a cutscene's
    s.pressed(7000);                 // refused by the game
    CHECK_FALSE(s.update(7005, 2));
    CHECK_FALSE(s.update(9000, 3));  // a cutscene's again
}
