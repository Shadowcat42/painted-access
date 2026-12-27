// Navigation wording from positions: where something is relative to where the camera looks.
// Unreal units are centimetres; X is forward at yaw 0 and yaw grows towards +Y (to the right).
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include <string_view>

namespace e33::core {

// Angle from the camera's forward direction to (dx, dy), in degrees, -180 to 180; positive is right.
double relative_bearing(double dx, double dy, double camera_yaw_deg);

// 0 ahead, 1 ahead right, 2 right ... 7 ahead left (45-degree sectors centred on each direction).
int direction_sector(double relative_deg);

// Decides when a guide direction is worth saying: only when it changes (each word covers its exact
// 45-degree sector, so "ahead" is never more than 22.5 degrees off). No reminders of an unchanged
// direction (the player found them redundant; the distance countdown marks progress instead). A
// margin that held on to the last word until 35 degrees off made steering over long distances
// worse, so there is none.
class DirectionGate {
public:
    // The sector to speak now, or -1 for nothing.
    // A new direction is spoken once the bearing is this far past the edge of the last one's slice.
    static constexpr double kEdgeMarginDeg = 10;
    int update(uint64_t now_ms, double relative_deg);
    void reset() { *this = DirectionGate{}; }

private:
    int spoken_ = -1;
};

// Counts the distance left every 10 m, both ways: the metres to say when it drops past a multiple
// of 10 (47 -> 39 says 40), or rises a whole 10 m past the last number said (39 -> 50 says 50, so
// walking away from the route is heard); else -1. The first update only sets the count. A number
// is never said twice in a row, so hovering on a multiple of 10 stays quiet.
class DistanceCountdown {
public:
    static constexpr int kStepM = 10;
    int update(double remaining_m);
    // The distance was just said some other way ("south, 70 metres"): don't say it again.
    void said(int metres) { said_ = (std::max(0, metres) + kStepM - 1) / kStepM * kStepM; }
    void reset() { *this = DistanceCountdown{}; }

private:
    int said_ = -1;  // the last number said (or the multiple of 10 above the start)
};

// 0 north ... 7 northwest, for a yaw in degrees measured from north (a world yaw minus the
// level's north, core::level_north_yaw).
int compass_sector(double yaw_deg);


// The compass point (0 north ... 7 northwest, as a count of 45-degree steps from north that may
// leave 0..7) the snap commands turn the camera to, from its yaw measured from north. step 0: the
// nearest; -1: the next one to the left; +1: the next to the right. Within 2 degrees of a point
// counts as on it, so a step from there goes on to the next.
int snap_point(double yaw_from_north_deg, int step);

// Notices when the camera has been turned by something other than the player: the game itself
// (respawn after a fall, teleports, super-jump pads, the end of a scripted look-at, R3's recentre).
// Fed the camera's yaw every tick and how long since the player's own look input; reports once
// when a turn of 30 degrees or more has settled (no change for 400 ms) with no look input from
// the player while it moved.
class CameraTurnWatch {
public:
    static constexpr double kMinTurnDeg = 30;
    static constexpr uint64_t kSettleMs = 400;
    static constexpr uint64_t kPlayerWindowMs = 300;  // look input this recent while it moves: the player's turn
    bool update(uint64_t now_ms, double yaw_deg, uint64_t look_age_ms);
    // The next update takes its yaw as the starting point (a new level, a battle, the mod's own turn).
    void reset() { have_ = false; }

private:
    bool have_ = false;
    double base_ = 0, last_ = 0;
    uint64_t changed_ = 0;
    bool moving_ = false, player_ = false;
};

// "12 metres, ahead left", plus ", above"/", below" when the height differs by more than 3 m.
// Distance is horizontal; under a metre it says "here". With compass_north (the level's north as a
// world yaw): "12 metres, northwest", and the camera's yaw isn't used.
std::string describe_offset(double dx, double dy, double dz, double camera_yaw_deg,
                            std::optional<double> compass_north = std::nullopt);

// Where the scanner puts something it doesn't know the way to yet: the distance across (cm), plus three times the
// height beyond 3 m. By distance across alone, someone in the street straight below a roof came before the grapple
// point beside the player (Lumiere's rooftops, 2026-12-27).
double unsettled_order(double flat, double dz);

// Readable name from an engine object name: "BP_Chest_Regular_C_UAID_0017A0B1_123" -> "Chest Regular",
// "NPC_GestralMerchant_2" -> "Gestral Merchant", "BP_JRPG_NPC_Dialog_NPC_Lumiere_Benoit_C" -> "Lumiere Benoit".
std::string readable_name(std::string_view raw);
// An encounter's enemy names, repeats counted, in first-seen order: {"Lancelier", "Portier",
// "Lancelier"} -> "2 Lancelier, Portier". Empty names are skipped.
std::string enemy_group(const std::vector<std::string>& names);
// What to call a talking character: `own`, the name set for them, or the one the subtitles will show, from
// `speakers`, who else than the party speaks in their conversation. Only a single speaker is surely them, and a
// name that says less than their own ("Gestral" for "Gestral Kid") doesn't replace it.
std::string talker_name(const std::string& own, const std::vector<std::string>& speakers);

}  // namespace e33::core
