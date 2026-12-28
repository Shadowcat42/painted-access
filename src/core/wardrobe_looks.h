// What each outfit and haircut looks like, for the describe command. Written from the game's own
// wardrobe pictures and hair models, so it tells a blind player what the screen shows everyone else.
#pragma once

#include <string_view>

namespace e33::core {

// By the item's name in the game's tables ("SkinLune_Default", "FaceVerso_Bald"), not its picture's:
// two items show another one's picture. Empty if there's none for it.
std::string_view wardrobe_look(std::string_view item);

}  // namespace e33::core
