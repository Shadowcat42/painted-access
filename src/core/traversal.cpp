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

double fall_time(const MoveLimits& m, double vz, double hold, double dz) {
    if (m.gravity <= 0) return 0;
    if (m.gravity_while_jumping || vz <= 0) hold = 0;
    hold = std::max(0.0, hold);
    const double disc = vz * vz + 2 * m.gravity * (vz * hold - dz);
    if (disc < 0) return 0;
    return std::max(0.0, hold + (vz + std::sqrt(disc)) / m.gravity);
}

AirPush air_push(double x, double y, double vx, double vy, double t) {
    if (t < 0.03) return {};
    const double k = 2 / (t * t * kAirBrake);
    AirPush p{(x - vx * t) * k, (y - vy * t) * k};
    const double len = std::hypot(p.x, p.y);
    if (len < 0.05) return {};
    if (len > 1) p = {p.x / len, p.y / len};
    return p;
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
    // The feet go up 93 to 99 cm in play, never the 113 the numbers give (700 jumps in the logs to 2026-12-30). Every climb of
    // over 250 cm failed (260, 264, 273), by a chest on Lumière's plaza again and again; one of 249 worked.
    constexpr double kRises = 0.88;
    return std::max(m.mantle_max, m.air_mantle_max > 0 ? kRises * jump_apex(m) + m.air_mantle_max : 0.0);
}

std::optional<double> jump_reach(const MoveLimits& m, double speed, double dz) {
    if (speed <= 0) return std::nullopt;
    const auto t = jump_time(m, dz);
    if (!t) return std::nullopt;
    return speed * *t * kReachMargin;
}

std::optional<double> jump_speed_for(const MoveLimits& m, double dist, double dz) {
    const auto t = jump_time(m, dz);
    if (!t || *t <= 0) return std::nullopt;
    return std::max(0.0, dist) / (*t * kReachMargin);
}

namespace {
double table_at(const std::vector<std::pair<double, double>>& c, double v) {
    if (c.empty()) return 0;
    if (v <= c.front().first) return c.front().second;
    for (size_t i = 1; i < c.size(); ++i) {
        if (v <= c[i].first) {
            const double f = (v - c[i - 1].first) / std::max(1e-9, c[i].first - c[i - 1].first);
            return c[i - 1].second + (c[i].second - c[i - 1].second) * f;
        }
    }
    return c.back().second;
}
double accel_at(const MoveLimits& m, double v) { return table_at(m.ground_accel, v); }
constexpr double kSpeedStep = 5;  // cm/s per step: run-ups come out within a centimetre
}  // namespace

double runup_for(const MoveLimits& m, double speed) {
    double x = 0;
    for (double v = 0; v < speed; v += kSpeedStep) {
        const double a = accel_at(m, v + kSpeedStep / 2);
        if (a <= 0) return 1e9;
        x += (v + kSpeedStep / 2) * std::min(kSpeedStep, speed - v) / a;  // v dv / a
    }
    return x;
}

double speed_after(const MoveLimits& m, double dist) {
    double x = 0, v = 0;
    while (v < m.sprint_speed) {
        const double a = accel_at(m, v + kSpeedStep / 2);
        if (a <= 0) break;
        const double dx = (v + kSpeedStep / 2) * kSpeedStep / a;
        if (x + dx > dist) return v + kSpeedStep * (dist - x) / dx;
        x += dx;
        v += kSpeedStep;
    }
    return std::min(v, m.sprint_speed);
}

double stop_distance(const MoveLimits& m, double speed) {
    double x = 0;
    for (double v = 0; v < speed; v += kSpeedStep) {
        const double b = table_at(m.ground_brake, v + kSpeedStep / 2);
        if (b <= 0) return 1e9;
        x += (v + kSpeedStep / 2) * std::min(kSpeedStep, speed - v) / b;
    }
    return x;
}

Drop classify_drop(const MoveLimits& m, double drop_cm, double min_ledge_cm) {
    if (drop_cm < 0) return Drop::Reset;
    // The detector measures the straight line from where the fall began, so sideways travel counts
    // too: assume the worst, leaving the edge at sprint speed and keeping it all the way down.
    if (m.gravity > 0 && m.falls_reset) {
        const double t = std::sqrt(2 * drop_cm / m.gravity);
        const double along = std::hypot(drop_cm, m.sprint_speed * t);
        if (m.kill_fall > 0 && along >= m.kill_fall * 0.95) return Drop::Reset;
        if (m.kill_time > 0 && t >= m.kill_time * 0.95) return Drop::Reset;
    }
    if (drop_cm >= min_ledge_cm) return Drop::Ledge;
    return Drop::None;
}

}  // namespace e33::core
