// The mod's own map of where the player can go, and the route finder over it.
//
// The game's navmesh only covers patches of the player's walkable area (it's built for the AI), so
// the mod maps the world itself: a 2.5D grid of 50 cm columns, each holding the heights of the floors
// a character can stand on there, found with collision traces through a WorldOracle. Columns are
// sampled lazily, as the route search reaches them, and cached per level. Between neighbouring floors
// the search knows these moves: walk (within a step's height), mantle (climb a ledge up), drop (step
// off an edge, never one that resets the player to a checkpoint), jump and sprint jump across a gap (from the jump arc's real reach),
// plus the game's own traversal points (ladders, ropes, grapple points, short jumps) as links.
//
// The search is resumable: it stops whenever the oracle says the tick's time is used up, and goes on
// from there on the next call. Pure: the oracle is the only way out to the world, so tests run it on
// synthetic maps.
#pragma once

#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/traversal.h"

namespace e33::core {

// A point in Unreal units (cm): X, Y flat, Z up. Route points are at floor (feet) height.
struct P3 {
    double x = 0, y = 0, z = 0;
};
double flat_distance(const P3& a, const P3& b);

// Walking a route: the player within 2 m of waypoint `wp` counts as past it when already on the
// leg after it (beyond wp towards `next`, within 75 cm of that leg), so a corner isn't walked back
// to. Being merely "beyond" it isn't enough: after a stall the detour's first waypoints all lie
// within 2 m, and that skipped the whole detour, straight back into the gap (Lumière, 2026-12-14).
bool on_next_leg(const P3& feet, const P3& wp, const P3& next);

enum class Move : uint8_t { Walk, Drop, Mantle, Jump, SprintJump, ShortJump, Ladder, Rope, Grapple, Climb };
std::string_view move_id(Move m);  // for the log
bool is_link_move(Move m);         // one of the game's own traversal points

// A floor a character can stand on: its height, and where in the column the body fits (offset from
// the column's centre; non-zero beside a wall, where it only fits moved away from it).
struct Floor {
    double z = 0;
    double dx = 0, dy = 0;
};

// Where the game crouches the player: a box (centre, yaw, half extents) the game's
// BP_GPE_StanceVolume puts over a low passage. Stepping in, its script crouches the character
// (Crouch(), the capsule shrinks to CrouchedHalfHeight) and stands it up on leaving.
struct CrouchZone {
    P3 centre;
    double yaw_deg = 0;
    P3 extent;  // half sizes along the box's own axes
};
// True if `p` lies in the box (its feet: the box's height is checked against `p.z` as given).
bool inside(const CrouchZone& z, const P3& p);

class WorldOracle {
public:
    virtual ~WorldOracle() = default;
    // The floors a character can stand on in the column around (x, y): walkable slope and room for
    // the capsule. Searched from `top` down to `bottom`, any order.
    virtual std::vector<Floor> floors(double x, double y, double top, double bottom) = 0;
    // True if nothing solid lies on the straight line from a to b.
    virtual bool clear(const P3& a, const P3& b) = 0;
    // True if a capsule (radius, half height) centred at a can move to b without hitting anything.
    // Unlike a line, it can't slip between the bars of a railing.
    virtual bool sweep(const P3& a, const P3& b, double radius, double half_height) = 0;
    // True if the line from a to b hits a surface the game lets the character mantle onto. Its
    // mantle check only grabs what blocks the "Climbable" channel (props placed as Climbable_Prop),
    // not every wall.
    virtual bool climbable(const P3& a, const P3& b) = 0;
    // True when this tick's time for world queries is used up; the planner pauses until next time.
    virtual bool out_of_time() = 0;
    // A walking step from a to b (feet) that the thin lines let through but the body doesn't fit:
    // a gap narrower than the character. For the log.
    virtual void too_narrow(const P3& /*a*/, const P3& /*b*/) {}
    // The body's half height while standing at `feet` if the game crouches the player there, or 0
    // where it doesn't (the standing capsule then). floors() applies it to its own room check.
    virtual double crouch_half_height(const P3& /*feet*/) { return 0; }
};

// One of the game's own ways from one place to another. `from` is where the player starts it.
struct Link {
    P3 from, to;
    Move move = Move::Ladder;
    int id = 0;          // the caller's own number, handed back in route waypoints
    double radius = 100; // usable from anywhere this close to `from` (flat, and in height)
};

struct NavSettings {
    MoveLimits limits;
    double cell = 50;
    double band_up = 300;            // a column is searched from this far above the height it's needed at...
    double band_down = 3000;         // ...to this far below
    double ledge_min_drop = 100;     // drops below this are just steps down
    double max_drop_unknown = 600;   // the biggest drop a route takes while the kill distance isn't known
    double max_jump_drop = 400;      // a jump may land this far below its take-off
    double smooth_max = 2000;        // longest straight run the route merges into one leg
};

// Cached floors per column, plus edges already checked. Lives as long as the level does.
class NavGrid {
public:
    explicit NavGrid(const NavSettings& s = {});
    const NavSettings& settings() const { return s_; }
    void set_limits(const MoveLimits& m) { s_.limits = m; }
    void clear();
    // Something here changed or blocked the player: sample it afresh, and route around it a while.
    void forget_near(const P3& p, double radius);
    void penalize(const P3& p, double radius);
    double penalty_at(const P3& p) const;  // the extra cost of passing p (stuck spots, people)
    // Where people stand now (feet): routes planned after this go round them if there's a way,
    // and through them if not (a cost, not a wall: they move, and one may be the target).
    void set_people(const std::vector<P3>& feet, double radius);
    bool person_at(const P3& p) const;
    void set_links(std::vector<Link> links);
    const std::vector<Link>& links() const { return links_; }
    std::vector<int> links_near(const P3& p, double radius) const;  // indices into links()

    int cell_of(double v) const;
    double centre(int i) const;
    // Floors in the column (ix, iy), sampled through the oracle when first needed (or when needed at a
    // height outside the part of the column sampled so far).
    const std::vector<double>& column(WorldOracle& o, int ix, int iy, double ref_z);
    // Only what's cached; null if never sampled.
    const std::vector<double>* cached_column(int ix, int iy) const;
    // Where the body fits on the floor at height z in column (ix, iy) (feet height): the column's
    // centre, or beside it for a floor against a wall. The centre if the column isn't sampled.
    P3 stand_at(int ix, int iy, double z) const;
    size_t column_count() const { return cols_.size(); }

    // Results of edge checks, by kind (walk, mantle, drop, jump), so a replan doesn't trace again.
    int edge(uint64_t a, uint64_t b, uint8_t kind) const;  // -1 unknown, 0 blocked, 1 clear
    void set_edge(uint64_t a, uint64_t b, uint8_t kind, bool clear);

private:
    struct Column {
        double top = 0, bottom = 0;
        std::vector<double> floors;
        std::vector<Floor> fits;  // the same floors, with where the body fits
    };
    struct EdgeKey {
        uint64_t a, b;
        uint8_t kind;
        bool operator==(const EdgeKey&) const = default;
    };
    struct EdgeHash {
        size_t operator()(const EdgeKey& k) const;
    };
    struct Penalty {
        P3 p;
        double radius;
    };
    NavSettings s_;
    std::unordered_map<uint64_t, Column> cols_;
    std::unordered_map<EdgeKey, bool, EdgeHash> edges_;
    std::vector<Link> links_;
    std::vector<Penalty> penalties_;
    std::unordered_map<uint64_t, std::vector<double>> people_;  // column -> feet heights
};

// A route: each waypoint says how to get there from the one before it.
struct Waypoint {
    P3 pos;
    Move move = Move::Walk;
    double drop = 0;  // for Drop: how far
    int link = -1;    // for link moves: Link::id
    bool over = false;  // for jumps: over something standing in the way, not across a gap
    bool standing = false;  // for Jump: from standing still at the edge, not a running jump
};

// A corner that has to be walked as planned: a turn between walking legs, at least one of them short
// (the route is merged into long straight legs wherever the ground allows it) and rising or falling.
// Cut by the usual 75 cm, the route met a rock's edge where it's 61 cm high instead of 36 cm, over
// what the game walks up (Spring Meadows, before the second expedition flag, 2026-12-19).
bool tight_corner(const std::vector<Waypoint>& route, size_t i);

// Whether walking waypoint `i` counts as reached from `feet`: within 75 cm or already on the leg
// after it; at a tight corner, within `tight` cm, or past it along its leg and that close to the side.
bool walk_reached(const P3& feet, const std::vector<Waypoint>& route, size_t i, double tight);

// Where auto-walk steers for walking waypoint `i`: the waypoint, but on a leg to or from a tight
// corner a point on the leg just ahead, so it gets back on the planned line instead of heading
// for the end from wherever it is.
P3 walk_aim(const P3& feet, const std::vector<Waypoint>& route, size_t i);

enum class PlanStatus : uint8_t { Idle, Searching, Found, Partial, Failed };
std::string_view status_id(PlanStatus s);

// How far a target may be above or below the feet and still count as reached: what "arrived" uses.
constexpr double kReachAbove = 200, kReachBelow = 100;

struct PlanRequest {
    // A target at `at`: the route has to end where the player counts as arrived, with 10 cm to spare.
    // Looser than that, the floor 2.4 m under a chest's ledge was a "found" route that never
    // arrived, and the real way round was never searched for (Spring Meadows, 2026-12-19).
    void set_target(const P3& at) {
        goal = {at.x, at.y, at.z - (kReachAbove - kReachBelow) / 2};
        goal_height = (kReachAbove + kReachBelow) / 2 - 10;
    }
    P3 start;                    // the player's feet
    bool grounded = true;        // standing (not in the air): the floor is right under the feet
    P3 goal;                     // where to get to
    double goal_radius = 150;    // close enough, flat...
    double goal_height = 250;    // ...and in height
    double max_range = 8000;     // the search stays within this flat distance of the start
    size_t max_expansions = 40000;
};

class Planner {
public:
    void start(NavGrid& grid, const PlanRequest& r);
    // The column under the feet had no floor at the feet (the map missed what the player stands
    // on), so the route starts beside it or at the feet themselves.
    bool start_guessed() const { return start_guessed_; }
    // Searches until done or the oracle's time runs out. Found: the route reaches the goal. Partial:
    // the goal can't be reached within range (or at all); the route goes as close as it can. Failed:
    // the start isn't on any floor.
    PlanStatus run(WorldOracle& o);
    // Stop searching: the next run() returns the best route so far as Partial.
    void give_up();
    PlanStatus status() const { return status_; }
    // While searching: the reached spot closest to the goal so far, where giving up would end the route.
    P3 best_spot() const;
    const std::vector<Waypoint>& route() const { return route_; }
    size_t expansions() const { return expansions_; }

private:
    bool start_guessed_ = false;
    struct Node {
        int ix = 0, iy = 0;
        double z = 0;
        double g = 0;
        uint64_t parent = 0;
        bool has_parent = false;
        bool closed = false;
        Move move = Move::Walk;
        double drop = 0;
        int link = -1;
        bool over = false;
        bool standing = false;
    };
    struct Open {
        double f;
        double g;
        uint64_t key;
        bool operator>(const Open& o) const { return f > o.f; }
    };
    P3 pos(const Node& n) const;
    double h(const Node& n) const;
    double closeness(const P3& p) const;  // for the partial route's end
    bool find_start(WorldOracle& o);
    void expand(WorldOracle& o, uint64_t key);
    void push(uint64_t from, int ix, int iy, double z, Move m, double cost, double drop, int link, bool over = false,
              bool standing = false);
    bool walk_ok(WorldOracle& o, const P3& a, const P3& b, uint64_t ka, uint64_t kb, uint8_t kind);
    bool drop_ok(WorldOracle& o, const P3& a, const P3& b, double land_z, uint64_t ka, uint64_t kb);
    bool arc_ok(WorldOracle& o, const P3& a, const P3& b, uint64_t ka, uint64_t kb);
    void try_jump(WorldOracle& o, uint64_t key, const Node& n, int dx, int dy);
    bool runup_ok(WorldOracle& o, const Node& n, int dx, int dy, int cells);
    void finish(uint64_t last, PlanStatus s);
    bool smooth_step(WorldOracle& o);
    bool line_walkable(WorldOracle& o, const Waypoint& a, const Waypoint& b);

    NavGrid* grid_ = nullptr;
    PlanRequest req_;
    PlanStatus status_ = PlanStatus::Idle;
    bool started_ = false;
    bool smoothing_ = false;
    std::unordered_map<uint64_t, Node> nodes_;
    std::vector<Open> open_;  // a heap (std::push_heap with greater)
    uint64_t best_ = 0;
    double best_h_ = 0;  // the best partial end's closeness (closeness(), not the heuristic)
    size_t expansions_ = 0;
    std::vector<Waypoint> raw_, route_;
    size_t si_ = 0, sj_ = 0, sbest_ = 0;  // smoothing progress
    PlanStatus final_ = PlanStatus::Idle;
};

// Node keys: the column and the floor height, to 5 cm.
uint64_t node_key(int ix, int iy, double z);

}  // namespace e33::core
