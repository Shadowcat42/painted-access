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

// How high to look at an exit whose box stands on `foot` and has its middle at `centre`: its foot, eye level and
// the middle. The foot alone was hidden by any rise in the ground (Flying Waters, 2026-12-30, 13 m off).
inline std::vector<double> exit_sight_heights(double foot, double centre) {
    std::vector<double> out{foot};
    if (centre > foot + 200) out.push_back(foot + 150);
    if (centre > foot + 50) out.push_back(centre);
    return out;
}

// The player has just come in by an exit or is going out by it: `across` cm from its middle, `rise` cm between the
// feet and its foot. Levels put arrivals 8 to 16 m in front of the exit they belong to (nine read from the game's files).
inline bool exit_used(double across, double rise, double radius, double half_height, bool arriving) {
    if (rise < 0) rise = -rise;
    if (arriving && across <= 2000 && rise <= 1000) return true;
    return across <= radius + 300 && rise <= half_height * 2 + 300;
}

}  // namespace e33::core
