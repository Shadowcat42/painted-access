// What the player can do right now, as the game's state says: which mod commands apply, and whether
// navigation sounds may play.
#pragma once
#include <cstdint>

#include "core/config.h"

namespace e33::core {

struct Situation {
    bool buffers = false;     // the victory screen, or a menu page the review commands read
    bool battle = false;
    bool map_screen = false;  // the world map screen
    bool held = false;        // the player isn't free to move: a menu, a conversation, a cutscene, no character
};

// The one context whose commands apply. The map screen holds the player too, but next and previous
// item step through its places, so it keeps the world's commands.
constexpr CommandContext context_now(const Situation& s) {
    if (s.buffers) return CommandContext::Menu;
    if (s.battle) return CommandContext::Battle;
    if (s.map_screen) return CommandContext::World;
    return s.held ? CommandContext::Menu : CommandContext::World;
}

// Navigation sounds stop the moment the player is held and come back once they've been free for a
// while: between a cutscene and its battle the game lets go for a tenth of a second.
class QuietGate {
public:
    explicit QuietGate(uint64_t free_ms) : free_ms_(free_ms) {}

    // True while sounds must be quiet.
    bool update(uint64_t now, bool held) {
        if (held) {
            quiet_ = true;
            counting_ = false;
        } else if (quiet_) {
            if (!counting_) {
                counting_ = true;
                since_ = now;
            }
            if (now - since_ >= free_ms_) quiet_ = counting_ = false;
        }
        return quiet_;
    }

private:
    uint64_t free_ms_;
    uint64_t since_ = 0;
    bool quiet_ = false, counting_ = false;
};

}  // namespace e33::core
