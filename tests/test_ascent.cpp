#include <doctest/doctest.h>

#include "core/ascent.h"
#include "core/strings.h"

using namespace e33::core;

TEST_CASE("a long fall says the height it lost; a short, planned or undone one doesn't") {
    Landing l{{0, 0, 9000}, {200, 0, 6650}, {210, 0, 6600}, std::nullopt};
    CHECK(height_lost(l) == doctest::Approx(2400));
    CHECK(e33::strings::fell(24) == "Fell 24 metres");
    l.planned = P3{250, 0, 6600};
    CHECK(height_lost(l) == 0);
    l.planned = P3{250, 0, 8000};  // missed it
    CHECK(height_lost(l) == doctest::Approx(2400));
    l.planned.reset();
    l.from.z = 6900;
    CHECK(height_lost(l) == 0);
    // Sent back to the start, lower than where the fall began.
    CHECK(height_lost({{0, 0, 9000}, {100, 0, 1170}, {500, 0, 2199}, std::nullopt}) == 0);
    CHECK(height_lost({{0, 0, 9000}, {100, 0, 2300}, {5000, 0, 2199}, std::nullopt}) == 0);
    CHECK(moved_by_game({100, 0, 1170}, {500, 0, 2199}));
    CHECK_FALSE(moved_by_game({100, 0, 5000}, {300, 0, 4200}));
}

TEST_CASE("a fall the game cuts short by moving the player starts again from there") {
    FallTrack f;
    f.start({0, 0, 20000});
    for (double z = 19000; z > 1000; z -= 300) f.go({0, 0, z});  // off the tower, into the sea
    CHECK(f.from.z == 20000);
    f.go({400, 2000, 2250});  // put back at the start, still falling
    f.go({400, 2000, 2205});
    CHECK(height_lost({f.from, f.last, {400, 2000, 2199}, std::nullopt}) == 0);
    // Left alone, all of it counts.
    f.start({0, 0, 9000});
    for (double z = 8900; z > 6600; z -= 100) f.go({0, 0, z});
    CHECK(height_lost({f.from, f.last, {0, 0, 6600}, std::nullopt}) == doctest::Approx(2400));
}
