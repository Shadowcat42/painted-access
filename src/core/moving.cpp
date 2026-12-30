#include "core/moving.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace e33::core {

namespace {
constexpr double kRad = std::numbers::pi / 180.0;
constexpr double kHoleRoom = 60;  // kept from the hole's rim: the body's radius and a little
constexpr double kBody = 35;      // the body's radius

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

namespace {
// Out between two posts: from the middle of the gap's inner end straight out, both turning with the wheel. The gap is
// the one that comes nearest the exit.
DiscWalk between_posts(const Disc& d, const P3& feet, const P3& exit, double speed, const DiscWalk& straight, int* kept) {
    const auto& p = d.posts;
    const double out = std::hypot(exit.x - d.centre.x, exit.y - d.centre.y), r = std::hypot(feet.x - d.centre.x, feet.y - d.centre.y);
    if (p.count < 2 || out < p.out - p.radius - kBody || r > d.outer) return straight;
    const double pitch = 2 * std::numbers::pi / p.count, first = p.at * kRad + pitch / 2;
    auto spot = [&](double a, double far) { return P3{d.centre.x + std::cos(a) * far, d.centre.y + std::sin(a) * far, exit.z}; };
    const double me = std::atan2(feet.y - d.centre.y, feet.x - d.centre.x);
    // Among the posts already: on through this gap.
    const double inner = p.out - p.radius - kBody - 10;
    if (r > inner + 15) return {spot(first + std::round((me - first) / pitch) * pitch, std::max(out, p.out + 20)), straight.seconds};
    const P3 there = carried(d, exit, -straight.seconds);
    const double want = std::atan2(there.y - d.centre.y, there.x - d.centre.x);
    int none = -1;
    int& n = kept ? *kept : none;
    if (n < 0 || n >= p.count) n = (static_cast<int>(std::lround((want - first) / pitch)) % p.count + p.count) % p.count;
    const double gap = first + n * pitch;
    // In line with it: out. Otherwise to its inner end first.
    if (r > d.inner + kHoleRoom && std::fabs(wrap(me - gap)) * r < 12 + (inner - r) * 0.1) return {spot(gap, std::max(out, p.out + 20)), straight.seconds};
    Disc bare = d;
    bare.posts = {};
    bare.rate = 0;  // the spot turns with the wheel, so it stays put for who walks on it
    return {disc_walk(bare, feet, spot(gap, inner), speed).aim, straight.seconds};
}
}  // namespace

DiscWalk disc_walk(const Disc& d, const P3& feet, const P3& exit, double speed, int* gap) {
    if (d.posts.count > 0) {
        Disc bare = d;
        bare.posts = {};
        return between_posts(d, feet, exit, speed, disc_walk(bare, feet, exit, speed), gap);
    }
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

P3 step_off_aim(const Disc& d, const P3& feet, const P3& to, double speed) {
    const double l = flat_distance(feet, to);
    if (l < 1 || speed <= 0) return to;
    const double ux = (to.x - feet.x) / l, uy = (to.y - feet.y) / l, w = d.rate * kRad;
    const double aside = w * (feet.y - d.centre.y) * uy + w * (feet.x - d.centre.x) * ux;  // the carry across the way there
    const double s = std::clamp(-aside / speed, -0.45, 0.45), f = std::sqrt(1 - s * s);
    return {feet.x + (ux * f - uy * s) * l, feet.y + (uy * f + ux * s) * l, to.z};
}

bool among_posts(const Disc& d, const P3& feet) {
    return d.posts.count > 1 && flat_distance(feet, d.centre) > d.posts.out - d.posts.radius - kBody;
}

GapJump gap_jump(const Disc& d, const P3& feet, double vx, double vy, const P3& next, bool& running) {
    const auto& p = d.posts;
    const double r = flat_distance(feet, d.centre), me = std::atan2(feet.y - d.centre.y, feet.x - d.centre.x);
    const double pitch = 2 * std::numbers::pi / p.count, first = p.at * kRad + pitch / 2;
    const double gap = first + std::round((me - first) / pitch) * pitch, ux = std::cos(gap), uy = std::sin(gap);
    // How much further it turns until the gap faces the next wheel: the run out and the press take about 0.25 s of it.
    const double to_go = wrap(std::atan2(next.y - d.centre.y, next.x - d.centre.x) - gap) * (d.rate < 0 ? -1 : 1) / kRad;
    const P3 stand{d.centre.x + ux * p.out, d.centre.y + uy * p.out, feet.z};
    const double off = flat_distance(feet, stand), aside = std::fabs(wrap(me - gap)) * r;
    if (!running) running = to_go > 2 && to_go < 16 && off < 25 && std::hypot(vx, vy) < 120;
    if (to_go < -12 || aside > 30) running = false;
    if (!running) return {stand, off < 15, false};
    const double out = vx * ux + vy * uy, across = std::fabs(vy * ux - vx * uy);
    return {{d.centre.x + ux * (p.out + 400), d.centre.y + uy * (p.out + 400), feet.z}, false,
            out > 150 && across < out * 0.4 && r > d.outer - std::max(15.0, out * 0.08)};
}

PostRing post_ring(const std::vector<bool>& high) {
    const size_t n = high.size();
    size_t begin = 0;
    while (begin < n && high[begin]) ++begin;
    if (begin == n) return {};
    std::vector<std::pair<double, double>> posts;  // middle, width, in samples
    for (size_t k = 1; k <= n; ++k) {
        if (!high[(begin + k) % n]) continue;
        size_t w = 1;
        while (high[(begin + k + w) % n]) ++w;
        posts.emplace_back(static_cast<double>(begin + k) + static_cast<double>(w - 1) / 2, static_cast<double>(w));
        k += w;
    }
    if (posts.size() < 3) return {};
    const double one = 360.0 / static_cast<double>(n), pitch = static_cast<double>(n) / static_cast<double>(posts.size());
    double width = 0, shift = 0;
    for (size_t i = 0; i < posts.size(); ++i) {
        const double off = posts[i].first - posts[0].first - pitch * static_cast<double>(i);
        if (std::fabs(off) > pitch * 0.15) return {};
        shift += off;
        width += posts[i].second;
    }
    const double count = static_cast<double>(posts.size());
    return {static_cast<int>(posts.size()), width / count / 2 * one, (posts[0].first + shift / count) * one};
}

WheelLanding fly_onto(const Disc& d, Flight f, double push_x, double push_y, const AirRules& r) {
    constexpr double kStep = 1.0 / 120;
    const auto& p = d.posts;
    const double reach = p.radius + r.body, pitch = p.count > 0 ? 360.0 / p.count : 360;
    double touched = -1;
    for (double t = 0; t < 1.5;) {
        if (f.hold <= 0) f.vz -= r.gravity * kStep;
        f.hold -= kStep;
        f.at.z += f.vz * kStep;
        f.vx += push_x * r.accel * kStep;
        f.vy += push_y * r.accel * kStep;
        if (const double v = std::hypot(f.vx, f.vy); v > r.top_speed) {
            f.vx *= r.top_speed / v;
            f.vy *= r.top_speed / v;
        }
        f.at.x += f.vx * kStep;
        f.at.y += f.vy * kStep;
        t += kStep;
        const double dx = f.at.x - d.centre.x, dy = f.at.y - d.centre.y, out = std::hypot(dx, dy);
        if (p.count > 0 && std::fabs(out - p.out) < reach) {
            const double base = p.at + d.rate * t;
            const double a = (base + std::round((std::atan2(dy, dx) / kRad - base) / pitch) * pitch) * kRad;
            const double qx = d.centre.x + p.out * std::cos(a), qy = d.centre.y + p.out * std::sin(a);
            const double ux = f.at.x - qx, uy = f.at.y - qy, far = std::hypot(ux, uy);
            if (far < reach && far > 0) {  // slides along the post, which goes on turning
                touched = t;
                f.at.x = qx + ux / far * reach;
                f.at.y = qy + uy / far * reach;
                if (const double in = (f.vx * ux + f.vy * uy) / far; in < 0) {
                    f.vx -= in * ux / far;
                    f.vy -= in * uy / far;
                }
            }
        }
        if (f.vz < 0 && f.at.z <= d.centre.z) {
            const double at = std::hypot(f.at.x - d.centre.x, f.at.y - d.centre.y);
            // Not with a post against them: the post turned into the body, and they came down through the floor (2026-12-29).
            const bool clear = touched < 0 || t - touched > 0.1;
            return {clear && at < d.outer && (d.inner <= 0 || at > d.inner + r.body), at, touched >= 0};
        }
    }
    return {};
}

PostPush post_push(const Disc& d, const Flight& f, const AirRules& r) {
    PostPush best;
    for (int i = -1; i < 12; ++i) {
        const double a = i * 30 * kRad, x = i < 0 ? 0 : std::cos(a), y = i < 0 ? 0 : std::sin(a);
        double sure = 0;
        for (const double late : {0.0, -0.06, 0.06}) {
            Disc then = d;
            then.posts.at += d.rate * late;
            const WheelLanding l = fly_onto(then, f, x, y, r);
            if (!l.on) continue;
            const double in = std::min(d.outer - l.out, d.inner > 0 ? l.out - d.inner - r.body : 1e9);
            sure += (0.5 + 0.5 * std::clamp(in / 60, 0.0, 1.0)) / 3 * (l.touched ? 0.6 : 1);
        }
        if (sure > best.sure + 0.01) best = {x, y, sure};
    }
    if (best.sure == 0) {  // nothing lands: at its middle, for what the steps may have missed
        const double dx = d.centre.x - f.at.x, dy = d.centre.y - f.at.y, l = std::max(1.0, std::hypot(dx, dy));
        best = {dx / l, dy / l, 0};
    }
    return best;
}

double press_sure(const Disc& d, Flight f, double carry_x, double carry_y, double wait, const AirRules& r) {
    f.at.x += (f.vx + carry_x) * wait;
    f.at.y += (f.vy + carry_y) * wait;
    Disc then = d;
    then.posts.at += d.rate * wait;
    return post_push(then, f, r).sure;
}

double coming_sure(const Disc& d, const Flight& f, double carry_x, double carry_y, double wait, double within, const AirRules& r) {
    double best = 0;
    for (double t = 0; t <= within && best < kSurePress; t += 1.0 / 30) best = std::max(best, press_sure(d, f, carry_x, carry_y, wait + t, r));
    return best;
}

P3 onto_aim(const Disc& d, const P3& from) {
    // The runs that got on at the most moments of the turn were 10 to 25 degrees off the middle (worked out on Wipeout's).
    const double a = -20 * kRad * (d.rate > 0 ? 1 : d.rate < 0 ? -1 : 0);
    const double x = d.centre.x - from.x, y = d.centre.y - from.y;
    return {from.x + x * std::cos(a) - y * std::sin(a), from.y + x * std::sin(a) + y * std::cos(a), d.centre.z};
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

bool run_up_reached(double behind, double aside, double off, double runup) {
    const double slack = std::clamp(runup / 2, 10.0, 30.0);
    return (behind >= runup - slack && aside <= 40) || off <= slack + 5;
}

bool moving_away(double vx, double vy, double ux, double uy) { return std::hypot(vx, vy) > 50 && vx * ux + vy * uy < 0; }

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

std::optional<bool> PaceWatch::frame(int gait, bool quiet, uint64_t now_ms) {
    const bool walking = gait == 0;
    if (quiet || gait == 2 || (known_ && walking == said_)) {
        since_ = 0;
        return std::nullopt;
    }
    if (!since_) since_ = now_ms;
    if (!known_ && now_ms - since_ < kSettle) return std::nullopt;
    since_ = 0;
    // Running is what the game starts with, so only walking is news at first.
    const bool news = known_ || walking;
    known_ = true;
    said_ = walking;
    return news ? std::optional(walking) : std::nullopt;
}

Push after_dead_zone(double x, double y, double dead) {
    dead = std::clamp(dead, 0.0, 0.9);
    auto axis = [&](double v) { return std::fabs(v) <= dead ? 0.0 : std::copysign((std::fabs(v) - dead) / (1 - dead), v); };
    return {axis(x), axis(y)};
}

Push before_dead_zone(double x, double y, double dead) {
    dead = std::clamp(dead, 0.0, 0.9);
    auto axis = [&](double v) { return std::fabs(v) < 0.002 ? 0.0 : std::copysign(dead + std::fabs(v) * (1 - dead), v); };
    return {axis(x), axis(y)};
}

double lean_in(double off, double width) {
    const double left = width / 2 * (1 - std::fabs(off));
    return std::clamp((15 - left) / 15, 0.0, 1.0) * 6 * std::numbers::pi / 180;
}

double true_across(double across, double shift, double along) { return across - std::atan2(shift, along); }

bool narrow_corner_reached(const P3& feet, const P3& a, const P3& corner) {
    const double dx = corner.x - a.x, dy = corner.y - a.y, len = std::hypot(dx, dy);
    if (len < 1) return true;
    return ((corner.x - feet.x) * dx + (corner.y - feet.y) * dy) / len < 35;
}

double off_middle(double from, double to) {
    const double half = (to - from) / 2;
    return half < 1 ? 0 : std::clamp(-(from + to) / 2 / half, -1.0, 1.0);
}

std::optional<P3> strip_middle(const P3& at, double ax, double ay, const Holds& holds) {
    constexpr double kStep = 5, kReach = 60, kWidest = 130;
    auto floor = [&](double d, double z) { return holds(at.x + ax * d, at.y + ay * d, z); };
    double in = 0, z = 0;
    bool found = false;
    for (double d = 0; d <= kReach && !found; d += kStep) {
        for (const double s : {d, -d}) {
            const auto h = floor(s, at.z);
            if (!h) continue;
            in = s;
            z = *h;
            found = true;
            break;
        }
    }
    if (!found) return std::nullopt;
    auto edge = [&](double step) {
        double d = in, last = z;
        while (std::fabs(d - in) <= kWidest) {
            const auto h = floor(d + step, last);
            if (!h) break;
            d += step;
            last = *h;
        }
        return d;
    };
    const double from = edge(-kStep), to = edge(kStep), mid = (from + to) / 2;
    if (to - from > kWidest) return std::nullopt;
    return P3{at.x + ax * mid, at.y + ay * mid, floor(mid, z).value_or(z)};
}

std::optional<P3> strip_corner(const std::vector<Waypoint>& w, size_t i, const Holds& holds) {
    constexpr double kNear = 100, kFar = 220, kMost = 90;
    if (i == 0 || i + 1 >= w.size() || w[i].move != Move::Walk || w[i + 1].move != Move::Walk) return std::nullopt;
    // The route `d` cm before (way -1) or after (way 1) the corner, walking legs only.
    auto along = [&](int way, double d) -> std::optional<P3> {
        for (size_t k = i; way > 0 ? k + 1 < w.size() && w[k + 1].move == Move::Walk : k > 0 && w[k].move == Move::Walk; k += way) {
            const P3 &a = w[k].pos, &b = w[k + way].pos;
            const double len = flat_distance(a, b);
            if (len >= d) return P3{a.x + (b.x - a.x) * d / len, a.y + (b.y - a.y) * d / len, a.z + (b.z - a.z) * d / len};
            d -= len;
        }
        return std::nullopt;
    };
    struct Line {
        P3 at;
        double ux = 0, uy = 0;
    };
    auto middle = [&](int way) -> std::optional<Line> {
        const auto near = along(way, kNear), far = along(way, kFar);
        if (!near || !far) return std::nullopt;
        const double len = flat_distance(*near, *far);
        if (len < 60) return std::nullopt;
        const double ux = (far->x - near->x) / len, uy = (far->y - near->y) / len;
        const auto a = strip_middle(*near, -uy, ux, holds), b = strip_middle(*far, -uy, ux, holds);
        const double l = a && b ? flat_distance(*a, *b) : 0;
        if (l < 60) return std::nullopt;
        return Line{*a, (b->x - a->x) / l, (b->y - a->y) / l};
    };
    const auto in = middle(-1), out = middle(1);
    if (!in || !out) return std::nullopt;
    const double cross = in->ux * out->uy - in->uy * out->ux;
    if (std::fabs(cross) < std::sin(20 * kRad)) return std::nullopt;  // straight on, or back
    const double t = ((out->at.x - in->at.x) * out->uy - (out->at.y - in->at.y) * out->ux) / cross;
    const P3 at{in->at.x + in->ux * t, in->at.y + in->uy * t, w[i].pos.z};
    if (flat_distance(at, w[i].pos) > kMost) return std::nullopt;
    const auto z = holds(at.x, at.y, at.z);
    if (!z) return std::nullopt;
    return P3{at.x, at.y, *z};
}

bool side_near(double off, double width, double slant, double speed) {
    const double across = std::sin(slant) * speed;
    if (across == 0) return false;
    const double left = width / 2 * (1 - (across > 0 ? off : -off));
    return left < 10 + std::fabs(across) * 0.2;  // the next looks and the braking, and never the last 10 cm
}

Balance balance_tone(double off) {
    constexpr double kQuiet = 0.25;
    const double a = std::fabs(off);
    if (a <= kQuiet) return {};
    const double t = std::min(1.0, (a - kQuiet) / (1 - kQuiet));
    return {static_cast<float>(0.15 + 0.6 * t), static_cast<float>(1 + 0.7 * t)};
}

}  // namespace e33::core
