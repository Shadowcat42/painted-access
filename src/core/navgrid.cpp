#include "core/navgrid.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace e33::core {

bool inside(const CrouchZone& z, const P3& p) {
    const double a = z.yaw_deg * 3.14159265358979323846 / 180.0;
    const double dx = p.x - z.centre.x, dy = p.y - z.centre.y;
    const double lx = dx * std::cos(a) + dy * std::sin(a), ly = -dx * std::sin(a) + dy * std::cos(a);
    return std::fabs(lx) <= z.extent.x && std::fabs(ly) <= z.extent.y && std::fabs(p.z - z.centre.z) <= z.extent.z;
}

namespace {

constexpr double kSqrt2 = 1.4142135623730951;
constexpr uint8_t kEdgeWalk = 0, kEdgeMantle = 1, kEdgeDrop = 2, kEdgeJump = 3, kEdgeLine = 4;

// Extra cost of each kind of move over its length, so the route prefers walking and takes a
// jump or a drop only when it saves a real detour.
// Jumping over something standing on the same ground (a row of flower pots read as a gap, Lumière
// 2026-12-09) counts like a 15 m detour: walking round is much easier to follow without sight.
constexpr double kCostHurdle = 1500;
// Passing a cell where someone stands; their footprint is about 3 cells across, so walking through
// someone costs about a 9 m detour: a way round wins, and a crowd with no way round is still passed.
constexpr double kPersonCost = 300;
constexpr double kCostMantle = 150, kCostDrop = 60, kCostDropPerCm = 0.5, kCostJump = 200, kCostSprintJump = 400,
                 kCostLink = 300;

uint64_t column_key(int ix, int iy) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(ix)) << 32) | static_cast<uint32_t>(iy);
}

constexpr int kDirs[8][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}, {1, 1}, {-1, 1}, {-1, -1}, {1, -1}};

}  // namespace

double flat_distance(const P3& a, const P3& b) { return std::hypot(b.x - a.x, b.y - a.y); }

std::string_view move_id(Move m) {
    switch (m) {
        case Move::Walk: return "walk";
        case Move::Drop: return "drop";
        case Move::Mantle: return "mantle";
        case Move::Jump: return "jump";
        case Move::SprintJump: return "sprint_jump";
        case Move::ShortJump: return "short_jump";
        case Move::Ladder: return "ladder";
        case Move::Rope: return "rope";
        case Move::Grapple: return "grapple";
        case Move::Climb: return "climb";
    }
    return "?";
}

bool is_link_move(Move m) { return m == Move::ShortJump || m == Move::Ladder || m == Move::Rope || m == Move::Grapple || m == Move::Climb; }

std::string_view status_id(PlanStatus s) {
    switch (s) {
        case PlanStatus::Idle: return "idle";
        case PlanStatus::Searching: return "searching";
        case PlanStatus::Found: return "found";
        case PlanStatus::Partial: return "partial";
        case PlanStatus::Failed: return "failed";
    }
    return "?";
}

uint64_t node_key(int ix, int iy, double z) {
    // 22 bits each for the column, 20 for the height in 5 cm steps.
    const auto zq = static_cast<int64_t>(std::lround(z / 5.0));
    const uint64_t ux = static_cast<uint64_t>(ix + (1 << 21)) & 0x3FFFFF;
    const uint64_t uy = static_cast<uint64_t>(iy + (1 << 21)) & 0x3FFFFF;
    const uint64_t uz = static_cast<uint64_t>(zq + (1 << 19)) & 0xFFFFF;
    return (ux << 42) | (uy << 20) | uz;
}

// ---- NavGrid ----

NavGrid::NavGrid(const NavSettings& s) : s_(s) {}

size_t NavGrid::EdgeHash::operator()(const EdgeKey& k) const {
    return std::hash<uint64_t>()(k.a * 0x9E3779B97F4A7C15ull ^ (k.b + k.kind));
}

void NavGrid::clear() {
    people_.clear();
    cols_.clear();
    edges_.clear();
    penalties_.clear();
}

int NavGrid::cell_of(double v) const { return static_cast<int>(std::floor(v / s_.cell)); }
double NavGrid::centre(int i) const { return (i + 0.5) * s_.cell; }

bool on_next_leg(const P3& feet, const P3& wp, const P3& next) {
    if (flat_distance(feet, wp) >= 200) return false;
    const double lx = next.x - wp.x, ly = next.y - wp.y;
    const double l2 = lx * lx + ly * ly;
    if (l2 < 1) return false;
    const double t = ((feet.x - wp.x) * lx + (feet.y - wp.y) * ly) / l2;
    if (t <= 0) return false;
    const double c = std::min(t, 1.0);
    return std::hypot(feet.x - (wp.x + lx * c), feet.y - (wp.y + ly * c)) < 75;
}

bool tight_corner(const std::vector<Waypoint>& w, size_t i) {
    if (i == 0 || i + 1 >= w.size() || w[i].move != Move::Walk || w[i + 1].move != Move::Walk) return false;
    const P3 &a = w[i - 1].pos, &b = w[i].pos, &c = w[i + 1].pos;
    const double in = flat_distance(a, b), out = flat_distance(b, c);
    if (in < 1 || out < 1 || std::min(in, out) >= 150) return false;
    if (std::max(std::fabs(b.z - a.z), std::fabs(c.z - b.z)) < 10) return false;
    const double cosang = ((b.x - a.x) * (c.x - b.x) + (b.y - a.y) * (c.y - b.y)) / (in * out);
    return cosang < 0.94;  // turning more than 20 degrees
}

bool walk_reached(const P3& feet, const std::vector<Waypoint>& w, size_t i, double tight) {
    const P3& t = w[i].pos;
    if (std::fabs(feet.z - t.z) >= 150) return false;
    const double d = flat_distance(feet, t);
    if (!tight_corner(w, i)) return d < 75 || (i + 1 < w.size() && on_next_leg(feet, t, w[i + 1].pos));
    if (d < tight) return true;
    const P3& a = w[i - 1].pos;
    const double lx = t.x - a.x, ly = t.y - a.y, len = std::hypot(lx, ly);
    const double past = ((feet.x - t.x) * lx + (feet.y - t.y) * ly) / len;
    const double side = std::fabs((feet.x - t.x) * ly - (feet.y - t.y) * lx) / len;
    return past >= 0 && d < 100 && side < tight;
}

P3 walk_aim(const P3& feet, const std::vector<Waypoint>& w, size_t i) {
    const P3& b = w[i].pos;
    if (i == 0 || !(tight_corner(w, i) || tight_corner(w, i - 1))) return b;
    const P3& a = w[i - 1].pos;
    const double lx = b.x - a.x, ly = b.y - a.y, len = std::hypot(lx, ly);
    if (len < 1) return b;
    constexpr double kAhead = 20;
    const double along = ((feet.x - a.x) * lx + (feet.y - a.y) * ly) / len;
    const double t = std::clamp((along + kAhead) / len, 0.0, 1.0);
    return {a.x + lx * t, a.y + ly * t, a.z + (b.z - a.z) * t};
}

void NavGrid::forget_near(const P3& p, double radius) {
    const int r = static_cast<int>(std::ceil(radius / s_.cell));
    const int cx = cell_of(p.x), cy = cell_of(p.y);
    for (int x = cx - r; x <= cx + r; ++x) {
        for (int y = cy - r; y <= cy + r; ++y) cols_.erase(column_key(x, y));
    }
    // Edge results near here can't be told apart cheaply by place; forget them all (cheap to redo).
    edges_.clear();
}

void NavGrid::penalize(const P3& p, double radius) {
    if (penalties_.size() >= 32) penalties_.erase(penalties_.begin());
    penalties_.push_back({p, radius});
}

double NavGrid::penalty_at(const P3& p) const {
    double total = 0;
    for (const auto& q : penalties_) {
        if (flat_distance(p, q.p) <= q.radius && std::fabs(p.z - q.p.z) < 200) total += 2000;
    }
    if (person_at(p)) total += kPersonCost;
    return total;
}

bool NavGrid::person_at(const P3& p) const {
    if (people_.empty()) return false;
    const auto it = people_.find(column_key(cell_of(p.x), cell_of(p.y)));
    if (it == people_.end()) return false;
    return std::any_of(it->second.begin(), it->second.end(), [&](double z) { return std::fabs(p.z - z) < 150; });
}

void NavGrid::set_people(const std::vector<P3>& feet, double radius) {
    people_.clear();
    const int r = static_cast<int>(std::ceil(radius / s_.cell));
    for (const P3& f : feet) {
        const int cx = cell_of(f.x), cy = cell_of(f.y);
        for (int x = cx - r; x <= cx + r; ++x) {
            for (int y = cy - r; y <= cy + r; ++y) {
                if (std::hypot(centre(x) - f.x, centre(y) - f.y) <= radius) people_[column_key(x, y)].push_back(f.z);
            }
        }
    }
}

void NavGrid::set_links(std::vector<Link> links) { links_ = std::move(links); }

std::vector<int> NavGrid::links_near(const P3& p, double radius) const {
    std::vector<int> out;
    for (size_t i = 0; i < links_.size(); ++i) {
        const auto& l = links_[i];
        const double r = std::max(radius, l.radius);
        if (flat_distance(p, l.from) <= r && std::fabs(p.z - l.from.z) <= std::max(150.0, l.radius)) out.push_back(static_cast<int>(i));
    }
    return out;
}

const std::vector<double>& NavGrid::column(WorldOracle& o, int ix, int iy, double ref_z) {
    const double top = ref_z + s_.band_up, bottom = ref_z - s_.band_down;
    auto [it, fresh] = cols_.try_emplace(column_key(ix, iy));
    Column& c = it->second;
    auto add = [&](double t, double b) {
        for (const Floor& f : o.floors(centre(ix), centre(iy), t, b)) {
            if (std::none_of(c.floors.begin(), c.floors.end(), [&](double g) { return std::fabs(g - f.z) < 5; })) {
                c.floors.push_back(f.z);
                c.fits.push_back(f);
            }
        }
    };
    if (fresh) {
        c.top = top;
        c.bottom = bottom;
        add(top, bottom);
    } else if (top > c.top + 1 || bottom < c.bottom - 1) {
        // Needed at another height: sample the part not covered yet and merge.
        if (top > c.top + 1) add(top, std::max(c.top, bottom));
        if (bottom < c.bottom - 1) add(std::min(c.bottom, top), bottom);
        c.top = std::max(c.top, top);
        c.bottom = std::min(c.bottom, bottom);
    }
    return c.floors;
}

const std::vector<double>* NavGrid::cached_column(int ix, int iy) const {
    auto it = cols_.find(column_key(ix, iy));
    return it == cols_.end() ? nullptr : &it->second.floors;
}

P3 NavGrid::stand_at(int ix, int iy, double z) const {
    P3 p{centre(ix), centre(iy), z};
    auto it = cols_.find(column_key(ix, iy));
    if (it == cols_.end()) return p;
    for (const Floor& f : it->second.fits) {
        if (std::fabs(f.z - z) < 5) {
            p.x += f.dx;
            p.y += f.dy;
            break;
        }
    }
    return p;
}

int NavGrid::edge(uint64_t a, uint64_t b, uint8_t kind) const {
    auto it = edges_.find({a, b, kind});
    return it == edges_.end() ? -1 : (it->second ? 1 : 0);
}

void NavGrid::set_edge(uint64_t a, uint64_t b, uint8_t kind, bool clear) {
    if (edges_.size() > 400000) edges_.clear();
    edges_[{a, b, kind}] = clear;
}

// ---- Planner ----

P3 Planner::pos(const Node& n) const { return {grid_->centre(n.ix), grid_->centre(n.iy), n.z}; }

// Weighted A*: the straight-line estimate counts 1.3 times, so the search heads for the target
// instead of widening evenly round the player, at the price of routes up to 30% longer than the
// shortest in the worst case (in practice a few percent). Most of a search's time is the traces
// that map new ground, and each expansion costs some, so fewer expansions is faster.
constexpr double kHeuristicWeight = 1.3;
double Planner::h(const Node& n) const { return kHeuristicWeight * flat_distance(pos(n), req_.goal); }

// How close a spot is to the goal, to pick where a partial route ends: across, plus each
// centimetre of height beyond the goal's own height tolerance counted twice. By the flat
// distance alone, a spot 20 m under a chest on a ledge beat one on the chest's own level beside
// the ledge, and the route went back down a climbing wall to stand under it (Spring Meadows,
// 2026-12-17).
namespace {
constexpr double kPartialHeightWeight = 2.0;
}
double Planner::closeness(const P3& p) const {
    const double over = std::max(0.0, std::fabs(p.z - req_.goal.z) - req_.goal_height);
    return flat_distance(p, req_.goal) + kPartialHeightWeight * over;
}

P3 Planner::best_spot() const {
    const auto it = nodes_.find(best_);
    return it == nodes_.end() ? req_.start : pos(it->second);
}

void Planner::start(NavGrid& grid, const PlanRequest& r) {
    grid_ = &grid;
    req_ = r;
    status_ = PlanStatus::Searching;
    started_ = false;
    smoothing_ = false;
    nodes_.clear();
    open_.clear();
    expansions_ = 0;
    raw_.clear();
    route_.clear();
}

// The floor the player stands on, in their own column. The column's middle can be up to 35 cm from
// the feet, inside a wall or a prop the player stands beside, where no floor fits: then the
// nearest neighbouring column within two cells whose floor is within a step of the feet.
bool Planner::find_start(WorldOracle& o) {
    const auto& s = grid_->settings();
    const int cx = grid_->cell_of(req_.start.x), cy = grid_->cell_of(req_.start.y);
    const double step = s.limits.step_height;
    int ix = cx, iy = cy;
    double best = 0;
    bool found = false;
    start_guessed_ = false;
    {
        const auto& fl = grid_->column(o, cx, cy, req_.start.z);
        // The floor under the feet: the highest one not above them by more than a step. Standing,
        // it must be at the feet: a floor far below is another level (a fresh save in Lumière's
        // gardens started 6 m down, searched there for 4 s and found nothing).
        const double lowest = req_.grounded ? req_.start.z - step - 60 : -1e18;
        for (double f : fl) {
            if (f <= req_.start.z + step && f >= lowest && (!found || f > best)) {
                best = f;
                found = true;
            }
        }
    }
    double best_d = 1e18;
    for (int r = 1; r <= 2 && !found; ++r) {
        for (int dx = -r; dx <= r; ++dx) {
            for (int dy = -r; dy <= r; ++dy) {
                if (std::max(std::abs(dx), std::abs(dy)) != r) continue;  // this ring only
                for (double f : grid_->column(o, cx + dx, cy + dy, req_.start.z)) {
                    if (std::fabs(f - req_.start.z) > step) continue;
                    const P3 c{grid_->centre(cx + dx), grid_->centre(cy + dy), f};
                    const double d = flat_distance(c, req_.start);
                    if (d < best_d) {
                        best_d = d;
                        best = f;
                        ix = cx + dx;
                        iy = cy + dy;
                        found = true;
                    }
                }
            }
        }
    }
    if (!found && req_.grounded) {
        // Nothing mapped at the feet nearby either: the player stands there, so start there.
        best = req_.start.z;
        found = true;
        start_guessed_ = true;
    } else if (found && (ix != cx || iy != cy)) {
        start_guessed_ = true;
    }
    if (!found) return false;
    Node n;
    n.ix = ix;
    n.iy = iy;
    n.z = best;
    const uint64_t k = node_key(ix, iy, best);
    nodes_[k] = n;
    best_ = k;
    best_h_ = closeness(pos(n));
    open_.push_back({h(n), 0, k});
    return true;
}

void Planner::give_up() {
    if (started_ && !smoothing_ && status_ == PlanStatus::Searching) open_.clear();
}

void Planner::push(uint64_t from, int ix, int iy, double z, Move m, double cost, double drop, int link, bool over,
                   bool standing) {
    const Node& f = nodes_.at(from);
    Node cand;
    cand.ix = ix;
    cand.iy = iy;
    cand.z = z;
    if (flat_distance(pos(cand), req_.start) > req_.max_range) return;
    const double g = f.g + cost + grid_->penalty_at(pos(cand));
    const uint64_t k = node_key(ix, iy, z);
    auto [it, fresh] = nodes_.try_emplace(k, cand);
    Node& n = it->second;
    if (!fresh && (n.closed || n.g <= g)) return;
    n.g = g;
    n.parent = from;
    n.has_parent = true;
    n.move = m;
    n.drop = drop;
    n.link = link;
    n.over = over;
    n.standing = standing;
    open_.push_back({g + h(n), g, k});
    std::push_heap(open_.begin(), open_.end(), std::greater<>());
}

bool Planner::walk_ok(WorldOracle& o, const P3& a, const P3& b, uint64_t ka, uint64_t kb, uint8_t kind) {
    const int cached = grid_->edge(ka, kb, kind);
    if (cached >= 0) return cached == 1;
    const auto& L = grid_->settings().limits;
    // Crouched where the game crouches the player (either end in a crouch zone): the smaller body.
    // Standing only, the planner stopped at the edge of Spring Meadows' crawl space (2026-12-16).
    double body = L.capsule_half_height;
    for (const P3& p : {a, b}) {
        if (const double c = o.crouch_half_height(p); c > 0) body = std::min(body, c);
    }
    const double knee = L.step_height + 10, chest = body * 1.5;
    bool ok = o.clear({a.x, a.y, a.z + knee}, {b.x, b.y, b.z + knee}) &&
              o.clear({a.x, a.y, a.z + chest}, {b.x, b.y, b.z + chest});
    if (ok) {
        // And the body: the floor check's capsule (from a step up to head height, 0.9 x the
        // radius), moved from where it fits at one end to where it fits at the other. Thin lines
        // fit through gaps narrower than the character: a crate beside a low wall at the Lumière
        // festival stalled auto-walk (2026-12-14). Starting where the body fits, a step along a
        // wall doesn't start inside it.
        const double half = body - L.step_height / 2;
        const double lift = L.step_height + half + 5;
        const P3 sa = grid_->stand_at(grid_->cell_of(a.x), grid_->cell_of(a.y), a.z);
        const P3 sb = grid_->stand_at(grid_->cell_of(b.x), grid_->cell_of(b.y), b.z);
        ok = o.sweep({sa.x, sa.y, a.z + lift}, {sb.x, sb.y, b.z + lift}, L.capsule_radius * 0.9, half);
        if (!ok) o.too_narrow(a, b);
    }
    grid_->set_edge(ka, kb, kind, ok);
    return ok;
}

// Walking off an edge: the thin lines between the cell centres, and the character's own capsule
// out to where it steps off. In Lumière an invisible wall (100 cm thick, 15 m tall) stood 4-10 cm
// past the drop's end point: the lines stopped short of it, so routes sent the player "dropping"
// through it (2026-12-10).
bool Planner::drop_ok(WorldOracle& o, const P3& a, const P3& b, double land_z, uint64_t ka, uint64_t kb) {
    const int cached = grid_->edge(ka, kb, kEdgeDrop);
    if (cached >= 0) return cached == 1;
    const auto& L = grid_->settings().limits;
    const double knee = L.step_height + 10, chest = L.capsule_half_height * 1.5;
    constexpr double kLift = 15;  // the capsule's bottom above the floor it walks off
    const double hh = L.capsule_half_height;
    // And nothing to land on before the floor below: straight down the landing column from the
    // upper floor's knee height. A street the floor check had rejected (the body didn't fit beside
    // a curb) left only a hollow 6 m under it in the map, and guide said "drop down" onto a street
    // the player was walking on (Lumière, 2026-12-12).
    const bool ok = o.clear({b.x, b.y, a.z + knee}, {b.x, b.y, land_z + L.step_height}) &&
                    o.clear({a.x, a.y, a.z + knee}, {b.x, b.y, b.z + knee}) &&
                    o.clear({a.x, a.y, a.z + chest}, {b.x, b.y, b.z + chest}) &&
                    o.sweep({a.x, a.y, a.z + hh + kLift}, {b.x, b.y, b.z + hh + kLift}, L.capsule_radius * 0.9, hh);
    grid_->set_edge(ka, kb, kEdgeDrop, ok);
    return ok;
}

bool Planner::arc_ok(WorldOracle& o, const P3& a, const P3& b, uint64_t ka, uint64_t kb) {
    const int cached = grid_->edge(ka, kb, kEdgeJump);
    if (cached >= 0) return cached == 1;
    // The character's own capsule, swept along the jump's real path in a few straight pieces. Thin
    // lines slipped between the bars of a railing, and the planner sent the player "jumping" through
    // it between two floors at the same height (Lumière, 2026-12-09).
    const auto& L = grid_->settings().limits;
    const double r = L.capsule_radius * 0.9, hh = L.capsule_half_height;
    constexpr double kLift = 15;  // the capsule's bottom above the floors at either end
    constexpr int kPieces = 6;
    bool ok = false;
    if (const auto t_land = jump_time(L, b.z - a.z)) {
        ok = true;
        P3 prev{a.x, a.y, a.z + hh + kLift};
        for (int i = 1; i <= kPieces && ok; ++i) {
            const double f = static_cast<double>(i) / kPieces;
            const double feet = i == kPieces ? b.z : a.z + std::max(0.0, jump_height_at(L, f * *t_land));
            const P3 cur{a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f, feet + hh + kLift};
            ok = o.sweep(prev, cur, r, hh);
            prev = cur;
        }
    }
    grid_->set_edge(ka, kb, kEdgeJump, ok);
    return ok;
}

bool Planner::runup_ok(WorldOracle& o, const Node& n, int dx, int dy, int cells) {
    const double step = grid_->settings().limits.step_height;
    for (int k = 1; k <= cells; ++k) {
        const auto& fl = grid_->column(o, n.ix - dx * k, n.iy - dy * k, n.z);
        if (std::none_of(fl.begin(), fl.end(), [&](double f) { return std::fabs(f - n.z) <= step; })) return false;
    }
    return true;
}

void Planner::try_jump(WorldOracle& o, uint64_t key, const Node& n, int dx, int dy) {
    const auto& s = grid_->settings();
    const auto& L = s.limits;
    if (!L.can_jump) return;
    const double apex = jump_apex(L);
    const double unit = s.cell * ((dx && dy) ? kSqrt2 : 1.0);
    const auto far = jump_reach(L, L.sprint_speed, 0);
    if (!far) return;
    const int kmax = std::min(16, static_cast<int>(*far / unit) + 1);
    const P3 a = pos(n);
    // Over the gap, track the highest floor seen down in it (a pit's bottom); the far side is the
    // first floor that rises above that again, within the jump's height.
    constexpr double kNone = -1e18;
    double pit = kNone;
    for (int k = 1; k <= kmax; ++k) {
        const int jx = n.ix + dx * k, jy = n.iy + dy * k;
        const auto& fl = grid_->column(o, jx, jy, n.z);
        bool wall = false;
        double land = kNone, lowest_high = kNone;
        for (double f : fl) {
            const double dz = f - n.z;
            if (dz > apex - 20) {
                if (dz <= s.band_up) wall = true;
                continue;
            }
            lowest_high = std::max(lowest_high, f);
            if (dz >= -s.max_jump_drop) land = std::max(land, f);
        }
        if (k == 1) {
            if (land > n.z - L.step_height) return;  // not a gap: a step or a ledge to mantle
            if (wall && lowest_high == kNone) return;  // a wall
            pit = lowest_high;
            continue;
        }
        const bool far_side = land > kNone && land > pit + L.step_height;
        if (!far_side) {
            if (wall) return;  // something tall in the way
            pit = std::max(pit, lowest_high);
            continue;          // still over the gap
        }
        const double dz = land - n.z;
        const double dist = k * unit;
        const auto run = jump_reach(L, L.run_speed, dz), sprint = jump_reach(L, L.sprint_speed, dz);
        const auto stand = stand_jump_reach(L, dz);
        Move m;
        // The standing jump first: stopped at the edge, its distance hardly depends on the approach
        // (measured 1.26-1.28 m in play against 1.31 m from the maths), where a running jump's
        // depends on the speed at take-off.
        const bool standing = stand && *stand >= dist;
        if (standing) m = Move::Jump;
        else if (run && *run >= dist && runup_ok(o, n, dx, dy, 1)) m = Move::Jump;
        else if (sprint && *sprint >= dist && runup_ok(o, n, dx, dy, 4)) m = Move::SprintJump;
        else return;  // the nearest landing is out of reach; farther ones are too
        // A jump carries as far as its speed takes it, not to the nearest floor: a run jump onto a
        // stack 1.5 m away flew 3.8 m, landed on the far side's sloped rim and fell off (Lumière,
        // 2026-12-09). The floor must go on, at the landing's height, for the full flight (no
        // safety margin) plus the take-off pressed a little past the cell's centre.
        if (const auto t = jump_time(L, dz)) {
            const double carry = standing ? jump_carry(L, 0, L.run_speed, *t) + 20  // stopped at the edge
                                          : (m == Move::Jump ? L.run_speed : L.sprint_speed) * *t + 40;
            const int kend = static_cast<int>(std::ceil(carry / unit));
            for (int kk = k + 1; kk <= kend; ++kk) {
                const auto& fl2 = grid_->column(o, n.ix + dx * kk, n.iy + dy * kk, land);
                if (std::none_of(fl2.begin(), fl2.end(), [&](double f) { return std::fabs(f - land) <= L.step_height; })) return;
            }
        }
        const P3 b{grid_->centre(jx), grid_->centre(jy), land};
        if (!arc_ok(o, a, b, key, node_key(jx, jy, land))) return;
        // A gap is empty at shin and knee height; something there is standing in the way.
        auto up = [](const P3& p, double d) { return P3{p.x, p.y, p.z + d}; };
        const bool over = !o.clear(up(a, 30), up(b, 30)) || !o.clear(up(a, L.step_height + 10), up(b, L.step_height + 10));
        push(key, jx, jy, land, m, std::hypot(dist, dz) + (m == Move::Jump ? kCostJump : kCostSprintJump) + (over ? kCostHurdle : 0), 0, -1, over,
             standing);
        return;
    }
}

void Planner::expand(WorldOracle& o, uint64_t key) {
    const Node n = nodes_.at(key);  // a copy: push() may rehash
    const auto& s = grid_->settings();
    const auto& L = s.limits;
    const P3 a = pos(n);
    for (const auto& d : kDirs) {
        const int jx = n.ix + d[0], jy = n.iy + d[1];
        const double len = s.cell * ((d[0] && d[1]) ? kSqrt2 : 1.0);
        const std::vector<double> fl = grid_->column(o, jx, jy, n.z);  // a copy: sampling may add columns
        const double bx = grid_->centre(jx), by = grid_->centre(jy);

        // Walk: the floor nearest our height, within a step.
        bool walk = false;
        double wz = 0;
        for (double f : fl) {
            if (std::fabs(f - n.z) <= L.step_height && (!walk || std::fabs(f - n.z) < std::fabs(wz - n.z))) {
                wz = f;
                walk = true;
            }
        }
        if (walk) {
            const P3 b{bx, by, wz};
            if (walk_ok(o, a, b, key, node_key(jx, jy, wz), kEdgeWalk)) push(key, jx, jy, wz, Move::Walk, len + std::fabs(wz - n.z) * 0.5, 0, -1);
            continue;
        }

        // Mantle up onto a ledge: the lowest floor above a step and within the mantle's reach.
        bool up = false;
        double uz = 0;
        for (double f : fl) {
            const double dz = f - n.z;
            if (L.can_jump && dz > L.step_height && dz <= climb_max(L) && (!up || f < uz)) {
                uz = f;
                up = true;
            }
        }
        if (up) {
            const double over = L.step_height + 10;
            const P3 from{a.x, a.y, uz + over}, to{bx, by, uz + over};
            const uint64_t kb = node_key(jx, jy, uz);
            int ok = grid_->edge(key, kb, kEdgeMantle);
            if (ok < 0) {
                ok = o.clear(from, to) && o.clear({a.x, a.y, a.z + L.step_height + 10}, {a.x, a.y, uz + over}) ? 1 : 0;
                // Above what a jump lands on, only the game's mantle gets there, and it only grabs
                // ledges whose top is climbable.
                if (ok == 1 && uz - n.z > jump_apex(L) - 10 && !o.climbable({bx, by, uz + 40}, {bx, by, uz - 20})) ok = 0;
                grid_->set_edge(key, kb, kEdgeMantle, ok == 1);
            }
            if (ok == 1) push(key, jx, jy, uz, Move::Mantle, len + (uz - n.z) + kCostMantle, 0, -1);
        }

        // Drop off an edge: the highest floor below, if the fall is survivable.
        bool down = false;
        double dzf = 0;
        for (double f : fl) {
            if (f < n.z - L.step_height && (!down || f > dzf)) {
                dzf = f;
                down = true;
            }
        }
        const double drop = down ? n.z - dzf : -1;
        const Drop cls = classify_drop(L, drop, s.ledge_min_drop);
        const bool survivable = down && cls != Drop::Reset && (L.kill_fall > 0 || drop <= s.max_drop_unknown);
        if (survivable) {
            const P3 b{bx, by, n.z};  // walking off at our own height
            if (drop_ok(o, a, b, dzf, key, node_key(jx, jy, dzf))) {
                push(key, jx, jy, dzf, Move::Drop, len + kCostDrop + drop * kCostDropPerCm, drop, -1);
            }
        }

        // Jump across a gap: nothing to walk onto here.
        try_jump(o, key, n, d[0], d[1]);
    }

    // The game's own traversal points that start here.
    for (int li : grid_->links_near(a, s.cell * 2)) {
        const Link& l = grid_->links()[static_cast<size_t>(li)];
        const int jx = grid_->cell_of(l.to.x), jy = grid_->cell_of(l.to.y);
        const auto& fl = grid_->column(o, jx, jy, l.to.z);
        double z = l.to.z;
        double bestd = 200;
        for (double f : fl) {
            if (std::fabs(f - l.to.z) < bestd) {
                bestd = std::fabs(f - l.to.z);
                z = f;
            }
        }
        const P3 b{grid_->centre(jx), grid_->centre(jy), z};
        const double dist = std::hypot(flat_distance(a, b), b.z - a.z);
        push(key, jx, jy, z, l.move, dist + kCostLink, 0, l.id);
    }
}

void Planner::finish(uint64_t last, PlanStatus s) {
    raw_.clear();
    for (uint64_t k = last;;) {
        const Node& n = nodes_.at(k);
        raw_.push_back({pos(n), n.move, n.drop, n.link, n.over, n.standing});
        if (!n.has_parent) break;
        k = n.parent;
    }
    std::reverse(raw_.begin(), raw_.end());
    final_ = s;
    smoothing_ = true;
    route_.clear();
    route_.push_back(raw_.front());
    si_ = 0;
    sj_ = 1;
    sbest_ = 1;
}

bool Planner::line_walkable(WorldOracle& o, const Waypoint& a, const Waypoint& b) {
    const auto& s = grid_->settings();
    const double step = s.limits.step_height;
    const double len = flat_distance(a.pos, b.pos);
    if (len > s.smooth_max) return false;
    const int samples = static_cast<int>(len / (s.cell * 0.5));
    double z = a.pos.z;
    for (int i = 1; i < samples; ++i) {
        const double t = static_cast<double>(i) / samples;
        const double x = a.pos.x + (b.pos.x - a.pos.x) * t, y = a.pos.y + (b.pos.y - a.pos.y) * t;
        const auto& fl = grid_->column(o, grid_->cell_of(x), grid_->cell_of(y), z);
        bool found = false;
        double best = 0;
        for (double f : fl) {
            if (std::fabs(f - z) <= step && (!found || std::fabs(f - z) < std::fabs(best - z))) {
                best = f;
                found = true;
            }
        }
        if (!found) return false;
        z = best;
        // A straight leg mustn't cut back through what the search went round: someone standing
        // there, or where auto-walk got stuck.
        if (grid_->penalty_at({x, y, z}) > 0) return false;
    }
    if (std::fabs(z - b.pos.z) > step) return false;
    const uint64_t ka = node_key(grid_->cell_of(a.pos.x), grid_->cell_of(a.pos.y), a.pos.z);
    const uint64_t kb = node_key(grid_->cell_of(b.pos.x), grid_->cell_of(b.pos.y), b.pos.z);
    return walk_ok(o, a.pos, b.pos, ka, kb, kEdgeLine);
}

// String-pulling: merge runs of walking into straight legs where the straight line is walkable too,
// so the guide speaks a few turns instead of one per 50 cm cell. Returns true when done.
bool Planner::smooth_step(WorldOracle& o) {
    while (si_ + 1 < raw_.size()) {
        if (o.out_of_time()) return false;
        if (sj_ < raw_.size() && raw_[sj_].move == Move::Walk &&
            (sj_ == si_ + 1 || line_walkable(o, raw_[si_], raw_[sj_]))) {
            sbest_ = sj_;
            ++sj_;
            continue;
        }
        if (sbest_ == si_) sbest_ = si_ + 1;  // a non-walking move: keep it as its own leg
        route_.push_back(raw_[sbest_]);
        si_ = sbest_;
        sj_ = si_ + 1;
        sbest_ = si_;
    }
    return true;
}

PlanStatus Planner::run(WorldOracle& o) {
    if (status_ != PlanStatus::Searching || !grid_) return status_;
    if (smoothing_) {
        if (!smooth_step(o)) return status_;
        smoothing_ = false;
        status_ = final_;
        return status_;
    }
    if (!started_) {
        started_ = true;
        if (!find_start(o)) {
            status_ = PlanStatus::Failed;
            return status_;
        }
    }
    while (!open_.empty()) {
        if (o.out_of_time()) return status_;
        std::pop_heap(open_.begin(), open_.end(), std::greater<>());
        const Open top = open_.back();
        open_.pop_back();
        Node& n = nodes_.at(top.key);
        if (n.closed || top.g > n.g + 1e-6) continue;
        n.closed = true;
        const P3 p = pos(n);
        if (const double c = closeness(p); c < best_h_) {
            best_h_ = c;
            best_ = top.key;
        }
        // Across by the plain distance: the weighted estimate made the goal 1.3 times smaller.
        if (flat_distance(p, req_.goal) <= req_.goal_radius && std::fabs(p.z - req_.goal.z) <= req_.goal_height) {
            finish(top.key, PlanStatus::Found);
            return run(o);
        }
        if (++expansions_ > req_.max_expansions) break;
        expand(o, top.key);
    }
    finish(best_, PlanStatus::Partial);
    return run(o);
}

}  // namespace e33::core
