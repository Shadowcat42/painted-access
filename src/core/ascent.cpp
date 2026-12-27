#include "core/ascent.h"

#include <cmath>

namespace e33::core {

namespace {
constexpr double kWorthSaying = 500;  // the player's falls of a whole evening: two over 4 m (2026-12-24)
}

bool moved_by_game(const P3& last, const P3& now) {
    return std::hypot(now.x - last.x, now.y - last.y) > 1000 || now.z - last.z > 500;
}

double height_lost(const Landing& l) {
    const double lost = l.from.z - l.at.z;
    if (lost < kWorthSaying || moved_by_game(l.last, l.at)) return 0;
    if (l.planned && std::hypot(l.planned->x - l.at.x, l.planned->y - l.at.y) < 300 && std::fabs(l.planned->z - l.at.z) < 150) return 0;
    return lost;
}

}  // namespace e33::core
