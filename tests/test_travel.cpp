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

TEST_CASE("the objective is the way in, not a marked far end the player hasn't come out of") {
    using V = std::vector<size_t>;
    const std::string in = "Level.SpawnPoint.SeaCliff.Entry", out = "Level.SpawnPoint.SeaCliff.Exit";
    CHECK(objective_ends({{"SeaCliff", out, true}, {"Other", "Level.SpawnPoint.Other.Entry"}, {"SeaCliff", in}}) == V{2});
    CHECK(objective_ends({{"SeaCliff", out, true, true}, {"SeaCliff", in}}) == V{0});
    CHECK(objective_ends({{"SeaCliff", in, true}, {"SeaCliff", out}}) == V{0});
    CHECK(objective_ends({{"SeaCliff", in, true}, {"SeaCliff", out, true}}) == V{0});
    CHECK(objective_ends({{"SeaCliff", out, true}}) == V{0});  // no other way in
    CHECK(objective_ends({{"SeaCliff", in}}).empty());
    CHECK(far_end("Level.SpawnPoint.OldLumiere.EndPath"));
    CHECK_FALSE(far_end("Level.SpawnPoint.MonocoStation.EntryForgotten"));
}

TEST_CASE("exits: no two of a level sound alike") {
    using V = std::vector<std::string>;
    const std::string w = "Level.SpawnPoint.WorldMap.";
    CHECK(exit_names({}).empty());
    CHECK(exit_names({{"a", w + "SpringMeadowsEntry", ""}}) == V{"Exit"});
    CHECK(exit_names({{"a", w + "SeaCliffExit", ""}, {"b", w + "SeaCliffEntry", ""}}) == V{"Exit", "Entrance"});
    CHECK(exit_names({{"a", w + "DarkShoresExit", ""}, {"b", w + "DarkShoresEntrance", ""}}) == V{"Exit", "Entrance"});
    // Three ways out that don't say which end: numbered, the same whichever order the game lists them in.
    CHECK(exit_names({{"c", w + "MonocoStationEntryForgotten", ""}, {"a", w + "MonocoStationEntryOldLumiere", ""}, {"b", w + "MonocoStationEntryFrozenHearts", ""}}) ==
          V{"Exit 3", "Exit 1", "Exit 2"});
    CHECK(exit_names({{"a", w + "FrozenHeartsEntry", "Worldmap_MonocoMountain_Entry"}, {"b", w + "FrozenHeartsEntry", ""}}) == V{"Exit 1", "Exit 2"});
    // On into another level, and back to the world map.
    CHECK(exit_names({{"a", w + "AxonPathEntry", ""}, {"b", "Level.SpawnPoint.SimonArea.Entry", ""}}) == V{"Exit 1", "Exit 2"});
    CHECK(exit_names({{"a", w + "RedForest", "World Map"}}) == V{"Exit to World Map"});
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
