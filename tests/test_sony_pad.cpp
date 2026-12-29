#include <ostream>

#include <cstring>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "core/pad_arbiter.h"
#include "core/pad_filter.h"
#include "core/sony_pad.h"

using namespace e33::core;

namespace {
SonyPadData at_rest() {
    SonyPadData d{};
    d.lx = d.ly = d.rx = d.ry = 128;
    d.connected = 1;
    return d;
}
}  // namespace

TEST_CASE("Sony pad: buttons, sticks and triggers are read") {
    auto d = at_rest();
    CHECK(read_sony(d) == PadSnapshot{});
    d.buttons = (1u << 14) | (1u << 4) | (1u << 3);
    CHECK(read_sony(d).buttons == (bit(Button::Cross) | bit(Button::DpadUp) | bit(Button::Options)));
    d.ly = 0;  // pushed up
    d.rx = 255;
    d.l2 = 200;
    const auto s = read_sony(d);
    CHECK(s.ly == 32767);
    CHECK(s.rx == 32512);
    CHECK(s.l2 == 200);
    d.ly = 255;
    CHECK(read_sony(d).ly < -32000);
}

TEST_CASE("Sony pad: Create and the touchpad's click are both Select; pressed for the player it's the click") {
    auto d = at_rest();
    d.buttons = kSonyCreate;
    const auto held = read_sony(d);
    CHECK(held.buttons == bit(Button::Share));
    d.buttons = kSonyCreate | kSonyTouchpad;
    CHECK(read_sony(d).buttons == bit(Button::Share));
    write_sony(d, held, {});
    CHECK(d.buttons == 0);
    write_sony(d, {}, held);
    CHECK(d.buttons == kSonyTouchpad);
}

TEST_CASE("Sony pad: an unchanged snapshot leaves the data alone, other bits and values included") {
    auto d = at_rest();
    d.buttons = kSonyCreate | (1u << 16) | (1u << 9) | (1u << 13);
    d.lx = 37;
    d.ry = 201;
    d.r2 = 90;
    d.motion_and_touch[5] = 7;
    const auto was = d;
    const auto s = read_sony(d);
    write_sony(d, s, s);
    CHECK(std::memcmp(&d, &was, sizeof d) == 0);
}

TEST_CASE("Sony pad: every stick position survives being written back") {
    for (int v = 0; v < 256; ++v) {
        auto d = at_rest();
        d.lx = d.ly = static_cast<uint8_t>(v);
        const auto s = read_sony(d);
        auto out = at_rest();
        write_sony(out, {}, s);
        CHECK(out.lx == v);
        CHECK(out.ly == v);
    }
    auto d = at_rest();
    write_sony(d, {}, {.lx = 32767, .ly = 32767, .r2 = 255});
    CHECK(d.lx == 255);
    CHECK(d.ly == 0);
    CHECK(d.r2 == 255);
    CHECK((d.buttons & (1u << 9)) != 0);
}

TEST_CASE("Sony pad: a tap of Create reaches the game as the click, a chord doesn't") {
    PadFilter f(Button::Share, 100);
    const auto step = [&](uint64_t now, uint32_t sony) {
        auto d = at_rest();
        d.buttons = sony;
        const auto before = read_sony(d);
        const auto out = f.update(now, before.buttons);
        auto after = before;
        after.buttons = (after.buttons & ~out.suppress) | out.inject;
        write_sony(d, before, after);
        return std::pair(d.buttons, out.chords);
    };
    CHECK(step(1000, kSonyCreate).first == 0);
    CHECK(step(1050, 0).first == kSonyTouchpad);
    CHECK(step(1300, 0).first == 0);
    step(2000, kSonyCreate);
    const auto [seen, chords] = step(2200, kSonyCreate | (1u << 14));
    CHECK(seen == 0);
    CHECK(chords == std::vector{Button::Cross});
}

TEST_CASE("pads: one that comes twice counts once") {
    PadArbiter<3> a;
    CHECK(a.update(1000, 0, false));        // the first one seen, until another is used
    CHECK_FALSE(a.update(1000, 2, false));
    CHECK(a.update(1016, 2, true));         // pressed there first
    CHECK_FALSE(a.update(1017, 0, true));   // the same press, by the other way
    CHECK(a.update(1100, 2, false));
    CHECK_FALSE(a.update(1101, 0, true));   // let go a little later there
    CHECK_FALSE(a.update(1300, 0, false));
}

TEST_CASE("pads: another takes over when it's used, or when the first is gone") {
    PadArbiter<3> a;
    CHECK(a.update(1000, 0, true));
    CHECK_FALSE(a.update(1200, 1, true));
    a.update(1300, 0, false);
    CHECK(a.update(1301, 1, true));
    CHECK_FALSE(a.update(1302, 0, false));
    a.gone(1);
    CHECK(a.update(1303, 0, false));
    CHECK(a.update(2400, 1, false));        // 0 not read for over a second
}
