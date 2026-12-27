#include "core/tile_grid.h"

namespace e33::core {

std::optional<int> TileGrid::on_focus(int now, int count) {
    if (now < 0 || now >= count) {
        index_ = -1;
        return std::nullopt;
    }
    const int before = count == count_ ? index_ : -1;  // another list, or filtered: start over
    count_ = count;
    if (before >= 0 && now == count - 1 && now / columns_ == before / columns_ + 1 && before % columns_ > now % columns_)
        return before;
    index_ = now;
    return std::nullopt;
}

}  // namespace e33::core
