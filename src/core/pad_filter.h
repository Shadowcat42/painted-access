// The mod button, as a pure state machine over controller snapshots (a bit per core::Button).
//
// - Tap the mod button (released within hold_ms, nothing else pressed): the game sees one short
//   press of it afterwards, so its normal use (pause) still works.
// - Hold it past hold_ms, or press another button while holding it: the mod layer is on. Every
//   button pressed while it is on is hidden from the game until that button is released (even if
//   the mod button is let go first), and each press is reported as a chord.
// - A button in `holdable` has something else on a hold, so its press waits: let go (it or the mod button)
//   before kChordHoldMs, it's a chord; held that long, a hold, reported then.
// - Buttons already held when the mod button goes down keep working in the game.
//
// update() may be called any number of times per frame: presses are detected against the
// previous snapshot, so repeated identical snapshots report nothing new.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "core/config.h"

namespace e33::core {

struct PadOutput {
    uint32_t suppress = 0;          // clear these before the game sees the snapshot
    uint32_t inject = 0;            // and set these
    std::vector<Button> chords;     // buttons pressed in the mod layer, in bit order
    std::vector<Button> holds;      // and those just held long enough
    bool entered_by_hold = false;   // the layer just turned on because the hold time passed
};

class PadFilter {
public:
    PadFilter(Button mod_button, uint32_t hold_ms, uint32_t tap_ms = 100)
        : mod_(bit(mod_button)), hold_ms_(hold_ms), tap_ms_(tap_ms) {}

    PadOutput update(uint64_t now_ms, uint32_t held, uint32_t holdable = 0);
    bool in_layer() const { return state_ == State::Layer; }

private:
    enum class State { Idle, Pending, Layer };
    State state_ = State::Idle;
    uint32_t mod_;
    uint32_t hold_ms_;
    uint32_t tap_ms_;
    uint64_t pressed_at_ = 0;
    uint64_t inject_until_ = 0;
    uint32_t prev_ = 0;
    uint32_t latched_ = 0;  // pressed in the layer, hidden until released
    uint32_t waiting_ = 0;  // pressed in the layer, not yet known to be a press or a hold
    std::array<uint64_t, kButtonCount> since_{};  // of those: when they went down
};

}  // namespace e33::core
