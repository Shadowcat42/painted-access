#include <doctest/doctest.h>

#include "core/announce_gate.h"
#include "core/game_versions.h"
#include "core/strings.h"

using namespace e33::core;

TEST_CASE("focus speaks once per control and interrupts") {
    AnnounceGate g;
    auto u = g.on_focus("btn:new", "New Game, button, 1 of 4");
    REQUIRE(u);
    CHECK(u->interrupt);
    CHECK(u->text == "New Game, button, 1 of 4");
    // Hover and focus events both firing, or the poll seeing it again: silent.
    CHECK_FALSE(g.on_focus("btn:new", "New Game, button, 1 of 4"));
    CHECK(g.on_focus("btn:load", "Load Game, button, 2 of 4"));
    CHECK(g.on_focus("btn:new", "New Game, button, 1 of 4"));
}

TEST_CASE("same control with changed text speaks again") {
    AnnounceGate g;
    g.on_focus("tgl:vsync", "VSync, checkbox, off");
    CHECK(g.on_focus("tgl:vsync", "VSync, checkbox, on"));
}

TEST_CASE("focus bouncing back after a value change speaks only the value") {
    AnnounceGate g;
    CHECK(g.on_focus("row:lang", "Language, English, 3 of 19", "English, 3 of 19"));
    auto u = g.on_focus("row:lang", "Language, Deutsch, 2 of 19", "Deutsch, 2 of 19");
    REQUIRE(u);
    CHECK(u->text == "Deutsch, 2 of 19");
}

TEST_CASE("a value spoken by the poll is not repeated when focus bounces back") {
    AnnounceGate g;
    g.on_focus("row:size", "Size, Medium", "Medium");
    auto u = g.on_value("row:size", "Large");
    REQUIRE(u);
    CHECK(u->text == "Large");
    CHECK_FALSE(g.on_focus("row:size", "Size, Large", "Large"));
    CHECK(g.repeat()->text == "Size, Large");
}

TEST_CASE("a value seeded by focus is not spoken again by the poll") {
    AnnounceGate g;
    g.on_focus("row:cb", "Colourblind Mode, Disable", "Disable");
    CHECK_FALSE(g.on_value("row:cb", "Disable"));
    CHECK(g.on_value("row:cb", "Protanopia"));
}

TEST_CASE("empty text is never spoken") {
    AnnounceGate g;
    CHECK_FALSE(g.on_focus("x", ""));
    CHECK_FALSE(g.repeat());
}

TEST_CASE("value changes speak only after the first report") {
    AnnounceGate g;
    g.on_focus("sld:music", "Music, slider, 50 percent");
    CHECK_FALSE(g.on_value("sld:music", "50 percent"));  // already in the focus line
    auto u = g.on_value("sld:music", "55 percent");
    REQUIRE(u);
    CHECK(u->text == "55 percent");
    CHECK_FALSE(g.on_value("sld:music", "55 percent"));
    CHECK_FALSE(g.on_value("sld:other", "10 percent"));  // not focused
}

TEST_CASE("moving focus forgets the old value") {
    AnnounceGate g;
    g.on_focus("a", "A");
    g.on_value("a", "1");
    g.on_focus("b", "B");
    g.on_focus("a", "A");
    CHECK_FALSE(g.on_value("a", "1"));  // first report again
}

TEST_CASE("repeat and reset") {
    AnnounceGate g;
    g.on_focus("a", "Options, button");
    REQUIRE(g.repeat());
    CHECK(g.repeat()->text == "Options, button");
    g.reset();
    CHECK_FALSE(g.repeat());
    CHECK(g.on_focus("a", "Options, button"));
}

TEST_CASE("a settings row's tooltip follows it, and a changed value doesn't bring it back") {
    const std::vector<std::string> tip = {"The language of the text.", "Needs a restart."};
    const std::string row = e33::strings::with_tooltip("Text Language, English, 1 of 6", tip);
    CHECK(row == "Text Language, English, 1 of 6. The language of the text. Needs a restart.");
    CHECK(e33::strings::with_tooltip("Subtitles, On", {}) == "Subtitles, On");
    CHECK(e33::strings::with_tooltip("", tip) == "The language of the text. Needs a restart.");
    AnnounceGate g;
    CHECK(g.on_focus("row", row, "English, 1 of 6")->text == row);
    CHECK(g.on_value("row", "French, 2 of 6")->text == "French, 2 of 6");
    CHECK_FALSE(g.on_focus("row", e33::strings::with_tooltip("Text Language, French, 2 of 6", tip), "French, 2 of 6"));
}

TEST_CASE("strings helpers") {
    CHECK(e33::strings::position(1, 7) == "2 of 7");
    CHECK(e33::strings::percent(80) == "80 percent");
    CHECK(e33::strings::charge_cost("1") == "1 gradient charge");
    CHECK(e33::strings::charge_cost("3") == "3 gradient charges");
    CHECK(e33::strings::gradient_gauge(1, 3, 40) == "Gradient charges 1 of 3, next 40 percent");
    CHECK(e33::strings::gradient_gauge(3, 3, 100) == "Gradient charges 3 of 3");
    CHECK(e33::strings::gradient_gained(2, 3) == "Gradient charge gained, 2 of 3");
}

TEST_CASE("version table lookup") {
    CHECK(find_build(0xC2CCDB0Bu, 0x09F02000u));
    CHECK_FALSE(find_build(0xC2CCDB0Bu, 0x1u));
    CHECK_FALSE(find_build(0u, 0x09F02000u));
}
