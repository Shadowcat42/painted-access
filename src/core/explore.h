// Explore mode's sounds, as pure maths: the wall hum's four directions and how loud each is, and
// the pings for things nearby (how they sound by where they are, and which one is due next).
// See docs/navigation.md, "Explore mode".
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

namespace e33::core {

// The wall hum's directions, relative to the way the stick moves the character (the camera).
enum class HumDir : uint8_t { Ahead, Right, Behind, Left, Count };
inline constexpr size_t kHumDirs = static_cast<size_t>(HumDir::Count);

// Bearing of each direction from straight ahead, degrees (positive right).
double hum_dir_bearing(HumDir d);

// How each direction sounds: four pitches (ahead highest, behind lowest), the sides panned fully.
struct WallVoice {
    float pan = 0;
    float pitch = 1;
};
WallVoice wall_voice(HumDir d);

// The hum's gain for a wall `distance` cm from the body's edge: 1 touching it, fading with distance
// (quicker near the end), 0 at `range` and beyond. Never quieter than kWallMinGain while in range,
// so a wall at the edge of range is still heard.
inline constexpr double kWallMinGain = 0.15;
float wall_gain(double distance, double range);

// A ping's pitch: lower behind (the user's rule, as the wall hum: from 1 at 90 degrees off to
// kBehindPitch straight behind), nudged up or down by height (at most kHeightPitch, reached 6 m
// above or below).
inline constexpr double kBehindPitch = 0.7;
inline constexpr double kHeightPitch = 0.1;  // less than half the behind drop: never mistaken for it
float ping_pitch(double bearing_deg, double rise_cm);

// A ping's gain by distance: 1 within 3 m, down to 0.3 at `range`.
float ping_gain(double distance_cm, double range_cm);

// Which thing to ping next: one ping per `interval_ms`, to the thing in the list pinged longest ago
// (never pinged counts as longest; among those, the first in the list, so nearest first). Things are
// keyed by any stable 64-bit id; one that leaves the list and comes back keeps its last ping time.
class PingSchedule {
public:
    explicit PingSchedule(uint64_t interval_ms = 300) : interval_(interval_ms) {}
    // The index in `ids` to ping now, or nothing (too soon, or the list is empty).
    std::optional<size_t> next(uint64_t now_ms, const std::vector<uint64_t>& ids);
    void reset() { last_.clear(), at_ = 0, any_ = false; }

private:
    uint64_t interval_;
    uint64_t at_ = 0;
    bool any_ = false;
    std::unordered_map<uint64_t, uint64_t> last_;
};

}  // namespace e33::core
