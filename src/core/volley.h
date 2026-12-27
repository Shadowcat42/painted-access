// Gestral Beach volleyball: what the ear needs to know about a ball in flight. Read from the game's scripts
// (docs/minigames.md, Volleyball). Pure: no engine, unit-tested.
//
// Every ball takes the same time: a timeline of 3 s carries it along one of three splines, and its position
// is the clock used here (it stands at 0 for the first 0.2 s, and follows pauses).
#pragma once

#include <array>
#include <cstddef>
#include <optional>

namespace e33::core {

// Seconds along the ball's timeline.
inline constexpr double kBallShown = 0.25;    // its lane shows from here
inline constexpr double kBallInReach = 2.73;  // it comes down to where a strike can touch it...
inline constexpr double kBallLands = 2.85;    // ...and hits the raft
// A strike sweeps this long after the press.
inline constexpr double kStrikeFrom = 0.22, kStrikeTo = 0.61;

// How far along its spline (0 to 1) the ball is: the game's own curve.
double ball_progress(double t);

// Where the ball will be at these moments, still in reach. The first is the higher and further one.
inline constexpr std::array<double, 2> kContactAt = {2.75, 2.80};

// A spot from where the player stands: to the camera's right, and away from it, cm.
struct Beside {
    double side = 0, ahead = 0;
};
Beside beside(double dx, double dy, double camera_yaw);

// The strike's reach from the character's middle: forward and to each side, with the ball's own radius.
struct StrikeReach {
    double ahead = 410, side = 110;
};
StrikeReach strike_reach(double length, double half_ahead, double half_side);

// Standing where a strike straight ahead meets the ball.
bool in_its_way(const std::array<Beside, 2>& at, const StrikeReach& reach);
// Where a strike in some direction meets it.
bool can_reach(const std::array<Beside, 2>& at, const StrikeReach& reach);

// Left or right for the ball's sounds: full at the next lane over.
float lane_pan(double side);

// One ball's sounds: one as it's launched, then four beats, evenly spaced, the last as it comes into reach. The balls
// are at least 1.4 s apart, so two balls' beats never mix.
inline constexpr int kBeats = 4;
inline constexpr double kBeatGap = 0.35;
struct BallSound {
    int beat = -1;  // -1: the launch
    float pitch = 1, gain = 1;
};
class BallSounds {
public:
    // The sound due at t, if any. One that's more than a moment late is dropped.
    std::optional<BallSound> update(double t);

private:
    int next_ = -1;
};

// A press now would sweep through the ball's time in reach, with some left to react in.
bool press_time(double t);

}  // namespace e33::core
