#include <doctest/doctest.h>

#include "core/settled_flag.h"

using e33::core::SettledFlag;

TEST_CASE("settled flag: says a change once it has held") {
    SettledFlag f(1000);
    CHECK_FALSE(f.update(0, true));
    CHECK(f.update(1000, true) == true);
    CHECK_FALSE(f.update(5000, true));
    CHECK_FALSE(f.update(6000, false));
    CHECK_FALSE(f.update(6500, true));  // a flicker
    CHECK_FALSE(f.update(9000, true));
    CHECK_FALSE(f.update(10000, false));
    CHECK(f.update(11000, false) == false);
    CHECK_FALSE(f.update(20000, false));
}

TEST_CASE("settled flag: no at first is not a change") {
    SettledFlag f(1000);
    CHECK_FALSE(f.update(0, false));
    CHECK_FALSE(f.update(2000, false));
    CHECK_FALSE(f.update(3000, true));
    CHECK(f.update(4000, true) == true);
}

TEST_CASE("settled flag: an interruption keeps what was said; a reset doesn't") {
    SettledFlag f(1000);
    f.update(0, true);
    CHECK(f.update(1000, true) == true);
    f.interrupt();
    CHECK_FALSE(f.update(50000, true));
    CHECK_FALSE(f.update(52000, true));
    f.interrupt();
    CHECK_FALSE(f.update(90000, false));  // the wait starts again
    CHECK(f.update(91000, false) == false);
    f.reset();
    CHECK_FALSE(f.update(92000, true));
    CHECK(f.update(93000, true) == true);
}
