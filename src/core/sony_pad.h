// PlayStation controllers as the game reads them itself. Its exe has Sony's own pad library (scePad) built in, through
// Unreal's WinDualShock module, and a DualSense or DualShock 4 that Windows shows as itself comes that way, never
// through XInput. This is the part of Sony's snapshot the mod reads and changes; checked in the exe's code (Steam build
// 23765773, 2026-12-28; docs/input-bindings.md, "PlayStation controllers read directly").
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/config.h"

namespace e33::core {

struct SonyPadData {  // ScePadData
    uint32_t buttons;
    uint8_t lx, ly, rx, ry;  // 0..255, 128 at rest, y down
    uint8_t l2, r2;
    uint8_t motion_and_touch[0x4C - 0x0A];
    uint8_t connected;
    uint8_t rest[0x78 - 0x4D];
};
static_assert(sizeof(SonyPadData) == 0x78 && offsetof(SonyPadData, connected) == 0x4C);

inline constexpr uint32_t kSonyCreate = 1u << 0;
inline constexpr uint32_t kSonyTouchpad = 1u << 20;
inline constexpr uint32_t kSonyIntercepted = 1u << 31;  // the system has the pad: the game ignores the snapshot

// The mod's own view of a pad, the same for every kind: sticks as XInput gives them (-32768..32767, y up).
struct PadSnapshot {
    uint32_t buttons = 0;  // a bit per core::Button, L2 and R2 left out (see the triggers)
    int16_t lx = 0, ly = 0, rx = 0, ry = 0;
    uint8_t l2 = 0, r2 = 0;
    friend bool operator==(const PadSnapshot&, const PadSnapshot&) = default;
};

// Create and a click of the touchpad both count as Share: the game gives the click what an Xbox pad has on View
// (pause), and Create nothing.
PadSnapshot read_sony(const SonyPadData& d);

// Puts what changed between two snapshots into the pad's data, and leaves the rest as it was. Share pressed is the
// touchpad's click, as that's the one the game knows.
void write_sony(SonyPadData& d, const PadSnapshot& before, const PadSnapshot& after);

}  // namespace e33::core
