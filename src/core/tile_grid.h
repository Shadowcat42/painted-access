// The player's place in a menu's grid of tiles (the Pictos and Lumina lists), so that moving down never
// leaves the column. The game does at a short last row: from a column the row doesn't reach, down lands on
// the last item. Here the column ends at its own last item instead (the user's call, 2026-12-25).
// Items are numbered across, then down.
#pragma once

#include <optional>

namespace e33::core {

class TileGrid {
public:
    explicit TileGrid(int columns) : columns_(columns) {}

    // Focus is on item `now` of `count`. Returns the item to go back to, when moving down left the
    // column for the last item.
    std::optional<int> on_focus(int now, int count);

    int index() const { return index_; }  // the item the player is on, -1 before any

private:
    int columns_;
    int count_ = 0;
    int index_ = -1;
};

}  // namespace e33::core
