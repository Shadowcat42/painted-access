#pragma once
// Travel on the world map, an assist: back to a level entrance the player has been to. The game keeps the levels
// visited, not the entrances, and some levels have several (all five beaches are one level). For those the mod
// remembers which it saw the player at, by the entrance's arrival point.
#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "core/strings.h"

namespace e33::core {

// The far end of a level, by the arrival point its entrance leads to ("Level.SpawnPoint.SeaCliff.Exit").
inline bool far_end(std::string_view spawn) { return spawn.ends_with(".Exit") || spawn.ends_with(".EndPath"); }

// Which end of its level an exit is at, by the place on the world map it leads to ("...WorldMap.SeaCliffExit").
enum class ExitEnd { Unknown, Start, Far };
inline ExitEnd exit_end(std::string_view spawn) {
    if (spawn.find(".WorldMap.") == std::string_view::npos) return ExitEnd::Unknown;
    if (spawn.ends_with("Exit")) return ExitEnd::Far;
    if (spawn.ends_with("Entry") || spawn.ends_with("Entrance")) return ExitEnd::Start;
    return ExitEnd::Unknown;
}

struct LevelExit {
    std::string id;     // its actor's name: numbers go by it, so they stay the same
    std::string spawn;  // the arrival point it leads to
    std::string area;   // the game's own name for where it leads; mostly none
};

// What to call each of a level's exits, so that no two sound alike: by the end of the level they're at, where the level
// has both, and with a number where that isn't enough. An only exit is just "Exit".
inline std::vector<std::string> exit_names(const std::vector<LevelExit>& all) {
    bool start = false, far = false;
    for (const auto& e : all) {
        start = start || exit_end(e.spawn) == ExitEnd::Start;
        far = far || exit_end(e.spawn) == ExitEnd::Far;
    }
    std::vector<std::string> names;
    for (const auto& e : all) {
        const ExitEnd end = start && far ? exit_end(e.spawn) : ExitEnd::Unknown;
        // "Worldmap_MonocoMountain_Entry": a leftover, not a name.
        names.push_back(end == ExitEnd::Start ? std::string(strings::exit_start)
                        : end == ExitEnd::Far ? std::string(strings::exit_far)
                        : e.area.empty() || e.area.find('_') != std::string::npos ? std::string(strings::exit_unnamed)
                                                                                 : strings::exit_to(e.area));
    }
    std::vector<std::string> out = names;
    for (size_t i = 0; i < all.size(); ++i) {
        int same = 0, before = 0;
        for (size_t k = 0; k < all.size(); ++k) {
            if (names[k] != names[i]) continue;
            ++same;
            before += all[k].id < all[i].id;
        }
        if (same > 1) out[i] = strings::numbered(names[i], before + 1);
    }
    return out;
}

struct EntranceEnd {
    std::string level;
    std::string spawn;    // the arrival point inside it
    bool marked = false;  // the game's map marks it as the objective
    bool been = false;    // the player has been at it
};

// Which entrances lead to the objective: the marked ones, but the way in instead of a marked far end the player hasn't
// come out of yet. Stone Wave Cliffs has its marker on the far end, over water, and the way in has none (2026-12-28).
inline std::vector<size_t> objective_ends(const std::vector<EntranceEnd>& all) {
    std::vector<size_t> out;
    for (size_t i = 0; i < all.size(); ++i) {
        if (!all[i].marked) continue;
        size_t to = i;
        if (far_end(all[i].spawn) && !all[i].been) {
            for (size_t k = 0; k < all.size(); ++k) {
                if (all[k].level == all[i].level && !far_end(all[k].spawn)) to = k;
            }
        }
        if (std::find(out.begin(), out.end(), to) == out.end()) out.push_back(to);
    }
    return out;
}

struct TravelFacts {
    bool visited = false;     // the game: its level has been visited
    bool discovered = false;  // the game: it's in a part of the map that's been discovered. Older saves than the mod's memory differ here
    bool only_one = false;    // no other entrance leads to the same level
    bool seen_there = false;  // the mod saw the player at this one
};

enum class TravelAnswer : uint8_t { Go, NotBeen, NotSeen };

inline TravelAnswer may_travel(const TravelFacts& f) {
    if (!f.visited || !f.discovered) return TravelAnswer::NotBeen;
    return f.only_one || f.seen_there ? TravelAnswer::Go : TravelAnswer::NotSeen;
}

// The entrances the player has been at. Saved as text, one arrival point's tag a line, in lower case: the engine's
// names don't keep theirs.
class SeenEntrances {
public:
    bool add(std::string_view tag) { return !tag.empty() && lower(tag) != "none" && tags_.insert(lower(tag)).second; }  // true: new
    bool has(std::string_view tag) const { return tags_.contains(lower(tag)); }
    size_t size() const { return tags_.size(); }
    std::string text() const {
        std::string out;
        for (const auto& t : tags_) out += t + "\n";
        return out;
    }
    static SeenEntrances parse(std::string_view text) {
        SeenEntrances s;
        while (!text.empty()) {
            const size_t end = std::min(text.find('\n'), text.size());
            std::string_view line = text.substr(0, end);
            text.remove_prefix(std::min(end + 1, text.size()));
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
            s.add(line);
        }
        return s;
    }

private:
    static std::string lower(std::string_view s) {
        std::string out(s);
        for (char& c : out) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
        return out;
    }
    std::set<std::string> tags_;
};

}  // namespace e33::core
