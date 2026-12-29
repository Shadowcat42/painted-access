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
};
void set_menu_mode(bool on);
std::vector<MenuEvent> take_menu_events();

// Auto-walk: hold the left stick at (x, y), each -1..1, y up = forward, until switched off. If the
// player moves the stick themselves it switches off, and take_stick_override() reports it once.
void set_walk_stick(bool on, float x = 0, float y = 0);
bool take_stick_override();
// The same, but a stick already pushed counts only once it has been let go (the jump assist starts with
// the player leaning towards the jump).
void set_walk_stick_from_push();

// The jump assist. While armed, a press of X that starts is held back until it's a tap (the game then
// gets it) or a hold, which take_jump_hold() reports once and the game never sees.
void arm_jump_hold(bool on);
bool take_jump_hold();

// The game's window has the focus (another window in front: false).
bool game_in_front();

// How long since the player last turned the camera themselves (right stick past its dead zone on
// the player's controller, as the game sees it, or any mouse movement); UINT64_MAX if never.
uint64_t look_input_age_ms();

// How many times Square has gone down on the player's controller as the game sees it (the player's or the
// mod's press), for the log.
uint32_t square_presses();

// Auto-moves: buttons pressed on the player's controller, after the mod's own filtering, so the
// game sees an ordinary press. press_button holds the button for `ms`; hold_button keeps it down
// until released. L2/R2 are pressed fully.
void press_button(core::Button b, unsigned ms);
void hold_button(core::Button b, bool down);
void release_all_buttons();

// Ledge guard. The player's own left stick as last read from their controller (-1..1, y up), before any
// change of ours, and how long ago that was; and a block that takes the stick's push along (nx, ny)
// (stick space, a unit vector) out of what the game sees, until switched off.
struct Stick {
    float x = 0, y = 0;
    uint64_t age_ms = UINT64_MAX;  // since the last controller read
};
Stick player_stick();
void set_stick_block(bool on, float nx = 0, float ny = 0);

}  // namespace e33::input
