#include <doctest/doctest.h>

#include "core/map_list.h"
#include "core/ready_map.h"

using namespace e33::core;

namespace {
const std::string A(64, 'a'), B(64, 'b');
bool any(std::string_view, uint32_t) { return true; }
}  // namespace

TEST_CASE("map list: read and written") {
    const auto l = parse_map_list("# maps\r\n" + std::string(64, 'A') + "  1200  1  Level_A.map\r\n\n" + B + " 34 2 Level_B.act1.map\n");
    REQUIRE(l);
    REQUIRE(l->size() == 2);
    CHECK((*l)[0].sha256 == A);
    CHECK((*l)[0].bytes == 1200);
    CHECK((*l)[1].rules == 2);
    CHECK((*l)[1].file == "Level_B.act1.map");
    CHECK((*l)[1].level() == "Level_B");
    CHECK(map_list_text(*parse_map_list(map_list_text(*l))) == map_list_text(*l));
}

TEST_CASE("map list: anything odd and none of it counts") {
    CHECK_FALSE(parse_map_list(""));
    CHECK_FALSE(parse_map_list("<html>not found</html>"));
    CHECK_FALSE(parse_map_list(A + "  12  1  Level_A.map\n" + B + "  5"));  // cut short
    CHECK_FALSE(parse_map_list(A + "  12  1  ..\\..\\version.map\n"));
    CHECK_FALSE(parse_map_list(A + "  12  1  a/b.map\n"));
    CHECK_FALSE(parse_map_list(A + "  12  1  version.dll\n"));
    CHECK_FALSE(parse_map_list(A + "  x  1  Level_A.map\n"));
    CHECK_FALSE(map_file_name(".map"));
    CHECK_FALSE(map_file_name("a..map"));
    CHECK_FALSE(map_file_name("C:a.map"));
}

TEST_CASE("map list: only missing and changed maps are fetched, withdrawn ones go") {
    const std::vector<ListedMap> l{{A, 10, 1, "Level_A.map"}, {A, 20, 1, "Level_B.map"}, {A, 40, 1, "Level_C.map"}};
    const auto p = plan_maps(l, {{"Level_A.map", A}, {"level_b.map", B}, {"Level_Old.map", A}}, any);
    REQUIRE(p.fetch.size() == 2);
    CHECK(p.fetch[0].file == "Level_B.map");
    CHECK(p.fetch[1].file == "Level_C.map");
    CHECK(p.bytes() == 60);
    REQUIRE(p.remove.size() == 1);
    CHECK(p.remove[0] == "Level_Old.map");
}

TEST_CASE("map list: a map this mod can't use isn't fetched, and the one it has stays") {
    const std::vector<ListedMap> l{{A, 10, 2, "Level_A.map"}, {A, 10, 1, "Level_B.map"}};
    const auto p = plan_maps(l, {{"Level_A.map", B}}, [](std::string_view, uint32_t rules) { return rules == 1; });
    REQUIRE(p.fetch.size() == 1);
    CHECK(p.fetch[0].file == "Level_B.map");
    CHECK(p.remove.empty());
}

TEST_CASE("map rules: one level can need newer ones than the rest") {
    static const LevelRules raised[] = {{"Level_B", 3}};
    CHECK(map_rules_fit("Level_A", 1, 1, 3, raised));
    CHECK(map_rules_fit("Level_A", 3, 1, 3, raised));
    CHECK_FALSE(map_rules_fit("Level_A", 4, 1, 3, raised));  // from a newer mod
    CHECK_FALSE(map_rules_fit("Level_A", 1, 2, 3, raised));
    CHECK_FALSE(map_rules_fit("Level_B", 2, 1, 3, raised));
    CHECK(map_rules_fit("Level_B", 3, 1, 3, raised));
    CHECK(map_rules_fit("Level_A", kMapRules));
}

TEST_CASE("map answer: asked once per version after a no, never after a yes") {
    MapAnswer a;
    CHECK(ask_for_maps(a, "0.3.0"));
    CHECK_FALSE(fetch_maps(a, true));
    a = {false, "0.3.0", false, false};
    a = parse_map_answer(map_answer_text(a));
    CHECK_FALSE(ask_for_maps(a, "0.3.0"));
    CHECK(ask_for_maps(a, "0.4.0"));
    CHECK_FALSE(fetch_maps(a, true));
    a = parse_map_answer("wanted = yes\r\nasked = 0.3.0\r\n");  // as the installer writes it
    CHECK_FALSE(ask_for_maps(a, "0.4.0"));
    CHECK(fetch_maps(a, true));
    CHECK(fetch_maps(a, false));  // until they've come once
    CHECK_FALSE(wait_for_maps(a));
    a = parse_map_answer("wanted = yes\r\nwhen = before\r\n");
    CHECK(wait_for_maps(a));
    CHECK(wait_for_maps(parse_map_answer(map_answer_text(a))));
    a.complete = true;
    CHECK_FALSE(wait_for_maps(a));  // later changes come while playing
    a = parse_map_answer(map_answer_text(a));
    CHECK(fetch_maps(a, true));
    CHECK_FALSE(fetch_maps(a, false));
}
