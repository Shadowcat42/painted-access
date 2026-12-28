#include <doctest/doctest.h>

#include "core/riding.h"

using namespace e33::core;

TEST_CASE("riding: rough ground is fine, water and closed parts aren't") {
    const RideSkills none;
    CHECK(rideable({Zone::Walkable}, none));
    CHECK(rideable({Zone::Rough}, none));
    CHECK(rideable({Zone::Walkable, Zone::Rough}, none));
    CHECK_FALSE(rideable({Zone::Water}, none));
    CHECK_FALSE(rideable({Zone::Closed}, none));
    CHECK_FALSE(rideable({Zone::Walkable, Zone::Water}, none));
}

TEST_CASE("riding: ground in no zone counts as water") {
    CHECK_FALSE(rideable(std::vector<Zone>{}, RideSkills{}));
    CHECK(rideable(std::vector<Zone>{}, RideSkills{true, false}));
}

TEST_CASE("riding: water by what's unlocked") {
    CHECK(rideable({Zone::Water}, RideSkills{true, false}));
    CHECK_FALSE(rideable({Zone::DeepWater}, RideSkills{true, false}));
    CHECK_FALSE(rideable({Zone::DeepWater}, RideSkills{false, true}));
    CHECK(rideable({Zone::DeepWater}, RideSkills{true, true}));
    CHECK_FALSE(rideable({Zone::Closed}, RideSkills{true, true}));
}

TEST_CASE("riding: height above the ground, or the water over the sea bed") {
    CHECK(below(5000, 1000).height == doctest::Approx(4000));
    CHECK_FALSE(below(5000, 1000).water);
    CHECK(below(4984, -350).height == doctest::Approx(5000));
    CHECK(below(4984, -350).water);
}

TEST_CASE("flying: distances at marks, then over it once") {
    using Say = FlightTalk::Say;
    FlightTalk t;
    CHECK(t.update(800) == Say::Nothing);
    CHECK(t.update(600) == Say::Nothing);
    CHECK(t.update(499) == Say::Distance);
    CHECK(t.update(400) == Say::Nothing);
    CHECK(t.update(150) == Say::Distance);  // two marks in one step: said once
    CHECK(t.update(120) == Say::Nothing);
    CHECK(t.update(25) == Say::Over);
    CHECK(t.update(10) == Say::Nothing);
    CHECK(t.update(45) == Say::Nothing);
    CHECK(t.update(20) == Say::Nothing);  // circling over it
    CHECK(t.update(300) == Say::Nothing);
    CHECK(t.update(190) == Say::Distance);  // coming back
    CHECK(t.update(29) == Say::Over);
}

TEST_CASE("flying: told to go up, reminded, and told when it's enough") {
    using Kind = AirWay::Kind;
    const AirWay clear, up{Kind::Up, 60}, left{Kind::Left};
    AirTalk t;
    CHECK_FALSE(t.update(0, clear));
    CHECK_FALSE(t.update(300, up));  // one look isn't enough
    REQUIRE(t.update(600, up));
    CHECK_FALSE(t.update(900, {Kind::Up, 40}));
    CHECK(t.update(6700, {Kind::Up, 20})->up_m == 20);
    CHECK_FALSE(t.update(7000, clear));
    CHECK(t.update(7300, clear)->kind == Kind::Clear);
    CHECK_FALSE(t.update(20000, clear));
    CHECK_FALSE(t.update(20300, left));
    CHECK(t.update(20600, left)->kind == Kind::Left);
    CHECK_FALSE(t.update(20900, clear));
    CHECK_FALSE(t.update(21200, clear));  // round it: nothing to say
}

TEST_CASE("out of reach: what the way there has to cross") {
    const RideSkills none, water{true, false};
    CHECK(crossed({Zone::Walkable}, false, none) == Past::None);  // a way the map missed: no reason to give
    CHECK(crossed({}, false, none) == Past::None);
    CHECK(crossed({Zone::Walkable, Zone::Rough}, false, none) == Past::Rough);
    CHECK(crossed({Zone::Water, Zone::Rough}, false, none) == Past::Water);
    CHECK(crossed({Zone::DeepWater}, false, water) == Past::Water);  // on foot
    CHECK(crossed({Zone::Rough}, true, none) == Past::None);
    CHECK(crossed({Zone::DeepWater}, true, none) == Past::Water);
    CHECK(crossed({Zone::Water}, true, water) == Past::None);
    CHECK(crossed({Zone::Water, Zone::DeepWater}, true, water) == Past::DeepWater);
    CHECK_FALSE(left_out(Past::Rough, Zone::Water));
    CHECK_FALSE(left_out(Past::Water, Zone::Closed));
}
