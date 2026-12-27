// The race on Gestral Beach, as its timer goes: what to say, and where a run to the finish may be sprinted. Pure; the
// game side is ui/race.cpp.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "core/navgrid.h"

namespace e33::core {

// The race as the game has it at one moment.
struct RaceSeen {
    bool up = false;       // its timer is on the screen (WBP_GestralRace_Timer_C)
    int count = -1;        // CurrentCountdownValue: 3, 2, 1, then 0 for "Go!"
    bool timing = false;   // the clock runs
    double elapsed = 0;    // seconds
    bool finished = false; // over the line, rather than called off
};

enum class RacePhase : uint8_t { None, Countdown, Running };

// What has just happened.
struct RaceNews {
    bool began = false;      // the countdown
    bool count = false;      // the countdown shows something new
    bool started = false;    // the clock
    std::optional<size_t> past;  // this medal's time has gone by: 0 gold, 1 silver, 2 bronze
    bool finished = false;
    bool cancelled = false;
};

class RaceWatch {
public:
    // Each medal's time, seconds, best first. A finish at exactly that time still earns it. None: 0.
    void set_times(const std::array<double, 3>& t) { times_ = t; }
    RaceNews update(const RaceSeen& s);
    RacePhase phase() const { return phase_; }
    double elapsed() const { return elapsed_; }

private:
    std::array<double, 3> times_{};
    RacePhase phase_ = RacePhase::None;
    int count_ = -1;
    size_t gone_ = 0;  // medals whose time has gone by
    double elapsed_ = 0;
};

// Whether to sprint on the walking leg to `next`, from `feet`: with the way ahead straight, and room to slow down
// before it turns, or before a move that isn't a sprint jump. `sprinting`: already doing so, which takes less room.
bool sprint_ahead(const P3& feet, const std::vector<Waypoint>& w, size_t next, bool sprinting);

}  // namespace e33::core
