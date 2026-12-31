#include <doctest/doctest.h>

#include "core/tap.h"

using e33::core::TapWatch;

TEST_CASE("a tap is told once, as the button is let go, with when it began") {
    TapWatch w;
    CHECK(w.update(false, 900) == 0);
    CHECK(w.update(true, 1000) == 0);
    CHECK(w.update(true, 1100) == 0);
    CHECK(w.update(false, 1150) == 1000);
    CHECK(w.update(false, 1200) == 0);
}

TEST_CASE("a hold is no tap, and the next press counts afresh") {
    TapWatch w;
    w.update(true, 1000);
    CHECK(w.update(false, 1500) == 0);
    w.update(true, 1600);
    CHECK(w.update(false, 1700) == 1600);
}
