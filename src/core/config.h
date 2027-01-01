// The player's settings: paintedaccess.ini in the mod's folder. Which controller button opens the mod
// layer, which button or key runs each mod command, and what the buttons are called when the mod
// speaks them. Pure: no Windows, no engine. Key codes are Windows virtual-key numbers, which are
// fixed values, so this file needs no Windows header.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/sounds.h"

namespace e33::core {

// Controller buttons, PlayStation names. The XInput backend maps Xbox positions onto these.
enum class Button : uint8_t {
    Cross, Circle, Square, Triangle,
    L1, R1, L2, R2, L3, R3,
    Share, Options,
    DpadUp, DpadDown, DpadLeft, DpadRight,
    // Right stick pushed past a threshold, one direction at a time: usable only as mod chords.
    RStickUp, RStickDown, RStickLeft, RStickRight,
    Count
};
inline constexpr size_t kButtonCount = static_cast<size_t>(Button::Count);
constexpr uint32_t bit(Button b) { return 1u << static_cast<unsigned>(b); }

// What sets off a command while the mod button is held: a button pressed, or one held kChordHoldMs. The two are
// separate bindings, so one button can have a command on each.
struct Chord {
    Button button{};
    bool hold = false;
    constexpr Chord() = default;
    constexpr Chord(Button b, bool held = false) : button(b), hold(held) {}
    friend constexpr bool operator==(const Chord&, const Chord&) = default;
};
inline constexpr uint64_t kChordHoldMs = 500;

// Mod commands. Order matches strings::command_names.
enum class Command : uint8_t {
    NextItem, PreviousItem, NextCategory, PreviousCategory, WhereIsItem,
    Guide, AutoWalk, Facing, SnapCamera, SnapCameraLeft, SnapCameraRight, LedgeGuard, Objective, Help, Settings, RepeatLast, ResetSpeech,
    NextFighter, PreviousFighter, NextLine, PreviousLine, Mechanic,
    Explore, DropMark, DeleteMark, RenameMark, HideItem,
    ScreenButtons,
    Resource, Hp, Ap,
    WhereAmI,
    Describe,
    Travel,
    Unexplored,
    Count
};

// Where a command works: one or more of these. Only one is on at a time (core/play_state.h), so
// commands with none in common may share a button or key.
//   World: walking freely, and the world map screen. Battle. Menu: every other time, that is menus,
//   shops, conversations, cutscenes, the title screen.
enum class CommandContext : uint8_t { World = 1, Battle = 2, Menu = 4, BattleAndMenu = Battle | Menu, Everywhere = World | Battle | Menu };
constexpr bool overlap(CommandContext a, CommandContext b) { return (static_cast<uint8_t>(a) & static_cast<uint8_t>(b)) != 0; }
CommandContext context_of(Command c);
std::string_view context_id(CommandContext c);  // for the log
inline constexpr size_t kCommandCount = static_cast<size_t>(Command::Count);

enum class ButtonNames : uint8_t { PlayStation, Xbox };

// [navigation] directions: how guide and the scanner say where things are.
//   Camera: relative to where the camera looks ("ahead left"), as the stick moves.
//   Compass: the level's compass points, as the game's compass shows them ("northwest").
enum class DirectionWords : uint8_t { Camera, Compass };

// [navigation] climb_guide: on a climbing wall, the ways on from each handhold, as words, sounds
// (one per way: panned across, pitched by height), both, or neither.
enum class ClimbGuide : uint8_t { Both, Speech, Sounds, Off };
// [navigation] guide_directions: how guide says which way to go and how far: words, the beacon (a tick from that
// way), or both. What to do (a jump, a climb, what's in the way) is always said.
enum class GuideDirections : uint8_t { Both, Speech, Sound };
// [navigation] explore_pings: everything on one beat, or one thing after another.
enum class ExplorePings : uint8_t { Together, InTurn };

// [navigation] scan_range, metres.
inline constexpr int kScanRangeStep = 25, kScanRangeMax = 150;

// [navigation]. Everything not yet tested in game starts off (see docs/navigation.md).
// Player preferences only; how the map and routes work isn't a setting.
struct NavConfig {
    bool auto_moves = true;   // auto-walk jumps, climbs and uses traversal points itself
    bool ledge_guard = true;  // also toggled by its command
    GuideDirections guide = GuideDirections::Both;
    bool guide_speaks() const { return guide != GuideDirections::Sound; }
    bool guide_ticks() const { return guide != GuideDirections::Speech; }
    int scan_range = 100;     // metres: how far the scanner lists things; 150 for a file from before it could be set
    int cue_volume = 80;      // percent; 0 = no sound cues (navigation and battle)
    DirectionWords directions = DirectionWords::Camera;
    ClimbGuide climb_guide = ClimbGuide::Both;
    // Explore mode: sounds for the surroundings while walking freely (docs/navigation.md).
    bool explore = false;            // on at start; its command toggles it
    bool explore_walls = true;       // the wall hum
    bool explore_things = true;      // pings for loot and other things to use
    bool explore_people = true;      // pings for people
    bool explore_exits = true;       // pings for exits
    bool explore_traversal = true;   // ladders, ropes, grapples, jump spots, climbing walls
    ExplorePings explore_pings = ExplorePings::Together;
    bool explore_enemies = true;     // enemies to fight
    bool explore_ways = true;        // at a fork, a sound towards each way on
    bool explore_breakables = true;  // crates, barrels and lamps that can be smashed (quieter)
};

// [speech] damage: how the damage numbers the game pops up are spoken.
//   Each: once the target's HP settles, every hit's number together ("Goblu, 25, 30").
//   Total: the same, with the hits added up ("Goblu, 55").
//   Instant: each number as it appears; no health line after (the review lists have it).
enum class DamageMode : uint8_t { Each, Total, Instant };

// [assists] enemy_awareness: how readily enemies in the world notice the player.
//   Normal: as the game has it. Reduced: they see half as far and take twice as long to notice.
//   None: they never notice; walking into one, or striking it, still starts the battle.
enum class Awareness : uint8_t { Normal, Reduced, None };

// [assists]: help beyond what a sighted player gets, for a player who wants it. All off by default
// (the user's call, 2026-12-17): unlike the rest of the mod, these change the game, not just read it.
struct AssistConfig {
    bool wider_windows = false;  // dodge and parry windows as wide as on Story difficulty
    // A sound just before each enemy hit, press_lead ms ahead of it (real time, slow motion included).
    bool press_cue = false;
    int press_lead = 300;
    bool strike_reach = false;   // the world strike reaches further and wider
    bool enemies_stay = false;   // world enemies don't wander; they still chase if they notice you
    bool strike_ping = false;    // a ping from an enemy within strike reach
    Awareness awareness = Awareness::Normal;
    bool jump_help = false;      // guide: holding X at a jump or climb does that one move for the player
    bool map_travel = false;     // on the world map: straight to an entrance the player has been to
    bool auto_aim = false;       // free aim, in battle and in the world: the camera turns to the target by itself
};

struct Config {
    Button mod_button = Button::Share;
    Button jump_button = Button::Cross;  // what the game has jump on; for the menu's words, not a setting
    std::string jump_key;                // the same on the keyboard, in words, while that's what the player uses
    ButtonNames names = ButtonNames::PlayStation;  // the preset button_names was set from
    int hold_ms = 100;
    bool announce_mod_layer = false;
    DamageMode damage = DamageMode::Each;  // [speech] damage = each | total | instant
    bool read_dialogue = true;   // [speech] dialogue: conversation boxes are read as they appear; off: only lines with no sound
    bool read_subtitles = true;  // [speech] subtitles: lines spoken with no box (in battle, cutscenes)
    // Also [speech]: how much is said where either way is reasonable. What to do on the way (a jump, what's blocking it,
    // no way any further, arriving) and answers to commands have no switch.
    bool repeat_skills = false;  // the skill, item and gradient wheels are read in full each time they open
    bool prompt_targets = true;  // an interaction prompt also says what it's for ("Square, Interact, Expedition flag")
    bool character_switch = true;  // the name of who the player switches to while exploring
    bool say_distance = true;  // guide: the metres left, counted down
    bool say_search = true;  // guide and autowalk: how the search for a route is going
    bool say_facing = true;  // "Facing north" when the game turns the camera by itself
    bool say_pace = true;  // "Walking" and "Running" when the pace changes
    bool say_ride_camp = true;  // on the world map: when camping, and riding with Esquie, become possible or stop being so
    bool say_flags = true;  // "Near ..." as the player comes to a flag
    SoundVolumes sound_volumes = default_sound_volumes();  // [sound_volumes], percent, by sound
    NavConfig nav;
    AssistConfig assists;
    bool update_check = true;    // [updates] check: look for a new version when the game starts
    std::array<std::string, kButtonCount> button_names;      // what speech calls each button
    std::array<std::optional<Chord>, kCommandCount> pad{};   // pressed or held while the mod button is held
    std::array<int, kCommandCount> keys{};                   // a key (see below), 0 = none
    std::vector<std::string> problems;                       // lines that could not be used, for the log

    std::string_view button_name(Button b) const { return button_names[static_cast<size_t>(b)]; }
    // Every command on this input; no two work in the same context.
    std::vector<Command> commands_for_button(Chord c) const;
    std::string chord_name(Chord c) const;  // "X", "hold X"
    std::vector<Command> commands_for_key(int vk) const;
};

// A key as bound: its virtual-key code, plus these for what's held with it.
inline constexpr int kKeyCtrl = 0x100, kKeyAlt = 0x200, kKeyShift = 0x400;
constexpr int key_code(int key) { return key & 0xFF; }
constexpr int key_mods(int key) { return key & (kKeyCtrl | kKeyAlt | kKeyShift); }

Config default_config();

// Reads an ini text on top of the defaults. Anything it can't use is skipped and described in
// `problems`; it never fails as a whole.
Config parse_config(std::string_view text);

// The ini text for a config: every setting with its comment. Written when no file exists, and
// whenever the settings menu changes something.
std::string config_text(const Config& c);
std::string default_config_text();
// Button names from a preset (the per-button names in [button_names] are set over it).
void apply_button_names(Config& c, ButtonNames preset);
// True if commands a and b can't share an input: some context has both.
bool contexts_clash(Command a, Command b);
// True if the key can be bound: letters, digits, F1-F24, numpad digits, and the named keys, alone or
// with Ctrl, Alt or Shift. Arrows need one of those: alone they move through the game's menus.
bool bindable_key(int key);
constexpr bool arrow_key(int key) { return key_code(key) >= 0x25 && key_code(key) <= 0x28; }

// Names as written in the ini.
std::string_view command_id(Command c);
std::string_view button_id(Button b);
std::string_view climb_guide_id(ClimbGuide g);  // its ini value
std::string_view guide_directions_id(GuideDirections g);
std::string_view awareness_id(Awareness a);     // its ini value
std::optional<Button> parse_button(std::string_view name);  // PlayStation or Xbox names
std::string chord_id(Chord c);                              // "cross", "hold cross"
std::optional<Chord> parse_chord(std::string_view name);
std::optional<int> parse_key(std::string_view name);        // "]", "ctrl+up"; 0 for "none"
std::string key_ini_name(int key);
// Unreal's key names: "Gamepad_FaceButton_Bottom" -> Cross. Triggers' axis names count too.
std::optional<Button> button_from_engine_key(std::string_view key);
std::string key_spoken_name(int key);  // "right bracket", "Control Up Arrow"

}  // namespace e33::core
