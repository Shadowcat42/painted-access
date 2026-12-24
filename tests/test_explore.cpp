#include <doctest/doctest.h>

#include "core/config.h"
#include "core/explore.h"
#include "core/marks.h"
#include "core/text_entry.h"

using namespace e33::core;

TEST_CASE("wall hum: four pitches, sides panned") {
    const auto a = wall_voice(HumDir::Ahead), r = wall_voice(HumDir::Right), l = wall_voice(HumDir::Left),
               b = wall_voice(HumDir::Behind);
    CHECK(a.pitch > r.pitch);
    CHECK(r.pitch > l.pitch);
    CHECK(l.pitch > b.pitch);
    CHECK(r.pan == 1.0f);
    CHECK(l.pan == -1.0f);
    CHECK(a.pan == 0.0f);
    CHECK(b.pan == 0.0f);
    CHECK(hum_dir_bearing(HumDir::Left) == -90);
}

TEST_CASE("wall hum: louder when closer, silent past the range") {
    CHECK(wall_gain(0, 200) == doctest::Approx(1.0));
    CHECK(wall_gain(100, 200) < wall_gain(50, 200));
    CHECK(wall_gain(199, 200) >= kWallMinGain);
    CHECK(wall_gain(200, 200) == 0);
    CHECK(wall_gain(500, 200) == 0);
}

TEST_CASE("pings: lower behind, height nudges, quieter far away") {
    CHECK(ping_pitch(0, 0) == doctest::Approx(1.0));
    CHECK(ping_pitch(90, 0) == doctest::Approx(1.0));
    CHECK(ping_pitch(-90, 0) == doctest::Approx(1.0));
    CHECK(ping_pitch(180, 0) == doctest::Approx(kBehindPitch));
    CHECK(ping_pitch(-180, 0) == doctest::Approx(kBehindPitch));
    CHECK(ping_pitch(135, 0) == doctest::Approx((1 + kBehindPitch) / 2));
    CHECK(ping_pitch(0, 600) == doctest::Approx(1 + kHeightPitch));
    CHECK(ping_pitch(0, -6000) == doctest::Approx(1 - kHeightPitch));
    // Behind is lower than anything ahead, whatever the height.
    CHECK(ping_pitch(180, 600) < ping_pitch(0, -600));
    CHECK(ping_gain(100, 2000) == 1.0f);
    CHECK(ping_gain(2000, 2000) == doctest::Approx(0.3));
    CHECK(ping_gain(1000, 2000) < 1.0f);
}

TEST_CASE("ping schedule: one per interval, nearest new first, then oldest") {
    PingSchedule s(300);
    const std::vector<uint64_t> ids{10, 20, 30};
    CHECK(s.next(1000, ids) == 0u);
    CHECK_FALSE(s.next(1100, ids).has_value());
    CHECK(s.next(1300, ids) == 1u);
    CHECK(s.next(1600, ids) == 2u);
    CHECK(s.next(1900, ids) == 0u);  // all pinged: the oldest
    // A new nearest thing comes in: it goes next.
    const std::vector<uint64_t> more{40, 10, 20, 30};
    CHECK(s.next(2200, more) == 0u);
    CHECK(s.next(2500, more) == 2u);  // 20, pinged at 1300
    CHECK_FALSE(s.next(2900, {}).has_value());
    CHECK_FALSE(s.rested(2900, 20, 2000));  // pinged at 2500
    CHECK(s.rested(4500, 20, 2000));
    CHECK(s.rested(2900, 99, 2000));  // never pinged
}

TEST_CASE("pings together: one beat, the same sound spread out") {
    PingChorus c(600);
    // Two chests side by side, a person, a third chest far off.
    std::vector<ChorusThing> things{{1, 0, 0, 0, 0}, {2, 0, 300, 0, 0}, {3, 1, 0, 100, 0}, {4, 0, 5000, 0, 0}};
    std::unordered_map<uint64_t, std::vector<uint64_t>> at;
    std::unordered_map<uint64_t, float> pitch;
    auto run = [&](uint64_t from, uint64_t to) {
        at.clear();
        for (uint64_t t = from; t < to; t += 10) {
            for (const auto& p : c.due(t, things)) at[things[p.index].id].push_back(t), pitch[things[p.index].id] = p.pitch;
        }
    };
    run(6000, 7800);
    for (uint64_t id : {1, 2, 3, 4}) {
        REQUIRE(at[id].size() >= 2);
        for (size_t i = 1; i < at[id].size(); ++i) CHECK(at[id][i] - at[id][i - 1] == 600);
    }
    CHECK(at[1].back() == at[3].back());  // different sounds, at once
    CHECK((at[2].back() % 600) - (at[1].back() % 600) == 80);
    CHECK((at[4].back() % 600) - (at[1].back() % 600) == 160);
    CHECK(pitch[1] != pitch[2]);
    CHECK(pitch[4] == 0.0f);  // on its own
    // Walking past them changes which is nearest, not which sounds how.
    const auto was = at[2].back() % 600;
    const float was_pitch = pitch[2];
    std::swap(things[0], things[1]);
    run(7800, 9600);
    CHECK(at[2].back() % 600 == was);
    CHECK(pitch[2] == was_pitch);
}

TEST_CASE("marks: names, levels, round trip") {
    Marks m;
    CHECK(m.add({"Lumiere", "", 1, 2, 3, 90}) == 0u);
    CHECK(m.all()[0].name == "Mark 1");
    m.add({"Lumiere", "  the\tfountain \n", 10, 20, 30, -45});
    CHECK(m.all()[1].name == "the fountain");
    m.add({"Meadows", "", 0, 0, 0, 0});
    CHECK(m.all()[2].name == "Mark 1");  // numbered per level
    m.add({"Lumiere", " ", 0, 0, 0, 0});
    CHECK(m.all()[3].name == "Mark 2");
    CHECK(m.in_level("Lumiere") == std::vector<size_t>{0, 1, 3});
    m.remove(0);
    CHECK(m.default_name("Lumiere") == "Mark 1");
    m.rename(0, "fountain");
    CHECK(m.all()[0].name == "fountain");
    m.rename(0, "   ");
    CHECK(m.all()[0].name == "fountain");  // a blank rename keeps the name

    int bad = -1;
    const Marks back = Marks::parse(m.text(), &bad);
    CHECK(bad == 0);
    REQUIRE(back.all().size() == m.all().size());
    CHECK(back.all()[0].level == "Lumiere");
    CHECK(back.all()[0].x == 10);
    CHECK(back.all()[0].yaw == -45);
    CHECK(back.all()[0].name == "fountain");
}

TEST_CASE("marks: bad lines are skipped") {
    int bad = 0;
    const Marks m = Marks::parse("# comment\r\nL\t1\t2\t3\t4\tok\r\nL\tx\t2\t3\t4\tno\nL\t1\t2\t3\nL\t1\t2\t3\t4\t\n\nL\t5\t6\t7\t8\ttab\tin name\n", &bad);
    CHECK(bad == 3);
    REQUIRE(m.all().size() == 2);
    CHECK(m.all()[0].name == "ok");
    CHECK(m.all()[1].name == "tab in name");
}

TEST_CASE("text entry: typing, backspace, speech") {
    TextEntry t;
    CHECK(t.type("a") == "a");
    CHECK(t.type(" ") == "space");
    CHECK(t.type("\xC3\xA9") == "\xC3\xA9");  // é
    CHECK(t.type("\r").empty());
    CHECK(t.text() == "a \xC3\xA9");
    CHECK(t.backspace() == "\xC3\xA9");
    CHECK(t.backspace() == "space");
    CHECK(t.backspace() == "a");
    CHECK(t.backspace() == "blank");
    CHECK(t.empty());
    TextEntry pre("Mark 1");
    CHECK(pre.text() == "Mark 1");
    CHECK(utf8_chars("a\xC3\xA9z").size() == 3);
}

TEST_CASE("explore settings: defaults and ini round trip") {
    const Config d = default_config();
    CHECK_FALSE(d.nav.explore);
    CHECK(d.nav.explore_walls);
    CHECK(d.pad[static_cast<size_t>(Command::Explore)] == Button::RStickDown);
    CHECK_FALSE(d.pad[static_cast<size_t>(Command::DropMark)].has_value());
    Config c = d;
    c.nav.explore = true;
    c.nav.explore_people = false;
    const Config back = parse_config(config_text(c));
    CHECK(back.problems.empty());
    CHECK(back.nav.explore);
    CHECK_FALSE(back.nav.explore_people);
    CHECK(back.nav.explore_exits);
    c.nav.explore_breakables = false;
    CHECK_FALSE(parse_config(config_text(c)).nav.explore_breakables);
    CHECK(d.nav.explore_breakables);
    CHECK(d.nav.explore_pings == ExplorePings::Together);
    c.nav.explore_pings = ExplorePings::InTurn;
    CHECK(parse_config(config_text(c)).nav.explore_pings == ExplorePings::InTurn);
    c.nav.explore_enemies = false;
    CHECK_FALSE(parse_config(config_text(c)).nav.explore_enemies);
    CHECK(d.nav.explore_enemies);
    c.nav.explore_ways = false;
    CHECK_FALSE(parse_config(config_text(c)).nav.explore_ways);
    CHECK(d.nav.explore_ways);
}
