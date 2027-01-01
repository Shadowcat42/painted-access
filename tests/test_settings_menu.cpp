#include <ostream>
#include <string>
#include <vector>

#include <doctest/doctest.h>

#include "core/config.h"
#include "core/settings_menu.h"

using namespace e33::core;

namespace {
constexpr size_t idx(Command c) { return static_cast<size_t>(c); }

// Opens the menu and goes into the category at `cat` (0 = Speech).
SettingsMenu in_category(size_t cat, Config c = default_config()) {
    SettingsMenu m(c);
    m.open();
    for (size_t i = 0; i < cat; ++i) m.press(MenuKey::Down);
    m.press(MenuKey::Confirm);
    return m;
}

// Into a command category's group (0 = Navigation, 2 = Battle and menu pages).
SettingsMenu in_group(size_t cat, size_t group) {
    auto m = in_category(cat);
    for (size_t i = 0; i < group; ++i) m.press(MenuKey::Down);
    m.press(MenuKey::Confirm);
    return m;
}
}  // namespace

TEST_CASE("settings menu: command categories hold groups") {
    SettingsMenu m;
    m.open();
    for (int i = 0; i < 4; ++i) m.press(MenuKey::Down);
    CHECK(m.press(MenuKey::Confirm).speech == "Controller commands, Navigation, 1 of 4");
    CHECK(m.press(MenuKey::Down).speech == "Explore and marks, 2 of 4");
    CHECK(m.press(MenuKey::Confirm).speech == "Explore and marks, Explore sounds, right stick down, 1 of 4");
    CHECK(m.press(MenuKey::Back).speech == "Explore and marks, 2 of 4");
    CHECK(m.press(MenuKey::Back).speech == "Controller commands, 5 of 9");
}

TEST_CASE("settings menu: opening and moving through categories") {
    SettingsMenu m;
    CHECK(m.open().speech == "Settings, Speech, 1 of 9");
    CHECK(m.press(MenuKey::Up).speech == "Speech, 1 of 9");  // stays at the top
    CHECK(m.press(MenuKey::Down).speech == "Controller, 2 of 9");
    CHECK(m.press(MenuKey::Down).speech == "Navigation, 3 of 9");
    for (int i = 0; i < 10; ++i) m.press(MenuKey::Down);
    CHECK(m.press(MenuKey::Down).speech == "Help, 9 of 9");
    CHECK(m.press(MenuKey::Confirm).help);
    const auto back = m.press(MenuKey::Back);
    CHECK(back.closed);
    CHECK(back.speech == "Settings closed");
}

TEST_CASE("settings menu: a switch flips and says its new value") {
    auto m = in_category(2);  // Navigation: auto moves, ledge guard, guide directions, scanner range, direction words, climbing wall guidance
    CHECK(m.press(MenuKey::Down).speech == "Ledge guard, on, 2 of 16");
    const auto r = m.press(MenuKey::Confirm);
    CHECK(r.changed);
    CHECK(r.speech == "off");
    CHECK_FALSE(m.config().nav.ledge_guard);
    CHECK(m.press(MenuKey::Back).speech == "Navigation, 3 of 9");
}

TEST_CASE("settings menu: direction words switch between camera and compass") {
    auto m = in_category(2);
    for (int i = 0; i < 3; ++i) m.press(MenuKey::Down);
    CHECK(m.press(MenuKey::Down).speech == "Direction words, camera, 5 of 16");
    const auto r = m.press(MenuKey::Confirm);
    CHECK(r.changed);
    CHECK(r.speech == "compass");
    CHECK(m.config().nav.directions == DirectionWords::Compass);
    CHECK(m.press(MenuKey::Left).speech == "camera");
}

TEST_CASE("settings menu: guide directions by speech, sound or both") {
    auto m = in_category(2);
    m.press(MenuKey::Down);
    CHECK(m.press(MenuKey::Down).speech == "Guide directions, speech and sound, 3 of 16");
    CHECK(m.config().nav.guide_speaks());
    CHECK(m.config().nav.guide_ticks());
    CHECK(m.press(MenuKey::Right).speech == "speech");
    CHECK(m.config().nav.guide_speaks());
    CHECK_FALSE(m.config().nav.guide_ticks());
    CHECK(m.press(MenuKey::Confirm).speech == "sound");
    CHECK_FALSE(m.config().nav.guide_speaks());
    CHECK(m.config().nav.guide_ticks());
    CHECK(m.press(MenuKey::Right).speech == "speech and sound");
    CHECK(m.press(MenuKey::Left).speech == "sound");
}

TEST_CASE("settings menu: climbing wall guidance cycles both ways") {
    auto m = in_category(2);
    for (int i = 0; i < 4; ++i) m.press(MenuKey::Down);
    CHECK(m.press(MenuKey::Down).speech == "Climbing wall guidance, speech and sounds, 6 of 16");
    CHECK(m.press(MenuKey::Right).speech == "speech");
    CHECK(m.press(MenuKey::Right).speech == "sounds");
    CHECK(m.press(MenuKey::Right).speech == "off");
    CHECK(m.config().nav.climb_guide == ClimbGuide::Off);
    CHECK(m.press(MenuKey::Right).speech == "speech and sounds");
    CHECK(m.press(MenuKey::Left).speech == "off");
}

TEST_CASE("settings menu: numbers step and stop at their limits") {
    auto m = in_category(6);  // the volume for all sounds, 80
    CHECK(m.press(MenuKey::Right).speech == "90 percent");
    CHECK(m.press(MenuKey::Right).speech == "100 percent");
    const auto top = m.press(MenuKey::Right);
    CHECK_FALSE(top.changed);
    CHECK(top.speech == "100 percent");
    for (int i = 0; i < 10; ++i) m.press(MenuKey::Left);
    CHECK(m.config().nav.cue_volume == 0);
    CHECK(m.press(MenuKey::Up).speech == "All sounds, volume, off, 1 of 7");
}

TEST_CASE("settings menu: scanner range") {
    auto m = in_category(2);
    for (int i = 0; i < 2; ++i) m.press(MenuKey::Down);
    CHECK(m.press(MenuKey::Down).speech == "Scanner range, 100 metres, 4 of 16");
    for (const char* v : {"125 metres", "150 metres"}) CHECK(m.press(MenuKey::Right).speech == v);
    CHECK_FALSE(m.press(MenuKey::Right).changed);
    CHECK(m.press(MenuKey::Left).speech == "125 metres");
    for (int i = 0; i < 10; ++i) m.press(MenuKey::Left);
    CHECK(m.config().nav.scan_range == 25);
}

TEST_CASE("settings menu: damage cycles both ways") {
    auto m = in_group(0, 1);  // Speech, Battle: repeat skills, damage
    m.press(MenuKey::Down);
    CHECK(m.press(MenuKey::Right).speech == "total");
    CHECK(m.press(MenuKey::Right).speech == "instant");
    CHECK(m.press(MenuKey::Right).speech == "each hit");
    CHECK(m.press(MenuKey::Left).speech == "instant");
}

TEST_CASE("settings menu: button names switch every button's name") {
    auto m = in_group(0, 0);  // Speech, General: conversations, subtitles, say mod, button names
    for (int i = 0; i < 3; ++i) m.press(MenuKey::Down);
    CHECK(m.press(MenuKey::Confirm).speech == "Xbox");
    CHECK(m.config().button_name(Button::Cross) == "A");
    CHECK(m.config().names == ButtonNames::Xbox);
}

TEST_CASE("settings menu: binding a chord swaps with the command that had it") {
    auto m = in_group(4, 0);  // controller commands, navigation: first is next item (R1)
    CHECK(m.press(MenuKey::Confirm).speech == "Press or hold a button for Next item. Select cancels.");
    CHECK(m.capture() == Capture::PadButton);
    const auto r = m.pad_button(Button::L1);  // previous item's
    CHECK(r.changed);
    CHECK(r.speech == "L1, Previous item now on R1");
    CHECK(m.config().pad[idx(Command::NextItem)] == Button::L1);
    CHECK(m.config().pad[idx(Command::PreviousItem)] == Button::R1);
    CHECK(m.capture() == Capture::None);
}

TEST_CASE("settings menu: a hold is a binding of its own") {
    auto m = in_group(4, 0);
    m.press(MenuKey::Confirm);
    CHECK(m.pad_up(Button::Cross).speech.empty());  // the X that chose the command, let go
    CHECK(m.pad_down(Button::L1, 1000).speech.empty());
    CHECK(m.pad_time(1000 + kChordHoldMs - 1).speech.empty());
    auto r = m.pad_time(1000 + kChordHoldMs);
    CHECK(r.changed);
    CHECK(r.speech == "hold L1");
    CHECK(m.config().pad[idx(Command::NextItem)] == Chord(Button::L1, true));
    CHECK(m.config().pad[idx(Command::PreviousItem)] == Button::L1);  // kept
    CHECK(m.pad_up(Button::L1).speech.empty());

    m.press(MenuKey::Confirm);  // the hold X that hide has: they swap
    m.pad_down(Button::Cross, 3000);
    CHECK(m.pad_time(4000).speech == "hold X, Hide or unhide selected item now on hold L1");

    m.press(MenuKey::Confirm);  // let go early: a press
    m.pad_down(Button::R1, 5000);
    CHECK(m.pad_time(5100).speech.empty());
    CHECK(m.pad_up(Button::R1).speech == "R1");

    m.press(MenuKey::Confirm);
    CHECK(m.pad_down(Button::Share, 6000).speech == "Cancelled");
    CHECK(m.capture() == Capture::None);
    m.press(MenuKey::Confirm);
    m.pad_down(Button::L2, 7000);
    m.cancel();
    CHECK(m.pad_time(9000).speech.empty());
}

TEST_CASE("settings menu: the mod button takes a held binding's button too") {
    auto m = in_category(1);
    m.press(MenuKey::Confirm);
    const auto r = m.pad_down(Button::Cross, 0);  // at once: a mod button isn't held or pressed
    CHECK(r.changed);
    CHECK(m.config().pad[idx(Command::HideItem)] == Chord(Button::Share, true));
    CHECK(m.config().pad[idx(Command::WhereIsItem)] == Button::Share);
}

TEST_CASE("settings menu: a battle command may share a world command's button") {
    auto m = in_group(4, 2);  // battle: first is next fighter
    m.press(MenuKey::Confirm);
    const auto r = m.pad_button(Button::R1);  // next item's, a world command
    CHECK(r.speech == "R1");
    CHECK(m.config().pad[idx(Command::NextItem)] == Button::R1);
}

TEST_CASE("settings menu: a command that works everywhere swaps with a battle command") {
    auto m = in_group(4, 2);
    m.press(MenuKey::Confirm);
    m.pad_button(Button::Circle);  // repeat last line's
    CHECK(m.config().pad[idx(Command::NextFighter)] == Button::Circle);
    CHECK(m.config().pad[idx(Command::RepeatLast)] == Button::RStickRight);
}

TEST_CASE("settings menu: the mod button cancels a capture; Square or Backspace unbinds") {
    auto m = in_group(4, 0);
    m.press(MenuKey::Confirm);
    CHECK(m.pad_button(Button::Share).speech == "Cancelled");
    CHECK(m.config().pad[0] == Button::R1);
    CHECK(m.press(MenuKey::Clear).speech == "unbound");
    CHECK_FALSE(m.config().pad[0]);
}

TEST_CASE("settings menu: keys are captured, checked and swapped") {
    auto m = in_group(5, 0);  // keyboard commands, navigation: next item (.)
    CHECK(m.press(MenuKey::Confirm).speech == "Press a key for Next item. Escape cancels, Backspace unbinds.");
    CHECK(m.key(0x0D).speech == "That key can't be used. Press another, or Escape.");  // Enter
    CHECK(m.key(0x26).speech == "Arrows need Control, Alt or Shift. Press another, or Escape.");
    CHECK(m.key(0x26 | kKeyCtrl).speech == "Control Up Arrow");
    CHECK(parse_config(config_text(m.config())).keys[0] == (0x26 | kKeyCtrl));
    m.press(MenuKey::Confirm);
    m.key(0xBE);
    m.press(MenuKey::Confirm);
    CHECK(m.capture() == Capture::Key);
    const auto r = m.key(0xDB);  // [, previous category's
    CHECK(r.speech == "left bracket, Previous category now on period");
    CHECK(m.config().keys[idx(Command::PreviousCategory)] == 0xBE);
    m.press(MenuKey::Confirm);
    CHECK(m.key(0x08).speech == "unbound");
    CHECK(m.config().keys[0] == 0);
}

TEST_CASE("settings menu: a new mod button takes no command with it") {
    auto m = in_category(1);  // controller: mod button
    CHECK(m.press(MenuKey::Confirm).speech == "Press the new mod button. Select keeps it.");
    CHECK(m.pad_button(Button::RStickUp).speech == "A stick direction can't be the mod button. Press a button.");
    const auto r = m.pad_button(Button::L3);  // reset speech's chord
    CHECK(r.speech == "L3, Reset speech now on Select");
    CHECK(m.config().mod_button == Button::L3);
    CHECK(m.config().pad[idx(Command::ResetSpeech)] == Button::Share);
}

TEST_CASE("config text: what the menu writes reads back the same") {
    Config c = default_config();
    apply_button_names(c, ButtonNames::Xbox);
    c.button_names[static_cast<size_t>(Button::Cross)] = "jump button";
    c.hold_ms = 300;
    c.damage = DamageMode::Instant;
    c.nav.guide = GuideDirections::Sound;
    c.nav.cue_volume = 40;
    c.nav.directions = DirectionWords::Compass;
    c.pad[idx(Command::DropMark)] = Button::RStickDown;
    c.pad[idx(Command::Explore)].reset();  // right stick down's default
    c.pad[idx(Command::Help)] = Chord(Button::DpadUp, true);
    c.read_dialogue = false;
    c.keys[idx(Command::Settings)] = 'Y';
    const Config r = parse_config(config_text(c));
    CHECK(r.problems.empty());
    CHECK(r.names == ButtonNames::Xbox);
    CHECK(r.button_name(Button::Cross) == "jump button");
    CHECK(r.button_name(Button::Circle) == "B");
    CHECK(r.hold_ms == 300);
    CHECK(r.damage == DamageMode::Instant);
    CHECK(r.nav.guide == GuideDirections::Sound);
    CHECK(r.nav.cue_volume == 40);
    CHECK(r.nav.directions == DirectionWords::Compass);
    CHECK_FALSE(r.read_dialogue);
    CHECK(r.read_subtitles);
    CHECK(r.pad == c.pad);
    CHECK(r.keys == c.keys);
}

TEST_CASE("defaults: settings on Options and F2, help on F1 only") {
    const Config c = default_config();
    CHECK(c.pad[idx(Command::Settings)] == Button::Options);
    CHECK(c.keys[idx(Command::Settings)] == 0x71);
    CHECK_FALSE(c.pad[idx(Command::Help)]);
    CHECK(c.keys[idx(Command::Help)] == 0x70);
    CHECK(parse_config(default_config_text()).problems.empty());
}

TEST_CASE("settings menu: speech switches and the sound glossary") {
    auto m = in_group(0, 0);
    CHECK(m.press(MenuKey::Down).speech == "Read subtitles, on, 2 of 4");
    CHECK(m.press(MenuKey::Confirm).speech == "off");
    CHECK_FALSE(m.config().read_subtitles);
    SettingsMenu g;
    g.open();
    for (int i = 0; i < 6; ++i) g.press(MenuKey::Down);
    const auto cat = g.press(MenuKey::Confirm);
    CHECK(cat.speech == "Sound glossary and volumes, All sounds, volume, 80 percent, 1 of 7");
    CHECK(g.press(MenuKey::Confirm).speech == "90 percent");  // an entry of its own, not a group
    CHECK(g.press(MenuKey::Down).speech == "Guide and autowalk, 2 of 7");
    CHECK(g.press(MenuKey::Down).speech == "Edges, climbing and platforms, 3 of 7");
    CHECK(g.press(MenuKey::Confirm).speech == "Edges, climbing and platforms, Edge warning, 100 percent, 1 of 8");
    g.press(MenuKey::Down);
    const auto r = g.press(MenuKey::Confirm);
    CHECK(r.play_cue == 1);
    CHECK_FALSE(r.changed);
    CHECK(r.speech.empty());
    CHECK(g.press(MenuKey::Back).speech == "Edges, climbing and platforms, 3 of 7");
    g.press(MenuKey::Up);
    CHECK(g.press(MenuKey::Up).speech == "All sounds, volume, 90 percent, 1 of 7");
    CHECK(g.press(MenuKey::Back).speech == "Sound glossary and volumes, 7 of 9");
}

TEST_CASE("settings menu: the glossary's groups hold every sound once") {
    std::vector<int> times(glossary_sounds.size());
    for (size_t group = 1; group <= 6; ++group) {
        auto m = in_group(6, group);
        std::string last;
        for (;;) {
            const int cue = m.press(MenuKey::Confirm).play_cue;
            REQUIRE(cue >= 0);
            ++times[static_cast<size_t>(cue)];
            const std::string now = m.press(MenuKey::Down).speech;
            if (now == last) break;  // it stayed where it was: the end of the group
            last = now;
        }
    }
    for (const int n : times) CHECK(n == 1);
}

TEST_CASE("settings menu: each sound has its own volume, heard as it changes") {
    auto m = in_group(6, 2);
    const auto r = m.press(MenuKey::Left);  // the edge warning
    CHECK(r.changed);
    CHECK(r.speech == "90 percent");
    CHECK(r.play_cue == 0);
    CHECK(m.config().sound_volumes[sound_index("edge")] == 90);
    CHECK(m.config().sound_volumes[sound_index("jump")] == 100);
    // The second warning is the same sound, lower: one volume for both.
    CHECK(m.press(MenuKey::Down).speech == "Warning for a drop that sends you back to a checkpoint, 90 percent, 2 of 8");
    for (int i = 0; i < 20; ++i) m.press(MenuKey::Right);
    CHECK(m.config().sound_volumes[sound_index("edge")] == 200);
    const auto top = m.press(MenuKey::Right);
    CHECK_FALSE(top.changed);
    CHECK(top.play_cue == 1);
    for (int i = 0; i < 25; ++i) m.press(MenuKey::Left);
    CHECK(m.press(MenuKey::Left).speech == "off");
}

TEST_CASE("sounds: every glossary entry has one, and every one is in the glossary") {
    for (const auto id : glossary_sounds) CHECK(sound_index(id) < kSoundCount);
    for (const auto id : sound_ids) CHECK(std::find(glossary_sounds.begin(), glossary_sounds.end(), id) != glossary_sounds.end());
}

TEST_CASE("config text: scanner range and sound volumes") {
    Config c = default_config();
    CHECK(c.nav.scan_range == 100);
    CHECK(parse_config(default_config_text()).nav.scan_range == 100);
    CHECK(parse_config("").nav.scan_range == 100);
    CHECK(parse_config("[navigation]\nbeacon = on\n").nav.scan_range == 150);  // from before it could be set
    CHECK(parse_config("[navigation]\nscan_range = 75\n").nav.scan_range == 75);
    c.nav.scan_range = 50;
    c.sound_volumes[sound_index("climb_hold")] = 0;
    c.sound_volumes[sound_index("control_back")] = 170;
    const Config r = parse_config(config_text(c));
    CHECK(r.problems.empty());
    CHECK(r.nav.scan_range == 50);
    CHECK(r.sound_volumes == c.sound_volumes);
    const Config bad = parse_config("[sound_volumes]\nedge = 300\nnonsense = 5\nloot = loud\n");
    CHECK(bad.problems.size() == 3);
    CHECK(bad.sound_volumes[sound_index("edge")] == 200);
    CHECK(bad.sound_volumes[sound_index("loot")] == 100);
}

TEST_CASE("settings menu: assists start off, awareness cycles both ways") {
    auto m = in_category(3);
    CHECK(m.config().assists.awareness == Awareness::Normal);
    CHECK_FALSE(m.config().assists.wider_windows);
    CHECK_FALSE(m.config().assists.strike_reach);
    CHECK_FALSE(m.config().assists.strike_ping);
    const auto first = m.press(MenuKey::Up);
    CHECK(first.speech == "Wider dodge and parry windows, off, 1 of 10");
    const auto on = m.press(MenuKey::Confirm);
    CHECK(on.changed);
    CHECK(on.speech == "on");
    CHECK(m.config().assists.wider_windows);
    CHECK(m.press(MenuKey::Down).speech == "Dodge and parry cue, off, 2 of 10");
    CHECK(m.press(MenuKey::Down).speech == "Dodge and parry cue, time before the hit, 300 milliseconds, 3 of 10");
    CHECK(m.press(MenuKey::Right).speech == "325 milliseconds");
    CHECK(m.config().assists.press_lead == 325);
    CHECK(m.press(MenuKey::Down).speech == "Longer strike reach, off, 4 of 10");
    CHECK(m.press(MenuKey::Down).speech == "Strike range ping, off, 5 of 10");
    CHECK(m.press(MenuKey::Down).speech == "Enemies don't wander, off, 6 of 10");
    CHECK(m.press(MenuKey::Down).speech == "Enemy awareness, normal, 7 of 10");
    CHECK(m.press(MenuKey::Right).speech == "reduced");
    CHECK(m.press(MenuKey::Right).speech == "none");
    CHECK(m.press(MenuKey::Right).speech == "normal");
    CHECK(m.press(MenuKey::Left).speech == "none");
    CHECK(m.config().assists.awareness == Awareness::None);
    CHECK(m.press(MenuKey::Down).speech == "Guide: hold X to have a jump or climb done for you, off, 8 of 10");
    CHECK(m.press(MenuKey::Confirm).speech == "on");
    CHECK(m.config().assists.jump_help);
    CHECK(m.press(MenuKey::Down).speech == "World map: travel to entrances you've been to, off, 9 of 10");
    m.press(MenuKey::Confirm);
    CHECK(m.config().assists.map_travel);
    CHECK(m.press(MenuKey::Down).speech == "Autoaim for shots, off, 10 of 10");
    m.press(MenuKey::Confirm);
    CHECK(m.config().assists.auto_aim);
}

TEST_CASE("settings menu: speech in three groups") {
    auto m = in_category(0);
    CHECK(m.press(MenuKey::Up).speech == "General, 1 of 3");
    CHECK(m.press(MenuKey::Down).speech == "Battle, 2 of 3");
    CHECK(m.press(MenuKey::Confirm).speech == "Battle, Read skills and items every time you open them, off, 1 of 2");
    CHECK(m.press(MenuKey::Confirm).speech == "on");
    CHECK(m.config().repeat_skills);
    CHECK(m.press(MenuKey::Back).speech == "Battle, 2 of 3");
    CHECK(m.press(MenuKey::Down).speech == "Navigation, 3 of 3");
    const std::pair<std::string, bool Config::*> lines[] = {
        {"Distance left while guiding", &Config::say_distance},
        {"Route search updates", &Config::say_search},
        {"New direction when the game turns the camera", &Config::say_facing},
        {"Walking and running", &Config::say_pace},
        {"Esquie and camp prompts", &Config::say_ride_camp},
        {"Names of flags you come near", &Config::say_flags},
        {"Interaction prompts say what they're for", &Config::prompt_targets},
        {"Say who you switch to while exploring", &Config::character_switch},
    };
    std::string heard = m.press(MenuKey::Confirm).speech;
    int i = 0;
    for (const auto& [label, flag] : lines) {
        CHECK(heard == (i == 0 ? "Navigation, " : "") + label + ", on, " + std::to_string(i + 1) + " of 8");
        CHECK(m.press(MenuKey::Confirm).speech == "off");
        CHECK_FALSE(m.config().*flag);
        ++i;
        heard = m.press(MenuKey::Down).speech;
    }
    const Config r = parse_config(config_text(m.config()));
    CHECK(r.problems.empty());
    CHECK(r.repeat_skills);
    for (const auto& line : lines) CHECK_FALSE(r.*(line.second));
}

TEST_CASE("config text: assists read back the same") {
    Config c = default_config();
    CHECK(parse_config(config_text(c)).assists.awareness == Awareness::Normal);
    c.assists.wider_windows = true;
    c.assists.press_cue = true;
    c.assists.press_lead = 450;
    c.assists.strike_reach = true;
    c.assists.strike_ping = true;
    c.assists.enemies_stay = true;
    c.assists.jump_help = true;
    c.assists.map_travel = true;
    c.assists.auto_aim = true;
    c.assists.awareness = Awareness::Reduced;
    const Config r = parse_config(config_text(c));
    CHECK(r.problems.empty());
    CHECK(r.assists.wider_windows);
    CHECK(r.assists.press_cue);
    CHECK(r.assists.press_lead == 450);
    CHECK(parse_config("[assists]\npress_lead = 5000\n").assists.press_lead == 800);
    CHECK(r.assists.strike_reach);
    CHECK(r.assists.strike_ping);
    CHECK(r.assists.enemies_stay);
    CHECK(r.assists.jump_help);
    CHECK(r.assists.map_travel);
    CHECK(r.assists.auto_aim);
    CHECK(r.assists.awareness == Awareness::Reduced);
    CHECK(parse_config("[assists]\nenemy_awareness = None\n").assists.awareness == Awareness::None);
    const Config bad = parse_config("[assists]\nenemy_awareness = sleepy\n");
    CHECK(bad.assists.awareness == Awareness::Normal);
    CHECK(bad.problems.size() == 1);
}

TEST_CASE("settings menu: update check") {
    auto m = in_category(7);  // Updates
    CHECK(m.press(MenuKey::Up).speech == "Check for updates when the game starts, on, 1 of 3");
    const auto r = m.press(MenuKey::Confirm);
    CHECK(r.changed);
    CHECK_FALSE(r.check_updates);
    CHECK_FALSE(m.config().update_check);
    CHECK(m.press(MenuKey::Down).speech == "Check for updates now, 2 of 3");
    const auto now = m.press(MenuKey::Confirm);
    CHECK(now.check_updates);
    CHECK_FALSE(now.changed);
    CHECK_FALSE(m.press(MenuKey::Right).check_updates);  // only Confirm starts it
    CHECK(m.press(MenuKey::Down).speech == "Download ready-made maps, 3 of 3");
    CHECK_FALSE(m.press(MenuKey::Right).download_maps);
    CHECK(m.press(MenuKey::Confirm).download_maps);
    // The download's progress, on its entry.
    CHECK(m.map_download(0, 1000).empty());
    CHECK(m.map_download(9, 9000).empty());
    CHECK(m.map_download(12, 9100) == "12 percent");
    CHECK(m.map_download(25, 11000).empty());  // too soon
    CHECK(m.map_download(41, 12200) == "41 percent");
    m.press(MenuKey::Up);
    CHECK(m.map_download(60, 20000).empty());
    CHECK(m.press(MenuKey::Down).speech == "Download ready-made maps, downloading, 60 percent, 3 of 3");
    CHECK(m.map_download(61, 30000).empty());
    CHECK(m.map_download(std::nullopt, 40000).empty());
    m.press(MenuKey::Up);
    CHECK(m.press(MenuKey::Down).speech == "Download ready-made maps, 3 of 3");
    CHECK_FALSE(parse_config(config_text(m.config())).update_check);
    CHECK(parse_config("[updates]\ncheck = true\n").update_check);
}
