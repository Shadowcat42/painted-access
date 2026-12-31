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

#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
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
// Ground buried just under a floor the body stands on (landscape under a low rock): the body check begins a step up, so
// it passes over the upper one and finds room. `upper`: the lowest floor found above it so far.
inline bool buried(double upper, double ground, double step) { return upper - ground <= step + 5; }

enum class Move : uint8_t { Walk, Drop, Mantle, Jump, SprintJump, ShortJump, Ladder, Rope, Grapple, Climb, Door, Ride,
                            Platform };  // Platform: carried across by one that goes to and fro on its own
std::string_view move_id(Move m);  // for the log
inline bool is_jump(Move m) { return m == Move::Jump || m == Move::SprintJump; }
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

// The capsule that tests whether the body has room over a floor: its centre's height above the floor
// and its half height, for the swept radius. Standing: from a step up (anything lower is stepped onto)
// to just over head height. Crouched: no higher than the crouched body itself. The standing margins
// asked for 112 cm where the body is 106, and the manor's crawl passage has 115 cm of headroom with
// rough floors (2026-12-20); the game crouches the player exactly where it means them to fit.
struct BodyCheck {
    double lift = 0, half = 0;
};
BodyCheck body_check(const MoveLimits& l, double crouched_half, double radius);

// The most surfaces floors() looks past in one go: enough for the whole height of a column, 60 cm at a time. With 5, a room
// under rocks and roofs was never found once the ground above it had been looked at, though the column counted as seen all
// the way down (Spring Meadows, 2026-12-29).
constexpr int kFloorLayers = 60;

class WorldOracle {
public:
    virtual ~WorldOracle() = default;
    // The floors a character can stand on in the column around (x, y): walkable slope and room for
    // the capsule. Searched from `top` down to `bottom`, any order.
    virtual std::vector<Floor> floors(double x, double y, double top, double bottom) = 0;
    // The ground met first on the way down from `top` to `bottom` at (x, y), if it can be stood on: no check for the
    // body's room. For following the ground between columns that lie far apart.
    virtual std::optional<double> ground(double x, double y, double top, double bottom) {
        std::optional<double> best;
        for (const Floor& f : floors(x, y, top, bottom)) {
            if (!best || f.z > *best) best = f.z;
        }
        return best;
    }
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
    // The one that asks the game itself, for one that answers from memory first (Recall).
    virtual WorldOracle& live() { return *this; }
};

class ReadyMap;

// One of the game's own ways from one place to another. `from` is where the player starts it.
struct Link {
    P3 from, to;
    Move move = Move::Ladder;
    int id = 0;          // the caller's own number, handed back in route waypoints
    double radius = 100; // usable from anywhere this close to `from` (flat, and in height)
    bool shut = false;   // a closed door's way through: routes never take it, a survey looks past it
    bool unsure = false; // a rope far off that starts rolled up, and may have been let down since: only if other ways are far longer
};

// A rope answers within its trigger's 75 cm and the body's 35 (BP_GPE_Rope's interaction parameters). With 100, one whose
// foot is behind a wall's face was 4 cm out of reach of the nearest square (Spring Meadows, 2026-12-29).
constexpr double kRopeReach = 110;

struct NavSettings {
    MoveLimits limits;
    double cell = 50;                // over 100 (a wide body): steps between columns follow the ground every 50 cm or so
    double band_up = 300;            // a column is searched from this far above the height it's needed at...
    double band_down = 3000;         // ...to this far below
    double max_drop_look = 9000;     // ...and this far for a drop, where falls reset nobody
    double max_lip = 350;            // how far out past a rim that can't be stood on a drop may begin
    double ledge_min_drop = 100;     // drops below this are just steps down
    double max_drop_unknown = 600;   // the biggest drop a route takes while the kill distance isn't known
    double max_jump_drop = 400;      // a jump may land this far below its take-off
    double takeoff_early = 30;       // autowalk presses jump once the floor ends this close ahead
    double smooth_max = 2000;        // longest straight run the route merges into one leg
    size_t max_edges = 2000000;      // checked steps kept (24 bytes each); past it the farther half goes
};

// Cached floors per column, plus edges already checked. Lives as long as the level does.
class NavGrid {
public:
    explicit NavGrid(const NavSettings& s = {});
    const NavSettings& settings() const { return s_; }
    void set_limits(const MoveLimits& m) {
        if (!(m == s_.limits)) tries_.clear(), try_count_ = 0;
        s_.limits = m;
    }
    void set_home(const P3& p) { home_ = p; }
    size_t edge_count() const { return edge_count_; }
    void clear();
    // This map becomes `base` with those columns looked at afresh, for a search that supposes something in
    // them is gone. What it finds stays here: `base` keeps what really stands there. It reads `base` as it
    // goes, so `base` has to outlive it.
    void over(const NavGrid& base, const std::vector<uint64_t>& columns);
    // A map made beforehand to lie under this one (core/ready_map.h): what isn't here is read from it, but for ground that
    // was forgotten. It has to outlive this. Null: none. clear() takes it away too.
    void set_ready(const ReadyMap* m);
    const ReadyMap* ready() const { return ready_; }
    // Whether the made map still holds for this column.
    bool made(uint64_t column) const;
    // Everything here into a made map, but for its things and limits; and what remembering it needs besides: with
    // note_facts, each check that is neither a floor nor a step is written down as it's made.
    void fill(ReadyMap& m) const;
    void note_facts(bool on) { noting_facts_ = on; }
    // For making a map: every try kept, however many. In play they're all dropped past 300,000, for the memory.
    void keep_all_tries() { all_tries_ = true; }
    // Something here changed or blocked the player: sample it afresh, and route around it a while.
    void forget_near(const P3& p, double radius);
    // The same for these columns only (column_at), and the steps and jumps that may have met what stood
    // in them.
    void forget_columns(const std::vector<uint64_t>& columns);
    uint64_t column_at(const P3& p) const;
    P3 column_centre(uint64_t column) const;  // z is 0
    // `cost` for every step within it. Crossing one of 1.5 m is about six steps: a way round is taken that's up to 120 m longer, or
    // 30 m with kSlightPenalty.
    static constexpr double kPenalty = 2000, kSlightPenalty = 500;
    void penalize(const P3& p, double radius, double cost = kPenalty);
    double penalty_at(const P3& p) const;  // the extra cost of passing p (stuck spots, people)
    // Where people stand now (feet): routes planned after this go round them if there's a way,
    // and through them if not (a cost, not a wall: they move, and one may be the target).
    void set_people(const std::vector<P3>& feet, double radius);
    bool person_at(const P3& p) const;
    // Something to stay `radius` away from where there's another way (a Pétank, until the player is on the
    // right side of it): routes planned after this go round. Radius 0: nothing.
    void set_keep_away(const P3& p, double radius) { away_ = {p, radius}; }
    void set_links(std::vector<Link> links);
    // Level exits: touching the box leaves the level, so nothing lies beyond one. A route goes into one
    // only to reach a target in it; a survey goes in and no further.
    void set_exits(std::vector<CrouchZone> exits) { exits_ = std::move(exits); }
    const std::vector<CrouchZone>& exits() const { return exits_; }
    // Ground the player has walked: from a to b on foot, so it can be walked, both ways, whatever the
    // traces say. Kept through clear(); clear_trail() for another level.
    void add_trail(const P3& a, const P3& b);
    void clear_trail() { trail_.clear(); }
    void forget_trail_near(const P3& p, double radius);  // something shut there
    size_t trail_size() const { return trail_.size(); }
    struct Trod {
        P3 at;    // where the player stood in this column
        P3 next;  // ...and in the neighbouring one they came from or went on to
    };
    const std::vector<Trod>* trail_at(int ix, int iy) const;
    // Drops columns found without any floor: parts of a level that hadn't streamed in yet look that way.
    void forget_empty();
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
    // The whole map as plain bytes, for comparing with a copy of the level made from the game's files: counts, then
    // columns (x, y, heights looked at, floors) and steps (from, to, kind, clear).
    std::string raw() const;

    // Results of edge checks, by kind (walk, mantle, drop, jump), so a replan doesn't trace again.
    int edge(uint64_t a, uint64_t b, uint8_t kind) const;  // -1 unknown, 0 blocked, 1 clear
    void set_edge(uint64_t a, uint64_t b, uint8_t kind, bool clear);

    // A jump at the limit or off a pillar that was tried, and what came of it. Each feels for both rims 10 cm at a time,
    // some 50 checks: not kept, they were three quarters of a second survey's checks (2026-12-29).
    struct Try {
        uint64_t a, b;
        bool pillar;
        bool works;
        bool climb = false;
        Move move = Move::Jump;
        double cost = 0, runup = 0, middle = 0;
    };
    const Try* tried(uint64_t a, uint64_t b, bool pillar) const;  // null: not yet
    void set_tried(const Try& t);

private:
    struct Column {
        std::vector<std::pair<double, double>> looked;  // the heights sampled so far, bottom to top, apart
        std::vector<double> floors;
        std::vector<Floor> fits;  // the same floors, with where the body fits
        bool made = false;        // from the made map
    };
    struct Edge {
        uint64_t a, b;
        uint8_t kind;
        bool clear;
    };
    struct Penalty {
        P3 p;
        double radius, cost;
    };
    const Column* find_column(uint64_t key) const;
    NavSettings s_;
    const NavGrid* base_ = nullptr;                    // over(): what isn't here is read from it...
    std::unordered_set<uint64_t> own_, own_steps_, own_moves_;  // ...but not these columns, steps and jumps
    const ReadyMap* ready_ = nullptr;  // under this one, as base_ is
    bool noting_facts_ = false;
    mutable std::unordered_map<uint64_t, float> facts_;  // noted, for fill()
    friend class Recall;
    friend class Planner;
    mutable std::unordered_map<uint64_t, Column> cols_;  // the made map's are copied in as they're looked up
    // By the column they start in, so a change clears only the ones near it. The straight legs of smoothed
    // routes are long: kept apart, and dropped at any change (there are few).
    std::unordered_map<uint64_t, std::vector<Edge>> edges_, lines_;
    size_t edge_count_ = 0;
    bool all_tries_ = false;
    std::unordered_map<uint64_t, std::vector<Try>> tries_;  // by the column they start in
    size_t try_count_ = 0;
    std::unordered_set<uint64_t> emptied_;    // forgotten by forget_empty(): ground there now is new
    std::unordered_set<uint64_t> own_blocks_;  // over(): where the base's tries don't count
    void forget_tries(const std::vector<uint64_t>& columns);
    P3 home_{};  // where the last search began
    void drop_far_edges();
    std::vector<Link> links_;
    std::vector<Penalty> penalties_;
    Penalty away_{};
    std::vector<CrouchZone> exits_;
    std::unordered_map<uint64_t, std::vector<Trod>> trail_;  // column -> steps from it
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
    bool climb = false;     // for jumps: onto a ledge above the jump's height, which the game climbs in the air
    // For running jumps with little room to speed up: start the run this far back from the take-off (all the
    // room there is, a column's far edge), not wherever the player happens to be. 0: room enough.
    double runup = 0;
    // For running jumps onto a landing too short to run on over (a pillar's top): how far past take-off its middle
    // is, along the jump. Steered in the air to come down there. 0: an ordinary landing.
    double middle = 0;
    // A turn from one narrow strip onto another (core::strip_corner), once looked at on the way: cut short, it leads
    // over the drop between them.
    enum class Corner : uint8_t { Unlooked, Wide, Strips } corner = Corner::Unlooked;
};

// A corner that has to be walked as planned: a turn between walking legs, at least one of them short
// (the route is merged into long straight legs wherever the ground allows it) and rising or falling.
// Cut by the usual 75 cm, the route met a rock's edge where it's 61 cm high instead of 36 cm, over
// what the game walks up (Spring Meadows, before the second expedition flag, 2026-12-19).
bool tight_corner(const std::vector<Waypoint>& route, size_t i);

// A point of the route worth a sound once it's passed: a jump, climb, drop or other move done, or a turn of more than
// 45 degrees, measured over 3 m either side so a bend in short pieces counts. Most points are neither. Not the last.
bool milestone(const std::vector<Waypoint>& route, size_t i);

// Whether the body can walk from one place straight to the other: ground all the way with nothing over a step in it,
// up or down, and room for the body. For where guide points; the routes themselves are checked by the planner.
bool straight_way(WorldOracle& o, const MoveLimits& l, const P3& from, const P3& to);

// Where to take up a route again some way ahead: the first walking point at least `ahead` cm on along it from
// `feet` (route[next] being the next one), with at least `beyond` cm of route after it.
std::optional<size_t> rejoin_at(const std::vector<Waypoint>& route, size_t next, const P3& feet, double ahead, double beyond);

// How far route[i], a drop, really goes for someone who runs off its edge: past a ledge too short to land on at that
// speed, down to the one below it, and so on. The drop itself where it's landed on.
double run_off(const std::vector<Waypoint>& route, size_t i, const MoveLimits& l, double cell);

// An upright box: something a route may lead through.
struct Block {
    P3 centre, extent;  // extent: half its size each way
};
// Where a route first meets one of `blocks`, for a body this wide and tall that steps over what's lower
// than `step`; and the same route ending `back` cm before that, or at the take-off of a jump or climb there.
struct Blocked {
    size_t block = 0;  // index into blocks
    P3 at;             // the feet there
    std::vector<Waypoint> route;
};
std::optional<Blocked> blocked_by(const std::vector<Waypoint>& route, const std::vector<Block>& blocks, double radius, double height, double step,
                                  double back);

// Whether walking waypoint `i` counts as reached from `feet`: within 75 cm or already on the leg
// after it; at a tight corner, within `tight` cm, or past it along its leg and that close to the side.
bool walk_reached(const P3& feet, const std::vector<Waypoint>& route, size_t i, double tight);

// Whether a jump or climb from `from` has got the feet up to `to`: over half its height, if it goes up more than a
// step. "Within 120 cm" alone was true on the ground under a ledge 1 m up: the climb counted as done with no jump
// made, and of two ledges, one over the other, the lower was skipped (Esquie's Nest, 2026-12-27).
bool climbed(const P3& feet, const P3& from, const P3& to, double step);

// Whether the player was put somewhere else rather than walking there: 20 m between two looks a frame or so apart,
// and still that far off half a second later (a battle's stage may show for a moment as it starts or ends).
class WarpWatch {
public:
    // True once for each warp.
    bool update(P3 at, uint64_t now_ms) {
        const auto far_from = [&](const P3& o) { return std::hypot(at.x - o.x, at.y - o.y, at.z - o.z) > 2000; };
        if (since_ && !far_from(from_)) since_ = 0;  // back again
        else if (!since_ && seen_ && far_from(last_)) from_ = last_, since_ = now_ms;
        last_ = at;
        seen_ = true;
        if (!since_ || now_ms - since_ < 500) return false;
        since_ = 0;
        return true;
    }
    void reset() { *this = {}; }

private:
    P3 last_, from_;
    uint64_t since_ = 0;  // when it was moved; 0: it wasn't
    bool seen_ = false;
};

// Auto-walk pushing against something: the feet have been within a hand's breadth of one spot for a while. A tight
// corner can lie closer to a wall than the body gets (18 cm short of it, Gestral Village, 2026-12-25), so then it counts
// as reached from kPinnedTight.
class Pinned {
public:
    static constexpr uint64_t kMs = 700;
    static constexpr double kPinnedTight = 45;
    bool update(uint64_t now_ms, const P3& feet) {
        if (std::hypot(feet.x - at_.x, feet.y - at_.y) > 10) {
            at_ = feet;
            since_ = now_ms;
        }
        return now_ms - since_ >= kMs;
    }

private:
    P3 at_{1e18, 0, 0};
    uint64_t since_ = 0;
};

// Where auto-walk steers for walking waypoint `i`: the waypoint, but on a leg to or from a tight
// corner a point on the leg just ahead, so it gets back on the planned line instead of heading
// for the end from wherever it is.
P3 walk_aim(const P3& feet, const std::vector<Waypoint>& route, size_t i);

// How far off the line of the jump at waypoint `jump` the way to its take-off comes in, degrees: over its last 2 m,
// walked from the feet by way of waypoint `next`. 0 when they're all but there.
double approach_off(const P3& feet, const std::vector<Waypoint>& route, size_t next, size_t jump);

enum class PlanStatus : uint8_t { Idle, Searching, Found, Partial, Failed };
std::string_view status_id(PlanStatus s);

// How far a target may be above or below the feet and still count as reached: what "arrived" uses.
constexpr double kReachAbove = 200, kReachBelow = 100;
// How close to a character's middle a route has to end, flat. The two bodies can't get nearer than their radii
// together, and the map's columns are 50 cm apart.
constexpr double reach_radius(double body, double player) { return std::max(150.0, body + player + 60); }
// The same for someone to talk to: the game offers that once the player's body is in their sphere. An invisible wall
// keeps the player 199 cm from Limonsol, behind a table, so a route to within 150 was "no way" (Gestral Village,
// 2026-12-25). 10 cm to spare.
constexpr double talk_radius(double sphere, double player) { return sphere + player - 10; }

// The ground within `margin` of a line: where a search in small squares looks first, along a way found in big ones.
class Strip {
public:
    Strip(const std::vector<P3>& line, double margin);
    bool holds(const P3& p) const { return cells_.contains(key(cell(p.x), cell(p.y))); }

private:
    static constexpr double kCell = 100;
    static int cell(double v) { return static_cast<int>(std::floor(v / kCell)); }
    static uint64_t key(int x, int y) { return (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32) | static_cast<uint32_t>(y); }
    std::unordered_set<uint64_t> cells_;
};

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
    // The search stays within this flat distance of the start, or (a search for a goal) of the goal: the
    // only way to an enemy 65 m off went 120 m out past it, by a grapple point down into its pit, and a
    // range round the start alone ruled it out (Flying Waters, 2026-12-20).
    double max_range = 8000;
    // Ground not to go onto, for making a map beforehand: a level's empty edges.
    std::function<bool(const P3&)> leave_out;
    bool in_range(const P3& p) const {
        if (leave_out && leave_out(p)) return false;
        return flat_distance(p, start) <= max_range || (!survey && flat_distance(p, goal) <= max_range);
    }
    size_t max_expansions = 40000;
    // No goal: find everywhere that can be reached, nearest first, and what lies behind shut doors
    // after that. Asked with reached().
    bool survey = false;
    // How many places may be tried for the hardest jumps; 0: as many as there's time for in play. A map made beforehand
    // tries them all: with the survey's 20,000 whole levels' jumps were left out of it (2026-12-29).
    size_t last_resorts = 0;
    // Only walking and stepping or dropping down: no jumps, climbs or traversal points. For the ways on
    // from here (core/ways.h), which stops at `max_cost` cm of walking.
    bool ground_only = false;
    double max_cost = 1e18;
    // Also from the squares round the feet that a clear line leads to. By a wall or on a ridge a wide square's middle
    // can be somewhere no step leads on from: the search was over after one place (world map, 2026-12-28).
    bool loose_start = false;
    // The route as it was found, square by square: for making a strip of.
    bool raw = false;
    // Only this ground, if there is one.
    std::shared_ptr<const Strip> strip;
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
    // It left ground out: past its range, or past its size limit. Without a route, there may still be one.
    bool clipped() const { return clipped_; }
    // While searching: the reached spot closest to the goal so far, where giving up would end the route.
    P3 best_spot() const;
    const std::vector<Waypoint>& route() const { return route_; }
    size_t expansions() const { return expansions_; }

    // A survey's answers, good while it runs and after.
    struct Reach {
        double cost = 0;  // how far it is to walk from the survey's start, with moves other than walking counted extra
        int shut = -1;    // only through this shut door (Link::id), or -1
    };
    // The nearest reached spot within `radius` (flat) and `height` of `at`, if any.
    std::optional<Reach> reached(const P3& at, double radius, double height) const;
    // The way it went there, start first. Empty if it didn't get there.
    std::vector<P3> way_to(const P3& at, double radius, double height) const;
    // It went everywhere: whatever it didn't reach can't be reached from its start, as far as the map
    // shows. False if it stopped at its range or size limit, or isn't done.
    // Everything that's open has been seen; what's left is behind shut doors.
    bool open_seen() const { return req_.survey && (status_ == PlanStatus::Found || (status_ == PlanStatus::Searching && frontier_ >= kCostShut)); }
    // Whether not reaching `at` means there's no way there: the survey is done (or past the open ground),
    // didn't stop at its size limit, and `at` is well inside its range. A level bigger than the range
    // never counted as seen whole, so a place 4 m off that it couldn't reach was "not known" and listed
    // after a chest 125 m off (Flying Waters, 2026-12-20). A way that leaves the range and comes back
    // is missed: 30 m inside it, that's taken as rare.
    bool rules_out(const P3& at) const {
        return open_seen() && (!clipped_ || flat_distance(at, req_.start) <= req_.max_range - 3000);
    }
    bool exhausted() const { return req_.survey && status_ == PlanStatus::Found && !clipped_; }
    const P3& from() const { return req_.start; }
    // Everywhere a ground_only survey has been, the start first, nearest first; and which of them can be
    // walked between directly (pairs of indices). Reads nothing of the map: it may run on another thread.
    struct Spot {
        P3 at;
        double cost = 0;  // cm to walk from the start
        int parent = -1;  // the spot it was reached from
        double drop = 0;  // cm fallen on the way from there
    };
    std::vector<Spot> spots(std::vector<std::pair<int, int>>& joined) const;
    // Everywhere a survey has been, for Explored::look: `count` of its buckets a call, from `bucket` on, so that a big one
    // is read over several frames. False once that was all. The survey mustn't run on in between.
    struct Ground {
        uint64_t key = 0, from = 0;  // the place, and the one it was reached from
        P3 at;
        double cost = 0;  // as Reach::cost; over 1e7 behind a shut door
        int ix = 0, iy = 0;
        bool has_from = false;
        bool walk = true;   // walked to from there
        bool done = false;  // false: known, but the survey stopped before it got there
    };
    bool ground(size_t& bucket, size_t count, std::vector<Ground>& out) const;

private:
    // A survey goes everywhere that's open before it looks past any shut door.
    static constexpr double kCostShut = 1e7;
    double frontier_ = 0;
    bool start_guessed_ = false;
    bool push_climb_ = false;  // the next push() is a jump that climbs onto its ledge
    double push_runup_ = 0;    // the next push() is a running jump from this far back (Waypoint::runup)
    double push_middle_ = 0;   // ... onto a small landing whose middle is this far on (Waypoint::middle)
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
        bool climb = false;  // a jump onto a ledge, climbed in the air
        double runup = 0;
        double middle = 0;
        int shut = -1;       // the first shut door on the way here
        bool trod = false;   // reached over ground the player has walked: pass where they did
        double x = 0, y = 0;
    };
    struct Open {
        double f;
        double g;
        uint64_t key;
        bool operator>(const Open& o) const { return f > o.f; }
    };
    const Node* reached_node(const P3& at, double radius, double height) const;
    P3 pos(const Node& n) const;
    double h(const Node& n) const;
    double closeness(const P3& p) const;  // for the partial route's end
    bool find_start(WorldOracle& o);
    PlanStatus search(WorldOracle& o);
    void expand(WorldOracle& o, uint64_t key);
    void push(uint64_t from, int ix, int iy, double z, Move m, double cost, double drop, int link, bool over = false,
              bool standing = false, const Link* door = nullptr, const P3* trod = nullptr);
    bool walk_ok(WorldOracle& o, const P3& a, const P3& b, uint64_t ka, uint64_t kb, uint8_t kind);
    // Columns too far apart to compare their floors alone: a slope of 20 degrees rises over a step from one to the next.
    bool wide() const { return grid_->settings().cell > 100; }
    // The ground walked from a towards b, looked at every 50 cm or so: each piece within a step of the last, and the
    // body fits along it. False if it can't be walked, or ends more than a step from b.
    bool follow(WorldOracle& o, const P3& a, const P3& b);
    // Column (jx, jy)'s floor that walking there from n leads to, if any.
    std::optional<double> walk_to(WorldOracle& o, uint64_t key, const Node& n, int jx, int jy, const std::vector<double>& floors);
    bool drop_ok(WorldOracle& o, const P3& a, const P3& b, double land_z, uint64_t ka, uint64_t kb);
    bool arc_ok(WorldOracle& o, const P3& a, const P3& b, uint64_t ka, uint64_t kb, uint8_t kind = 0);
    void try_jump(WorldOracle& o, uint64_t key, const Node& n, int dx, int dy);
    void try_lip(WorldOracle& o, uint64_t key, const Node& n, int dx, int dy);
    // The straight run there's room for behind a take-off, at its height, to its cell's centre.
    double runup_room(WorldOracle& o, const Node& n, int dx, int dy);
    // A running jump `dist` across onto a floor `dz` up from node n: the move, the run-up to start from
    // (Waypoint::runup) and the speed it leaves at. nullopt if no run-up there gets there.
    struct RunJump {
        Move move;
        double runup;
        double speed;
    };
    std::optional<RunJump> running_jump(WorldOracle& o, const Node& n, int dx, int dy, double dist, double dz);
    void jump_climb(WorldOracle& o, uint64_t key, const Node& n, int dx, int dy, int k, double ledge, double far = 1e18);
    // Jumps at the limit of the game's reach, tried once nothing else is left.
    bool last_resort() const;
    void limit_jumps(WorldOracle& o, uint64_t key);
    bool hop(WorldOracle& o, uint64_t key, const Node& n, const P3& a, int jx, int jy, double land, double extra);
    void pillar_hops(WorldOracle& o, uint64_t key);
    bool limit_jump(WorldOracle& o, uint64_t key, const Node& n, const P3& a, int jx, int jy, double land);
    // One of those two from what the map remembers, or looked at now and remembered.
    bool try_once(WorldOracle& o, uint64_t key, const Node& n, const P3& a, int jx, int jy, double land, bool pillar);
    // Whether there's floor at z that far along the line of the jump being looked at.
    bool floor_along(WorldOracle& o, const P3& a, double ux, double uy, double along, double z);
    std::vector<std::pair<std::pair<double, double>, bool>> felt_;  // its answers for this jump: both rims are felt for twice
    NavGrid::Try* noting_ = nullptr;  // push() writes down here what it's given
    void finish(uint64_t last, PlanStatus s);
    bool smooth_step(WorldOracle& o);
    int exit_at(const P3& feet) const;  // the exit the body would touch there, of exits_, or -1
    std::vector<CrouchZone> exits_;     // those this search keeps out of, grown by the body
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
    bool clipped_ = false;
    std::vector<std::pair<int, int>> ring_;  // the cells within a jump at the limit, nearest first
    int ring_span_ = 0;
    bool resorting_ = false;        // the search ran out once, and those are being tried
    bool tight_ = false;  // trying jumps that only just work (try_jump, jump_climb): when nothing else goes on
    size_t resort_tried_ = 0;       // places at an edge they were looked for from
    std::vector<uint64_t> resort_;  // places searched, whose jumps at the limit haven't been tried
    std::unordered_map<uint64_t, std::vector<uint64_t>> by_column_;  // a survey's nodes
    std::vector<std::pair<uint64_t, uint64_t>> stepped_;  // a ground_only survey's: walked between directly
    std::vector<Waypoint> raw_, route_;
    size_t si_ = 0, sj_ = 0, sbest_ = 0;  // smoothing progress
    PlanStatus final_ = PlanStatus::Idle;
};

// Node keys: the column and the floor height, to 5 cm.
uint64_t node_key(int ix, int iy, double z);

}  // namespace e33::core
