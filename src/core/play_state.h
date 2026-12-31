// What the player can do right now, as the game's state says: which mod commands apply, and whether
// navigation sounds may play.
#pragma once
#include <cstdint>
#include <optional>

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

// When a cutscene takes the controls, and when the player has them back. Cutscenes in a row, or one that runs into
// a conversation, are one loss: it's over once the player has been in control for `free_ms`.
class ControlCue {
public:
    enum class Change : uint8_t { None, Lost, Back };
    explicit ControlCue(uint64_t free_ms) : gate_(free_ms), free_ms_(free_ms) {}

    // `in_control` only matters after a cutscene, while lost() is true.
    Change update(uint64_t now, bool cutscene, bool in_control) {
        if (!lost_) {
            if (!cutscene) return Change::None;
            lost_ = true;
            gate_.update(now, true);
            return Change::Lost;
        }
        if (gate_.update(now, cutscene || !in_control)) return Change::None;
        lost_ = false;
        return Change::Back;
    }
    bool lost() const { return lost_; }
    void reset() { *this = ControlCue(free_ms_); }

private:
    QuietGate gate_;
    uint64_t free_ms_;
    bool lost_ = false;
};

// Whether a change of character is the player's own: it and their press of the switch button come close together.
// Either can be seen first. The mod hears of the press once the game has finished with it, and may look at who the
// character is in the middle of that.
class OwnSwitch {
public:
    explicit OwnSwitch(uint64_t near_ms) : near_ms_(near_ms) {}
    void pressed(uint64_t now) { pressed_ = now; }
    // Who it is now; true once for each change of the player's own.
    bool update(uint64_t now, int who) {
        if (who_ && *who_ != who) changed_ = now;
        who_ = who;
        if (pressed_ && now - *pressed_ > near_ms_) pressed_.reset();
        if (changed_ && now - *changed_ > near_ms_) changed_.reset();
        if (!pressed_ || !changed_) return false;
        pressed_.reset();
        changed_.reset();
        return true;
    }

private:
    uint64_t near_ms_;
    std::optional<int> who_;
    std::optional<uint64_t> pressed_, changed_;
};

}  // namespace e33::core
