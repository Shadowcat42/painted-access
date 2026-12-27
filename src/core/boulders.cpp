#include "core/boulders.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace e33::core {

namespace {

// CurveFloat_0 of BP_GPE_FallingBoulder (Steam build 23765773): time, value, tangent. Straight to the
// second key, cubic after it.
struct Key {
    double t, v, tangent;
};
constexpr Key kKeys[] = {{0, 0, 0}, {0.13373145, 0.018750072, 0.061423346}, {0.36495423, 0.02241671, 0.14906245}, {2.6137226, 0.21675003, 0.21091124}, {5.0, 1.0, 0.7483423}};

constexpr double kMine = 120;      // nearer than this across: the climber's own lane
constexpr double kNextLane = 300;
constexpr double kHeard = 450;

}  // namespace

double boulder_covered(double time) {
    if (time <= 0) return 0;
    for (size_t i = 0; i + 1 < std::size(kKeys); ++i) {
        const Key &a = kKeys[i], &b = kKeys[i + 1];
        if (time > b.t) continue;
        const double d = b.t - a.t, u = (time - a.t) / d;
        if (i == 0) return a.v + (b.v - a.v) * u;
        const double p1 = a.v + a.tangent * d / 3, p2 = b.v - b.tangent * d / 3, w = 1 - u;
        return w * w * w * a.v + 3 * w * w * u * p1 + 3 * w * u * u * p2 + u * u * u * b.v;
    }
    return 1;
}

double boulder_time(double covered) {
    if (covered <= 0) return 0;
    if (covered >= 1) return kBoulderEnd;
    double lo = 0, hi = kBoulderEnd;
    for (int i = 0; i < 40; ++i) {
        const double mid = (lo + hi) / 2;
        (boulder_covered(mid) < covered ? lo : hi) = mid;
    }
    return hi;
}

double covered_at(const BoulderPath& path, const P3& p) {
    const auto& q = path.points;
    if (q.size() < 2) return 0;
    double best = std::numeric_limits<double>::max(), at = 0;
    for (size_t i = 0; i + 1 < q.size(); ++i) {
        const P3 d{q[i + 1].x - q[i].x, q[i + 1].y - q[i].y, q[i + 1].z - q[i].z};
        const double len2 = d.x * d.x + d.y * d.y + d.z * d.z;
        const double u = len2 > 0 ? std::clamp(((p.x - q[i].x) * d.x + (p.y - q[i].y) * d.y + (p.z - q[i].z) * d.z) / len2, 0.0, 1.0) : 0.0;
        const double ex = q[i].x + d.x * u - p.x, ey = q[i].y + d.y * u - p.y, ez = q[i].z + d.z * u - p.z;
        const double off = ex * ex + ey * ey + ez * ez;
        if (off < best) {
            best = off;
            at = (static_cast<double>(i) + u) / static_cast<double>(q.size() - 1);
        }
    }
    return at;
}

std::optional<BoulderPass> boulder_pass(const BoulderPath& path, double bottom, double top, double time, double rate) {
    const auto& q = path.points;
    if (q.size() < 2 || rate <= 0) return std::nullopt;
    size_t peak = 0;
    for (size_t i = 1; i < q.size(); ++i) {
        if (q[i].z > q[peak].z) peak = i;
    }
    // Where it comes down through a height, as an index with a fraction; its highest point for heights above that.
    const auto down_through = [&](double z) -> std::optional<double> {
        if (z >= q[peak].z) return static_cast<double>(peak);
        for (size_t i = peak; i + 1 < q.size(); ++i) {
            if (q[i].z >= z && q[i + 1].z < z) return static_cast<double>(i) + (q[i].z - z) / (q[i].z - q[i + 1].z);
        }
        return std::nullopt;
    };
    const double last = static_cast<double>(q.size() - 1);
    const auto meets = down_through(top + kBoulderRadius);
    if (!meets) return std::nullopt;
    const auto middle = down_through((top + bottom) / 2);
    const double leaves = down_through(bottom - kBoulderRadius).value_or(last);  // it bursts at the end of its path
    BoulderPass out;
    out.reaches = (boulder_time(*meets / last) - time) / rate;
    out.clear = (boulder_time(leaves / last) - time) / rate;
    const double m = middle.value_or(last);
    const size_t i = std::min(static_cast<size_t>(m), q.size() - 2);
    const double u = m - static_cast<double>(i);
    out.at = {q[i].x + (q[i + 1].x - q[i].x) * u, q[i].y + (q[i + 1].y - q[i].y) * u, q[i].z + (q[i + 1].z - q[i].z) * u};
    return out;
}

bool in_my_lane(double across) { return std::fabs(across) < kMine; }

BoulderTone boulder_tone(double reaches, double across) {
    BoulderTone out;
    const double off = std::fabs(across);
    if (off > kHeard) return out;
    const double s = std::clamp(reaches, 0.0, 4.0);
    // An octave every two seconds, down to the sound as it is when it arrives; louder from three seconds on.
    out.pitch = static_cast<float>(std::pow(2.0, s / 2));
    const double near_ = 1 - std::min(s / 3, 1.0);
    // The climber's own lane stands out over the ones beside it.
    const double lane = 1 - 0.5 * std::clamp((off - 40) / (kNextLane - 40), 0.0, 1.0);
    out.gain = static_cast<float>((0.3 + 0.7 * near_ * near_) * lane);
    out.pan = off < 40 ? 0.0f : static_cast<float>(std::clamp(across / 260, -1.0, 1.0));
    return out;
}

}  // namespace e33::core
