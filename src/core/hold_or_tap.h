// One button that does the game's thing on a tap and the mod's on a hold (the jump assist: X at a
// jump guide is giving). A press that starts while it's armed is hidden from the game until it's
// clear which it is: let go early, the game gets the press then; held on, it never does.
#pragma once

#include <cstdint>

namespace e33::core {

class HoldOrTap {
public:
    static constexpr uint64_t kHoldMs = 300;  // held this long, it's a hold
    static constexpr uint64_t kTapMs = 80;    // how long the game is given a tap (any press is a full jump)

    struct Out {
        bool hide = false;   // the game mustn't see the button
        bool press = false;  // the game sees it down, whatever the player does
        bool held = false;   // just now: it's a hold
    };

    Out update(uint64_t now, bool armed, bool down) {
        Out out;
        const bool pressed = down && !was_down_;
        was_down_ = down;
        if (pressed) {
            state_ = armed ? State::Waiting : State::Idle;
            since_ = now;
        }
        if (state_ == State::Waiting) {
            if (!down) {
                state_ = State::Idle;
                tap_until_ = now + kTapMs;
            } else if (now - since_ >= kHoldMs) {
                state_ = State::Held;
                out.held = true;
            }
        } else if (state_ == State::Held && !down) {
            state_ = State::Idle;
        }
        out.hide = state_ != State::Idle;
        out.press = !out.hide && now < tap_until_;
        return out;
    }

private:
    enum class State { Idle, Waiting, Held } state_ = State::Idle;
    bool was_down_ = false;
    uint64_t since_ = 0, tap_until_ = 0;
};

}  // namespace e33::core
