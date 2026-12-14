// The accessibility layer: turns game events into speech.
//
// The engine layer calls us on the game thread from its ProcessEvent hook. ui.cpp dispatches to
// the readers: focus.cpp (focus-driven menus and dialogs), screens.cpp (text that appears by
// itself: dialogue, tutorials, notifications), battle.cpp (combat, polled from the battle
// manager) and nav.cpp (the world scanner and guidance, driven by the mod's commands from the
// input layer). A 100 ms tick handles everything the game changes without passing through
// ProcessEvent (Blueprint-to-Blueprint calls).
#pragma once

#include <filesystem>

#include "core/config.h"

namespace e33::ui {

// Registers the watched functions and handlers with the engine. Call before engine::install().
// ini_path: where the settings menu saves (paintedaccess.ini).
void register_with_engine(const core::Config& config, const std::filesystem::path& ini_path);

}  // namespace e33::ui
