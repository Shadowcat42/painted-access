#include <doctest/doctest.h>

#include "core/message.h"
#include "core/strings.h"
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

TEST_CASE("stain and status icons are named, and repeats counted") {
    CHECK(clean_game_text("<keyword id=\"Consume_Earth\">Consumes</> <img id=\"Stain_Earth\"/> <img id=\"Stain_Earth\"/>: Costs 0 AP") ==
          "Consumes 2 Earth Stains: Costs 0 AP");
    CHECK(clean_game_text("Consumes <img id=\"Stain_Ice\"/><img id=\"Stain_Fire\"/> for more") == "Consumes Ice Stain Fire Stain for more");
    CHECK(clean_game_text("<img id=\"Stain_Generic\"/> and more") == "Stain and more");
    // A keyword tag styles its own word: the word is read once.
    CHECK(clean_game_text("and 3 <keyword id=\"StatusEffect_Burn\">Burn</>. 1 hit.") == "and 3 Burn. 1 hit.");
}

TEST_CASE("condition icons on skill cards are named") {
    CHECK(clean_game_text("<img id=\"StatusEffect_Mark\"/>: Increased damage.") == "Marked: Increased damage.");
    CHECK(clean_game_text("<img id=\"Rank_B\"/>: Increased damage.") == "Rank B: Increased damage.");
    CHECK(clean_game_text("Rank <img id=\"Rank_S\"/> on Break") == "Rank S on Break");
    CHECK(clean_game_text("<img id=\"Stance_Offensive\"/>: Applies 2 more Burn") == "Offensive Stance: Applies 2 more Burn");
}

TEST_CASE("a skill card keeps its line breaks as lines") {
    const auto lines = description_lines(
        "Low <keyword id=\"Element_Fire\">Fire</> damage that applies 3 <keyword id=\"StatusEffect_Burn\">Burn</>. 1 hit.\n"
        "<img id=\"StatusEffect_Mark\"/>: Applies 2 more <keyword id=\"StatusEffect_Burn\">Burns</>\n"
        "<keyword id=\"Consume_Ice\">Consumes</> <img id=\"Stain_Ice\"/>: Increased damage.");
    REQUIRE(lines.size() == 4);
    CHECK(lines[0] == "Low Fire damage that applies 3 Burn.");
    CHECK(lines[1] == "1 hit.");
    CHECK(lines[2] == "Marked: Applies 2 more Burns");
    CHECK(lines[3] == "Consumes Ice Stain: Increased damage.");
}

TEST_CASE("sentences split a description for review") {
    CHECK(sentences("Deals medium Ice damage. 1 hit. Consumes 2 Earth Stains : Costs 0 AP") ==
          std::vector<std::string>{"Deals medium Ice damage.", "1 hit.", "Consumes 2 Earth Stains : Costs 0 AP"});
    CHECK(sentences("Heals 30-50% Health.\nCosts 0 AP") == std::vector<std::string>{"Heals 30-50% Health.", "Costs 0 AP"});
    CHECK(sentences("") .empty());
    CHECK(sentences("Version 1.5 works") == std::vector<std::string>{"Version 1.5 works"});
}

TEST_CASE("description lines keep the game's line breaks") {
    const char* raw = "Deals low single target <keyword id=\"Element_Fire\">Fire</> damage and 3 <keyword id=\"StatusEffect_Burn\">Burn</>. 1 hit.\n"
                      "Applies 2 more <keyword id=\"StatusEffect_Burn\">Burns</> if the target is <keyword id=\"StatusEffect_Mark\">Marked</>\n"
                      "<keyword id=\"Consume_Ice\">Consumes</> <img id=\"Stain_Ice\"/> for increased damage.";
    CHECK(description_lines(raw) == std::vector<std::string>{"Deals low single target Fire damage and 3 Burn.", "1 hit.",
                                                             "Applies 2 more Burns if the target is Marked",
                                                             "Consumes Ice Stain for increased damage."});
}

TEST_CASE("stain icons from their textures") {
    CHECK(stains_from_textures({"T_UI_LuneStain_WATER"}) == "Ice Stain");
    CHECK(stains_from_textures({"T_UI_LuneStain_EARTH", "T_UI_LuneStain_EARTH"}) == "2 Earth Stains");
    CHECK(stains_from_textures({"T_UI_LuneStain_FIRE", "T_UI_LuneStain_LIGHTNING"}) == "Fire Stain, Lightning Stain");
    CHECK(stains_from_textures({"T_Something"}).empty());
}

TEST_CASE("weapon element icons by texture") {
    CHECK(element_from_texture("T_HUD_Icon_Element_LIGHTNING") == "Lightning");
    CHECK(element_from_texture("T_HUD_Icon_Element_ICE") == "Ice");
    CHECK(element_from_texture("T_UI_LuneStain_FIRE").empty());
}

TEST_CASE("tint icons by texture") {
    CHECK(tint_from_texture("T_UI_HealingTintB") == "Small Healing Tint");
    CHECK(tint_from_texture("T_UI_EnergyTintA") == "Energy Tint");
    CHECK(tint_from_texture("T_UI_ReviveTintS") == "Strong Revive Tint");
    CHECK(tint_from_texture("T_UI_HealingElixir").empty());
    CHECK(tint_from_texture("T_UI_").empty());
    CHECK(tint_from_texture("").empty());
}

TEST_CASE("counted list") {
    CHECK(counted_list({"Ice", "Ice", "Light", "Light"}) == "2 Ice, 2 Light");
    CHECK(counted_list({"Ice", "Light", "Ice"}) == "2 Ice, Light");
    CHECK(counted_list({"Fire", "", "Earth"}) == "Fire, Earth");
    CHECK(counted_list({}).empty());
}

TEST_CASE("damage numbers carry what their popups said") {
    CHECK(hit_list({"35"}, {"Weakness!"}) == "35, Weakness!");
    CHECK(hit_list({"2", "2", "2"}, {"", "", ""}) == "2, 2, 2");
    CHECK(hit_list({"35", "17"}, {"Resistant", "Resistant"}) == "35, 17, Resistant");
    CHECK(hit_list({"35", "17"}, {"Weakness!", ""}) == "35 Weakness!, 17");
    CHECK(hit_list({"35", "17"}, {}) == "35, 17");
    CHECK(hit_list({}, {}) == "");
}

TEST_CASE("a skill card's mechanic icon becomes words") {
    CHECK(skill_icon("T_UI_Offensive") == "switches to Offensive Stance");
    CHECK(skill_icon("T_UI_Defensive") == "switches to Defensive Stance");
    CHECK(skill_icon("T_UI_Virtuose") == "switches to Virtuose Stance");
    CHECK(skill_icon("T_UI_VersoRank_S") == "Rank S");
    CHECK(skill_icon("T_UI_ScielCard_Moon") == "Moon");
    CHECK(skill_icon("T_UI_Other") == "");
    CHECK(e33::strings::mask_steps(3) == "mask wheel 3");
    CHECK(e33::strings::mask_steps(-2) == "mask wheel back 2");
}

TEST_CASE("a skill's weapon element icon goes with its brackets") {
    const std::string raw = "Low <keyword id=\"Element_Physical\">Physical</>[<img id=\"FromWeapon\"></>] damage. 1 hit.\nMore.";
    CHECK(description_lines(raw) == std::vector<std::string>{"Low Physical damage.", "1 hit.", "More."});
    CHECK(clean_game_text("a [b] c") == "a [b] c");
}

TEST_CASE("numbers as the game writes them") {
    CHECK(shown_number("15,885") == 15885);
    CHECK(shown_number("1\xC2\xA0" "000 Chroma") == 1000);
    CHECK(shown_number("x5") == 5);
    CHECK(shown_number("x0") == 0);
    CHECK_FALSE(shown_number("?"));
    CHECK_FALSE(shown_number("\xE2\x88\x9E"));
    CHECK_FALSE(shown_number(""));
}

TEST_CASE("prompts drawn as an icon alone are named by what holds them") {
    const auto icon_prompt = [](const char* holder, const char* icon) { return std::string(e33::strings::icon_prompt(holder, icon)); };
    CHECK(icon_prompt("WBP_Top_MenuHorizontal_C", "PreviousBinding") == "previous tab");
    CHECK(icon_prompt("WBP_Top_MenuHorizontal_C", "NextBinding") == "next tab");
    CHECK(icon_prompt("WBP_CharacterSelector_C", "LeftSelection") == "previous character");
    CHECK(icon_prompt("WBP_CharacterSelector_C", "RightSelection") == "next character");
    CHECK(icon_prompt("WBP_SortDropdown_C", "DirectionInputActionBinding") == "reverse the order");
    CHECK(icon_prompt("WBP_SortDropdown_C", "ToggleInputActionBinding") == "sort");
    CHECK(icon_prompt("WBP_BattleWheel_Button_C", "Binding").empty());
}

TEST_CASE("an upgrade says what it changes") {
    using V = std::vector<std::string>;
    CHECK(changed_lines({"Level 2", "Power 83", "Element, Physical", "Vitality, C, (+1)", "Agility, D"},
                        {"Level 3", "Power 110", "Element, Physical", "Vitality, C, (+2)", "Agility, D, (+1)"}) ==
          V{"Level 2 to 3", "Power 83 to 110", "Vitality, C, (+1) to (+2)", "Agility, D, (+1)"});
    CHECK(changed_lines({"Luck, D, (+1)"}, {"Luck, C, (+3)"}) == V{"Luck, D, (+1) to C, (+3)"});
    CHECK(changed_lines({"locked, Level 4, Critical hits apply Burn."}, {"Level 4, Critical hits apply Burn."}) ==
          V{"unlocks Level 4, Critical hits apply Burn."});
    CHECK(changed_lines({"Level 2"}, {"Level 3", "Power 5"}) == V{"Level 3", "Power 5"});
    CHECK(changed_lines({"Level 2"}, {"Level 2"}).empty());
}

TEST_CASE("what an upgrade needs") {
    CHECK(e33::strings::needs("2", "Chroma Catalyst", "44") == "needs 2 Chroma Catalyst, 44 owned");
    CHECK(e33::strings::left("4", "Colour of Lumina") == "4 Colour of Lumina left");
}

TEST_CASE("a prompt's word inside the name of what it's for") {
    CHECK(contains_ignoring_case("Grapple Point", "Grapple"));
    CHECK(contains_ignoring_case("climbing wall", "Climb"));
    CHECK_FALSE(contains_ignoring_case("Expedition flag", "Interact"));
    CHECK_FALSE(contains_ignoring_case("", "Interact"));
    CHECK(contains_ignoring_case("anything", ""));
}
