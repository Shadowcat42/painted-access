#include <ostream>
#include <set>
#include <string>
#include <vector>

#include <doctest/doctest.h>

#include <cmath>

#include "core/hold_or_tap.h"
#include "core/config.h"
#include "core/level_north.h"
#include "core/nav_math.h"
#include "core/pad_filter.h"
#include "core/strings.h"

using namespace e33::core;

// ---- Settings ----

TEST_CASE("hold or tap: a tap goes to the game on release, a hold never does") {
    HoldOrTap b;
    CHECK_FALSE(b.update(0, true, false).hide);
    CHECK(b.update(10, true, true).hide);
    CHECK(b.update(100, true, true).hide);
    auto o = b.update(120, true, false);  // let go early: a tap
    CHECK_FALSE(o.hide);
    CHECK(o.press);
    CHECK_FALSE(b.update(120 + HoldOrTap::kTapMs, true, false).press);

    CHECK(b.update(1000, true, true).hide);
    int holds = 0;
    for (uint64_t t = 1010; t < 2000; t += 10) {
        o = b.update(t, t < 1500, true);  // no longer armed once the move is under way: still hidden
        CHECK(o.hide);
        CHECK_FALSE(o.press);
        holds += o.held;
    }
    CHECK(holds == 1);
    o = b.update(2000, true, false);
    CHECK_FALSE(o.hide);
    CHECK_FALSE(o.press);
}

TEST_CASE("hold or tap: a press begun while not armed is the game's throughout") {
    HoldOrTap b;
    CHECK_FALSE(b.update(0, false, true).hide);
    for (uint64_t t = 10; t < 1000; t += 10) {
        const auto o = b.update(t, true, true);
        CHECK_FALSE(o.hide);
        CHECK_FALSE(o.held);
    }
}

TEST_CASE("defaults: Share is the mod button, PlayStation names") {
    const Config c = default_config();
    CHECK(c.mod_button == Button::Share);
    CHECK(c.hold_ms == 100);
    CHECK(c.button_name(Button::Cross) == "X");
    CHECK(c.commands_for_button(Button::R1) == std::vector{Command::NextItem});
    CHECK(c.commands_for_button(Button::DpadUp) == std::vector{Command::LedgeGuard});
    CHECK(c.commands_for_button(Button::DpadLeft) == std::vector{Command::WhereAmI});
    CHECK(c.commands_for_key('N') == std::vector{Command::WhereAmI});
    CHECK(c.commands_for_button({Button::DpadLeft, true}) == std::vector{Command::Unexplored});
    CHECK(c.commands_for_key('N' | kKeyShift) == std::vector{Command::Unexplored});
    CHECK(c.commands_for_button(Button::DpadRight) == std::vector{Command::Objective});
    CHECK(c.commands_for_button(Button::DpadDown) == std::vector{Command::ScreenButtons});
    CHECK(c.commands_for_button(Button::Circle) == std::vector{Command::RepeatLast});
    CHECK(c.commands_for_button(Button::Share).empty());
    CHECK(c.commands_for_key(0xBE) == std::vector{Command::NextItem});  // period
    CHECK(c.commands_for_key(0xDD) == std::vector{Command::NextCategory});  // ]
    CHECK(c.commands_for_key(0x27 | kKeyCtrl) == std::vector{Command::NextFighter});
    CHECK(c.commands_for_key('H') == std::vector{Command::RenameMark, Command::Hp});  // world and battle
    // The battle review lists are on the right stick; the mod cue is off.
    CHECK(c.commands_for_button(Button::RStickRight) == std::vector{Command::SnapCameraRight, Command::NextFighter});  // world and battle
    CHECK(c.commands_for_button(Button::RStickUp) == std::vector{Command::SnapCamera, Command::PreviousLine});  // world and battle
    CHECK_FALSE(c.announce_mod_layer);
    // X, Square and Triangle: exploring, then menus and battle.
    CHECK(c.commands_for_button(Button::Cross) == std::vector{Command::WhereIsItem, Command::Resource, Command::Hp});
    CHECK(c.commands_for_button(Button::Square) == std::vector{Command::Guide, Command::Ap, Command::Describe});
    CHECK(c.commands_for_button(Button::Triangle) == std::vector{Command::AutoWalk, Command::Mechanic});
    CHECK(c.commands_for_key(0xBF) == std::vector{Command::WhereIsItem});  // slash, and with Shift and Ctrl
    CHECK(c.commands_for_key(0xBF | kKeyShift) == std::vector{Command::Guide});
    CHECK(c.commands_for_key(0xBF | kKeyCtrl) == std::vector{Command::AutoWalk});
    CHECK(c.commands_for_key(0xDC) == std::vector{Command::Resource});  // backslash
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
        "[controller_commands]\nnext_item = rb\nfacing = none\nguide = right_stick_down\n"
        "[keyboard_commands]\nprevious_category = ;\nhelp = F4\nnext_item = ]\nnext_line = ]\n");
    CHECK(c.mod_button == Button::Share);
    CHECK(c.hold_ms == 120);
    CHECK(c.commands_for_button(Button::R1) == std::vector{Command::NextItem});
    CHECK_FALSE(c.pad[static_cast<size_t>(Command::Facing)]);
    CHECK(c.commands_for_button(Button::RStickDown) == std::vector{Command::Guide, Command::NextLine});
    CHECK(c.commands_for_key(0xBA) == std::vector{Command::PreviousCategory});
    CHECK(c.commands_for_key(0x73) == std::vector{Command::Help});
    // next_item took ] from next_category, which is listed after it, so that one loses it.
    CHECK(c.commands_for_key(0xDD) == std::vector{Command::NextItem, Command::NextLine});
    CHECK(c.keys[static_cast<size_t>(Command::NextCategory)] == 0);
    // And guide took right stick down from explore, listed after it.
    CHECK_FALSE(c.pad[static_cast<size_t>(Command::Explore)]);
    CHECK(c.problems.size() == 2);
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
    CHECK(parse_key("Ctrl+Up") == (0x26 | kKeyCtrl));
    CHECK(parse_key("shift + control + page_down") == (0x22 | kKeyCtrl | kKeyShift));
    CHECK(parse_key("alt+-") == (0xBD | kKeyAlt));
    CHECK_FALSE(parse_key("up"));  // the game's menus
    CHECK_FALSE(parse_key("alt+f4"));
    CHECK_FALSE(parse_key("ctrl+none"));
    CHECK_FALSE(parse_key("ctrl+"));
    CHECK_FALSE(parse_key("win+k"));
    CHECK_FALSE(parse_key("shift+numpad3"));
    CHECK(key_spoken_name(0x26 | kKeyCtrl) == "Control Up Arrow");
    for (const int key : {0x25 | kKeyAlt, 'K' | kKeyCtrl | kKeyAlt | kKeyShift, 0xBB | kKeyShift}) CHECK(parse_key(key_ini_name(key)) == key);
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

TEST_CASE("a button with a command on a hold: let go early it's a press, else a hold") {
    const uint32_t mod = bit(Button::Share), x = bit(Button::Cross), both = mod | x;
    PadFilter f(Button::Share, 150);
    f.update(0, mod);
    auto o = f.update(200, both, x);
    CHECK(o.chords.empty());
    CHECK(o.suppress == both);
    CHECK(f.update(600, both, x).holds.empty());
    o = f.update(640, mod, x);
    CHECK(o.chords == std::vector{Button::Cross});
    CHECK(o.holds.empty());

    f.update(1000, both, x);
    o = f.update(1000 + kChordHoldMs, both, x);
    CHECK(o.holds == std::vector{Button::Cross});
    CHECK(o.chords.empty());
    o = f.update(3000, both, x);
    CHECK(o.holds.empty());  // once
    CHECK(o.suppress == both);
    CHECK(f.update(3100, mod, x).chords.empty());

    f.update(4000, both, x);  // the mod button let go first: still a press, and X stays hidden
    o = f.update(4100, x, x);
    CHECK(o.chords == std::vector{Button::Cross});
    CHECK(o.suppress == x);
    CHECK(f.update(4900, x, x).holds.empty());

    f.update(5000, 0, x);
    f.update(5100, mod, x);
    f.update(5300, both, x);
    CHECK(f.update(5350, both | bit(Button::R1), x).chords == std::vector{Button::R1});  // others act at once
}

TEST_CASE("held bindings in the ini") {
    const Config d = default_config();
    CHECK(d.commands_for_button({Button::Cross, true}) == std::vector{Command::HideItem});
    CHECK(d.chord_name({Button::Cross, true}) == "hold X");
    const Config c = parse_config("[controller_commands]\nhelp = hold dpad_up\nfacing = Hold A\nguide = hold elbow\n");
    CHECK(c.pad[static_cast<size_t>(Command::Help)] == Chord(Button::DpadUp, true));
    CHECK(c.pad[static_cast<size_t>(Command::WhereAmI)] == Button::DpadLeft);
    CHECK(c.pad[static_cast<size_t>(Command::Unexplored)] == Chord(Button::DpadLeft, true));
    CHECK(c.pad[static_cast<size_t>(Command::Facing)] == Chord(Button::Cross, true));
    CHECK_FALSE(c.pad[static_cast<size_t>(Command::HideItem)]);  // the same hold twice: the first keeps it
    CHECK(c.problems.size() == 2);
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

TEST_CASE("guide directions: every change at once, no reminders") {
    DirectionGate g;
    CHECK(g.update(0, 5) == 0);
    CHECK(g.update(100, 20) == -1);   // still ahead
    CHECK(g.update(200, 25) == -1);   // just past the edge: not yet (wobble)
    CHECK(g.update(250, 31) == -1);
    CHECK(g.update(300, 33) == 1);    // 10 degrees past: ahead right
    CHECK(g.update(350, 20) == -1);   // back over the edge, but not far enough
    CHECK(g.update(380, 12) == 0);    // clearly ahead again
    CHECK(g.update(400, 175) == 4);
    CHECK(g.update(1000, 180) == -1);
    CHECK(g.update(60000, 180) == -1);  // unchanged: never repeated
}

TEST_CASE("distance countdown every 10 metres, both ways") {
    DistanceCountdown c;
    CHECK(c.update(47) == -1);  // the start only sets the count
    CHECK(c.update(41) == -1);
    CHECK(c.update(39.5) == 40);
    CHECK(c.update(40.5) == -1);  // hovering on 40: quiet
    CHECK(c.update(39.8) == -1);
    CHECK(c.update(46) == -1);
    CHECK(c.update(52) == 50);    // walking away: heard
    CHECK(c.update(49) == -1);    // 50 was just said
    CHECK(c.update(73) == 70);    // a longer route: the nearest number
    CHECK(c.update(18) == 20);    // several at once: the nearest one
    CHECK(c.update(9) == 10);
    CHECK(c.update(2) == -1);
}

TEST_CASE("distance countdown: a number said with the direction isn't repeated") {
    DistanceCountdown c;
    CHECK(c.update(70.4) == -1);
    c.said(70);                   // "south, 70 metres"
    CHECK(c.update(69.5) == -1);  // was "70 metres" again
    CHECK(c.update(59.5) == 60);
    DistanceCountdown d;
    CHECK(d.update(73) == -1);
    d.said(73);
    CHECK(d.update(69.9) == 70);
}

TEST_CASE("snap points: nearest, next left, next right") {
    CHECK(snap_point(10, 0) == 0);
    CHECK(snap_point(30, 0) == 1);
    CHECK(snap_point(90, -1) == 1);   // on east: left goes to northeast
    CHECK(snap_point(90, 1) == 3);    // right to southeast
    CHECK(snap_point(100, -1) == 2);  // between east and southeast: left is east itself
    CHECK(snap_point(100, 1) == 3);
    CHECK(snap_point(91, -1) == 1);   // within 2 degrees of east counts as on it
    CHECK(snap_point(-170, 1) == -3); // wraps: southwest, as -3 steps
    CHECK(snap_point(170, 1) == 4);   // south
}

TEST_CASE("camera turns the game makes are reported once settled; the player's own aren't") {
    constexpr uint64_t never = UINT64_MAX;
    CameraTurnWatch w;
    CHECK_FALSE(w.update(0, 10, never));     // the starting point
    CHECK_FALSE(w.update(20, 100, never));   // the game turns it (a respawn)
    CHECK_FALSE(w.update(300, 100, never));  // not settled yet
    CHECK(w.update(420, 100, never));        // settled: report
    CHECK_FALSE(w.update(900, 100, never));  // once
    CHECK_FALSE(w.update(920, 160, 10));     // the player turns it
    CHECK_FALSE(w.update(1400, 160, 500));   // settled, but it was the player's
    CHECK_FALSE(w.update(1420, 175, never)); // a small turn
    CHECK_FALSE(w.update(1900, 175, never)); // under 30 degrees: nothing
    w.reset();
    CHECK_FALSE(w.update(2000, -90, never)); // after a reset the new yaw is the starting point
    CHECK_FALSE(w.update(2500, -90, never));
}

TEST_CASE("each level's north, from the game's level table") {
    CHECK(level_north_yaw("Level_Lumiere_Main_V2") == 90.0);
    CHECK(level_north_yaw("Level_WorldMap_Main_V2") == 0.0);
    CHECK_FALSE(level_north_yaw("Level_Nowhere").has_value());
}

TEST_CASE("offset wording") {
    CHECK(describe_offset(0, -100, 0, 123, 0.0) == "1 metre, west");
    CHECK(describe_offset(-700, 700, 0, 0, 0.0) == "10 metres, southeast");
    CHECK(describe_offset(0, 500, 0, 0, 90.0) == "5 metres, north");  // Lumiere: north is +Y
    CHECK(describe_offset(500, 0, 0, 0, 90.0) == "5 metres, west");
    CHECK(describe_offset(1200, 0, 0, 0) == "12 metres, ahead");
    CHECK(describe_offset(0, -100, 500, 0) == "1 metre, left, 5 metres up");
    CHECK(describe_offset(30, 20, -400, 0) == "here, 4 metres down");
    CHECK(describe_offset(2000, 0, 2000, 0) == "20 metres, ahead, 20 metres up");
    CHECK(describe_offset(2000, 0, 290, 0) == "20 metres, ahead");  // under 3 m: level enough
}

TEST_CASE("enemy groups count repeats in first-seen order") {
    CHECK(enemy_group({"Portier", "Lancelier", "Volester"}) == "Portier, Lancelier, Volester");
    CHECK(enemy_group({"Lancelier", "Portier", "Lancelier"}) == "2 Lancelier, Portier");
    CHECK(enemy_group({"", "Mime"}) == "Mime");
    CHECK(enemy_group({}).empty());
}

TEST_CASE("readable names") {
    CHECK(readable_name("BP_Chest_Regular_C_UAID_0017A0B1C7E1601_1234") == "Chest Regular");
    CHECK(readable_name("NPC_GestralMerchant_2") == "Gestral Merchant");
    CHECK(readable_name("BP_jRPG_MapTeleportPoint_C") == "Map Teleport Point");
    CHECK(readable_name("BP_C") == "BP");
    CHECK(readable_name("BP_JRPG_NPC_Dialog_NPC_Lumiere_Benoit_C") == "Lumiere Benoit");
    CHECK(readable_name("BP_JrpgNPCDialog_Mime_LumiereAct1_C") == "Mime Lumiere Act1");
    CHECK(readable_name("BP_NPC_Dialogue_Empty_Gardens_GustaveFlower_C") == "Gardens Gustave Flower");
    CHECK(readable_name("BP_NPC_Dialogue_Empty3_Furniture_C") == "Furniture");
    CHECK(readable_name("BP_NPC_Dialogue_Empty_Trashcan_C") == "Trashcan");
    CHECK(readable_name("BP_NPC_Dialogue_Empty_Trashcan_Useless_C") == "Trashcan Useless");
    CHECK(readable_name("BP_Character_Camp_Maelle_CivilianIntroSkin_C") == "Maelle Civilian Intro Skin");
}

TEST_CASE("spots with nobody there: one plain name each, and the gambler isn't one") {
    std::set<std::string_view> seen;
    for (const auto& s : e33::strings::talk_spots) {
        CAPTURE(s.conversation);
        CHECK(seen.insert(s.conversation).second);
        CHECK(s.conversation.ends_with("_C"));
        CHECK(!s.name.empty());
        // The masks and canvases must not say which is which.
        if (s.conversation.find("_Mask_") != std::string_view::npos) CHECK(s.name == "Mask");
        if (s.conversation.find("AlphaCanvas") != std::string_view::npos) CHECK(s.name == "Canvas");
    }
    CHECK(!seen.contains("BP_Dialogue_GV_GestralGambler_C"));
}

TEST_CASE("commands share an input only if no context has both") {
    const Config c = parse_config("[controller_commands]\nhelp = r1\nnext_fighter = r2\n");
    // help (works everywhere) took R1 from next_item; next_item is earlier in the list, so help loses it.
    CHECK(c.commands_for_button(Button::R1) == std::vector{Command::NextItem});
    CHECK_FALSE(c.pad[static_cast<size_t>(Command::Help)]);
    CHECK(c.commands_for_button(Button::R2) == std::vector{Command::NextCategory, Command::NextFighter});
    CHECK(c.problems.size() == 1);
    CHECK(context_of(Command::NextFighter) == CommandContext::BattleAndMenu);
    CHECK(context_of(Command::Mechanic) == CommandContext::Battle);
    CHECK(context_of(Command::Help) == CommandContext::Everywhere);
    CHECK_FALSE(contexts_clash(Command::Guide, Command::NextFighter));
    CHECK_FALSE(contexts_clash(Command::WhereIsItem, Command::Mechanic));
    CHECK(contexts_clash(Command::NextFighter, Command::Mechanic));  // both in battle
    CHECK(contexts_clash(Command::Help, Command::Mechanic));
    CHECK(contexts_clash(Command::Help, Command::Guide));
    CHECK_FALSE(overlap(CommandContext::World, CommandContext::Menu));  // free for menu commands later
}

TEST_CASE("combat damage setting") {
    CHECK(default_config().damage == DamageMode::Each);
    CHECK(parse_config(default_config_text()).damage == DamageMode::Each);
    CHECK(parse_config("[combat]\ndamage = Total\n").damage == DamageMode::Total);
    CHECK(parse_config("[combat]\ndamage = instant\n").damage == DamageMode::Instant);
    const Config bad = parse_config("[combat]\ndamage = some\n");
    CHECK(bad.damage == DamageMode::Each);
    CHECK(bad.problems.size() == 1);
}

TEST_CASE("verbosity settings") {
    const Config d = default_config();
    CHECK_FALSE(d.repeat_skills);
    CHECK(d.prompt_targets);
    CHECK(d.character_switch);
    const Config c = parse_config("[verbosity]\nrepeat_skills = on\nprompt_targets = off\ncutscene_sounds = off\ncharacter_switch = off\n");
    CHECK(c.problems.empty());
    CHECK(c.repeat_skills);
    CHECK_FALSE(c.prompt_targets);
    const Config r = parse_config(config_text(c));
    CHECK(r.problems.empty());
    CHECK(r.repeat_skills);
    CHECK_FALSE(r.prompt_targets);
    // The beeps' own switch, up to 0.3.0: now their volumes, whatever the file says of those after it.
    CHECK(r.sound_volumes[sound_index("control_lost")] == 0);
    CHECK(r.sound_volumes[sound_index("control_back")] == 0);
    CHECK(parse_config("[verbosity]\ncutscene_sounds = false\n[sound_volumes]\ncontrol_lost = 100\n").sound_volumes[sound_index("control_lost")] == 0);
    CHECK(parse_config("[verbosity]\ncutscene_sounds = true\n").sound_volumes == default_sound_volumes());
    CHECK(parse_config("[speech]\ndamage = total\nrepeat_skills = on\n").repeat_skills);
    CHECK_FALSE(r.character_switch);
    CHECK(parse_config("[verbosity]\nrepeat_skills = maybe\nchatty = yes\n").problems.size() == 2);
}

TEST_CASE("navigation settings") {
    const Config d = default_config();
    CHECK(d.nav.auto_moves);
    CHECK(d.nav.ledge_guard);
    CHECK(d.nav.guide == GuideDirections::Both);
    const Config c = parse_config(
        "[navigation]\nledge_guard = off\ncue_volume = 140\nauto_moves = no\nbeacon = false\nrouter = grid\n");
    CHECK_FALSE(c.nav.ledge_guard);
    CHECK(c.nav.cue_volume == 100);  // clamped, and reported
    CHECK_FALSE(c.nav.auto_moves);
    CHECK(c.nav.guide == GuideDirections::Speech);  // the beacon's own switch, up to 0.3.0
    CHECK(parse_config("[navigation]\nbeacon = true\n").nav.guide == GuideDirections::Both);
    CHECK(parse_config("[navigation]\nguide_directions = Sound\n").nav.guide == GuideDirections::Sound);
    CHECK(parse_config("[navigation]\nguide_directions = loud\n").problems.size() == 1);
    CHECK(c.problems.size() == 2);  // the clamp, and router (no longer a setting)
    const Config t = parse_config(default_config_text());
    CHECK(t.problems.empty());
    CHECK(t.nav.ledge_guard);
    CHECK(d.nav.directions == DirectionWords::Camera);
    CHECK(parse_config("[navigation]\ndirections = Compass\n").nav.directions == DirectionWords::Compass);
    CHECK(d.nav.climb_guide == ClimbGuide::Both);
    CHECK(parse_config("[navigation]\nclimb_guide = Sounds\n").nav.climb_guide == ClimbGuide::Sounds);
    CHECK(parse_config("[navigation]\nclimb_guide = off\n").nav.climb_guide == ClimbGuide::Off);
    CHECK(parse_config("[navigation]\nclimb_guide = loud\n").nav.climb_guide == ClimbGuide::Both);
    CHECK(parse_config(default_config_text()).nav.climb_guide == ClimbGuide::Both);
    const Config m = parse_config("[navigation]\ndirections = north\n");
    CHECK(m.nav.directions == DirectionWords::Camera);
    CHECK(m.problems.size() == 1);
}

TEST_CASE("config: an older ini's own bindings win over a newer command's defaults") {
    const Config c = parse_config("[controller_commands]\nhelp = dpad_left\n[keyboard_commands]\nhelp = n\n");
    CHECK(c.commands_for_button(Button::DpadLeft) == std::vector{Command::Help});
    CHECK(c.commands_for_key('N') == std::vector{Command::Help});
    CHECK_FALSE(c.pad[static_cast<size_t>(Command::WhereAmI)].has_value());
}
