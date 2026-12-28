#include <doctest/doctest.h>

#include "core/travel.h"

using namespace e33::core;

TEST_CASE("travel: only to an entrance the player has been to") {
    CHECK(may_travel({true, true, true, false}) == TravelAnswer::Go);
    CHECK(may_travel({false, true, true, true}) == TravelAnswer::NotBeen);
    CHECK(may_travel({true, false, true, true}) == TravelAnswer::NotBeen);  // a save from before it was found
    CHECK(may_travel({true, true, false, false}) == TravelAnswer::NotSeen);  // another beach was visited
    CHECK(may_travel({true, true, false, true}) == TravelAnswer::Go);
}

TEST_CASE("travel: the entrances seen are saved and read back") {
    SeenEntrances s;
    CHECK(s.add("Level.SpawnPoint.WorldMap.B"));
    CHECK(s.add("Level.SpawnPoint.WorldMap.A"));
    CHECK_FALSE(s.add("Level.SpawnPoint.WorldMap.A"));
    CHECK_FALSE(s.add("None"));
    CHECK_FALSE(s.add(""));
    const auto r = SeenEntrances::parse(s.text());
    CHECK(r.size() == 2);
    CHECK(r.has("Level.SpawnPoint.WorldMap.B"));
    CHECK(r.has("level.spawnpoint.worldmap.b"));
    CHECK(SeenEntrances::parse("a\r\n\r\nb").size() == 2);
    CHECK(SeenEntrances::parse("").size() == 0);
}
