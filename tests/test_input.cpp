#include <ostream>
#include <string>
#include <vector>

#include <doctest/doctest.h>

#include "core/config.h"
#include "core/nav_math.h"
#include "core/pad_filter.h"

using namespace e33::core;

// ---- Settings ----

TEST_CASE("defaults: Share is the mod button, PlayStation names, D-pad unbound") {
    const Config c = default_config();
    CHECK(c.mod_button == Button::Share);
    CHECK(c.hold_ms == 150);
    CHECK(c.button_name(Button::Cross) == "Cross");
    CHECK(c.commands_for_button(Button::R1) == std::vector{Command::NextItem});
    for (Button b : {Button::DpadUp, Button::DpadDown, Button::DpadLeft, Button::DpadRight, Button::Share}) {
        CHECK(c.commands_for_button(b).empty());
    }
    CHECK(c.commands_for_key(0xDD) == std::vector{Command::NextItem, Command::NextFighter});  // ], world and battle
    // The battle review lists are on the right stick; the mod cue is off.
    CHECK(c.commands_for_button(Button::RStickRight) == std::vector{Command::NextFighter});
    CHECK(c.commands_for_button(Button::RStickUp) == std::vector{Command::PreviousLine});
    CHECK_FALSE(c.announce_mod_layer);
    // A world and a battle command share Cross and backslash.
    CHECK(c.commands_for_button(Button::Cross) == std::vector{Command::WhereIsItem, Command::Timeline});
    CHECK(c.problems.empty());
}

TEST_CASE("the default file parses back to the defaults without problems") {
    const Config d = default_config();
    const Config c = parse_config(default_config_text());
    CHECK(c.problems.empty());
    CHECK(c.pad == d.pad);
    CHECK(c.keys == d.keys);
    CHECK(c.button_names == d.button_names);
}

TEST_CASE("Xbox preset, then a per-button override, in either order") {
    const Config c = parse_config("[button_names]\ncross = Jump button\n[controller]\nbutton_names = xbox\n");
    CHECK(c.button_name(Button::Cross) == "Jump button");
    CHECK(c.button_name(Button::Circle) == "B");
    CHECK(c.problems.empty());
}

TEST_CASE("rebinding, Xbox aliases, unbinding, and ; as a key") {
    const Config c = parse_config(
        "[controller]\nmod_button = back\nhold_ms = 120\n"
        "[controller_commands]\nnext_item = rb\nstop = none\nguide = dpad_up\n"
        "[keyboard_commands]\nprevious_category = ;\nhelp = F2\nnext_item = Page Down\n");
    CHECK(c.mod_button == Button::Share);
    CHECK(c.hold_ms == 120);
    CHECK(c.commands_for_button(Button::R1) == std::vector{Command::NextItem});
    CHECK_FALSE(c.pad[static_cast<size_t>(Command::Stop)]);
    CHECK(c.commands_for_button(Button::DpadUp) == std::vector{Command::Guide});
    CHECK(c.commands_for_key(0xBA) == std::vector{Command::PreviousCategory});
    CHECK(c.commands_for_key(0x71) == std::vector{Command::Help});
    // next_item took Page Down from next_category, which is listed after it, so that one loses it.
    CHECK(c.commands_for_key(0x22) == std::vector{Command::NextItem, Command::NextLine});
    CHECK(c.keys[static_cast<size_t>(Command::NextCategory)] == 0);
    CHECK(c.problems.size() == 1);
}

TEST_CASE("bad lines are reported and skipped") {
    const Config c = parse_config(
        "stray = 1\n[controller]\nhold_ms = soon\nhold_ms = 5000\nmod_button = elbow\nnonsense\n"
        "[controller_commands]\nfly = cross\nhelp = share\n[mystery]\na = b\n");
    CHECK(c.hold_ms == 1000);
    CHECK(c.mod_button == Button::Share);
    CHECK_FALSE(c.pad[static_cast<size_t>(Command::Help)]);  // on the mod button: unbound
    CHECK(c.problems.size() == 8);
}

TEST_CASE("key names") {
    CHECK(parse_key("k") == 'K');
    CHECK(parse_key("7") == '7');
    CHECK(parse_key("F12") == 0x7B);
    CHECK(parse_key("numpad3") == 0x63);
    CHECK(parse_key("pgdn") == 0x22);
    CHECK(parse_key("\\") == 0xDC);
    CHECK(parse_key("none") == 0);
    CHECK_FALSE(parse_key("hyperspace"));
    CHECK(key_spoken_name(0xDB) == "left bracket");
    CHECK(key_ini_name(0x22) == "page_down");
}

// ---- The mod button ----

TEST_CASE("a tap reaches the game after release, briefly") {
    PadFilter f(Button::Share, 150);
    auto o = f.update(0, bit(Button::Share));
    CHECK(o.suppress == bit(Button::Share));
    CHECK(o.inject == 0);
    o = f.update(80, 0);
    CHECK(o.inject == bit(Button::Share));
    CHECK(f.update(150, 0).inject == bit(Button::Share));
    CHECK(f.update(181, 0).inject == 0);
}

TEST_CASE("a hold turns the layer on once, and chords are hidden until released") {
    PadFilter f(Button::Share, 150);
    f.update(0, bit(Button::Share));
    CHECK_FALSE(f.update(100, bit(Button::Share)).entered_by_hold);
    auto o = f.update(150, bit(Button::Share));
    CHECK(o.entered_by_hold);
    CHECK(f.in_layer());
    CHECK_FALSE(f.update(160, bit(Button::Share)).entered_by_hold);

    const uint32_t both = bit(Button::Share) | bit(Button::R1);
    o = f.update(200, both);
    REQUIRE(o.chords.size() == 1);
    CHECK(o.chords[0] == Button::R1);
    CHECK(o.suppress == both);
    CHECK(f.update(210, both).chords.empty());  // same snapshot again: nothing new

    // Mod button let go first: R1 stays hidden until it is released too; no tap is injected.
    o = f.update(300, bit(Button::R1));
    CHECK(o.suppress == bit(Button::R1));
    CHECK(o.inject == 0);
    CHECK(f.update(310, 0).suppress == 0);
    CHECK(f.update(320, 0).inject == 0);
}

TEST_CASE("a quick chord turns the layer on without waiting or announcing") {
    PadFilter f(Button::Share, 150);
    f.update(0, bit(Button::Share));
    auto o = f.update(40, bit(Button::Share) | bit(Button::Cross));
    CHECK_FALSE(o.entered_by_hold);
    REQUIRE(o.chords.size() == 1);
    CHECK(o.chords[0] == Button::Cross);
    CHECK(f.update(60, 0).inject == 0);
}

TEST_CASE("a right stick flick is a chord like any button") {
    PadFilter f(Button::Share, 150);
    f.update(0, bit(Button::Share));
    f.update(200, bit(Button::Share));
    auto o = f.update(220, bit(Button::Share) | bit(Button::RStickRight));
    REQUIRE(o.chords.size() == 1);
    CHECK(o.chords[0] == Button::RStickRight);
    CHECK(f.update(400, bit(Button::Share) | bit(Button::RStickRight)).chords.empty());  // held: no repeat
    CHECK(parse_button("right_stick_left") == Button::RStickLeft);
}

TEST_CASE("buttons already held keep working in the game") {
    PadFilter f(Button::Share, 150);
    f.update(0, bit(Button::R2));
    auto o = f.update(10, bit(Button::R2) | bit(Button::Share));
    CHECK(o.suppress == bit(Button::Share));
    o = f.update(300, bit(Button::R2) | bit(Button::Share));
    CHECK(o.chords.empty());
    CHECK(o.suppress == bit(Button::Share));
}

// ---- Directions ----

TEST_CASE("directions relative to the camera") {
    CHECK(direction_sector(relative_bearing(100, 0, 0)) == 0);    // ahead
    CHECK(direction_sector(relative_bearing(0, 100, 0)) == 2);    // +Y is right
    CHECK(direction_sector(relative_bearing(0, -100, 0)) == 6);   // left
    CHECK(direction_sector(relative_bearing(-100, 0, 0)) == 4);   // behind
    CHECK(direction_sector(relative_bearing(0, 100, 90)) == 0);   // camera turned right: now ahead
    CHECK(direction_sector(relative_bearing(100, 100, 0)) == 1);  // ahead right
    CHECK(direction_sector(relative_bearing(100, -100, 350)) == 7);
    CHECK(compass_sector(-90) == 6);
}

TEST_CASE("guide directions: every change at once, and a reminder") {
    DirectionGate g;
    CHECK(g.update(0, 5) == 0);
    CHECK(g.update(100, 20) == -1);   // still ahead
    CHECK(g.update(200, 25) == 1);    // past 22.5: ahead right, at once
    CHECK(g.update(300, 20) == 0);
    CHECK(g.update(400, 175) == 4);
    CHECK(g.update(1000, 180) == -1);
    CHECK(g.update(5400, 180) == 4);  // reminder after 5 s
}

TEST_CASE("offset wording") {
    CHECK(describe_offset(1200, 0, 0, 0) == "12 metres, ahead");
    CHECK(describe_offset(0, -100, 500, 0) == "1 metre, left, above");
    CHECK(describe_offset(30, 20, -400, 0) == "here, below");
}

TEST_CASE("readable names") {
    CHECK(readable_name("BP_Chest_Regular_C_UAID_0017A0B1C7E1601_1234") == "Chest Regular");
    CHECK(readable_name("NPC_GestralMerchant_2") == "Gestral Merchant");
    CHECK(readable_name("BP_jRPG_MapTeleportPoint_C") == "Map Teleport Point");
    CHECK(readable_name("BP_C") == "BP");
    CHECK(readable_name("BP_JRPG_NPC_Dialog_NPC_Lumiere_Benoit_C") == "Lumiere Benoit");
    CHECK(readable_name("BP_NPC_Dialogue_Empty_Gardens_GustaveFlower_C") == "Gardens Gustave Flower");
    CHECK(readable_name("BP_Character_Camp_Maelle_CivilianIntroSkin_C") == "Maelle Civilian Intro Skin");
}

TEST_CASE("a world command and a global one may not share; world and battle may") {
    const Config c = parse_config("[controller_commands]\nhelp = r1\ntimeline = r2\n");
    // help (global) took R1 from next_item; next_item is earlier in the list, so help loses it.
    CHECK(c.commands_for_button(Button::R1) == std::vector{Command::NextItem});
    CHECK_FALSE(c.pad[static_cast<size_t>(Command::Help)]);
    CHECK(c.commands_for_button(Button::R2) == std::vector{Command::NextCategory, Command::Timeline});
    CHECK(c.problems.size() == 1);
    CHECK(context_of(Command::Timeline) == CommandContext::Battle);
}

TEST_CASE("combat damage setting") {
    CHECK(default_config().damage_per_hit);
    CHECK(parse_config(default_config_text()).damage_per_hit);
    CHECK_FALSE(parse_config("[combat]\ndamage = Total\n").damage_per_hit);
    const Config bad = parse_config("[combat]\ndamage = some\n");
    CHECK(bad.damage_per_hit);
    CHECK(bad.problems.size() == 1);
}
