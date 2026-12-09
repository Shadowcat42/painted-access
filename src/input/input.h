// Player input for the mod's own commands, kept apart from the game's.
//
// Controller: hooks XInputGetState (the game reads controllers through XInput) and runs every
// snapshot through core::PadFilter, so the mod button and its chords are hidden from the game and
// a tap of the mod button still reaches it. A Raw Input backend for controllers the game reads
// directly can be added here later without touching anything above.
//
// Keyboard: polls the configured keys from a thread of its own while the game window is in front.
//
// Commands are queued; the game thread takes them with take_commands().
#pragma once

#include <vector>

#include "core/config.h"

namespace e33::input {

// Installs the controller hook and starts the keyboard thread. Call once, after MH_Initialize is
// allowed (MinHook may already be initialised by the engine layer).
bool install(const core::Config& config);

std::vector<core::Command> take_commands();

// Auto-walk: hold the left stick at (x, y), each -1..1, y up = forward, until switched off. If the
// player moves the stick themselves it switches off, and take_stick_override() reports it once.
void set_walk_stick(bool on, float x = 0, float y = 0);
bool take_stick_override();

}  // namespace e33::input
