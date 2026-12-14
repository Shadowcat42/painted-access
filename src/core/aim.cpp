#include "core/aim.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace e33::core {

namespace {
constexpr double kDeg = 180.0 / std::numbers::pi;
double wrap180(double a) {
    a = std::fmod(a + 180.0, 360.0);
    if (a < 0) a += 360.0;
    return a - 180.0;
}
}  // namespace

AimOffset aim_offset(double cx, double cy, double cz, double cam_yaw, double cam_pitch, double tx, double ty, double tz) {
    const double dx = tx - cx, dy = ty - cy, dz = tz - cz;
    const double yaw = std::atan2(dy, dx) * kDeg;  // Unreal: Y is right of X, so positive yaw turns right
    const double pitch = std::atan2(dz, std::hypot(dx, dy)) * kDeg;
    return {wrap180(yaw - cam_yaw), wrap180(pitch - cam_pitch)};
}

float aim_pan(const AimOffset& o, double half_fov) {
    if (half_fov <= 0) half_fov = 45;
    return static_cast<float>(std::clamp(o.yaw / half_fov, -1.0, 1.0));
}

float aim_pitch(const AimOffset& o, double half_vfov) {
    if (half_vfov <= 0) half_vfov = 30;
    return static_cast<float>(std::pow(2.0, std::clamp(o.pitch / half_vfov, -1.0, 1.0)));
}

int aim_interval_ms(const AimOffset& o) {
    const double angle = std::min(40.0, std::hypot(o.yaw, o.pitch));
    return static_cast<int>(120 + (600 - 120) * angle / 40.0);
}

}  // namespace e33::core
