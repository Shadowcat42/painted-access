// Which named place the player is nearest to, for saying "Near Giant Bell Alley" as it changes. The game
// names its expedition flags, not the borders of the areas round them, so nearest is all there is to say.
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace e33::core {

class NearestPlace {
public:
    // `places`: each known place's name and how far it is, cm. The name to say when another place has
    // become the nearest, or empty. A place counts as nearer only by `margin`, so that walking half way
    // between two doesn't flip back and forth, and is said only within `range`. The first one of a visit
    // isn't said, nor one the player stands at (`at`): the flag's own menu has just named it.
    std::string update(const std::vector<std::pair<std::string, double>>& places);
    void reset() { current_.clear(); }
    const std::string& current() const { return current_; }

    static constexpr double margin = 1500, range = 10000, at = 800;

private:
    std::string current_;
};

}  // namespace e33::core
