// Each level's north, as the game's own compass shows it. WBP_WorldMapCompass (the HUD overlay's
// compass in levels, OverlayCompass in WBP_Exploration_HUD) turns its dial to
// LevelCompassYawOffset - camera yaw, so the camera faces the compass's north when its yaw equals
// the level's offset. That offset is the level's north as a world yaw (degrees).
#pragma once

#include <optional>
#include <string_view>

namespace e33::core {

// By the level's asset name (the UWorld's name, "Level_Lumiere_Main_V2"); nullopt if not in the table.
std::optional<double> level_north_yaw(std::string_view level_asset_name);

}  // namespace e33::core
