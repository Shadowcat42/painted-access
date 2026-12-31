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
        const int key = key_code(c.keys[i]);
        CHECK(has(k.update(c.keys, c.keys[i] & ~key, [&](int vk) { return vk == key; }), static_cast<Command>(i)));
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

TEST_CASE("the screen reader's keys go through the mod's menus") {
    constexpr int caps = 0x14, insert = 0x2D, t = 'T', down_arrow = 0x28;
    ReaderKeys r;
    CHECK(!r.pass(down_arrow, true, false));  // the menu's
    CHECK(!r.pass(down_arrow, false, false));
    for (const int modifier : {caps, insert}) {
        CHECK(r.pass(modifier, true, false));
        CHECK(r.pass(t, true, false));
        CHECK(r.pass(modifier, false, false));
        CHECK(r.pass(t, true, false));  // still repeating after the modifier: its release has to arrive too
        CHECK(r.pass(t, false, false));
        CHECK(!r.pass(t, true, false));  // a new press is the menu's again
        CHECK(!r.pass(t, false, false));
    }
    // Waiting for a key to bind: Insert can be one, Caps Lock can't.
    CHECK(!r.pass(insert, true, true));
    CHECK(!r.pass(t, true, true));
    CHECK(!r.pass(insert, false, true));
    CHECK(!r.pass(t, false, true));
    CHECK(r.pass(caps, true, true));
    CHECK(r.pass(t, true, true));
}

TEST_CASE("other programs' Ctrl hotkeys go through the mod's menus") {
    constexpr int f9 = 0x78, escape = 0x1B, shift = 0xA0, up = 0x26, enter = 0x0D, del = 0x2E, backspace = 0x08;
    for (const int ctrl : {0x11, 0xA2, 0xA3}) {
        CHECK(menu_lets_through(ctrl, 0, false, false));
        CHECK(!menu_lets_through(ctrl, 0, false, true));
    }
    for (const int key : {f9, int{'R'}, int{'1'}, escape, shift}) {
        CHECK(menu_lets_through(key, kKeyCtrl, false, false));
        CHECK(menu_lets_through(key, kKeyCtrl | kKeyShift, false, false));
        CHECK(!menu_lets_through(key, 0, false, false));          // the menu's
        CHECK(!menu_lets_through(key, kKeyShift, false, false));
        CHECK(!menu_lets_through(key, kKeyCtrl, true, false));    // a command's
        CHECK(!menu_lets_through(key, kKeyCtrl, false, true));    // being bound
    }
    for (const int key : {up, enter, del, backspace}) CHECK(!menu_lets_through(key, kKeyCtrl, false, false));
}
