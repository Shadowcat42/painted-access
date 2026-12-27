#include "core/volley.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace e33::core {

namespace {

// BP_GPE_BeachVolley_CanonBall's Timeline_Movement: time, value, slope (the same in and out).
struct Key {
    double t, v, slope;
};
constexpr Key kCurve[] = {{0, 0, 0}, {0.39558744, 0.27262086, 0.2801554}, {2.4142227, 0.6763575, 0.2861912}, {3.0, 1.0179808, 0}};

constexpr double kBallRadius = 50;
constexpr double kArrowAhead = 50;  // the strike's sweep starts this far in front of the character
constexpr double kMargin = 10;      // so "in its way" holds with a little to spare
constexpr double kLaneApart = 450;
constexpr double kLate = 0.12;

}  // namespace

double ball_progress(double t) {
    if (t <= 0) return 0;
    for (size_t i = 1; i < std::size(kCurve); ++i) {
        const Key &a = kCurve[i - 1], &b = kCurve[i];
        if (t > b.t) continue;
        const double d = b.t - a.t, u = (t - a.t) / d, w = 1 - u;
        const double p1 = a.v + a.slope * d / 3, p2 = b.v - b.slope * d / 3;
        return std::clamp(w * w * w * a.v + 3 * w * w * u * p1 + 3 * w * u * u * p2 + u * u * u * b.v, 0.0, 1.0);
    }
    return 1;
}

Beside beside(double dx, double dy, double camera_yaw) {
    const double y = camera_yaw * std::numbers::pi / 180.0, c = std::cos(y), s = std::sin(y);
    return {dy * c - dx * s, dx * c + dy * s};
}

StrikeReach strike_reach(double length, double half_ahead, double half_side) {
    return {kArrowAhead + length + half_ahead + kBallRadius, half_side + kBallRadius};
}

bool in_its_way(const std::array<Beside, 2>& at, const StrikeReach& reach) {
    return std::any_of(at.begin(), at.end(), [&](const Beside& b) {
        return std::fabs(b.side) <= reach.side - kMargin && b.ahead > 0 && b.ahead <= reach.ahead - kMargin;
    });
}

bool can_reach(const std::array<Beside, 2>& at, const StrikeReach& reach) {
    return std::any_of(at.begin(), at.end(), [&](const Beside& b) { return std::hypot(b.side, b.ahead) <= reach.ahead - kMargin; });
}

float lane_pan(double side) { return static_cast<float>(std::clamp(side / kLaneApart, -1.0, 1.0)); }

std::optional<BallSound> BallSounds::update(double t) {
    std::optional<BallSound> out;
    while (next_ < kBeats) {
        const double due = next_ < 0 ? kBallShown : kBallInReach - (kBeats - 1 - next_) * kBeatGap;
        if (t < due) break;
        if (t - due <= kLate) {
            BallSound s;
            s.beat = next_;
            if (next_ >= 0) {
                s.pitch = static_cast<float>(std::pow(2.0, next_ * 3 / 12.0));  // a minor third up each time
                s.gain = 0.55f + 0.15f * static_cast<float>(next_);
            }
            out = s;
        }
        ++next_;
    }
    return out;
}

bool press_time(double t) { return t >= kBallInReach - kStrikeTo + 0.03 && t <= kBallLands - kStrikeFrom - 0.1; }

}  // namespace e33::core
