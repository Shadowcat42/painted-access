#pragma once
// A level's map made beforehand from the game's files (dev tools, docs/navigation.md "Ready-made maps"): the ground, every checked
// step and jump, and the solid things it was made from with the ground each one bears on. It lies under the map made in play
// (NavGrid::set_ready): wherever the level turns out to differ, that ground is forgotten here and looked at in the game.

#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/navgrid.h"

namespace e33::core {

// A placed thing's name, as the game and its files both have it: "actor.component".
uint64_t thing_id(std::string_view actor, std::string_view part);

// What a check that isn't a floor or a step was asked, to the centimetre.
enum class Fact : uint8_t { Clear, Sweep, Climbable, Ground, Floor };
uint64_t fact_key(Fact kind, const P3& a, const P3& b, double r = 0, double h = 0);

// The rules a map's ground, steps and jumps were judged by. A map keeps those answers, so one made under other rules would go on
// giving them unnoticed: the mod doesn't use it. Raise this when an answer already in a map could come out differently: what
// counts as ground, a step, a jump, a climb or a drop, here, in navgrid.cpp or in how the game is asked (Probe, nav_route.cpp).
// Not for how a way is searched, walked or spoken, nor for a check asked in a new way (that's then asked in the game). Then make
// the maps again. A test (test_ready.cpp) notices many such changes in navgrid.cpp, not all.
constexpr uint32_t kMapRules = 1;

// Which maps still hold after kMapRules was raised. Where a change can only touch some levels (a kind of thing only they have), name
// those in kLevelRules with the new number, and only their maps are made again. Where it can touch any, raise kOldestMapRules too.
struct LevelRules {
    std::string_view level;
    uint32_t since = 0;  // older maps of it are out of date
};
constexpr uint32_t kOldestMapRules = 1;
inline constexpr std::span<const LevelRules> kLevelRules{};  // none yet
// A map of this level made under these rules can be used. Not one from a newer mod either.
inline bool map_rules_fit(std::string_view level, uint32_t rules, uint32_t oldest = kOldestMapRules, uint32_t newest = kMapRules,
                          std::span<const LevelRules> raised = kLevelRules) {
    for (const auto& r : raised) {
        if (r.level == level && r.since > oldest) oldest = r.since;
    }
    return rules >= oldest && rules <= newest;
}

// A level the story rebuilds has a map for each state of it, in a file of its own: "<level>.<state>.map". Which state it's in is
// told by the level's data layers, the parts the story switches on and off.
struct MapState {
    std::string_view level, name;
    std::vector<std::string_view> on, off;  // these layers all active, and none of these
};
bool map_by_state(std::string_view level);  // this level's map depends on its state
// The state the level is in, by which of its layers are active: null where none fits, and then it has no map.
const MapState* map_state(std::string_view level, const std::function<bool(std::string_view layer)>& active);

class ReadyMap {
public:
    uint32_t rules = kMapRules;  // those it was made under

    static constexpr double kPatch = 1600;  // the patches it's compared with the game in, cm

    std::string level;
    MoveLimits limits;  // of the character it was made for; the curves aren't kept
    // Made for this body, whatever it runs at: the ground and what stands on it are the same at any speed. The game holds
    // the player to a walk for a moment as a level starts, and the walk key does for as long as they like.
    bool fits(const MoveLimits& l) const;
    bool same_speed(const MoveLimits& l) const;  // its jumps hold too

    struct Column {
        uint64_t key = 0;
        std::vector<std::pair<float, float>> looked;
        std::vector<Floor> floors;
    };
    struct Thing {
        uint64_t id = 0;
        bool placed = false;       // `at` is where the component is; not for many in one
        P3 at;
        std::vector<uint64_t> columns;  // whose floors, steps or jumps met it
        std::vector<uint64_t> patches;  // where on it they did (patch_at)
    };
    // A grapple, a rope, a jump spot or a climbing wall one way across: the game only has those near the player.
    struct Way {
        std::string actor;
        Move move = Move::Rope;
        P3 from, to;
        double radius = 100;
        bool unsure = false;  // Link::unsure
    };
    std::vector<Way> ways;
    // The heights of the level's empty edges (sea bed) and of the huge level sheets that only stand for sea, cloud or cloth: ground
    // left out of the map where nothing is near. Ground at one with no column here isn't worth a search.
    std::vector<double> bare;
    // Where the map ends though the ground goes on: the places its making stopped at, outside what's near anything. By column
    // (add_border, settle).
    void add_border(uint64_t column_key, double z) { border_.push_back({column_key, static_cast<float>(std::round(z))}); }
    bool has_border() const { return !border_.empty(); }
    bool left_out(uint64_t column_key, double z) const { return (is_bare(z, 1) && !column(column_key)) || on_border(column_key, z); }
    bool on_border(uint64_t column_key, double z) const;
    bool is_bare(double z, double within) const {
        for (double b : bare) {
            if (z > b - within && z < b + within) return true;
        }
        return false;
    }
    static uint64_t patch_at(double x, double y);
    static std::pair<int, int> patch_xy(uint64_t patch) { return {static_cast<int32_t>(patch >> 32), static_cast<int32_t>(patch & 0xFFFFFFFF)}; }

    // Made in this order: columns first, then the rest; settle() once all is in.
    void add_column(Column c) { columns_.push_back(std::move(c)); }
    void add_edge(uint64_t a, uint64_t b, uint8_t kind, bool clear);
    void add_try(const NavGrid::Try& t) { tries_.push_back(t); }
    void add_fact(uint64_t key, float v) { facts_.push_back({key, v}); }
    std::vector<Thing> things;
    void settle();

    const Column* column(uint64_t key) const;
    const std::vector<Column>& columns() const { return columns_; }
    int edge(uint64_t a, uint64_t b, uint8_t kind) const;  // -1 not known
    const NavGrid::Try* tried(uint64_t a, uint64_t b, bool pillar) const;
    const float* fact(uint64_t key) const;
    size_t column_count() const { return columns_.size(); }
    size_t edge_count() const { return edges_.size(); }
    size_t fact_count() const { return facts_.size(); }
    size_t try_count() const { return tries_.size(); }

    std::string pack() const;
    static std::optional<ReadyMap> read(std::string_view bytes);  // nothing if it's damaged or of another kind

private:
    std::vector<Column> columns_;  // by key
    std::vector<std::pair<uint64_t, float>> border_;  // by key
    std::unordered_map<uint64_t, uint32_t> at_;
    // A step in 8 bytes: both heights (20 bits each), how many columns over (6 and 6), kind, clear. By column, then value.
    std::vector<std::pair<uint64_t, uint64_t>> loose_;  // column, step: until settle()
    std::vector<uint64_t> edges_;
    std::vector<uint32_t> edge_from_;  // columns_.size() + 1
    std::vector<NavGrid::Try> tries_;  // by a, b, pillar
    std::vector<std::pair<uint64_t, float>> facts_;  // by key
};

}  // namespace e33::core
