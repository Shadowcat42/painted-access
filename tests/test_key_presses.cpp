#include <doctest/doctest.h>

#include <algorithm>
#include <vector>

#include "core/key_presses.h"

using namespace e33::core;

namespace {
bool has(const std::vector<Command>& v, Command c) { return std::find(v.begin(), v.end(), c) != v.end(); }
}  // namespace

TEST_CASE("key presses: every command on a shared key gets the press, once") {
    std::array<int, kCommandCount> keys{};
    keys[static_cast<size_t>(Command::NextItem)] = 0xDD;
    keys[static_cast<size_t>(Command::NextFighter)] = 0xDD;
    keys[static_cast<size_t>(Command::Help)] = 0x70;
    KeyPresses k;
    const auto held = [](int vk) { return vk == 0xDD; };
    const auto none = [](int) { return false; };
    const auto first = k.update(keys, 0, held);
    CHECK(first.size() == 2);
    CHECK(has(first, Command::NextItem));
    CHECK(has(first, Command::NextFighter));
    CHECK(k.update(keys, 0, held).empty());  // still down
    CHECK(k.update(keys, 0, none).empty());
    CHECK(k.update(keys, 0, held).size() == 2);
}

TEST_CASE("key presses: with the default keys, no command is shadowed by another on its key") {
    const Config c = default_config();
    for (size_t i = 0; i < kCommandCount; ++i) {
        if (!c.keys[i]) continue;
        KeyPresses k;
        CHECK(has(k.update(c.keys, 0, [&](int vk) { return vk == c.keys[i]; }), static_cast<Command>(i)));
    }
}

TEST_CASE("key presses: a combination takes the key; without one, the plain key works whatever is held") {
    std::array<int, kCommandCount> keys{};
    keys[static_cast<size_t>(Command::NextItem)] = 0xDD;
    keys[static_cast<size_t>(Command::NextFighter)] = 0xDD | kKeyCtrl;
    keys[static_cast<size_t>(Command::NextLine)] = 0x28 | kKeyCtrl;
    const auto bracket = [](int vk) { return vk == 0xDD; };
    const auto down = [](int vk) { return vk == 0x28; };
    const auto press = [&](int mods, auto held) { return KeyPresses{}.update(keys, mods, held); };
    CHECK(press(0, bracket) == std::vector{Command::NextItem});
    CHECK(press(kKeyCtrl, bracket) == std::vector{Command::NextFighter});
    CHECK(press(kKeyShift, bracket) == std::vector{Command::NextItem});  // running
    CHECK(press(kKeyCtrl | kKeyShift, bracket) == std::vector{Command::NextItem});
    CHECK(press(kKeyCtrl, down) == std::vector{Command::NextLine});
    CHECK(press(0, down).empty());
    // Down before Ctrl: not a press of the combination.
    KeyPresses k;
    CHECK(k.update(keys, 0, down).empty());
    CHECK(k.update(keys, kKeyCtrl, down).empty());
}
