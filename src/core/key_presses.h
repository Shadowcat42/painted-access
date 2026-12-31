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

// The screen reader's keys: Caps Lock, Insert, and whatever goes down while one is held. The mod's hook hears a key
// before the screen reader's does, so in the mod's menus, which take every key, NVDA's commands were dead (2026-12-29).
class ReaderKeys {
public:
    static bool is_modifier(int vk) { return vk == 0x14 || vk == 0x2D; }
    // Each press, repeat and release as the hook hears it. True: it's for the screen reader, let it through. One that went
    // through goes on doing so until it's let go, also after the modifier. `take_insert`: the menu waits for a key to
    // bind, which Insert can be.
    bool pass(int vk, bool down, bool take_insert) {
        if (vk < 0 || vk > 255) return false;
        bool& through = through_[static_cast<size_t>(vk)];
        if (!down) {
            const bool was = through;
            through = false;
            return was;
        }
        if (!through) through = is_modifier(vk) ? !(vk == 0x2D && take_insert) : through_[0x14] || through_[0x2D];
        return through;
    }

private:
    std::array<bool, 256> through_{};
};

// Keys the mod's menus leave to other programs (a recorder's Ctrl+F9): Ctrl, and whatever goes down with it. `mods`: those
// held. The menu keeps the keys it uses itself (arrows, Enter, Delete, Backspace), which would also move the game's menus,
// a command's combination (`bound`), and everything while it waits for a key to bind.
constexpr bool menu_lets_through(int vk, int mods, bool bound, bool capturing) {
    if (capturing || bound) return false;
    if (vk == 0x11 || vk == 0xA2 || vk == 0xA3) return true;
    const bool menus_own = (vk >= 0x25 && vk <= 0x28) || vk == 0x0D || vk == 0x2E || vk == 0x08;
    return (mods & kKeyCtrl) && !menus_own;
}

}  // namespace e33::core
