// A yes/no the game shows, said only once it has held for a while: it can flicker, such as while an
// enemy walks back and forth at the edge of the distance that counts.
#pragma once
#include <cstdint>
#include <optional>

namespace e33::core {

class SettledFlag {
public:
    explicit SettledFlag(uint64_t hold_ms) : hold_ms_(hold_ms) {}

    // The new state when it's worth saying. The first one seen counts only if it's yes: there's
    // nothing it stopped being.
    std::optional<bool> update(uint64_t now, bool value) {
        if (!seen_ || *seen_ != value) {
            seen_ = value;
            since_ = now;
        }
        if (now - since_ < hold_ms_ || (known_ && *known_ == value)) return std::nullopt;
        const bool first = !known_;
        known_ = value;
        return first && !value ? std::nullopt : std::optional<bool>(value);
    }
    // Not being looked at for now: what's known stays, but the wait starts again.
    void interrupt() { seen_.reset(); }
    void reset() {
        seen_.reset();
        known_.reset();
    }

private:
    uint64_t hold_ms_;
    uint64_t since_ = 0;
    std::optional<bool> seen_, known_;
};

}  // namespace e33::core
