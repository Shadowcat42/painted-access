#include "core/ledge_guard.h"

namespace e33::core {

namespace {
// Short gaps in "pushing" (stick jitter, a probe that missed one tick) don't count as letting go.
constexpr uint64_t kLetGoMs = 300;
// After a released drop, the guard stays off until the player has stopped pushing at an edge this long.
constexpr uint64_t kRearmMs = 500;
}  // namespace

LedgeGuard::Out LedgeGuard::update(uint64_t now, bool pushing, uint64_t delay_ms) {
    Out out;
    if (pushing) last_push_ = now;
    switch (state_) {
        case State::Idle:
            if (pushing) {
                state_ = State::Holding;
                since_ = now;
                out.warn = true;
                out.block = true;
            }
            break;
        case State::Holding:
            if (!pushing && now - last_push_ > kLetGoMs) {
                state_ = State::Idle;
                break;
            }
            if (now - since_ >= delay_ms) {
                state_ = State::Released;
                break;
            }
            out.block = true;
            break;
        case State::Released:
            if (!pushing && now - last_push_ > kRearmMs) state_ = State::Idle;
            break;
    }
    return out;
}

void remove_stick_component(float& x, float& y, float nx, float ny) {
    const float d = x * nx + y * ny;
    if (d <= 0) return;
    x -= d * nx;
    y -= d * ny;
}

}  // namespace e33::core
