// The mod's keyboard commands from the keys held down. No Windows types here.
#pragma once

#include <array>
#include <cstddef>
#include <vector>

#include "core/config.h"

namespace e33::core {

// Commands can share a key when no context has both (] is the next item in the world and the next
// fighter in a review list), so a new press gives every command on the key; the caller runs the
// one that applies. Held with Ctrl, Alt or Shift, a key is its combination's commands if it has any, else its
// own: Shift is held to run, and the plain keys go on working. A key is marked as down only after all of them have been looked at.
class KeyPresses {
public:
    // `held(vk)`: is it down now? Called once for each key. `mods`: kKeyCtrl and the others held.
    template <class Held>
    std::vector<Command> update(const std::array<int, kCommandCount>& keys, int mods, Held held) {
        std::array<bool, 256> now{}, asked{};
        std::vector<Command> out;
        for (size_t i = 0; i < kCommandCount; ++i) {
            if (!key_code(keys[i])) continue;
            const auto vk = static_cast<size_t>(key_code(keys[i]));
            if (!asked[vk]) {
                asked[vk] = true;
                now[vk] = held(key_code(keys[i]));
            }
            if (!now[vk] || down_[vk]) continue;
            const int press = static_cast<int>(vk) | mods;
            if (keys[i] == (is_bound(keys, press) ? press : static_cast<int>(vk))) out.push_back(static_cast<Command>(i));
        }
        down_ = now;
        return out;
    }

    static bool is_bound(const std::array<int, kCommandCount>& keys, int key) {
        for (const int k : keys)
            if (k == key) return true;
        return false;
    }

private:
    std::array<bool, 256> down_{};
};

}  // namespace e33::core
