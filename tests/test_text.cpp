#include <doctest/doctest.h>

#include "core/message.h"
#include "core/text.h"

using namespace e33::core;

TEST_CASE("strip_rich_text removes Unreal markup") {
    CHECK(collapse_whitespace(strip_rich_text("<Bold>New Game</>")) == "New Game");
    CHECK(collapse_whitespace(strip_rich_text("Deal <Damage>50</> damage")) == "Deal 50 damage");
    CHECK(collapse_whitespace(strip_rich_text("Press <img id=\"Confirm\"/> to continue")) ==
          "Press to continue");
}

TEST_CASE("strip_rich_text keeps a bare less-than sign") {
    CHECK(strip_rich_text("HP < 50%") == "HP < 50%");
    CHECK(strip_rich_text("trailing <") == "trailing <");
}

TEST_CASE("strip_rich_text keeps text after an unclosed tag start") {
    CHECK(strip_rich_text("<Bold no close") == "<Bold no close");
}

TEST_CASE("collapse_whitespace trims and merges") {
    CHECK(collapse_whitespace("  Audio\r\n  Settings\t ") == "Audio Settings");
    CHECK(collapse_whitespace("") == "");
    CHECK(collapse_whitespace(" \n ") == "");
}

TEST_CASE("iequals is ASCII case-insensitive") {
    CHECK(iequals("Continue", "CONTINUE"));
    CHECK_FALSE(iequals("Continue", "Continues"));
}

TEST_CASE("MessageBuilder joins, cleans and de-duplicates") {
    MessageBuilder m;
    m.add("<Bold>Master Volume</>").add("master volume").add("").add("slider").add("80 percent");
    CHECK(m.build() == "Master Volume, slider, 80 percent");
}

TEST_CASE("MessageBuilder add_if") {
    MessageBuilder m;
    m.add("Load Game").add_if(false, "unavailable").add_if(true, "button");
    CHECK(m.build() == "Load Game, button");
    CHECK(MessageBuilder{}.empty());
}

TEST_CASE("icon tags are spoken through the resolver") {
    set_icon_resolver([](std::string_view tag) -> std::string { return tag.find("Dodge") != std::string_view::npos ? "Circle" : ""; });
    CHECK(clean_game_text("Press <img id=\"IA_Battle_Defense_Dodge\"/> to Dodge.") == "Press Circle to Dodge.");
    CHECK(clean_game_text("Press <img id=\"Unknown\"/> now") == "Press now");
    CHECK(clean_game_text("<Bold>Parry</>") == "Parry");
    set_icon_resolver(nullptr);
}

TEST_CASE("gauge text pieces") {
    CHECK(gauge_words("3, /10") == "3 of 10");
    CHECK(gauge_words("10, /10") == "10 of 10");
    CHECK(gauge_words("Stance, /Offensive") == "Stance, /Offensive");
    CHECK(gauge_words("") == "");
}

TEST_CASE("bar percentages") {
    CHECK(bar_percent(213, 336) == 63);
    CHECK(bar_percent(336, 336) == 100);
    CHECK(bar_percent(335.9, 336) == 99);
    CHECK(bar_percent(0.5, 336) == 1);
    CHECK(bar_percent(0, 336) == 0);
    CHECK(bar_percent(10, 0) == 0);
}
