#pragma once
// The ready-made maps next to the mod (paintedaccess\maps\<level>.map, or <level>.<state>.map), read away from the game's thread.
#include <memory>
#include <string>
#include <string_view>

#include "core/ready_map.h"

namespace e33::ui {

// Starts reading this level's map, if there is one, the one of this state if it's named; what was being read before is dropped.
// No level: only that.
void read_ready_file(const std::string& level, std::string_view state = {});
// The map asked for last, once: null until it's read, and if there's none.
std::unique_ptr<core::ReadyMap> take_ready_file();

}  // namespace e33::ui
