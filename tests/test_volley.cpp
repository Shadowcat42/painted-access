// Gestral Beach volleyball (core/volley.h). The numbers checked against are the game's own data, flown offline
// (docs/minigames.md, Volleyball).
#include <array>
#include <cmath>
#include <vector>

#include "core/volley.h"
#include <doctest/doctest.h>

using namespace e33::core;

namespace {
// Where each lane's ball is at kContactAt on the easy raft: from its middle, facing the enemy (cm).
struct Lane {
    std::array<Beside, 2> at;
};
const Lane kLeft{{{{-491, 529}, {-429, 462}}}};
const Lane kMiddle{{{{-8, 521}, {-4, 451}}}};
const Lane kRight{{{{464, 509}, {392, 452}}}};

std::array<Beside, 2> from(const Lane& l, double side, double ahead) {
    auto r = l.at;
    for (auto& b : r) b.side -= side, b.ahead -= ahead;
    return r;
}
const StrikeReach kReach = strike_reach(250, 60, 60);

std::vector<double> times_of_sounds(double from_t, double to_t, double step, int* launches = nullptr) {
    BallSounds s;
    std::vector<double> beats;
    for (double t = from_t; t <= to_t; t += step) {
        if (const auto x = s.update(t)) {
            if (x->beat < 0) {
                if (launches) ++*launches;
            } else {
                beats.push_back(t);
            }
        }
    }
    return beats;
}
}  // namespace

TEST_CASE("volleyball: the ball follows the game's curve") {
    CHECK(ball_progress(-1) == 0);
    CHECK(ball_progress(0) == 0);
    CHECK(ball_progress(0.39558744) == doctest::Approx(0.27262086));
    CHECK(ball_progress(2.4142227) == doctest::Approx(0.6763575));
    CHECK(ball_progress(3) == 1);  // the curve ends a little over 1: the spline stops at its end
    CHECK(ball_progress(9) == 1);
    double last = 0;
    for (double t = 0; t < 3; t += 0.01) {
        CHECK(ball_progress(t) >= last);
        last = ball_progress(t);
    }
}

TEST_CASE("volleyball: beside the player, as the camera sees it") {
    const Beside ahead = beside(100, 0, 0);
    CHECK(ahead.ahead == doctest::Approx(100));
    CHECK(ahead.side == doctest::Approx(0));
    CHECK(beside(0, 100, 0).side == doctest::Approx(100));  // Y is to the right at yaw 0
    // The easy raft, camera at yaw -71: the ball ahead comes from the enemy, down and to the right on the map.
    const Beside b = beside(917, -2724, -71.4);
    CHECK(b.ahead == doctest::Approx(2874).epsilon(0.01));
    CHECK(std::abs(b.side) < 10);
}

TEST_CASE("volleyball: where a strike meets each lane's ball") {
    CHECK(kReach.ahead == 410);
    CHECK(kReach.side == 110);
    // From the raft's middle the balls land too far forward; from the front, straight ahead.
    CHECK_FALSE(in_its_way(from(kMiddle, 0, 0), kReach));
    CHECK(in_its_way(from(kMiddle, 0, 290), kReach));
    CHECK_FALSE(in_its_way(from(kLeft, 0, 290), kReach));
    CHECK(in_its_way(from(kLeft, -420, 290), kReach));
    CHECK(in_its_way(from(kRight, 400, 290), kReach));
    CHECK_FALSE(in_its_way(from(kRight, -400, 290), kReach));
    // Turned to it, a strike meets it from further along.
    CHECK_FALSE(in_its_way(from(kLeft, -250, 290), kReach));
    CHECK(can_reach(from(kLeft, -250, 290), kReach));
    CHECK_FALSE(can_reach(from(kLeft, 200, 290), kReach));
    // A longer strike (the assist's) reaches from the middle.
    CHECK(in_its_way(from(kMiddle, 0, 0), strike_reach(500, 60, 120)));
}

TEST_CASE("volleyball: panned by where you stand") {
    CHECK(lane_pan(0) == 0);
    CHECK(lane_pan(-429) < -0.9f);
    CHECK(lane_pan(392) > 0.8f);
    CHECK(lane_pan(2000) == 1);
    CHECK(lane_pan(-100) < 0);
}

TEST_CASE("volleyball: every ball sounds the same: a launch, then four even beats") {
    int launches = 0;
    const auto beats = times_of_sounds(0, 3, 0.005, &launches);
    CHECK(launches == 1);
    REQUIRE(beats.size() == kBeats);
    for (size_t i = 1; i < beats.size(); ++i) CHECK(beats[i] - beats[i - 1] == doctest::Approx(kBeatGap).epsilon(0.03));
    CHECK(beats.back() == doctest::Approx(kBallInReach).epsilon(0.01));
    // They rise and get louder.
    BallSounds s;
    float pitch = 0, gain = 0;
    for (double t = 0; t < 3; t += 0.005) {
        const auto x = s.update(t);
        if (!x || x->beat < 0) continue;
        CHECK(x->pitch > pitch);
        CHECK(x->gain > gain);
        CHECK(x->gain <= 1);
        pitch = x->pitch, gain = x->gain;
    }
    // The next ball leaves at least 1.4 s later (the strongest Sakapatate), after the last one's beats took this long.
    CHECK(beats.back() - beats.front() < 1.4);
}

TEST_CASE("volleyball: a sound that's late is dropped, not caught up with") {
    BallSounds s;
    CHECK_FALSE(s.update(1.0));           // first seen in mid-flight: no launch
    CHECK(s.update(1.70)->beat == 0);     // 1.68
    CHECK(s.update(2.40)->beat == 2);     // a stall: 2.03 is gone, 2.38 isn't
    CHECK_FALSE(s.update(2.41));
    CHECK_FALSE(s.update(2.95));
}

TEST_CASE("volleyball: pressing on the beat before the last meets the ball") {
    const double press = kBallInReach - kBeatGap;
    CHECK(press + kStrikeFrom < kBallInReach);
    CHECK(press + kStrikeTo > kBallLands);
    CHECK(press_time(press));
    CHECK_FALSE(press_time(2.0));
    CHECK_FALSE(press_time(2.7));
    // Whenever it's time, the sweep meets the ball even 0.1 s later.
    for (double t = 0; t < 3; t += 0.01) {
        if (!press_time(t)) continue;
        for (double late : {0.0, 0.1}) {
            CHECK(t + late + kStrikeFrom <= kBallLands + 1e-9);
            CHECK(t + late + kStrikeTo >= kBallInReach);
        }
    }
}
