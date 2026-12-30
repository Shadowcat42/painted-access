#pragma once
// The ready-made maps next to the mod (paintedaccess\maps\<level>.map), read away from the game's thread.
#include <memory>
#include <string>

#include "core/ready_map.h"

namespace e33::ui {

// Starts reading this level's map, if there is one; what was being read before is dropped.
void read_ready_file(const std::string& level);
// The map asked for last, once: null until it's read, and if there's none.
std::unique_ptr<core::ReadyMap> take_ready_file();

}  // namespace e33::ui
