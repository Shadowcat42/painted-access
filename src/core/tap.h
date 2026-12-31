// Tells a tap of a button from a hold. Times are in milliseconds.
#pragma once

#include <cstdint>

namespace e33::core {

class TapWatch {
public:
    static constexpr uint64_t kTapMs = 500;  // held as long as this: a hold

    // The button's state now. Returns when the press began, as it ends in a tap; else 0.
    uint64_t update(bool down, uint64_t now) {
        const bool was = down_;
        down_ = down;
        if (down && !was) start_ = now;
        return was && !down && now - start_ < kTapMs ? start_ : 0;
    }

private:
    bool down_ = false;
    uint64_t start_ = 0;
};

}  // namespace e33::core
