// What each weapon looks like, for the describe command. Written from the game's own menu pictures
// (T_UI_<character>_Weapon_*), so it tells a blind player what the screen shows everyone else.
#pragma once

#include <string_view>

namespace e33::core {

// By the name of the picture's texture, not the weapon's: several weapons share a picture, and some
// pictures are filed under another weapon's name (DT_WeaponIcons). Empty if there's none for it.
std::string_view weapon_look(std::string_view texture);

}  // namespace e33::core
