// Player input for the mod's own commands, kept apart from the game's.
//
// Controller: hooks both ways the game reads one, XInputGetState and, for PlayStation pads that
// Windows shows as themselves, Sony's own library inside the exe (core/sony_pad.h). Every snapshot
// runs through core::PadFilter, so the mod button and its chords are hidden from the game and
// a tap of the mod button still reaches it. With several pads, or one that comes both ways, one
// counts at a time (core/pad_arbiter.h): "the player's controller" below.
//
// Keyboard: polls the configured keys from a thread of its own while the game window is in front.
//
// Menu mode (the mod's settings menu): every controller press and keyboard key goes to the mod
// as a MenuEvent and the game sees none of it; inputs still held when it ends stay hidden until
// released. Keys are taken with a low-level keyboard hook, which can also block them.
//
// Commands are queued; the game thread takes them with take_commands().
#pragma once

#include <cstdint>
#include <optional>
#include "core/ledge_guard.h"
#include <string_view>
#include <string>
#include <vector>

#include "core/config.h"

namespace e33::input {

// Installs the controller hook and starts the keyboard thread. Call once, after MH_Initialize is
// allowed (MinHook may already be initialised by the engine layer). The two offsets are the build's
// (core/game_versions.h), 0 if not known.
bool install(const core::Config& config, uint32_t sony_read, uint32_t sony_read_state);

std::vector<core::Command> take_commands();

// New settings (mod button, hold time, command bindings), from now on.
void apply_config(const core::Config& config);

// The buttons (a bit each) that have something on a hold right now: with the mod button, a press of one waits
// to see which it is. All others act as they go down.
void set_holdable(uint32_t buttons);

struct MenuEvent {
    bool pad = false;                 // a controller button, else a key
    core::Button button{};            // pad: which (right stick directions included)
    int vk = 0;                       // key: the virtual key
    bool up = false;                  // pad: let go, not pressed
    std::string text;                 // key: the character it types with the current layout (UTF-8), if any
    int mods = 0;                     // key: core::kKeyCtrl and the others held with it
};
void set_menu_mode(bool on);
void set_key_capture(bool on);  // the menu waits for a key to bind: Alt with a key is one too
std::vector<MenuEvent> take_menu_events();

// Auto-walk: hold the left stick at (x, y), each -1..1, y up = forward, until switched off. If the
// player moves the stick themselves it switches off, and take_stick_override() reports it once.
void set_walk_stick(bool on, float x = 0, float y = 0);
bool take_stick_override();  // a movement key pressed since the last call counts too
// The same, but a stick already pushed counts only once it has been let go (the jump assist starts with
// the player leaning towards the jump).
void set_walk_stick_from_push();

// The buttons the game's jump and interact are on now (its own rebinding); none if they're on something
// that isn't a button here. X and Square until told.
void set_game_buttons(std::optional<core::Button> jump, std::optional<core::Button> interact);

// The jump assist. While armed, a press of the jump button that starts is held back until it's a tap (the game then
// gets it) or a hold, which take_jump_hold() reports once and the game never sees. The same goes for the jump key.
void arm_jump_hold(bool on);
bool take_jump_hold();

// The game's window has the focus (another window in front: false).
bool game_in_front();

// How long since the player last turned the camera themselves (right stick past its dead zone on
// the player's controller, as the game sees it, or any mouse movement); UINT64_MAX if never.
uint64_t look_input_age_ms();

// How many times the interact button has gone down on the player's controller as the game sees it (the player's or the
// mod's press), for the log.
uint32_t interact_presses();
// A button of the game's, on the controller (a bit each) and the keyboard (virtual keys), watched for taps as the game
// would see them; the mod's own chords don't count. For where the game keeps a press to itself (a CommonUI prompt).
void watch_button(uint32_t buttons, std::vector<int> keys);
uint64_t take_watched_tap();  // when the last tap since the last call began (GetTickCount64); 0: none
bool watched_held();
// The keyboard's: the game's interact key (its presses are counted too), and those that move the character.
void set_game_keys(int interact, int jump, std::vector<core::MoveKey> movement);
int key_from_engine(std::string_view name);  // "Tilde" -> its virtual key on this keyboard layout; 0 if it isn't a key

// Auto-moves: buttons pressed on the player's controller, after the mod's own filtering, so the
// game sees an ordinary press. press_button holds the button for `ms`; hold_button keeps it down
// until released. L2/R2 are pressed fully.
void press_button(core::Button b, unsigned ms);
void hold_button(core::Button b, bool down);
// Without a controller these and the walk stick reach nobody (ui/drive.cpp has another way): true if the game read one
// within the last second.
bool pad_live();
void tap_key(int vk, unsigned ms);  // presses a key of the keyboard, if the game's window is in front
void release_all_buttons();

// Ledge guard. The player's own left stick as last read from their controller (-1..1, y up), before any
// change of ours, and how long ago that was; and a block that takes the stick's push along (nx, ny)
// (stick space, a unit vector) out of what the game sees, until switched off. Movement keys that push that way are let
// go of in the game, and pressed again after if they're still held. They are too while the walk stick is on.
struct Stick {
    float x = 0, y = 0;
    uint64_t age_ms = UINT64_MAX;  // since the last controller read
};
Stick player_stick();
void set_stick_dead(double dead);  // the game's dead zone on each axis: the block works on what the game makes of the stick
Stick player_keys();  // the way the movement keys held now push: 0 or a unit vector
std::optional<Stick> walk_stick();  // where set_walk_stick holds it; none if it's off
void set_stick_block(bool on, float nx = 0, float ny = 0);

}  // namespace e33::input
