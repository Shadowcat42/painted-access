#include "core/herd.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace e33::core {

namespace {

// The game's test: the cosine between the way to the linked point and the way to the player.
double toward_player(const P3& from, const P3& link, const P3& player) {
    const double ax = link.x - from.x, ay = link.y - from.y, az = link.z - from.z;
    const double bx = player.x - from.x, by = player.y - from.y, bz = player.z - from.z;
    const double la = std::sqrt(ax * ax + ay * ay + az * az), lb = std::sqrt(bx * bx + by * by + bz * bz);
    if (la < 1e-3 || lb < 1e-3) return 0;
    return (ax * bx + ay * by + az * bz) / (la * lb);
}

bool valid(const std::vector<HerdPoint>& points, int i) { return i >= 0 && i < static_cast<int>(points.size()); }

}  // namespace

int herd_next(const std::vector<HerdPoint>& points, int cur, const P3& player) {
    if (!valid(points, cur) || points[cur].end) return -1;
    double best = 1;
    int next = -1;
    for (int l : points[cur].links) {
        if (!valid(points, l)) continue;
        const double d = toward_player(points[cur].at, points[l].at, player);
        if (d < best) {
            best = d;
            next = l;
        }
    }
    return next;
}

int herd_way(const std::vector<HerdPoint>& points, int cur) {
    if (!valid(points, cur) || points[cur].end) return -1;
    constexpr double kFar = std::numeric_limits<double>::infinity();
    std::vector<double> cost(points.size(), kFar);
    std::vector<int> prev(points.size(), -1);
    std::vector<bool> done(points.size(), false);
    cost[cur] = 0;
    for (;;) {
        int i = -1;
        for (int k = 0; k < static_cast<int>(points.size()); ++k) {
            if (!done[k] && cost[k] < kFar && (i < 0 || cost[k] < cost[i])) i = k;
        }
        if (i < 0) return -1;
        if (points[i].end) {
            while (prev[i] != cur) i = prev[i];
            return i;
        }
        done[i] = true;
        for (int l : points[i].links) {
            if (!valid(points, l)) continue;
            const P3 &a = points[i].at, &b = points[l].at;
            const double c = cost[i] + std::hypot(b.x - a.x, b.y - a.y, b.z - a.z);
            if (c < cost[l]) {
                cost[l] = c;
                prev[l] = i;
            }
        }
    }
}

double herd_margin(const std::vector<HerdPoint>& points, int cur, int want, const P3& player) {
    if (!valid(points, cur) || !valid(points, want)) return -2;
    const double own = toward_player(points[cur].at, points[want].at, player);
    double other = own + 2;
    for (int l : points[cur].links) {
        if (l != want && valid(points, l)) other = std::min(other, toward_player(points[cur].at, points[l].at, player));
    }
    return other - own;
}

std::vector<HerdSpot> herd_spots(const std::vector<HerdPoint>& points, int cur, int want, double distance) {
    std::vector<HerdSpot> out;
    if (!valid(points, cur)) return out;
    const P3& c = points[cur].at;
    for (int k = 0; k < 36; ++k) {
        const double a = k * 10 * std::numbers::pi / 180;
        const P3 at{c.x + std::cos(a) * distance, c.y + std::sin(a) * distance, c.z};
        const double m = herd_margin(points, cur, want, at);
        if (m > 0) out.push_back({at, m});
    }
    std::stable_sort(out.begin(), out.end(), [](const HerdSpot& a, const HerdSpot& b) { return a.margin > b.margin; });
    return out;
}

}  // namespace e33::core
