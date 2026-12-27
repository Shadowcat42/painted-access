// Where Esquie can go on the world map. The game keeps a character on foot out of rough ground, water and closed
// parts with solid zones; those let Esquie through, and his own script (BP_WorldMapCharacter.TryEnterZone) stops
// him by the kind of zone he comes into (DT_WorldMapZoneTypeRestrictions). Ground in no zone counts as water
// (BP_WorldMapZoneDetectorComponent.DefaultZoneType).
#pragma once
#include <cstdint>
#include <optional>
#include <vector>

namespace e33::core {

// E_WorldMapZoneType.
enum class Zone : uint8_t { Walkable, Closed, Rough, Water, DeepWater };

// What the player has unlocked for him, beyond walking (E_WorldMapExplorationCapacity 3 and 4).
struct RideSkills {
    bool water = false, deep_water = false;
    bool operator==(const RideSkills&) const = default;
};

inline bool rideable(Zone z, const RideSkills& s) {
    switch (z) {
        case Zone::Walkable:
        case Zone::Rough: return true;
        case Zone::Water: return s.water;
        case Zone::DeepWater: return s.water && s.deep_water;
        case Zone::Closed: break;
    }
    return false;
}

// All the zones at one place: he's stopped on coming into any he can't enter.
inline bool rideable(const std::vector<Zone>& zones, const RideSkills& s) {
    if (zones.empty()) return s.water;
    for (Zone z : zones) {
        if (!rideable(z, s)) return false;
    }
    return true;
}

// The world map's sea: its surface (BP_FluxSurface_Coastline). Nothing solid is there; Esquie swims by wading on
// the bed, about 3.3 m down, so a floor lower than this has water over it.
inline constexpr double kSeaLevel = -16;

struct Below {
    double height = 0;  // cm from the feet down to the ground or the water, whichever comes first
    bool water = false;
};
inline Below below(double feet_z, double ground_z) {
    const bool water = ground_z < kSeaLevel;
    return {feet_z - (water ? kSeaLevel : ground_z), water};
}

// Guide in the air, at 40 to 75 m/s: distances at these marks on the way in, not every 10 m, and "over it" once
// there. Going away again starts afresh.
class FlightTalk {
public:
    static constexpr int kMarks[] = {2000, 1000, 500, 300, 200, 100, 50};  // metres
    static constexpr double kOver = 30, kLeft = 60;
    enum class Say { Nothing, Distance, Over };

    Say update(double metres) {
        if (metres > kLeft) over_ = false;
        if (metres <= kOver) {
            if (over_) return Say::Nothing;
            over_ = true;
            last_ = metres;
            return Say::Over;
        }
        if (last_ < 0 || metres > last_ * 1.5) {  // the direction says the first one; and turned back
            last_ = metres;
            return Say::Nothing;
        }
        for (int mark : kMarks) {
            if (last_ > mark && metres <= mark) {
                last_ = metres;
                return Say::Distance;
            }
        }
        return Say::Nothing;
    }
    // Said some other way.
    void said(double metres) { last_ = metres; }

private:
    double last_ = -1;
    bool over_ = false;
};

// What the straight line to the target meets, from the player's height.
struct AirWay {
    enum class Kind { Clear, Up, Left, Right, Blocked } kind = Kind::Clear;
    int up_m = 0;  // Up: how much higher it's clear
    bool operator==(const AirWay&) const = default;
};

// When that's worth saying: once two looks in a row agree, again every 6 s while it holds, and once when the
// height told is reached.
class AirTalk {
public:
    static constexpr uint64_t kAgainMs = 6000;

    // What to say now: Clear stands for "high enough".
    std::optional<AirWay> update(uint64_t now, const AirWay& way) {
        const bool agrees = way.kind == seen_;
        seen_ = way.kind;
        if (!agrees) return std::nullopt;
        if (way.kind == said_ && (way.kind == AirWay::Kind::Clear || now - at_ < kAgainMs)) return std::nullopt;
        const bool was_up = said_ == AirWay::Kind::Up;
        said_ = way.kind;
        at_ = now;
        if (way.kind == AirWay::Kind::Clear && !was_up) return std::nullopt;  // gone round it: the direction says so
        return way;
    }

private:
    AirWay::Kind seen_ = AirWay::Kind::Clear, said_ = AirWay::Kind::Clear;
    uint64_t at_ = 0;
};

}  // namespace e33::core
