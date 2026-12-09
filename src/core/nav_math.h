// Navigation wording from positions: where something is relative to where the camera looks.
// Unreal units are centimetres; X is forward at yaw 0 and yaw grows towards +Y (to the right).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace e33::core {

// Angle from the camera's forward direction to (dx, dy), in degrees, -180 to 180; positive is right.
double relative_bearing(double dx, double dy, double camera_yaw_deg);

// 0 ahead, 1 ahead right, 2 right ... 7 ahead left (45-degree sectors centred on each direction).
int direction_sector(double relative_deg);

// Decides when a guide direction is worth saying: at once when it changes (each word covers its
// exact 45-degree sector, so "ahead" is never more than 22.5 degrees off), and repeated now and
// then as a reminder. A margin that held on to the last word until 35 degrees off made steering
// over long distances worse, so there is none.
class DirectionGate {
public:
    static constexpr uint64_t kRepeatMs = 5000;    // reminder interval

    // The sector to speak now, or -1 for nothing.
    int update(uint64_t now_ms, double relative_deg);
    void reset() { *this = DirectionGate{}; }

private:
    int spoken_ = -1;
    uint64_t spoken_at_ = 0;
};

// 0 north (+X) ... 7 north west, for a yaw in degrees.
int compass_sector(double yaw_deg);

// "12 metres, ahead left", plus ", above"/", below" when the height differs by more than 3 m.
// Distance is horizontal; under a metre it says "here".
std::string describe_offset(double dx, double dy, double dz, double camera_yaw_deg);

// Readable name from an engine object name: "BP_Chest_Regular_C_UAID_0017A0B1_123" -> "Chest Regular",
// "NPC_GestralMerchant_2" -> "Gestral Merchant", "BP_JRPG_NPC_Dialog_NPC_Lumiere_Benoit_C" -> "Lumiere Benoit".
std::string readable_name(std::string_view raw);

}  // namespace e33::core
