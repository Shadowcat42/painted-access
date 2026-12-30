// Floors that move (core/moving.h), and the jumps at the limit of the game's reach (core/navgrid.h).
#include <cmath>
#include <functional>
#include <numbers>

#include "core/moving.h"
#include <doctest/doctest.h>

using namespace e33::core;

namespace {
// Wipeout's wheels: 7.2 s a turn, a hole in the middle.
const Disc kWheel{{1000, 2000, 1872}, 82, 480, 50};

double from_middle(const Disc& d, const P3& p) { return std::hypot(p.x - d.centre.x, p.y - d.centre.y); }

// Walks over a wheel the way it says, carried round by it, 50 looks a second. Seconds until within 25 cm of the
// exit, or -1; the closest it got to the middle in `closest`.
double cross(const Disc& d, P3 p, const P3& exit, double* closest = nullptr) {
    const double v = 350, dt = 0.02;
    double near = 1e9;
    for (double t = 0; t < 10; t += dt) {
        near = std::min(near, from_middle(d, p));
        if (closest) *closest = near;
        if (flat_distance(p, exit) < 25) return t;
        const P3 aim = disc_walk(d, p, exit, v).aim;
        const double l = std::max(1.0, flat_distance(p, aim));
        p = carried(d, {p.x + (aim.x - p.x) / l * v * dt, p.y + (aim.y - p.y) / l * v * dt, p.z}, dt);
    }
    return -1;
}
}  // namespace

TEST_CASE("a wheel's floor is a ring") {
    CHECK(floor_at(kWheel, 1300, 2000).value() == doctest::Approx(1872));
    CHECK_FALSE(floor_at(kWheel, 1000, 2000));
    CHECK_FALSE(floor_at(kWheel, 1490, 2000));
    CHECK_FALSE(floor_at(kWheel, 1470, 2000, 20));
}

TEST_CASE("a wheel carries what stands on it round, positive to the right") {
    const P3 p = carried(kWheel, {1300, 2000, 1872}, 1.8);  // a quarter turn; +y is right of +x
    CHECK(p.x == doctest::Approx(1000));
    CHECK(p.y == doctest::Approx(2300));
}

TEST_CASE("crossing a turning wheel comes out at the exit, either way it turns, round the hole") {
    for (double rate : {50.0, -50.0, 20.0, 0.0}) {
        Disc d = kWheel;
        d.rate = rate;
        for (int in = 0; in < 360; in += 45) {
            for (int out = 0; out < 360; out += 45) {
                auto at = [&](int deg) {
                    const double a = deg * std::numbers::pi / 180;
                    return P3{1000 + std::cos(a) * 440, 2000 + std::sin(a) * 440, 1872};
                };
                CAPTURE(rate);
                CAPTURE(in);
                CAPTURE(out);
                double closest = 0;
                const double t = cross(d, at(in), at(out), &closest);
                CHECK(t >= 0);
                CHECK(t < 4.5);
                CHECK(closest > d.inner + 35);
            }
        }
    }
}

namespace {
// Wipeout's first and third wheels: 16 posts, 1.1 m between.
Disc with_posts(double at, double rate = 50) {
    Disc d = kWheel;
    d.rate = rate;
    d.posts = {429, 29, 16, at};
    return d;
}

// Where a jump comes down, steered by post_push 30 times a second, each push a look late. `behind`: how old the look at
// the posts is besides, seconds.
WheelLanding steered(Disc d, Flight f, const AirRules& r, double behind) {
    constexpr int kSteps = 8;
    const double s = 1.0 / 30 / kSteps;
    PostPush last;
    double t = 0, touched = -1;
    for (int k = 0; k < 40; ++k) {
        Disc seen = d;
        seen.posts.at -= d.rate * behind;
        const PostPush p = post_push(seen, f, r), use = k ? last : p;
        last = p;
        for (int i = 0; i < kSteps; ++i, t += s) {
            if (f.hold <= 0) f.vz -= r.gravity * s;
            f.hold -= s;
            f.at.z += f.vz * s;
            f.vx += use.x * r.accel * s;
            f.vy += use.y * r.accel * s;
            if (const double v = std::hypot(f.vx, f.vy); v > r.top_speed) f.vx *= r.top_speed / v, f.vy *= r.top_speed / v;
            f.at.x += f.vx * s;
            f.at.y += f.vy * s;
            d.posts.at += d.rate * s;
            for (int q = 0; q < d.posts.count; ++q) {
                const double a = (d.posts.at + q * 360.0 / d.posts.count) * std::numbers::pi / 180;
                const double qx = d.centre.x + d.posts.out * std::cos(a), qy = d.centre.y + d.posts.out * std::sin(a);
                const double ux = f.at.x - qx, uy = f.at.y - qy, far = std::hypot(ux, uy), reach = d.posts.radius + r.body;
                if (far >= reach) continue;
                touched = t;
                f.at.x = qx + ux / far * reach;
                f.at.y = qy + uy / far * reach;
                if (const double in = (f.vx * ux + f.vy * uy) / far; in < 0) f.vx -= in * ux / far, f.vy -= in * uy / far;
            }
            if (f.vz < 0 && f.at.z <= d.centre.z) {
                const double out = from_middle(d, f.at);
                return {(touched < 0 || t - touched > 0.1) && out < d.outer && out > d.inner + r.body, out, touched >= 0};
            }
        }
    }
    return {};
}
}  // namespace

TEST_CASE("a ring of posts is told from how it stands high round the wheel") {
    std::vector<bool> high(360);
    for (int i = 0; i < 360; ++i) high[static_cast<size_t>(i)] = std::fabs(std::remainder(i - 5.0, 22.5)) <= 3.9;
    const auto r = post_ring(high);
    CHECK(r.count == 16);
    CHECK(r.half == doctest::Approx(3.9).epsilon(0.15));
    CHECK(std::fabs(std::remainder(r.at - 5, 22.5)) < 0.6);
    CHECK(post_ring(std::vector<bool>(360)).count == 0);
    CHECK(post_ring(std::vector<bool>(360, true)).count == 0);
    for (int i = 100; i < 200; ++i) high[static_cast<size_t>(i)] = false;  // some missing: not an even ring
    CHECK(post_ring(high).count == 0);
}

TEST_CASE("walking off a wheel with posts goes between them, at half speed too") {
    // The way is worked out for 350 cm/s: at the game's walking pace it stood still in one place for as long as it was
    // watched (2026-12-29), until the gap was kept.
    const double dt = 1.0 / 30;
    for (const double v : {350.0, 175.0}) for (const double rate : {50.0, -50.0}) {
        for (int in = 0; in < 360; in += 45) {
            for (int at = 0; at < 22; at += 3) {
                CAPTURE(rate);
                CAPTURE(in);
                CAPTURE(at);
                Disc d = with_posts(at, rate);
                const double a = in * std::numbers::pi / 180;
                const P3 exit{1450, 2000, 1872};
                P3 p{1000 + std::cos(a) * 300, 2000 + std::sin(a) * 300, 1872};
                double t = 0, touched = 0;
                int gap = -1;
                for (; t < 14 && (from_middle(d, p) < 430 || flat_distance(p, exit) > 120); t += dt) {
                    const P3 aim = disc_walk(d, p, exit, 350, &gap).aim;
                    const double l = std::max(1.0, flat_distance(p, aim));
                    const double s = std::min(v * dt, l);
                    p = carried(d, {p.x + (aim.x - p.x) / l * s, p.y + (aim.y - p.y) / l * s, p.z}, dt);
                    d.posts.at += rate * dt;
                    for (int q = 0; q < 16; ++q) {
                        const double b = (d.posts.at + q * 22.5) * std::numbers::pi / 180;
                        touched = std::max(touched, 64 - std::hypot(p.x - 1000 - 429 * std::cos(b), p.y - 2000 - 429 * std::sin(b)));
                    }
                }
                CHECK(t < (v > 300 ? 9.5 : 12));  // at most once more round, at the rim
                CHECK(touched < 2);
            }
        }
    }
}

TEST_CASE("stepping off a wheel pushes against its carry") {
    // At the rim furthest along +x, the floor goes towards +y (turning right): so the push leans to -y, and no further than 27 degrees.
    const P3 feet{1000 + 440, 2000, 1872}, to{1000 + 700, 2000, 1872};
    const P3 right = step_off_aim(kWheel, feet, to, 350);
    CHECK(right.y - 2000 == doctest::Approx(-0.45 * 260));
    CHECK(right.x > feet.x + 200);
    Disc left = kWheel;
    left.rate = -50;
    CHECK(step_off_aim(left, feet, to, 350).y > 2100);
    left.rate = 0;
    CHECK(step_off_aim(left, feet, to, 350).y == doctest::Approx(2000));
    // Going the way the floor goes, there's nothing to push against.
    CHECK(step_off_aim(kWheel, feet, {feet.x, 2400, 1872}, 350).x == doctest::Approx(feet.x));
}

TEST_CASE("jumps onto a wheel with posts: only at a sure moment, and then they land") {
    // Off Wipeout's last beam and its second wheel, as autowalk does it: judged 1.2 m before the edge, then pressed at
    // the first sure moment.
    const AirRules r{2450, 600, 720, 35};
    const double wait = 0.033, room = 120;
    for (const double behind : {0.0, 0.033}) {
        for (const double v : {450.0, 550.0, 650.0}) {
            for (const bool beam : {true, false}) {
                int went = 0, landed = 0, n = 0;
                for (double at = 0; at < 22.5; at += 0.75, ++n) {
                    Disc d = with_posts(at);
                    const P3 edge = beam ? P3{1000 + 590, 2000, 1850} : P3{1000 + 625, 2000, 1876};
                    const P3 aim = beam ? d.centre : onto_aim(d, edge);
                    const double l = flat_distance(edge, aim), ux = (aim.x - edge.x) / l, uy = (aim.y - edge.y) / l;
                    for (double left = room;; left -= v / 30) {
                        Disc seen = d;
                        seen.posts.at -= d.rate * behind;
                        Flight f{{edge.x - ux * left, edge.y - uy * left, edge.z}, ux * v, uy * v, 400, 0.2};
                        if (left == room && coming_sure(seen, f, 0, 0, wait, room / v, r) < kSurePress) break;
                        if (left < v / 30 || press_sure(seen, f, 0, 0, wait, r) >= kSurePress) {
                            f.at.x += f.vx * wait;
                            f.at.y += f.vy * wait;
                            d.posts.at += d.rate * wait;
                            ++went;
                            landed += steered(d, f, r, behind).on;
                            break;
                        }
                        d.posts.at += d.rate / 30;
                    }
                }
                CAPTURE(behind);
                CAPTURE(v);
                CAPTURE(beam);
                MESSAGE("went " << went << " of " << n << ", landed " << landed);
                // With looks a frame old, a slow run off a beam loses a few (13 of 16 at 450 cm/s).
                CHECK(landed >= went * (behind > 0 ? 0.8 : 1.0));
                CHECK(went >= n / 4);
            }
        }
    }
}

TEST_CASE("from a wheel with posts to the next: waits in a gap, then jumps out through it") {
    // Wipeout's first two wheels. The posts are in the way of the flight too, and what's pushed takes a look to come.
    const P3 next{1000, 2000 + 1079, 1876};
    for (const double rate : {50.0, -50.0}) for (int start = 0; start < 24; ++start) {
        Disc d = with_posts(start * 5.0);
        d.rate = rate;
        const double a0 = start * 15 * std::numbers::pi / 180;
        // In through the inner end of a gap, at a run.
        const double pitch = 22.5, g = std::round((a0 * 180 / std::numbers::pi - d.posts.at) / pitch - 0.5) * pitch + d.posts.at + pitch / 2;
        const double ga = g * std::numbers::pi / 180;
        P3 p{1000 + 370 * std::cos(ga), 2000 + 370 * std::sin(ga), 1872};
        double vx = 350 * std::cos(ga), vy = 350 * std::sin(ga), t = 0;
        bool running = false, pressed = false, last_still = false;
        P3 last_aim = next;
        for (; t < 10 && !pressed; t += 1.0 / 30) {
            const auto j = gap_jump(d, p, vx, vy, next, running);
            const double l = std::max(1.0, flat_distance(p, last_aim)), top = running ? 720 : 350;
            const double wx = last_still ? 0 : (last_aim.x - p.x) / l * top, wy = last_still ? 0 : (last_aim.y - p.y) / l * top;
            const double dx = wx - vx, dy = wy - vy, dv = std::hypot(dx, dy), most = (last_still ? 4000 : 2500) / 30.0;
            vx += dx * std::min(1.0, most / std::max(1.0, dv));
            vy += dy * std::min(1.0, most / std::max(1.0, dv));
            p.x += vx / 30, p.y += vy / 30;
            p = carried(d, p, 1.0 / 30);
            d.posts.at += rate / 30;
            last_aim = j.aim;
            last_still = j.still;
            pressed = j.press;
        }
        CAPTURE(rate);
        CAPTURE(start);
        REQUIRE(pressed);
        CHECK(from_middle(d, p) < 500);
        // The flight, with the posts it leaves pushing at it.
        double z = p.z, vz = 400;
        for (double f = 0; f < 1.5 && (vz > 0 || z > next.z); f += 1.0 / 240) {
            if (f > 0.2) vz -= 2450.0 / 240;
            z += vz / 240;
            p.x += vx / 240, p.y += vy / 240;
            d.posts.at += rate / 240;
            for (int q = 0; q < 16; ++q) {
                const double a = (d.posts.at + q * pitch) * std::numbers::pi / 180, qx = 1000 + 429 * std::cos(a), qy = 2000 + 429 * std::sin(a);
                const double ux = p.x - qx, uy = p.y - qy, far = std::hypot(ux, uy);
                if (far >= 64) continue;
                p.x = qx + ux / far * 64, p.y = qy + uy / far * 64;
                if (const double in = (vx * ux + vy * uy) / far; in < 0) vx -= in * ux / far, vy -= in * uy / far;
            }
        }
        CHECK(flat_distance(p, next) < 460);
    }
}

TEST_CASE("a wheel's shape is read from what lines down meet, posts or not") {
    std::vector<std::vector<std::optional<double>>> rings;
    for (int r = 20; r <= 520; r += 20) {
        auto& ring = rings.emplace_back();
        for (int i = 0; i < 20; ++i) {
            if (r < 90 || r > 480) ring.push_back(std::nullopt);
            else ring.push_back(r > 390 && r < 470 && i % 5 < 2 ? 2056.0 : 1872.0 + (i % 3));
        }
    }
    const auto d = disc_shape(rings, 20);
    REQUIRE(d);
    CHECK(d->centre.z == doctest::Approx(1873).epsilon(0.001));
    CHECK(d->inner == doctest::Approx(100));
    CHECK(d->outer == doctest::Approx(480));
    for (auto& ring : rings) std::fill(ring.begin(), ring.end(), std::nullopt);
    CHECK_FALSE(disc_shape(rings, 20));
}

TEST_CASE("a tilted platform's floor, and the spot of it nearest") {
    const Slab s{{13990, 6233, 2026}, {-176, 331, 38}, {321, 173.5, -26.5}};
    CHECK(floor_at(s, 13990, 6233).value() == doctest::Approx(2026));
    CHECK(floor_at(s, 13990 - 88, 6233 + 165.5).value() == doctest::Approx(2045));
    CHECK_FALSE(floor_at(s, 13990 - 190, 6233 + 360));
    CHECK_FALSE(floor_at(s, 13990 - 170, 6233 + 320, 40));
    const P3 p = nearest(s, {13990 + 642, 6233 + 347, 0});
    CHECK(p.x == doctest::Approx(13990 + 321).epsilon(0.001));
    CHECK(p.z == doctest::Approx(1999.5).epsilon(0.001));
    CHECK(moved(s, {10, 0, 5}).centre.z == doctest::Approx(2031));
}

TEST_CASE("narrow ground: a drop on both sides, going on one way at least") {
    auto ring = [](std::function<bool(double)> missing) {
        std::array<bool, kRing> out{};
        for (size_t i = 0; i < kRing; ++i) out[i] = missing(360.0 * static_cast<double>(i) / kRing);
        return out;
    };
    // A beam along x: ground within 30 degrees of 0 and 180.
    auto off = [](double a, double axis) { return std::fabs(std::remainder(a - axis, 180.0)); };
    const auto a = across_narrow(ring([&](double d) { return off(d, 0) > 30; }));
    REQUIRE(a);
    CHECK(*a == doctest::Approx(std::numbers::pi / 2));
    const auto b = across_narrow(ring([&](double d) { return off(d, 45) > 30; }));
    REQUIRE(b);
    CHECK(*b == doctest::Approx(3 * std::numbers::pi / 4));
    // Its end: nothing ahead either.
    CHECK(across_narrow(ring([&](double d) { return !(std::fabs(d - 180) < 30); })));
    CHECK_FALSE(across_narrow(ring([](double) { return false; })));             // open ground
    CHECK_FALSE(across_narrow(ring([](double) { return true; })));              // a small top
    CHECK_FALSE(across_narrow(ring([](double d) { return d > 20 && d < 160; })));  // a ledge: one side only
}

TEST_CASE("the balance tone: silent in the middle, louder and higher towards the edge") {
    CHECK(off_middle(-36, 36) == doctest::Approx(0));
    CHECK(off_middle(-60, 12) == doctest::Approx(0.667).epsilon(0.01));
    CHECK(off_middle(-12, 60) == doctest::Approx(-0.667).epsilon(0.01));
    CHECK(off_middle(10, 82) == doctest::Approx(-1));  // off the part that holds
    CHECK(balance_tone(0.2).gain == 0);
    CHECK(balance_tone(-0.5).gain > 0);
    CHECK(balance_tone(0.9).gain > balance_tone(0.5).gain);
    CHECK(balance_tone(0.9).pitch > balance_tone(0.5).pitch);
}

TEST_CASE("a push through the dead zone goes the way it was meant to") {
    auto game = [](double v, double dead) { return std::copysign(std::max(0.0, std::fabs(v) - dead) / (1 - dead), v); };
    for (double dead : {0.0, 0.2, 0.5}) {
        for (int deg = -180; deg < 180; deg += 3) {
            const double a = deg * std::numbers::pi / 180;
            const auto p = through_dead_zone(std::sin(a), std::cos(a), dead);
            const double x = game(p.x, dead), y = game(p.y, dead);
            CHECK(std::hypot(x, y) == doctest::Approx(1).epsilon(0.01));
            CHECK(std::fabs(std::remainder(std::atan2(x, y) - a, 2 * std::numbers::pi)) < 0.005);
            CHECK(std::max(std::fabs(p.x), std::fabs(p.y)) <= 1.0001);
        }
    }
    // A light push stays as light as straight ahead, and one inside the dead zone stays nothing.
    CHECK(through_dead_zone(0, 0.5, 0.2).y == doctest::Approx(0.5));
    CHECK(through_dead_zone(0.1, 0.1, 0.2).x == 0);
    CHECK(through_dead_zone(0, 0, 0.2).y == 0);
}

TEST_CASE("walking a beam comes back to its middle") {
    // Wipeout's third beam: middle at y 0, 35 cm to either side holds, the landing near its edge.
    P3 p{0, -34, 0};
    for (int i = 0; i < 90; ++i) {  // 3 s at 30 a second
        const P3 at = along_middle(p, 0, -p.y, {2000, -20, 0});
        const double a = std::atan2(at.y - p.y, at.x - p.x);
        p = {p.x + std::cos(a) * 350 / 30, p.y + std::sin(a) * 350 / 30, 0};
        CHECK(std::fabs(p.y) < 34);
    }
    CHECK(std::fabs(p.y) < 5);
    CHECK(along_middle({0, 0, 0}, 0, 30, {90, 0, 0}).x == 90);    // nearly there: straight to it
    CHECK(along_middle({0, 0, 0}, 30, 5, {500, 0, 0}).y == 0);    // the strip lies across the way
    CHECK(along_middle({0, 0, 0}, 30, 0, {0, 500, 0}).x == doctest::Approx(30));
}

TEST_CASE("a right-angled corner of two beams is walked round on the beams") {
    // Where Wipeout's sixth beam meets the seventh, as measured in the offline copy: the middles run along x - y = 14380
    // and x + y = 13090, 35 cm to either side holds. The route is the one autowalk fell on (2026-12-29).
    const double r2 = std::sqrt(2.0);
    const Holds holds = [&](double x, double y, double) -> std::optional<double> {
        const double in = (x - y - 14380) / r2, out = (x + y - 13090) / r2;  // off the sixth's middle, off the seventh's
        const bool sixth = std::fabs(in) < 35 && out < 35, seventh = std::fabs(out) < 35 && in > -35;
        return sixth || seventh ? std::optional(1335.0) : std::nullopt;
    };
    std::vector<Waypoint> w{{{12875, -1475, 1334}}, {{13725, -675, 1335}}, {{14575, -1525, 1335}}};
    // Walked at 30 looks a second; where it leaves the beams, or the way there.
    auto fell = [&](std::vector<Waypoint> route, bool careful) {
        P3 p{13400, -980, 1335};
        double vx = 247, vy = 247;
        size_t next = 1;
        for (int k = 0; k < 400; ++k) {
            while (next + 1 < route.size() && walk_reached(p, route, next, 12)) ++next;
            const P3& to = route[next].pos;
            const bool slow = careful && next == 1 ? flat_distance(p, to) < 150 : careful && flat_distance(p, route[next - 1].pos) < 60;
            const double d = flat_distance(p, to), v = slow ? 175 : 350, dt = 1.0 / 30, ease = 1 - std::exp(-8 * dt);
            vx += ((to.x - p.x) / d * v - vx) * ease;
            vy += ((to.y - p.y) / d * v - vy) * ease;
            p = {p.x + vx * dt, p.y + vy * dt, p.z};
            if (!holds(p.x, p.y, p.z)) return true;
            if (next == 2 && flat_distance(p, route[1].pos) > 400) return false;
        }
        return true;
    };
    CHECK(fell(w, false));
    const auto at = strip_corner(w, 1, holds);
    REQUIRE(at);
    CHECK(at->x == doctest::Approx(13735).epsilon(0.0005));
    CHECK(at->y == doctest::Approx(-645).epsilon(0.01));
    w[1].pos = *at;
    w[1].corner = Waypoint::Corner::Strips;
    CHECK_FALSE(fell(w, true));
    // On open ground, and straight along one beam, it isn't one.
    CHECK_FALSE(strip_corner(w, 1, [](double, double, double z) { return std::optional(z); }));
    CHECK_FALSE(strip_corner({{{0, 0, 0}}, {{500, 0, 0}}, {{1000, 5, 0}}}, 1, [](double, double y, double) { return std::fabs(y) < 35 ? std::optional(0.0) : std::nullopt; }));
}

TEST_CASE("the two corner rules together get round every kind of beam corner") {
    // walk_reached at strip_corner's place, then narrow_corner_reached, as nav_route.cpp's advance asks them: neither may
    // hold the other up, nor let the walk off a beam. Turns as Wipeout's have them, the route's points off the middle,
    // and the corner as one point or as two.
    const double deg = std::numbers::pi / 180;
    for (const double turn : {-100.0, -90.0, -60.0, -45.0, 45.0, 60.0, 90.0, 100.0}) {
        for (const double off : {-30.0, 0.0, 30.0}) {
            for (const bool split : {false, true}) {
                CAPTURE(turn);
                CAPTURE(off);
                CAPTURE(split);
                const double cx = std::cos(turn * deg), cy = std::sin(turn * deg);
                const Holds holds = [&](double x, double y, double) -> std::optional<double> {
                    const double on = x * cx + y * cy, by = -x * cy + y * cx;
                    const bool first = x < 35 && std::fabs(y) < 35, second = on > -35 && std::fabs(by) < 35;
                    return first || second ? std::optional(0.0) : std::nullopt;
                };
                std::vector<Waypoint> w{{{-1200, off / 2, 0}}, {{off, off / 2, 0}}};
                if (split) w.push_back({{cx * 90 - cy * off / 2, cy * 90 + cx * off / 2, 0}});
                w.push_back({{cx * 1200, cy * 1200, 0}});
                P3 p{-500, -20, 0};
                double vx = 350, vy = 0;
                size_t next = 1;
                bool fell = false, there = false;
                for (int k = 0; k < 600 && !fell && !there; ++k) {
                    for (size_t i = next; i + 1 < w.size() && flat_distance(p, w[i].pos) < 500; ++i) {
                        if (w[i].corner != Waypoint::Corner::Unlooked) continue;
                        const auto at = strip_corner(w, i, holds);
                        w[i].corner = at ? Waypoint::Corner::Strips : Waypoint::Corner::Wide;
                        if (at) w[i].pos = *at;
                    }
                    while (next + 1 < w.size() && walk_reached(p, w, next, 12) && narrow_corner_reached(p, w[next - 1].pos, w[next].pos)) ++next;
                    // The strip's middle from the feet, on whichever beam they are, away from the corner.
                    const double on = p.x * cx + p.y * cy, by = -p.x * cy + p.y * cx;
                    P3 to = w[next].pos;
                    if (p.x < -100) to = along_middle(p, 0, -p.y, to);
                    else if (on > 100) to = along_middle(p, cy * by, -cx * by, to);
                    const bool slow = (w[next].corner == Waypoint::Corner::Strips && flat_distance(p, w[next].pos) < 150) ||
                                      (w[next - 1].corner == Waypoint::Corner::Strips && flat_distance(p, w[next - 1].pos) < 60);
                    const double d = std::max(1.0, flat_distance(p, to)), v = slow ? 175 : 350, dt = 1.0 / 30, ease = 1 - std::exp(-8 * dt);
                    vx += ((to.x - p.x) / d * v - vx) * ease;
                    vy += ((to.y - p.y) / d * v - vy) * ease;
                    p = {p.x + vx * dt, p.y + vy * dt, 0};
                    fell = !holds(p.x, p.y, 0);
                    there = p.x * cx + p.y * cy > 600;
                }
                CHECK_FALSE(fell);
                CHECK(there);
            }
        }
    }
}

TEST_CASE("a run that starts askew comes onto the jump's line, and one along it isn't touched") {
    CHECK(push_to({0, 0, 0}, 720, 0, {500, 0, 0}) == doctest::Approx(0));
    CHECK(push_to({0, 0, 0}, 0, 0, {0, 500, 0}) == doctest::Approx(std::numbers::pi / 2));
    CHECK(push_to({0, 0, 0}, 700, 60, {500, 0, 0}) < 0);  // drifting to +y: pushed to -y
    // The run that missed Wipeout's fourth beam: in the air at 720, 5 degrees off, with the game's air control.
    auto beside = [](bool steady) {
        P3 p{0, 0, 0};
        double vx = 720 * std::cos(0.09), vy = 720 * std::sin(0.09);
        const P3 aim{560, 0, 0};
        for (int i = 0; i < 38; ++i) {
            const double a = steady ? push_to(p, vx, vy, aim) : std::atan2(aim.y - p.y, aim.x - p.x), dt = 1 / 60.0;
            vx += std::cos(a) * 600 * dt;
            vy += std::sin(a) * 600 * dt;
            const double v = std::hypot(vx, vy);
            if (v > 720) { vx *= 720 / v; vy *= 720 / v; }
            p = {p.x + vx * dt, p.y + vy * dt, 0};
        }
        return std::fabs(p.y);
    };
    CHECK(beside(true) < 36);  // what holds on a beam, either side of its middle
    CHECK(beside(true) < beside(false));
}

TEST_CASE("narrow ground: drifting to a side") {
    const double slant = 20 * 3.14159265 / 180;
    CHECK_FALSE(e33::core::side_near(0, 70, slant, 168));    // down the middle, at a slant
    CHECK(e33::core::side_near(0.43, 70, slant, 168));       // the fall of 2026-12-29
    CHECK(e33::core::side_near(0.2, 70, slant, 350));        // faster: sooner
    CHECK_FALSE(e33::core::side_near(0.43, 70, -slant, 168));  // back to the middle
    CHECK(e33::core::side_near(-0.9, 70, -slant, 168));      // the other side
    CHECK_FALSE(e33::core::side_near(0.9, 70, 0, 350));      // straight along
}

TEST_CASE("narrow ground: which way it really runs") {
    const double deg = 3.14159265358979 / 180;
    // A beam running along x + 6 degrees; the ring said its across is at 90. A quarter turn on from 90 is -x.
    const double shift = -100 * std::tan(6 * deg);
    CHECK(e33::core::true_across(90 * deg, shift, 100) / deg == doctest::Approx(96));
    CHECK(e33::core::true_across(1.0, 0, 100) == doctest::Approx(1.0));
}

TEST_CASE("narrow ground: a corner is met before turning") {
    const e33::core::P3 a{0, 0, 0}, corner{1000, 0, 0};
    CHECK_FALSE(e33::core::narrow_corner_reached({930, 0, 0}, a, corner));  // where autowalk turned, and fell
    CHECK(e33::core::narrow_corner_reached({970, 0, 0}, a, corner));
    CHECK(e33::core::narrow_corner_reached({1005, 40, 0}, a, corner));      // past it
}

TEST_CASE("dead zone: a small push aside survives it") {
    const auto lost = e33::core::after_dead_zone(0.17, 0.97, 0.2);  // 10 degrees aside: the game goes straight on
    CHECK(lost.x == 0);
    CHECK(lost.y > 0.9);
    const auto put = e33::core::before_dead_zone(-0.17, 0.97, 0.2);  // ... and what it takes to get those 10 degrees
    const auto got = e33::core::after_dead_zone(put.x, put.y, 0.2);
    CHECK(got.x == doctest::Approx(-0.17));
    CHECK(got.y == doctest::Approx(0.97));
    CHECK(e33::core::before_dead_zone(0, 1, 0.2).x == 0);
}

TEST_CASE("narrow ground: turned in a little at the very side") {
    CHECK(e33::core::lean_in(0, 70) == 0);
    CHECK(e33::core::lean_in(0.5, 70) == 0);
    CHECK(e33::core::lean_in(-1, 70) * 180 / 3.14159265 == doctest::Approx(6));
    CHECK(e33::core::lean_in(0.9, 70) > 0);
}

TEST_CASE("the pace is said as soon as it changes") {
    PaceWatch w;
    auto after = [&](bool walking, uint64_t from, bool quiet = false) {
        std::optional<bool> said;
        for (uint64_t t = from; t < from + 1000; t += 33)
            if (const auto s = w.frame(walking ? 0 : 1, quiet, t)) {
                CHECK(!said);  // once
                said = s;
            }
        return said;
    };
    CHECK(!after(false, 1000));  // running from the start: nothing new
    CHECK(after(true, 2000) == true);
    CHECK(!after(true, 3000));
    CHECK(after(false, 4000) == false);
    CHECK(w.frame(0, false, 5000) == true);  // at once
    CHECK(!w.frame(0, false, 5033));
    CHECK(!w.frame(2, false, 5066));  // a sprint out of walking and back into it: nothing new
    CHECK(!w.frame(0, false, 5100));
    CHECK(!w.frame(2, false, 5133));
    CHECK(w.frame(1, false, 5166) == false);  // it left running behind
    CHECK(!w.frame(2, false, 5200));
    CHECK(w.frame(0, false, 5233) == true);  // sprint let go of standing still: the game goes to walking
    CHECK(w.frame(1, false, 5266) == false);
    CHECK(!after(true, 7000, true));  // autowalk
    CHECK(after(true, 8000) == true);  // still so when it ends
    CHECK(!after(false, 9000, true));
    CHECK(after(false, 10000) == false);
    w.reset();
    CHECK(after(true, 11000) == true);  // walking from the start
}

TEST_CASE("a short run-up is really gone back for") {
    CHECK_FALSE(run_up_reached(-1, 0, 31, 30));  // landed at the take-off: that was called far enough
    CHECK(run_up_reached(16, 0, 14, 30));
    CHECK_FALSE(run_up_reached(60, 0, 40, 100));
    CHECK(run_up_reached(75, 0, 25, 100));
    CHECK_FALSE(run_up_reached(100, 60, 60, 100));  // beside the line
}

TEST_CASE("no jump while moving away from it") {
    CHECK(moving_away(-154, -197, 0.707, 0.707));  // the fall from the first pillar, Flying Waters
    CHECK_FALSE(moving_away(300, 200, 0.707, 0.707));
    CHECK_FALSE(moving_away(-20, 0, 1, 0));
}
