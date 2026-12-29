#include "core/sony_pad.h"

#include <algorithm>

namespace e33::core {

namespace {

struct Mapping {
    uint32_t sony;
    Button button;
};
constexpr Mapping kMap[] = {
    {1u << 1, Button::L3},        {1u << 2, Button::R3},         {1u << 3, Button::Options},
    {1u << 4, Button::DpadUp},    {1u << 5, Button::DpadRight},  {1u << 6, Button::DpadDown},
    {1u << 7, Button::DpadLeft},  {1u << 10, Button::L1},        {1u << 11, Button::R1},
    {1u << 12, Button::Triangle}, {1u << 13, Button::Circle},    {1u << 14, Button::Cross},
    {1u << 15, Button::Square},
};
constexpr uint32_t kSonyL2 = 1u << 8, kSonyR2 = 1u << 9;

constexpr int16_t axis(uint8_t v) { return static_cast<int16_t>((v - 128) * 256); }
constexpr int16_t axis_up(uint8_t v) { return static_cast<int16_t>(std::min((128 - v) * 256, 32767)); }
constexpr uint8_t byte(int v) { return static_cast<uint8_t>(std::clamp(128 + (v >= 0 ? v + 128 : v - 128) / 256, 0, 255)); }

}  // namespace

PadSnapshot read_sony(const SonyPadData& d) {
    PadSnapshot s;
    for (const auto& m : kMap)
        if (d.buttons & m.sony) s.buttons |= bit(m.button);
    if (d.buttons & (kSonyCreate | kSonyTouchpad)) s.buttons |= bit(Button::Share);
    s.lx = axis(d.lx);
    s.ly = axis_up(d.ly);
    s.rx = axis(d.rx);
    s.ry = axis_up(d.ry);
    s.l2 = d.l2;
    s.r2 = d.r2;
    return s;
}

void write_sony(SonyPadData& d, const PadSnapshot& before, const PadSnapshot& after) {
    const uint32_t changed = before.buttons ^ after.buttons;
    for (const auto& m : kMap) {
        if (!(changed & bit(m.button))) continue;
        if (after.buttons & bit(m.button)) d.buttons |= m.sony;
        else d.buttons &= ~m.sony;
    }
    if (changed & bit(Button::Share)) {
        if (after.buttons & bit(Button::Share)) d.buttons |= kSonyTouchpad;
        else d.buttons &= ~(kSonyCreate | kSonyTouchpad);
    }
    if (after.lx != before.lx) d.lx = byte(after.lx);
    if (after.ly != before.ly) d.ly = byte(-after.ly);
    if (after.rx != before.rx) d.rx = byte(after.rx);
    if (after.ry != before.ry) d.ry = byte(-after.ry);
    const auto trigger = [&](uint8_t& analog, uint32_t pressed, uint8_t was, uint8_t now) {
        if (was == now) return;
        analog = now;
        d.buttons = now ? d.buttons | pressed : d.buttons & ~pressed;
    };
    trigger(d.l2, kSonyL2, before.l2, after.l2);
    trigger(d.r2, kSonyR2, before.r2, after.r2);
}

}  // namespace e33::core
