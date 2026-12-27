#include "core/pad_filter.h"

namespace e33::core {

PadOutput PadFilter::update(uint64_t now_ms, uint32_t held, uint32_t holdable) {
    PadOutput out;
    const uint32_t pressed = held & ~prev_;
    prev_ = held;
    latched_ &= held;

    if (state_ == State::Idle && (pressed & mod_)) {
        state_ = State::Pending;
        pressed_at_ = now_ms;
        inject_until_ = 0;
    }
    if (state_ == State::Pending) {
        if (!(held & mod_)) {
            state_ = State::Idle;
            inject_until_ = now_ms + tap_ms_;  // a tap: hand it to the game now
        } else if (pressed & ~mod_) {
            state_ = State::Layer;  // a chord before the hold time: no announcement needed
        } else if (now_ms - pressed_at_ >= hold_ms_) {
            state_ = State::Layer;
            out.entered_by_hold = true;
        }
    }
    if (state_ == State::Layer) {
        if (!(held & mod_)) {
            state_ = State::Idle;
        } else {
            const uint32_t chord = pressed & ~mod_;
            latched_ |= chord;
            for (unsigned i = 0; i < kButtonCount; ++i) {
                if (!(chord & (1u << i))) continue;
                if (holdable & (1u << i)) {
                    waiting_ |= 1u << i;
                    since_[i] = now_ms;
                } else {
                    out.chords.push_back(static_cast<Button>(i));
                }
            }
        }
    }
    for (unsigned i = 0; waiting_ && i < kButtonCount; ++i) {
        const uint32_t b = 1u << i;
        if (!(waiting_ & b)) continue;
        if (!(held & b) || !(held & mod_)) out.chords.push_back(static_cast<Button>(i));
        else if (now_ms - since_[i] >= kChordHoldMs) out.holds.push_back(static_cast<Button>(i));
        else continue;
        waiting_ &= ~b;
    }

    out.suppress = latched_ | (held & mod_);
    if (state_ == State::Idle && now_ms < inject_until_) out.inject = mod_;
    return out;
}

}  // namespace e33::core
