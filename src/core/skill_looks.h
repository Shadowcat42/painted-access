// What each skill's animation looks like, for the describe command. Written from recordings of every
// skill in battle.
#pragma once

#include <string_view>

namespace e33::core {

// By the skill's data asset ("DA_Skill_Lune_Hell"), not its name: Gustave and Verso share some names.
// Empty if there's none for it.
std::string_view skill_look(std::string_view asset);

}  // namespace e33::core
