#include <doctest/doctest.h>

#include "core/aim.h"

using namespace e33::core;

TEST_CASE("aim_offset: straight ahead, right, above, behind") {
    auto o = aim_offset(0, 0, 0, 0, 0, 1000, 0, 0);
    CHECK(o.yaw == doctest::Approx(0));
    CHECK(o.pitch == doctest::Approx(0));
    o = aim_offset(0, 0, 0, 0, 0, 1000, 1000, 0);  // +Y is right of +X in Unreal
    CHECK(o.yaw == doctest::Approx(45));
    o = aim_offset(0, 0, 0, 0, 0, 1000, 0, 1000);
    CHECK(o.pitch == doctest::Approx(45));
    o = aim_offset(0, 0, 0, 90, 0, 0, 1000, 0);  // camera turned right, target there
    CHECK(o.yaw == doctest::Approx(0));
    o = aim_offset(0, 0, 0, 170, 0, -1000, -100, 0);  // wraps across 180
    CHECK(o.yaw == doctest::Approx(15.7).epsilon(0.01));
}

TEST_CASE("aim_offset: camera pitched down") {
    const auto o = aim_offset(0, 0, 0, 0, -10, 1000, 0, 0);
    CHECK(o.pitch == doctest::Approx(10));
}

TEST_CASE("aim cues: pan, pitch, interval") {
    CHECK(aim_pan({45, 0}, 45) == doctest::Approx(1));
    CHECK(aim_pan({-90, 0}, 45) == doctest::Approx(-1));
    CHECK(aim_pan({0, 0}, 45) == doctest::Approx(0));
    CHECK(aim_pitch({0, 0}, 30) == doctest::Approx(1));
    CHECK(aim_pitch({0, 30}, 30) == doctest::Approx(2));
    CHECK(aim_pitch({0, -60}, 30) == doctest::Approx(0.5));
    CHECK(aim_interval_ms({0, 0}) == 120);
    CHECK(aim_interval_ms({90, 0}) == 600);
    CHECK(aim_interval_ms({20, 0}) == 360);
}
