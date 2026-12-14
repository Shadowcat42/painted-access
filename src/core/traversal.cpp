#include "core/traversal.h"

#include <algorithm>
#include <cmath>

namespace e33::core {

namespace {
constexpr double kReachMargin = 0.85;  // of the ideal ballistic distance
}

namespace {
// Seconds of rising at full speed before gravity takes over.
double hold(const MoveLimits& m) { return m.gravity_while_jumping ? 0 : std::max(0.0, m.jump_hold_time); }
}  // namespace

double jump_apex(const MoveLimits& m) {
    if (m.gravity <= 0) return 0;
    const double v = m.jump_z_velocity;
    return v * hold(m) + v * v / (2 * m.gravity);
}

std::optional<double> jump_time(const MoveLimits& m, double dz) {
    const double v = m.jump_z_velocity, g = m.gravity, h = hold(m);
    if (g <= 0 || v <= 0) return std::nullopt;
    // Rising at v for h seconds, then ballistic: z(h + s) = v h + v s - g s^2 / 2. Coming down to dz:
    // s = (v + sqrt(v^2 + 2 g (v h - dz))) / g.
    const double disc = v * v + 2 * g * (v * h - dz);
    if (disc < 0) return std::nullopt;
    return h + (v + std::sqrt(disc)) / g;
}

double jump_height_at(const MoveLimits& m, double t) {
    const double v = m.jump_z_velocity, g = m.gravity, h = hold(m);
    if (t <= h) return v * t;
    const double s = t - h;
    return v * h + v * s - g * s * s / 2;
}

double jump_carry(const MoveLimits& m, double v0, double vmax, double t) {
    if (t <= 0) return 0;
    const double a = m.air_accel;
    if (a <= 0 || v0 >= vmax) return v0 * t;
    const double t1 = (vmax - v0) / a;  // time to reach vmax
    if (t1 >= t) return v0 * t + a * t * t / 2;
    return v0 * t1 + a * t1 * t1 / 2 + vmax * (t - t1);
}

std::optional<double> stand_jump_carry(const MoveLimits& m, double dz) {
    const auto t = jump_time(m, dz);
    if (!t || m.air_accel <= 0) return std::nullopt;
    return jump_carry(m, 0, m.run_speed, *t);
}

std::optional<double> stand_jump_reach(const MoveLimits& m, double dz) {
    const auto c = stand_jump_carry(m, dz);
    if (!c) return std::nullopt;
    return *c * kReachMargin;
}

double climb_max(const MoveLimits& m) {
    return std::max(m.mantle_max, m.air_mantle_max > 0 ? jump_apex(m) + m.air_mantle_max : 0.0);
}

std::optional<double> jump_reach(const MoveLimits& m, double speed, double dz) {
    if (speed <= 0) return std::nullopt;
    const auto t = jump_time(m, dz);
    if (!t) return std::nullopt;
    return speed * *t * kReachMargin;
}

Drop classify_drop(const MoveLimits& m, double drop_cm, double min_ledge_cm) {
    if (drop_cm < 0) return Drop::Reset;
    // The detector measures the straight line from where the fall began, so sideways travel counts
    // too: assume the worst, leaving the edge at sprint speed and keeping it all the way down.
    if (m.gravity > 0) {
        const double t = std::sqrt(2 * drop_cm / m.gravity);
        const double along = std::hypot(drop_cm, m.sprint_speed * t);
        if (m.kill_fall > 0 && along >= m.kill_fall * 0.95) return Drop::Reset;
        if (m.kill_time > 0 && t >= m.kill_time * 0.95) return Drop::Reset;
    }
    if (drop_cm >= min_ledge_cm) return Drop::Ledge;
    return Drop::None;
}

}  // namespace e33::core
