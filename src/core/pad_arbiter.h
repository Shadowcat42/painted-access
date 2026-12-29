// Which controller is the player's, when the game reads several. One pad can come twice: Steam Input shows a DualSense
// as an Xbox pad while the game may still read the DualSense itself. Then every press would run its command twice, so
// one source counts at a time, and the mod shows the game the others at rest. Another source takes over when it's
// used while the current one has been at rest, or when the current one is gone.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace e33::core {

template <size_t N>
class PadArbiter {
public:
    static constexpr uint64_t kRestMs = 300;  // longer than one pad's two copies can be apart
    static constexpr uint64_t kGoneMs = 1000;  // not read for this long: the game stopped asking

    // `source` was read, with something pressed or a stick pushed (`input`). True if it's the player's.
    bool update(uint64_t now, size_t source, bool input) {
        if (active_ != source) {
            const bool gone = active_ == N || now - read_[active_] > kGoneMs;
            if (gone || (input && now - input_[active_] > kRestMs)) active_ = source;
        }
        read_[source] = now;
        if (input) input_[source] = now;
        return active_ == source;
    }
    void gone(size_t source) {
        if (active_ == source) active_ = N;
    }

private:
    size_t active_ = N;
    std::array<uint64_t, N> read_{}, input_{};
};

}  // namespace e33::core
