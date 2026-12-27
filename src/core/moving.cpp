#include "core/moving.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace e33::core {

namespace {
constexpr double kRad = std::numbers::pi / 180.0;
constexpr double kHoleRoom = 60;  // kept from the hole's rim: the body's radius and a little

double wrap(double a) {
    while (a > std::numbers::pi) a -= 2 * std::numbers::pi;
    while (a < -std::numbers::pi) a += 2 * std::numbers::pi;
    return a;
}
}  // namespace

std::optional<double> floor_at(const Disc& d, double x, double y, double inset) {
    const double r = std::hypot(x - d.centre.x, y - d.centre.y);
    if (r > d.outer - inset || (d.inner > 0 && r < d.inner + inset)) return std::nullopt;
    return d.centre.z;
}

P3 carried(const Disc& d, const P3& p, double seconds) {
    const double a = d.rate * seconds * kRad, c = std::cos(a), s = std::sin(a);
    const double x = p.x - d.centre.x, y = p.y - d.centre.y;
    return {d.centre.x + x * c - y * s, d.centre.y + x * s + y * c, p.z};
}

DiscWalk disc_walk(const Disc& d, const P3& feet, const P3& exit, double speed) {
    const double hole = d.inner > 0 ? d.inner + kHoleRoom : 0;
    // The walk to a spot of the wheel: how long it is, and where it heads first.
    auto way = [&](const P3& to) -> std::pair<double, P3> {
        const double ax = feet.x - d.centre.x, ay = feet.y - d.centre.y, bx = to.x - d.centre.x, by = to.y - d.centre.y;
        const double dx = bx - ax, dy = by - ay, len = std::hypot(dx, dy);
        if (hole <= 0 || len < 1) return {len, to};
        const double t = std::clamp(-(ax * dx + ay * dy) / (len * len), 0.0, 1.0);
        if (std::hypot(ax + dx * t, ay + dy * t) >= hole) return {len, to};
        // Round the hole on the shorter side: straight to where the way touches a circle round it, then along it.
        const double ra = std::hypot(ax, ay), rb = std::max(std::hypot(bx, by), hole);
        const double from = std::atan2(ay, ax), turn = wrap(std::atan2(by, bx) - from), side = turn < 0 ? -1 : 1;
        if (ra <= hole + 1) {  // at the circle already: along it, and out of it if inside
            const double a = from + side * 0.4;
            return {hole * std::fabs(turn) + rb - hole, {d.centre.x + std::cos(a) * (hole + 15), d.centre.y + std::sin(a) * (hole + 15), to.z}};
        }
        const double ta = std::acos(hole / ra), tb = std::acos(std::min(1.0, hole / rb));
        const double arc = std::max(0.0, std::fabs(turn) - ta - tb);
        const double a = from + side * ta;
        return {std::sqrt(ra * ra - hole * hole) + hole * arc + std::sqrt(rb * rb - hole * hole),
                {d.centre.x + std::cos(a) * hole, d.centre.y + std::sin(a) * hole, to.z}};
    };
    for (double t = 0; t < 6; t += 0.02) {
        const auto [len, aim] = way(carried(d, exit, -t));
        if (len <= speed * t + 1) return {aim, t};
    }
    return {exit, 6};
}

std::optional<Disc> disc_shape(const std::vector<std::vector<std::optional<double>>>& heights, double step) {
    std::vector<double> all;
    for (const auto& ring : heights) {
        for (const auto& h : ring) {
            if (h) all.push_back(*h);
        }
    }
    if (all.empty()) return std::nullopt;
    std::sort(all.begin(), all.end());
    // The height most samples share, to 10 cm.
    size_t best = 0, best_n = 0;
    for (size_t i = 0, j = 0; i < all.size(); ++i) {
        while (all[i] - all[j] > 10) ++j;
        if (i - j + 1 > best_n) {
            best_n = i - j + 1;
            best = (i + j) / 2;
        }
    }
    const double z = all[best];
    Disc d;
    d.centre.z = z;
    // The longest run of radii where at least half the angles are at that height.
    size_t run = 0, best_run = 0, end = 0;
    for (size_t i = 0; i < heights.size(); ++i) {
        const auto n = std::count_if(heights[i].begin(), heights[i].end(), [&](const auto& h) { return h && std::fabs(*h - z) <= 12; });
        run = heights[i].size() && static_cast<size_t>(n) * 2 >= heights[i].size() ? run + 1 : 0;
        if (run > best_run) {
            best_run = run;
            end = i;
        }
    }
    if (best_run * step < 100) return std::nullopt;
    d.outer = static_cast<double>(end + 1) * step;
    d.inner = end + 1 == best_run ? 0 : static_cast<double>(end + 2 - best_run) * step;
    return d;
}

std::optional<double> floor_at(const Slab& s, double x, double y, double inset) {
    const double det = s.u.x * s.v.y - s.u.y * s.v.x, lu = std::hypot(s.u.x, s.u.y), lv = std::hypot(s.v.x, s.v.y);
    if (std::fabs(det) < 1 || lu <= inset || lv <= inset) return std::nullopt;
    const double dx = x - s.centre.x, dy = y - s.centre.y;
    const double a = (dx * s.v.y - dy * s.v.x) / det, b = (s.u.x * dy - s.u.y * dx) / det;
    if (std::fabs(a) > 1 - inset / lu || std::fabs(b) > 1 - inset / lv) return std::nullopt;
    return s.centre.z + a * s.u.z + b * s.v.z;
}

Slab moved(const Slab& s, const P3& by) { return {{s.centre.x + by.x, s.centre.y + by.y, s.centre.z + by.z}, s.u, s.v}; }

P3 nearest(const Slab& s, const P3& p) {
    // The sides are square to each other, seen from above, near enough for a platform tilted a few degrees.
    const double dx = p.x - s.centre.x, dy = p.y - s.centre.y;
    const double a = std::clamp((dx * s.u.x + dy * s.u.y) / std::max(1.0, s.u.x * s.u.x + s.u.y * s.u.y), -1.0, 1.0);
    const double b = std::clamp((dx * s.v.x + dy * s.v.y) / std::max(1.0, s.v.x * s.v.x + s.v.y * s.v.y), -1.0, 1.0);
    return {s.centre.x + a * s.u.x + b * s.v.x, s.centre.y + a * s.u.y + b * s.v.y, s.centre.z + a * s.u.z + b * s.v.z};
}

std::optional<double> across_narrow(const std::array<bool, kRing>& missing) {
    // Directions missing together with their opposites, averaged as axes (an angle and its opposite are one).
    double x = 0, y = 0;
    for (size_t i = 0; i < kRing / 2; ++i) {
        if (!missing[i] || !missing[i + kRing / 2]) continue;
        const double a = 2 * 2 * std::numbers::pi * static_cast<double>(i) / kRing;
        x += std::cos(a);
        y += std::sin(a);
    }
    if (std::hypot(x, y) < 0.5) return std::nullopt;  // none, or all round: a small top, not a strip
    double across = std::atan2(y, x) / 2;
    if (across < 0) across += std::numbers::pi;
    // It goes on, one way or the other.
    const double along = (across + std::numbers::pi / 2) / (2 * std::numbers::pi) * kRing;
    const size_t k = static_cast<size_t>(std::lround(along)) % kRing;
    if (missing[k] && missing[(k + kRing / 2) % kRing]) return std::nullopt;
    return across;
}

double push_to(const P3& feet, double vx, double vy, const P3& aim) {
    const double want = std::atan2(aim.y - feet.y, aim.x - feet.x);
    if (std::hypot(vx, vy) < 200) return want;
    const double off = std::remainder(want - std::atan2(vy, vx), 2 * std::numbers::pi);
    constexpr double kMost = std::numbers::pi / 6;
    return want + std::clamp(off, -kMost, kMost);
}

Push through_dead_zone(double x, double y, double dead) {
    const double len = std::min(1.0, std::hypot(x, y));
    dead = std::clamp(dead, 0.0, 0.9);
    if (len <= dead) return {};
    const double full = std::hypot(x, y), go = (len - dead) / (1 - dead);
    auto axis = [&](double v) {
        const double out = v / full * go;  // what the game should be left with
        return std::fabs(out) < 0.002 ? 0.0 : std::copysign(dead + std::fabs(out) * (1 - dead), out);
    };
    return {axis(x), axis(y)};
}

P3 along_middle(const P3& feet, double dx, double dy, const P3& aim) {
    constexpr double kAhead = 150;
    const double d = flat_distance(feet, aim);
    if (d < 100) return aim;
    const double ux = (aim.x - feet.x) / d, uy = (aim.y - feet.y) / d;
    const double along = dx * ux + dy * uy, side = dy * ux - dx * uy;  // side: to the left of the way, as +y is of +x
    if (std::fabs(along) > std::fabs(side)) return aim;
    const double ahead = std::min(kAhead, d);
    return {feet.x + ux * ahead - uy * side, feet.y + uy * ahead + ux * side, feet.z + (aim.z - feet.z) * ahead / d};
}

double off_middle(double from, double to) {
    const double half = (to - from) / 2;
    return half < 1 ? 0 : std::clamp(-(from + to) / 2 / half, -1.0, 1.0);
}

Balance balance_tone(double off) {
    constexpr double kQuiet = 0.25;
    const double a = std::fabs(off);
    if (a <= kQuiet) return {};
    const double t = std::min(1.0, (a - kQuiet) / (1 - kQuiet));
    return {static_cast<float>(0.15 + 0.6 * t), static_cast<float>(1 + 0.7 * t)};
}

}  // namespace e33::core
