// The Pictos and Lumina lists' columns (core/tile_grid.h).
#include <algorithm>

#include "core/tile_grid.h"
#include <doctest/doctest.h>

using namespace e33::core;

namespace {
// The list as the game moves in it (logs of 2026-12-23 and 2026-12-25), with the mod's corrections.
struct List {
    int columns, count, at;
    TileGrid grid{columns};

    List(int columns_, int count_, int start) : columns(columns_), count(count_), at(start) { land(start); }
    void land(int i) {
        at = i;
        if (auto to = grid.on_focus(at, count)) {
            at = *to;
            CHECK_FALSE(grid.on_focus(at, count));
        }
        CHECK_FALSE(grid.on_focus(at, count));  // the game reports the same focus twice
    }
    int down() {
        if (at / columns < (count - 1) / columns) land(std::min(at + columns, count - 1));
        return at;
    }
    int up() {
        if (at >= columns) land(at - columns);
        return at;
    }
    int side(int by) {
        land(at + by);
        return at;
    }
};
}  // namespace

TEST_CASE("tile grid: up and down stay in the column and stop at its ends, at every size") {
    for (int columns : {2, 3}) {
        for (int count = 1; count <= 13; ++count) {
            for (int start = 0; start < std::min(columns, count); ++start) {
                CAPTURE(columns);
                CAPTURE(count);
                CAPTURE(start);
                List l(columns, count, start);
                int at = start;
                for (; at + columns < count; at += columns) CHECK(l.down() == at + columns);
                CHECK(l.down() == at);
                CHECK(l.down() == at);
                for (; at >= columns; at -= columns) CHECK(l.up() == at - columns);
                CHECK(l.up() == start);
            }
        }
    }
}

TEST_CASE("tile grid: Lumina's third column, 20 items, ends before Versatile (log of 2026-12-25)") {
    List l(3, 20, 14);
    CHECK(l.down() == 17);
    CHECK(l.down() == 17);  // the game alone: 19, Versatile
    CHECK(l.side(-1) == 16);
    CHECK(l.down() == 19);
    CHECK(l.side(-1) == 18);
    CHECK(l.side(1) == 19);
    CHECK(l.up() == 16);
}

TEST_CASE("tile grid: another list starts over") {
    TileGrid g(3);
    CHECK(g.index() == -1);
    CHECK_FALSE(g.on_focus(17, 20));
    CHECK_FALSE(g.on_focus(13, 14));  // filtered, not a move down
    CHECK(g.index() == 13);
    CHECK_FALSE(g.on_focus(-1, 14));
    CHECK(g.index() == -1);
}
