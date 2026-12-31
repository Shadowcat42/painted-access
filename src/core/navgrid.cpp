#include "core/navgrid.h"

#include "core/ready_map.h"

#include <numbers>
#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <functional>

namespace e33::core {

bool inside(const CrouchZone& z, const P3& p) {
    const double a = z.yaw_deg * 3.14159265358979323846 / 180.0;
    const double dx = p.x - z.centre.x, dy = p.y - z.centre.y;
    const double lx = dx * std::cos(a) + dy * std::sin(a), ly = -dx * std::sin(a) + dy * std::cos(a);
    return std::fabs(lx) <= z.extent.x && std::fabs(ly) <= z.extent.y && std::fabs(p.z - z.centre.z) <= z.extent.z;
}

BodyCheck body_check(const MoveLimits& l, double crouched_half, double radius) {
    const double above_step = l.step_height + 5;
    if (crouched_half <= 0) {
        const double half = l.capsule_half_height - l.step_height / 2;
        return {above_step + half, half};
    }
    const double top = std::max(2 * crouched_half - 8, 2 * radius + 5);
    const double bottom = std::min(above_step, top - 2 * radius);
    const double half = (top - bottom) / 2;
    return {bottom + half, half};
}

namespace {

constexpr double kSqrt2 = 1.4142135623730951;
constexpr uint8_t kEdgeWalk = 0, kEdgeMantle = 1, kEdgeDrop = 2, kEdgeJump = 3, kEdgeLine = 4,
                  kEdgeGap = 5,  // a jump within reach by its edges, not by the cells' centres
                  kEdgeGrab = 6,  // 6 up: an arc that ends higher and higher up a ledge's face
                  kEdgeMiddle = 200;  // a jump onto a small landing's middle

// Extra cost of each kind of move over its length, so the route prefers walking and takes a
// jump or a drop only when it saves a real detour.
// Jumping over something standing on the same ground (a row of flower pots read as a gap, Lumière
// 2026-12-09) counts like a 15 m detour: walking round is much easier to follow without sight.
constexpr double kCostHurdle = 1500;
// Fallen further than this below where the fall began, the game rolls the character on the way they face, stick or not:
// off the platform onto Wipeout's last wheel it went on from 7 m to 9 m, into the hole in its middle (2026-12-29). Only
// a cost, as nobody has measured how far it goes: another line or landing is taken where there is one.
constexpr double kRollFall = 140, kRoll = 350, kCostRollOff = 600, kCostRollSide = 300;
constexpr double kCostUnsure = 10000;  // a rope that may still be rolled up: 100 m
constexpr double kCostPillar = 200;  // a hop from a pillar's top, over other sprint jumps
// Passing a cell where someone stands; their footprint is about 3 cells across, so walking through
// someone costs about a 9 m detour: a way round wins, and a crowd with no way round is still passed.
constexpr double kPersonCost = 300;
constexpr double kCostMantle = 150, kCostDrop = 60, kCostDropPerCm = 0.5, kCostJump = 200, kCostSprintJump = 400,
                 kCostLink = 300, kCostRim = 1500;  // the rim: more than a hop and what the weighted estimate gains over a long grapple
constexpr double kRim = 40;  // cm of a grapple's range counted as its rim: a body's radius and a bit

uint64_t column_key(int ix, int iy) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(ix)) << 32) | static_cast<uint32_t>(iy);
}

// Jumps at the limit (Planner::limit_jumps): how much of the full flight they may use, and from how many
// places at an edge they're looked for.
constexpr double kLimitMargin = 0.97;
constexpr size_t kLastResortMax = 2000, kLastResortSurvey = 20000;
constexpr int kDirs[8][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}, {1, 1}, {-1, 1}, {-1, -1}, {1, -1}};

}  // namespace

namespace {
// The column a node key is in.
uint64_t key_column(uint64_t key) {
    return column_key(static_cast<int>(key >> 42) - (1 << 21), static_cast<int>((key >> 20) & 0x3FFFFF) - (1 << 21));
}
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
        case Move::Door: return "door";
        case Move::Ride: return "ride";
        case Move::Platform: return "platform";
    }
    return "?";
}

bool is_link_move(Move m) {
    return m == Move::ShortJump || m == Move::Ladder || m == Move::Rope || m == Move::Grapple || m == Move::Climb || m == Move::Door || m == Move::Ride || m == Move::Platform;
}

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

void NavGrid::clear() {
    people_.clear();
    cols_.clear();
    edges_.clear();
    lines_.clear();
    edge_count_ = 0;
    tries_.clear();
    try_count_ = 0;
    emptied_.clear();
    penalties_.clear();
    if (ready_) set_ready(nullptr);
}

void NavGrid::set_ready(const ReadyMap* m) {
    std::erase_if(cols_, [](const auto& c) { return c.second.made; });
    ready_ = m;
    own_.clear();
    own_steps_.clear();
    own_moves_.clear();
    own_blocks_.clear();
}

bool NavGrid::made(uint64_t column) const { return ready_ && !own_.contains(column) && ready_->column(column); }

void NavGrid::fill(ReadyMap& m) const {
    for (const auto& [k, c] : cols_) {
        ReadyMap::Column out;
        out.key = k;
        for (const auto& [b, t] : c.looked) out.looked.push_back({static_cast<float>(b), static_cast<float>(t)});
        out.floors = c.fits;
        m.add_column(std::move(out));
    }
    for (const auto& [k, list] : edges_) {
        for (const Edge& e : list) m.add_edge(e.a, e.b, e.kind, e.clear);
    }
    for (const auto& [k, list] : tries_) {
        for (const Try& t : list) m.add_try(t);
    }
    for (const auto& [k, v] : facts_) m.add_fact(k, v);
}

// Answers from the made map what it knows, where nothing near has changed; the rest goes to the game.
class Recall final : public WorldOracle {
public:
    Recall(const NavGrid& g, WorldOracle& o) : g_(g), o_(o) {}
    std::vector<Floor> floors(double x, double y, double top, double bottom) override {
        const double mid = (top + bottom) / 2;
        const float v = ask(Fact::Floor, {x, y, top}, {x, y, bottom}, 0, 0, [&] { return o_.floors(x, y, top, bottom).empty() ? 0.0f : 1.0f; });
        // Whoever asks this way only wants to know if there's any (column() asks live()).
        return v > 0 ? std::vector<Floor>{{mid}} : std::vector<Floor>{};
    }
    std::optional<double> ground(double x, double y, double top, double bottom) override {
        constexpr float kNone = -1e18f;
        const float v = ask(Fact::Ground, {x, y, top}, {x, y, bottom}, 0, 0, [&] { return static_cast<float>(o_.ground(x, y, top, bottom).value_or(kNone)); });
        return v > kNone / 2 ? std::optional<double>(v) : std::nullopt;
    }
    bool clear(const P3& a, const P3& b) override {
        return ask(Fact::Clear, a, b, 0, 0, [&] { return o_.clear(a, b) ? 1.0f : 0.0f; }) > 0;
    }
    bool sweep(const P3& a, const P3& b, double r, double h) override {
        return ask(Fact::Sweep, a, b, r, h, [&] { return o_.sweep(a, b, r, h) ? 1.0f : 0.0f; }) > 0;
    }
    bool climbable(const P3& a, const P3& b) override {
        return ask(Fact::Climbable, a, b, 0, 0, [&] { return o_.climbable(a, b) ? 1.0f : 0.0f; }) > 0;
    }
    bool out_of_time() override { return o_.out_of_time(); }
    void too_narrow(const P3& a, const P3& b) override { o_.too_narrow(a, b); }
    double crouch_half_height(const P3& feet) override { return o_.crouch_half_height(feet); }
    WorldOracle& live() override { return o_.live(); }

private:
    bool changed(const P3& p) const {
        const uint64_t c = g_.column_at(p);
        return g_.own_moves_.contains(c) || g_.own_steps_.contains(c);
    }
    template <class Fn>
    float ask(Fact kind, const P3& a, const P3& b, double r, double h, Fn game) {
        const uint64_t k = fact_key(kind, a, b, r, h);
        if (g_.ready_ && !changed(a) && !changed(b)) {
            if (const float* v = g_.ready_->fact(k)) return *v;
        }
        if (!g_.noting_facts_) return game();
        const auto [it, fresh] = g_.facts_.try_emplace(k, 0.0f);
        if (fresh) it->second = game();
        return it->second;
    }
    const NavGrid& g_;
    WorldOracle& o_;
};

// The columns whose steps, and whose jumps and climbs, may have met something standing in `columns`: a step
// starts next to what it met; a jump or a climb up to some 5 m off.
static void moves_near(const std::vector<uint64_t>& columns, std::unordered_set<uint64_t>& steps, std::unordered_set<uint64_t>& moves) {
    constexpr int kStep = 2, kFar = 10;
    for (uint64_t c : columns) {
        const int cx = static_cast<int32_t>(c >> 32), cy = static_cast<int32_t>(c & 0xFFFFFFFF);
        for (int x = -kFar; x <= kFar; ++x) {
            for (int y = -kFar; y <= kFar; ++y) {
                (std::abs(x) <= kStep && std::abs(y) <= kStep ? steps : moves).insert(column_key(cx + x, cy + y));
            }
        }
    }
}

// Jumps at the limit look at ground up to some 10 m from where they start: the run-up behind, the flight, what's run on
// over. By blocks of that size: a try goes if its block or one next to it holds a changed column.
constexpr int kTryBlock = 20;
static uint64_t try_block(uint64_t column, int dx = 0, int dy = 0) {
    const auto down = [](int v) { return v >= 0 ? v / kTryBlock : -((-v + kTryBlock - 1) / kTryBlock); };
    return column_key(down(static_cast<int32_t>(column >> 32)) + dx, down(static_cast<int32_t>(column & 0xFFFFFFFF)) + dy);
}
static std::unordered_set<uint64_t> blocks_round(const std::vector<uint64_t>& columns) {
    std::unordered_set<uint64_t> held, out;
    for (uint64_t c : columns) {
        if (!held.insert(try_block(c)).second) continue;
        for (int x = -1; x <= 1; ++x) {
            for (int y = -1; y <= 1; ++y) out.insert(try_block(c, x, y));
        }
    }
    return out;
}

void NavGrid::forget_tries(const std::vector<uint64_t>& columns) {
    if (tries_.empty() || columns.empty()) return;
    const auto blocks = blocks_round(columns);
    std::erase_if(tries_, [&](const auto& t) {
        if (!blocks.contains(try_block(t.first))) return false;
        try_count_ -= t.second.size();
        return true;
    });
}

const NavGrid::Try* NavGrid::tried(uint64_t a, uint64_t b, bool pillar) const {
    const uint64_t column = key_column(a);
    if (const auto it = tries_.find(column); it != tries_.end()) {
        for (const Try& t : it->second) {
            if (t.a == a && t.b == b && t.pillar == pillar) return &t;
        }
    }
    if (own_blocks_.contains(try_block(column))) return nullptr;
    if (base_) return base_->tried(a, b, pillar);
    return ready_ && ready_->same_speed(s_.limits) ? ready_->tried(a, b, pillar) : nullptr;  // jumps go by the speed
}

void NavGrid::set_tried(const Try& t) {
    if (try_count_ > 300000 && !all_tries_) {
        tries_.clear();
        try_count_ = 0;
    }
    tries_[key_column(t.a)].push_back(t);
    ++try_count_;
}

void NavGrid::over(const NavGrid& base, const std::vector<uint64_t>& columns) {
    *this = NavGrid(base.s_);
    base_ = &base;
    links_ = base.links_;
    penalties_ = base.penalties_;
    away_ = base.away_;
    exits_ = base.exits_;
    trail_ = base.trail_;
    people_ = base.people_;
    own_.insert(columns.begin(), columns.end());
    moves_near(columns, own_steps_, own_moves_);
    own_blocks_ = blocks_round(columns);
}

const NavGrid::Column* NavGrid::find_column(uint64_t key) const {
    if (const auto it = cols_.find(key); it != cols_.end()) return &it->second;
    if (own_.contains(key)) return nullptr;
    if (base_) return base_->find_column(key);
    const ReadyMap::Column* c = ready_ ? ready_->column(key) : nullptr;
    if (!c) return nullptr;
    Column& mine = cols_[key];
    mine.made = true;
    mine.fits = c->floors;
    for (const Floor& f : c->floors) mine.floors.push_back(f.z);
    for (const auto& [b, t] : c->looked) mine.looked.push_back({b, t});
    return &mine;
}

std::string NavGrid::raw() const {
    std::string out;
    const auto put = [&](auto v) { out.append(reinterpret_cast<const char*>(&v), sizeof v); };
    put(static_cast<uint32_t>(std::count_if(cols_.begin(), cols_.end(), [](const auto& c) { return !c.second.made; })));
    put(static_cast<uint32_t>(edge_count_));
    for (const auto& [k, c] : cols_) {
        if (c.made) continue;
        put(static_cast<int32_t>(k >> 32));
        put(static_cast<int32_t>(k & 0xFFFFFFFF));
        put(static_cast<uint16_t>(c.looked.size()));
        put(static_cast<uint16_t>(c.fits.size()));
        for (const auto& [b, t] : c.looked) put(static_cast<float>(b)), put(static_cast<float>(t));
        for (const Floor& f : c.fits) put(static_cast<float>(f.z)), put(static_cast<float>(f.dx)), put(static_cast<float>(f.dy));
    }
    for (const auto& [k, list] : edges_) {
        for (const Edge& e : list) put(e.a), put(e.b), put(e.kind), put(static_cast<uint8_t>(e.clear));
    }
    return out;
}

void NavGrid::add_trail(const P3& a, const P3& b) {
    auto add = [&](const P3& from, const P3& to) {
        auto& steps = trail_[column_key(cell_of(from.x), cell_of(from.y))];
        for (Trod& t : steps) {
            if (cell_of(t.next.x) == cell_of(to.x) && cell_of(t.next.y) == cell_of(to.y) && std::fabs(t.at.z - from.z) < s_.limits.step_height) {
                t = {from, to};
                return;
            }
        }
        steps.push_back({from, to});
    };
    if (cell_of(a.x) == cell_of(b.x) && cell_of(a.y) == cell_of(b.y)) return;
    add(a, b);
    add(b, a);
}

void NavGrid::forget_trail_near(const P3& p, double radius) {
    for (auto it = trail_.begin(); it != trail_.end();) {
        std::erase_if(it->second, [&](const Trod& t) {
            return std::fabs(t.at.z - p.z) < 250 && std::min(flat_distance(t.at, p), flat_distance(t.next, p)) < radius;
        });
        it = it->second.empty() ? trail_.erase(it) : std::next(it);
    }
}

const std::vector<NavGrid::Trod>* NavGrid::trail_at(int ix, int iy) const {
    const auto it = trail_.find(column_key(ix, iy));
    return it == trail_.end() ? nullptr : &it->second;
}

void NavGrid::forget_empty() {
    std::erase_if(cols_, [&](const auto& c) {
        if (!c.second.floors.empty() || c.second.made) return false;
        emptied_.insert(c.first);
        return true;
    });
}

int NavGrid::cell_of(double v) const { return static_cast<int>(std::floor(v / s_.cell)); }
double NavGrid::centre(int i) const { return (i + 0.5) * s_.cell; }

bool straight_way(WorldOracle& o, const MoveLimits& l, const P3& from, const P3& to) {
    const double len = flat_distance(from, to);
    if (len < 1) return std::fabs(from.z - to.z) <= l.step_height;
    const int n = std::max(1, static_cast<int>(std::ceil(len / 25)));
    const double r = l.capsule_radius * 0.9;
    const double crouched = std::max(o.crouch_half_height(from), o.crouch_half_height(to));
    const auto [lift, half] = body_check(l, crouched, r);
    P3 at = from, swept = from;
    for (int i = 1; i <= n; ++i) {
        const double t = static_cast<double>(i) / n;
        const double x = from.x + (to.x - from.x) * t, y = from.y + (to.y - from.y) * t;
        const auto z = o.ground(x, y, at.z + l.step_height, at.z - l.step_height);
        if (!z) return false;
        at = {x, y, *z};
        if (i % 2 && i < n) continue;
        if (!o.sweep({swept.x, swept.y, swept.z + lift}, {at.x, at.y, at.z + lift}, r, half)) return false;
        swept = at;
    }
    return std::fabs(at.z - to.z) <= l.step_height + 15;
}

std::optional<size_t> rejoin_at(const std::vector<Waypoint>& route, size_t next, const P3& feet, double ahead, double beyond) {
    if (next == 0 || next >= route.size()) return std::nullopt;
    double left = 0;
    for (size_t k = next + 1; k < route.size(); ++k) left += flat_distance(route[k - 1].pos, route[k].pos);
    double d = flat_distance(feet, route[next].pos);
    for (size_t k = next; k < route.size() && left >= beyond; ++k) {
        if (d >= ahead && route[k].move == Move::Walk) return k;
        if (k + 1 >= route.size()) break;
        const double leg = flat_distance(route[k].pos, route[k + 1].pos);
        d += leg;
        left -= leg;
    }
    return std::nullopt;
}

double run_off(const std::vector<Waypoint>& route, size_t i, const MoveLimits& l, double cell) {
    if (i == 0 || i >= route.size() || route[i].move != Move::Drop) return 0;
    const P3 edge = route[i - 1].pos;
    const double dx = route[i].pos.x - edge.x, dy = route[i].pos.y - edge.y;
    double fall = std::max(route[i].drop, edge.z - route[i].pos.z);
    for (size_t k = i + 1; k < route.size(); ++k) {
        if (route[k].move == Move::Walk) continue;
        if (route[k].move != Move::Drop) break;
        // The next edge, as far off as the run carries in the time it takes to fall there. The floor's edge is
        // up to a column past the last mapped place on it, and the body leaves it with its middle.
        const P3& next = route[k - 1].pos;
        const double nx = next.x - edge.x, ny = next.y - edge.y, away = std::hypot(nx, ny);
        const double carried = l.run_speed * std::sqrt(2 * fall / std::max(100.0, l.gravity)) + l.capsule_radius + cell;
        if (away > carried || (away > cell && dx * nx + dy * ny < 0.5 * away * std::hypot(dx, dy))) break;
        fall = edge.z - route[k].pos.z;
    }
    return fall;
}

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

bool milestone(const std::vector<Waypoint>& w, size_t i) {
    if (i == 0 || i + 1 >= w.size()) return false;
    if (w[i].move != Move::Walk) return true;
    if (w[i + 1].move != Move::Walk) return false;  // a take-off: guide says the move there
    constexpr double kReach = 300;
    // The place kReach along the walk from here, one way or the other, or where the walk ends.
    const auto along = [&](int step) {
        P3 p = w[i].pos;
        double left = kReach;
        for (size_t k = i;;) {
            if (step > 0 ? k + 1 >= w.size() || w[k + 1].move != Move::Walk : k == 0 || w[k].move != Move::Walk) return p;
            k = step > 0 ? k + 1 : k - 1;
            const P3& q = w[k].pos;
            const double d = flat_distance(p, q);
            if (d >= left) return P3{p.x + (q.x - p.x) * left / d, p.y + (q.y - p.y) * left / d, q.z};
            left -= d;
            p = q;
        }
    };
    const P3 a = along(-1), &b = w[i].pos, c = along(1);
    const double in = flat_distance(a, b), out = flat_distance(b, c);
    if (in < 50 || out < 50) return false;
    return ((b.x - a.x) * (c.x - b.x) + (b.y - a.y) * (c.y - b.y)) / (in * out) < 0.7;
}

std::optional<Blocked> blocked_by(const std::vector<Waypoint>& w, const std::vector<Block>& blocks, double radius, double height, double step,
                                  double back) {
    constexpr double kEvery = 20;
    for (size_t i = 1; i < w.size(); ++i) {
        const P3 &a = w[i - 1].pos, &b = w[i].pos;
        const int n = std::max(1, static_cast<int>(std::ceil(flat_distance(a, b) / kEvery)));
        for (int k = 0; k <= n; ++k) {
            const double t = static_cast<double>(k) / n;
            const P3 p{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
            std::optional<size_t> hit;
            double nearest = radius;
            for (size_t j = 0; j < blocks.size(); ++j) {
                const Block& q = blocks[j];
                if (p.z + height < q.centre.z - q.extent.z || p.z + step > q.centre.z + q.extent.z) continue;
                const double d = std::hypot(std::max(0.0, std::fabs(p.x - q.centre.x) - q.extent.x), std::max(0.0, std::fabs(p.y - q.centre.y) - q.extent.y));
                if (d < nearest) nearest = d, hit = j;
            }
            if (!hit) continue;
            // Back along the route, to where the player stands before it.
            P3 end = p;
            size_t leg = i;
            for (double left = back; leg > 0; --leg) {
                const P3& from = w[leg - 1].pos;
                const double d = flat_distance(from, end);
                if (w[leg].move == Move::Walk && d >= left) {
                    const double u = d > 0 ? left / d : 0;
                    end = {end.x + (from.x - end.x) * u, end.y + (from.y - end.y) * u, end.z + (from.z - end.z) * u};
                    break;
                }
                if (w[leg].move == Move::Walk) left -= d;
                else left = 0;
                end = from;
            }
            Blocked out{*hit, p, {w.begin(), w.begin() + static_cast<std::ptrdiff_t>(std::max<size_t>(leg, 1))}};
            out.route.push_back({end});
            return out;
        }
    }
    return std::nullopt;
}

bool walk_reached(const P3& feet, const std::vector<Waypoint>& w, size_t i, double tight) {
    const P3& t = w[i].pos;
    if (std::fabs(feet.z - t.z) >= 150) return false;
    const double d = flat_distance(feet, t);
    const bool strips = w[i].corner == Waypoint::Corner::Strips && i > 0;
    if (strips) tight = std::max(tight, 20.0);
    if (!strips && !tight_corner(w, i)) return d < 75 || (i + 1 < w.size() && on_next_leg(feet, t, w[i + 1].pos));
    if (d < tight) return true;
    const P3& a = w[i - 1].pos;
    const double lx = t.x - a.x, ly = t.y - a.y, len = std::max(1.0, std::hypot(lx, ly));
    const double past = ((feet.x - t.x) * lx + (feet.y - t.y) * ly) / len;
    const double side = std::fabs((feet.x - t.x) * ly - (feet.y - t.y) * lx) / len;
    return past >= 0 && d < 100 && side < tight;
}

bool climbed(const P3& feet, const P3& from, const P3& to, double step) {
    const double up = to.z - from.z;
    return up <= step || feet.z > from.z + up / 2;
}

double approach_off(const P3& feet, const std::vector<Waypoint>& w, size_t next, size_t jump) {
    if (next < 1 || jump <= next || jump >= w.size()) return 0;
    const P3 &at = w[jump - 1].pos, &to = w[jump].pos;
    P3 from = at;
    double left = 200;
    for (size_t k = jump - 1; left > 0; --k) {
        const P3& back = k > next ? w[k - 1].pos : feet;
        const double d = flat_distance(from, back), t = d > left ? left / d : 1;
        from = {from.x + (back.x - from.x) * t, from.y + (back.y - from.y) * t, from.z};
        left -= d;
        if (k == next) break;
    }
    if (flat_distance(from, at) < 60) return 0;
    const double in = std::atan2(at.y - from.y, at.x - from.x), out = std::atan2(to.y - at.y, to.x - at.x);
    return std::fabs(std::remainder(out - in, 2 * std::numbers::pi)) * 180 / std::numbers::pi;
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
    std::vector<uint64_t> gone;
    const int r = static_cast<int>(std::ceil(radius / s_.cell));
    const int cx = cell_of(p.x), cy = cell_of(p.y);
    for (int x = cx - r; x <= cx + r; ++x) {
        for (int y = cy - r; y <= cy + r; ++y) gone.push_back(column_key(x, y));
    }
    forget_columns(gone);
}

uint64_t NavGrid::column_at(const P3& p) const { return column_key(cell_of(p.x), cell_of(p.y)); }

P3 NavGrid::column_centre(uint64_t c) const {
    return {centre(static_cast<int32_t>(c >> 32)), centre(static_cast<int32_t>(c & 0xFFFFFFFF)), 0};
}

void NavGrid::forget_columns(const std::vector<uint64_t>& columns) {
    std::unordered_set<uint64_t> near, far;
    for (uint64_t c : columns) cols_.erase(c);
    forget_tries(columns);
    moves_near(columns, near, far);
    for (uint64_t c : near) {
        const auto it = edges_.find(c);
        if (it == edges_.end()) continue;
        edge_count_ -= it->second.size();
        edges_.erase(it);
    }
    for (uint64_t c : far) {
        const auto it = edges_.find(c);
        if (it != edges_.end()) edge_count_ -= std::erase_if(it->second, [](const Edge& e) { return e.kind != kEdgeWalk; });
    }
    if (ready_) {
        own_.insert(columns.begin(), columns.end());
        own_steps_.merge(near);
        own_moves_.merge(far);
        own_blocks_.merge(blocks_round(columns));
    }
    lines_.clear();
}

void NavGrid::penalize(const P3& p, double radius, double cost) {
    if (penalties_.size() >= 32) penalties_.erase(penalties_.begin());
    penalties_.push_back({p, radius, cost});
}

double NavGrid::penalty_at(const P3& p) const {
    double total = 0;
    for (const auto& q : penalties_) {
        if (flat_distance(p, q.p) <= q.radius && std::fabs(p.z - q.p.z) < 200) total += q.cost;
    }
    if (person_at(p)) total += kPersonCost;
    if (away_.radius > 0 && flat_distance(p, away_.p) <= away_.radius && std::fabs(p.z - away_.p.z) < 400) total += kPersonCost;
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
    const uint64_t key = column_key(ix, iy);
    if (ready_) find_column(key);
    auto [it, fresh] = cols_.try_emplace(key);
    Column& c = it->second;
    if (fresh && base_ && !own_.contains(key)) {
        if (const Column* known = base_->find_column(key)) {
            c = *known;
            fresh = false;
        }
    }
    auto add = [&](double t, double b) {
        for (const Floor& f : o.live().floors(centre(ix), centre(iy), t, b)) {
            if (std::none_of(c.floors.begin(), c.floors.end(), [&](double g) { return std::fabs(g - f.z) < 5; })) {
                c.floors.push_back(f.z);
                c.fits.push_back(f);
            }
        }
    };
    if (fresh) {
        c.looked.push_back({bottom, top});
        add(top, bottom);
        // It has loaded since: a jump that found nothing to land or run on over there may work now.
        if (emptied_.erase(it->first) && !c.floors.empty()) forget_tries({it->first});
        return c.floors;
    }
    for (const auto& [b, t] : c.looked) {
        if (top <= t + 1 && bottom >= b - 1) return c.floors;
    }
    // Needed at another height: sample what's missing, from the top down, and note the whole as one. A tower is
    // looked at far apart in one column: what lies between stays unknown until it's asked for.
    double low = bottom, high = top, from = top;
    for (auto it2 = c.looked.rbegin(); it2 != c.looked.rend(); ++it2) {
        const auto [b, t] = *it2;
        if (b > top || t < bottom) continue;
        if (from > t + 1) add(from, t);
        from = std::min(from, b);
        low = std::min(low, b);
        high = std::max(high, t);
    }
    if (from > bottom + 1) add(from, bottom);
    std::erase_if(c.looked, [&](const auto& l) { return l.first >= low && l.second <= high; });
    c.looked.insert(std::upper_bound(c.looked.begin(), c.looked.end(), std::pair{low, high}), {low, high});
    return c.floors;
}

const std::vector<double>* NavGrid::cached_column(int ix, int iy) const {
    const Column* c = find_column(column_key(ix, iy));
    return c ? &c->floors : nullptr;
}

P3 NavGrid::stand_at(int ix, int iy, double z) const {
    P3 p{centre(ix), centre(iy), z};
    const Column* c = find_column(column_key(ix, iy));
    if (!c) return p;
    for (const Floor& f : c->fits) {
        if (std::fabs(f.z - z) < 5) {
            p.x += f.dx;
            p.y += f.dy;
            break;
        }
    }
    return p;
}

int NavGrid::edge(uint64_t a, uint64_t b, uint8_t kind) const {
    const auto& from = kind == kEdgeLine ? lines_ : edges_;
    const uint64_t column = key_column(a);
    if (const auto it = from.find(column); it != from.end()) {
        for (const Edge& e : it->second) {
            if (e.b == b && e.a == a && e.kind == kind) return e.clear ? 1 : 0;
        }
    }
    // Not the long straight legs: they may pass anywhere.
    if ((!base_ && !ready_) || kind == kEdgeLine || own_steps_.contains(column) || (kind != kEdgeWalk && own_moves_.contains(column))) return -1;
    return base_ ? base_->edge(a, b, kind) : ready_->edge(a, b, kind);
}

// Not all of them: that was done at 600,000, which the search and the survey fill together in a big level. A route
// planned again in 1 s took 27 s from then on, and guide said it had none (Yellow Harvest, 2026-12-28).
void NavGrid::drop_far_edges() {
    std::vector<std::pair<double, uint64_t>> by_distance;
    by_distance.reserve(edges_.size());
    for (const auto& [c, list] : edges_) by_distance.push_back({flat_distance(column_centre(c), home_), c});
    std::sort(by_distance.begin(), by_distance.end(), std::greater<>());
    for (const auto& [d, c] : by_distance) {
        if (edge_count_ <= s_.max_edges / 2) break;
        const auto it = edges_.find(c);
        edge_count_ -= it->second.size();
        edges_.erase(it);
    }
}

void NavGrid::set_edge(uint64_t a, uint64_t b, uint8_t kind, bool clear) {
    if (kind == kEdgeLine) {
        if (lines_.size() > 20000) lines_.clear();
        lines_[key_column(a)].push_back({a, b, kind, clear});
        return;
    }
    if (edge_count_ > s_.max_edges) drop_far_edges();
    edges_[key_column(a)].push_back({a, b, kind, clear});
    ++edge_count_;
}

// ---- Planner ----

P3 Planner::pos(const Node& n) const { return {grid_->centre(n.ix), grid_->centre(n.iy), n.z}; }

// Weighted A*: the straight-line estimate counts 1.3 times, so the search heads for the target
// instead of widening evenly round the player, at the price of routes up to 30% longer than the
// shortest in the worst case (in practice a few percent). Most of a search's time is the traces
// that map new ground, and each expansion costs some, so fewer expansions is faster.
constexpr double kHeuristicWeight = 1.3;
double Planner::h(const Node& n) const { return req_.survey ? 0 : kHeuristicWeight * flat_distance(pos(n), req_.goal); }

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

Strip::Strip(const std::vector<P3>& line, double margin) {
    const int span = static_cast<int>(std::ceil(margin / kCell));
    for (size_t i = 0; i < line.size(); ++i) {
        const P3 a = line[i ? i - 1 : 0], b = line[i];
        const int n = std::max(1, static_cast<int>(std::ceil(flat_distance(a, b) / kCell)));
        for (int k = 0; k <= n; ++k) {
            const double t = static_cast<double>(k) / n;
            const int cx = cell(a.x + (b.x - a.x) * t), cy = cell(a.y + (b.y - a.y) * t);
            for (int dx = -span; dx <= span; ++dx) {
                for (int dy = -span; dy <= span; ++dy) {
                    if (dx * dx + dy * dy <= span * span) cells_.insert(key(cx + dx, cy + dy));
                }
            }
        }
    }
}

void Planner::start(NavGrid& grid, const PlanRequest& r) {
    grid_ = &grid;
    grid.set_home(r.start);
    req_ = r;
    status_ = PlanStatus::Searching;
    started_ = false;
    smoothing_ = false;
    nodes_.clear();
    open_.clear();
    expansions_ = 0;
    clipped_ = false;
    resort_.clear();
    resorting_ = false;
    resort_tried_ = 0;
    frontier_ = 0;
    by_column_.clear();
    stepped_.clear();
    raw_.clear();
    route_.clear();
    exits_.clear();
    const auto& L = grid.settings().limits;
    for (const auto& e : grid.exits()) {
        // Feet from a body's height under the box to its top touch it.
        auto grown = [&](double by, double up) {
            CrouchZone z = e;
            z.centre.z -= L.capsule_half_height;
            z.extent = {e.extent.x + by, e.extent.y + by, e.extent.z + L.capsule_half_height + up};
            return z;
        };
        if (!r.survey && inside(grown(L.capsule_radius, r.goal_height), r.goal)) continue;  // the target
        CrouchZone z = grown(L.capsule_radius + 30, 0);  // room for a walk that isn't exact
        if (inside(z, r.start)) z = grown(0, 0);
        if (inside(z, r.start)) continue;  // stood in it, and still here
        exits_.push_back(z);
    }
}

int Planner::exit_at(const P3& feet) const {
    for (size_t i = 0; i < exits_.size(); ++i) {
        if (inside(exits_[i], feet)) return static_cast<int>(i);
    }
    return -1;
}

// The floor the player stands on, in their own column. The column's middle can be up to 35 cm from
// the feet, inside a wall or a prop the player stands beside, where no floor fits: then the
// nearest neighbouring column within two cells whose floor is within a step of the feet.
bool Planner::find_start(WorldOracle& o) {
    const auto& s = grid_->settings();
    const int cx = grid_->cell_of(req_.start.x), cy = grid_->cell_of(req_.start.y);
    // The middle of a wide column lies up to 70% of its width from the feet, up or down a slope.
    const double step = s.limits.step_height + (wide() ? s.cell * 0.7 : 0);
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
    if (req_.survey) by_column_[column_key(ix, iy)].push_back(k);
    open_.push_back({h(n), 0, k});
    if (!req_.loose_start) return true;
    constexpr double kChest = 100;
    for (int dx = -2; dx <= 2; ++dx) {
        for (int dy = -2; dy <= 2; ++dy) {
            const double away = std::hypot(dx, dy) * s.cell;
            for (double f : grid_->column(o, cx + dx, cy + dy, req_.start.z)) {
                if (std::fabs(f - req_.start.z) > s.limits.step_height + away) continue;
                Node b;
                b.ix = cx + dx;
                b.iy = cy + dy;
                b.z = f;
                b.g = away;
                const P3 at = pos(b);
                if (!o.clear({req_.start.x, req_.start.y, req_.start.z + kChest}, {at.x, at.y, f + kChest})) continue;
                const uint64_t kb = node_key(b.ix, b.iy, f);
                if (!nodes_.try_emplace(kb, b).second) continue;
                if (req_.survey) by_column_[column_key(b.ix, b.iy)].push_back(kb);
                open_.push_back({b.g + h(b), b.g, kb});
                std::push_heap(open_.begin(), open_.end(), std::greater<>());
            }
        }
    }
    return true;
}

void Planner::give_up() {
    if (started_ && !smoothing_ && status_ == PlanStatus::Searching) open_.clear();
}

void Planner::push(uint64_t from, int ix, int iy, double z, Move m, double cost, double drop, int link, bool over,
                   bool standing, const Link* door, const P3* trod) {
    if (noting_) {
        noting_->works = true;
        noting_->climb = push_climb_;
        noting_->move = m;
        noting_->cost = cost;
        noting_->runup = push_runup_;
        noting_->middle = push_middle_;
    }
    const Node& f = nodes_.at(from);
    Node cand;
    cand.ix = ix;
    cand.iy = iy;
    cand.z = z;
    if (!req_.in_range(pos(cand)) || (req_.strip && !req_.strip->holds(pos(cand)))) {
        clipped_ = true;
        return;
    }
    if (!exits_.empty()) {
        if (req_.survey) {
            const int in = exit_at(pos(f));
            if (in >= 0 && exit_at(pos(cand)) != in) return;
        } else if (exit_at(pos(cand)) >= 0) {
            return;
        }
    }
    const bool shut = door && door->shut;
    const int behind = f.shut >= 0 ? f.shut : shut ? door->id : -1;
    // What's in a survey's way now (people, stuck spots) doesn't make a place further off.
    const double g = f.g + cost + (shut ? kCostShut : 0) + (req_.survey ? 0 : grid_->penalty_at(pos(cand)));
    const uint64_t k = node_key(ix, iy, z);
    auto [it, fresh] = nodes_.try_emplace(k, cand);
    Node& n = it->second;
    if (!fresh && (n.closed || n.g <= g)) return;
    if (fresh && req_.survey) by_column_[column_key(ix, iy)].push_back(k);
    n.g = g;
    n.parent = from;
    n.has_parent = true;
    n.move = m;
    n.drop = drop;
    n.link = link;
    n.over = over;
    n.standing = standing;
    n.climb = push_climb_;
    n.runup = push_runup_;
    n.middle = push_middle_;
    n.shut = behind;
    n.trod = trod != nullptr;
    if (trod) {
        n.x = trod->x;
        n.y = trod->y;
    }
    open_.push_back({g + h(n), g, k});
    std::push_heap(open_.begin(), open_.end(), std::greater<>());
}

bool Planner::follow(WorldOracle& o, const P3& a, const P3& b) {
    const auto& L = grid_->settings().limits;
    const double step = L.step_height;
    const int n = std::max(1, static_cast<int>(std::ceil(flat_distance(a, b) / 45)));
    std::vector<P3> way{a};
    for (int i = 1; i < n; ++i) {
        const double t = static_cast<double>(i) / n;
        const P3 p{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, 0};
        const auto z = o.ground(p.x, p.y, way.back().z + step, way.back().z - step);
        if (!z) return false;
        way.push_back({p.x, p.y, *z});
    }
    if (std::fabs(way.back().z - b.z) > step) return false;
    way.push_back(b);
    // The body: in one go if it's flat enough, otherwise along the ground piece by piece.
    double body = L.capsule_half_height;
    for (const P3& p : {a, b}) {
        if (const double c = o.crouch_half_height(p); c > 0) body = std::min(body, c);
    }
    const double r = L.capsule_radius * 0.9;
    const auto [lift, half] = body_check(L, body < L.capsule_half_height ? body : 0, r);
    const auto fits = [&](P3 p, P3 q) { return o.sweep({p.x, p.y, p.z + lift}, {q.x, q.y, q.z + lift}, r, half); };
    // Starting and ending where the floor check found the body fits, which may be beside the column's centre.
    const P3 sa = grid_->stand_at(grid_->cell_of(a.x), grid_->cell_of(a.y), a.z), sb = grid_->stand_at(grid_->cell_of(b.x), grid_->cell_of(b.y), b.z);
    if (fits(sa, sb)) return true;
    way.front() = sa;
    way.back() = sb;
    for (size_t i = 1; i < way.size(); ++i) {
        if (!fits(way[i - 1], way[i])) {
            o.too_narrow(a, b);
            return false;
        }
    }
    return true;
}

std::optional<double> Planner::walk_to(WorldOracle& o, uint64_t key, const Node& n, int jx, int jy, const std::vector<double>& floors) {
    const P3 a = pos(n);
    P3 b{grid_->centre(jx), grid_->centre(jy), 0};
    const double most = flat_distance(a, b) + grid_->settings().limits.step_height;  // a slope of 45 degrees
    std::vector<double> near;
    for (double f : floors) {
        if (std::fabs(f - n.z) <= most) near.push_back(f);
    }
    std::sort(near.begin(), near.end(), [&](double p, double q) { return std::fabs(p - n.z) < std::fabs(q - n.z); });
    for (double f : near) {
        b.z = f;
        const uint64_t kb = node_key(jx, jy, f);
        int ok = grid_->edge(key, kb, kEdgeWalk);
        if (ok < 0) ok = grid_->edge(kb, key, kEdgeWalk);  // the same ground the other way
        if (ok < 0) {
            ok = follow(o, a, b) ? 1 : 0;
            grid_->set_edge(key, kb, kEdgeWalk, ok == 1);
        }
        if (ok == 1) return f;
    }
    return std::nullopt;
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
        const double r = L.capsule_radius * 0.9;
        const auto [lift, half] = body_check(L, body < L.capsule_half_height ? body : 0, r);
        const P3 sa = grid_->stand_at(grid_->cell_of(a.x), grid_->cell_of(a.y), a.z);
        const P3 sb = grid_->stand_at(grid_->cell_of(b.x), grid_->cell_of(b.y), b.z);
        ok = o.sweep({sa.x, sa.y, a.z + lift}, {sb.x, sb.y, b.z + lift}, r, half);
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
    bool ok = o.clear({b.x, b.y, a.z + knee}, {b.x, b.y, land_z + L.step_height}) &&
                    o.clear({a.x, a.y, a.z + knee}, {b.x, b.y, b.z + knee}) &&
                    o.clear({a.x, a.y, a.z + chest}, {b.x, b.y, b.z + chest});
    if (ok && !o.sweep({a.x, a.y, a.z + hh + kLift}, {b.x, b.y, b.z + hh + kLift}, L.capsule_radius * 0.9, hh)) {
        // Or from where floors() stands it: a step up, and aside where it fits. On rubble beside a pillar it scraped both, so
        // the map led out of a ruined house and never in, and cut Spring Meadows in two (2026-12-29).
        const double r = L.capsule_radius * 0.9;
        const auto [lift, half] = body_check(L, 0, r);
        const P3 sa = grid_->stand_at(grid_->cell_of(a.x), grid_->cell_of(a.y), a.z);
        const P3 sb = grid_->stand_at(grid_->cell_of(b.x), grid_->cell_of(b.y), land_z);
        ok = o.sweep({sa.x, sa.y, a.z + lift}, {sb.x, sb.y, a.z + lift}, r, half);
    }
    // A long way down, the body has to fit too: a line slips through a seam between two floor pieces, and showed a 61 m
    // drop in the middle of the Glaise's arena (2026-12-28). From 4 m, not 30: a crack along an invisible wall led 27 m
    // down onto the sea bed of Stone Wave Cliffs (2026-12-29).
    if (ok && a.z - land_z > grid_->settings().max_jump_drop) {
        ok = o.sweep({b.x, b.y, a.z + hh + kLift}, {b.x, b.y, land_z + hh + kLift}, L.capsule_radius * 0.9, hh);
    }
    grid_->set_edge(ka, kb, kEdgeDrop, ok);
    return ok;
}

// Off an edge whose rim is too steep or narrow to stand on, with open air past it: walked off, the body slides or falls
// clear of it. The shaft down to the Chromatic Orphelins in Yellow Harvest begins 1 to 3 m out from the last floor, and
// the next column alone showed nothing to land on (2026-12-28).
void Planner::try_lip(WorldOracle& o, uint64_t key, const Node& n, int dx, int dy) {
    const auto& s = grid_->settings();
    const auto& L = s.limits;
    const P3 a = pos(n);
    const double step = s.cell * ((dx && dy) ? kSqrt2 : 1.0), hh = L.capsule_half_height, knee = L.step_height + 10;
    constexpr double kLift = 15;
    const double r = L.capsule_radius * 0.9;
    for (int k = 2; k * step <= s.max_lip; ++k) {
        const int jx = n.ix + dx * k, jy = n.iy + dy * k;
        const P3 b{grid_->centre(jx), grid_->centre(jy), n.z};
        if (!o.clear({a.x, a.y, n.z + knee}, {b.x, b.y, n.z + knee})) return;  // a wall: nothing further out either
        const auto land = o.ground(b.x, b.y, n.z + knee, n.z - s.max_drop_look);
        if (!land) continue;
        const double drop = n.z - *land;
        if (drop <= L.step_height) return;  // ground again: walked or jumped to
        if (drop <= s.max_jump_drop || classify_drop(L, drop, s.ledge_min_drop) == Drop::Reset) continue;
        const std::vector<double> fl = grid_->column(o, jx, jy, *land);
        const auto f = std::find_if(fl.begin(), fl.end(), [&](double z) { return std::fabs(z - *land) < 10; });
        if (f == fl.end()) continue;
        const uint64_t kb = node_key(jx, jy, *f);
        int ok = grid_->edge(key, kb, kEdgeDrop);
        if (ok < 0) {
            const double up = hh + kLift;
            ok = o.sweep({a.x, a.y, n.z + up}, {b.x, b.y, n.z + up}, r, hh) && o.sweep({b.x, b.y, n.z + up}, {b.x, b.y, *f + up}, r, hh) ? 1 : 0;
            grid_->set_edge(key, kb, kEdgeDrop, ok == 1);
        }
        if (ok != 1) continue;
        push(key, jx, jy, *f, Move::Drop, k * step + kCostDrop + drop * kCostDropPerCm, drop, -1);
        return;
    }
}

bool Planner::arc_ok(WorldOracle& o, const P3& a, const P3& b, uint64_t ka, uint64_t kb, uint8_t kind) {
    if (kind == 0) kind = kEdgeJump;
    const int cached = grid_->edge(ka, kb, kind);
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
    grid_->set_edge(ka, kb, kind, ok);
    return ok;
}

// Across a gap onto a ledge higher than a jump rises: the game's mantle grabs it in the air, if its
// top is climbable, while the feet are between air_mantle_min and air_mantle_max below it. The pillars
// by Flying Waters' second climbing wall: a ledge 1.4 m up, 1.5 m across a pit (2026-12-20).
// `far`: where the ledge ends, for one that a jump landing on it was found to run off.
void Planner::jump_climb(WorldOracle& o, uint64_t key, const Node& n, int dx, int dy, int k, double ledge, double far) {
    const auto& s = grid_->settings();
    const auto& L = s.limits;
    if (L.air_mantle_max <= 0) return;
    const double unit = s.cell * ((dx && dy) ? kSqrt2 : 1.0);
    const double edge = (k - 0.5) * unit;           // the ledge's edge, about, from the take-off cell's centre
    // The jump starts at the take-off edge (half a cell on), and the hands grab once the body's front is at the face.
    const double need = edge - unit * 0.5 - L.capsule_radius;
    const double low = ledge - L.air_mantle_max - n.z;  // the lowest the feet may be when they get there
    Move m = Move::Jump;
    double runup = 0, speed = 0;
    bool standing = false;
    // Whether a jump gets across with the feet at `up` when it's there, and which.
    auto reaches = [&](double up) {
        const auto stand = stand_jump_reach(L, up);
        m = Move::Jump;
        runup = 0;
        standing = stand && *stand >= need;
        if (standing) return true;
        const auto rj = running_jump(o, n, dx, dy, need, up);
        if (!rj) return false;
        m = rj->move;
        runup = rj->runup;
        speed = rj->speed;
        return true;
    };
    if (!reaches(low)) return;
    if (far < 1e17) {
        auto carry = [&](double up) {
            const auto t = jump_time(L, up);
            return standing ? stand_jump_carry(L, up).value_or(0) : t ? speed * *t : 0.0;
        };
        // Grabbed, the hands stop the body; with the feet less than air_mantle_min below, it lands on top.
        const double stop = stop_distance(L, standing ? L.run_speed : speed) + (standing ? 20 : 40);
        if (carry(ledge - L.air_mantle_min - n.z) >= need && carry(ledge - n.z) + stop > far) return;
    }
    const int jx = n.ix + dx * k, jy = n.iy + dy * k;
    const double bx = grid_->centre(jx), by = grid_->centre(jy);
    if (!o.climbable({bx, by, ledge + 40}, {bx, by, ledge - 20})) {
        return;
    }
    const P3 a = pos(n);
    const double ux = dx / std::hypot(double(dx), double(dy)), uy = dy / std::hypot(double(dx), double(dy));
    // The flight up to the ledge's face, the body short of it; then room on top.
    const double reach = edge - L.capsule_radius - s.cell * 0.5;  // the face may be anywhere in the half cell before the edge
    P3 face{a.x + ux * reach, a.y + uy * reach, n.z + std::max(0.0, low)};
    const uint64_t kb = node_key(jx, jy, ledge);
    if (!arc_ok(o, a, face, key, kb)) {
        if (!tight_) return;
        // The hands grab as soon as the body gets there, not at the last moment: with something at the ledge's
        // foot (a take-off that slopes up, an accordion wider below), a jump that gets there higher up still
        // clears it (Gestral Beach's tower, 2026-12-24).
        bool clear = false;
        const double high = std::min(ledge - L.air_mantle_min - n.z, jump_apex(L) - 10);
        uint8_t kind = kEdgeGrab;
        for (double up = std::max(0.0, low) + 30; up <= high && !clear; up += 30, ++kind) {
            if (!reaches(up)) return;
            face.z = n.z + up;
            clear = arc_ok(o, a, face, key, kb, kind);
        }
        if (!clear) return;
    }
    const double over = ledge + L.step_height + 10;
    if (!o.clear({face.x, face.y, over}, {bx, by, over})) return;
    push_climb_ = true;
    push_runup_ = runup;
    push(key, jx, jy, ledge, m, std::hypot(edge, ledge - n.z) + (m == Move::Jump ? kCostJump : kCostSprintJump) + kCostMantle, 0, -1, false, standing);
    push_climb_ = false;
    push_runup_ = 0;
}

// Nothing left to search: jumps at the limit of what the game allows, from everywhere the search has been.
// A route looks from the places nearest its goal; a survey from many more, or what lies past
// such a jump would count as out of reach. That adds about a third to a big level's survey (Flying Waters).
bool Planner::last_resort() const {
    if (resort_.empty() || req_.ground_only || req_.strip || expansions_ > req_.max_expansions) return false;
    return resort_tried_ < (req_.last_resorts ? req_.last_resorts : req_.survey ? kLastResortSurvey : kLastResortMax);
}

// Jumps no margin is left on, caught by the hands: a full sprint off the edge, and the game's mantle grabs the
// far edge while the feet are up to air_mantle_max below it and the face is within air_mantle_reach of the
// body's middle. Straight at the landing, whatever the angle: the other jumps go in eight directions, and these
// gaps are too long to be off by any. Gestral Beach's Wipeout has two: beams 4.3 m apart and half a metre out
// of line, and bridges 5.7 m apart 28 degrees off the grid (2026-12-24).
void Planner::limit_jumps(WorldOracle& o, uint64_t key) {
    const Node n = nodes_.at(key);  // a copy: push() may rehash
    const auto& s = grid_->settings();
    const auto& L = s.limits;
    if (!L.can_jump || L.air_mantle_max <= 0 || L.air_mantle_reach <= 0) return;
    auto level = [&](int ix, int iy) {
        const auto& fl = grid_->column(o, ix, iy, n.z);
        return std::any_of(fl.begin(), fl.end(), [&](double f) { return std::fabs(f - n.z) <= L.step_height; });
    };
    if (std::all_of(std::begin(kDirs), std::end(kDirs), [&](const auto& d) { return level(n.ix + d[0], n.iy + d[1]); })) return;  // no edge
    ++resort_tried_;
    // Cells by distance, as far as the longest flight and the arms go.
    const auto t = jump_time(L, -L.air_mantle_max);
    if (!t) return;
    const int span = static_cast<int>((L.sprint_speed * *t + L.air_mantle_reach) / s.cell) + 1;
    if (span != ring_span_) {
        ring_span_ = span;
        ring_.clear();
        for (int x = -span; x <= span; ++x) {
            for (int y = -span; y <= span; ++y) {
                if (const int q = x * x + y * y; q > 2 && q <= span * span) ring_.push_back({x, y});
            }
        }
        std::sort(ring_.begin(), ring_.end(), [](auto a, auto b) { return a.first * a.first + a.second * a.second < b.first * b.first + b.second * b.second; });
    }
    const P3 a = pos(n);
    int tries = 0;
    for (const auto& [x, y] : ring_) {
        const int jx = n.ix + x, jy = n.iy + y;
        double land = -1e18;
        for (double f : grid_->column(o, jx, jy, n.z)) {
            if (f <= n.z + climb_max(L) && f >= n.z - s.max_jump_drop) land = std::max(land, f);
        }
        if (land < -1e17) continue;
        if (const auto it = nodes_.find(node_key(jx, jy, land)); it != nodes_.end() && it->second.closed) continue;  // been there
        const double len = std::hypot(double(x), double(y));
        // Over the edge that way, not along the ground.
        if (level(grid_->cell_of(a.x + x / len * s.cell), grid_->cell_of(a.y + y / len * s.cell))) continue;
        if (try_once(o, key, n, a, jx, jy, land, false) || ++tries >= 4) return;
    }
}

bool Planner::try_once(WorldOracle& o, uint64_t key, const Node& n, const P3& a, int jx, int jy, double land, bool pillar) {
    const uint64_t kb = node_key(jx, jy, land);
    if (const auto* known = grid_->tried(key, kb, pillar)) {
        if (!known->works) return false;
        const NavGrid::Try t = *known;
        push_climb_ = t.climb;
        push_runup_ = t.runup;
        push_middle_ = t.middle;
        push(key, jx, jy, land, t.move, t.cost, 0, -1);
        push_climb_ = false;
        push_runup_ = push_middle_ = 0;
        return true;
    }
    NavGrid::Try t{key, kb, pillar, false};
    felt_.clear();
    noting_ = &t;
    const bool works = pillar ? hop(o, key, n, a, jx, jy, land, kCostPillar) : limit_jump(o, key, n, a, jx, jy, land);
    noting_ = nullptr;
    grid_->set_tried(t);
    return works;
}

bool Planner::floor_along(WorldOracle& o, const P3& a, double ux, double uy, double along, double z) {
    for (const auto& [at, there] : felt_) {
        if (std::fabs(at.first - along) < 0.01 && at.second == z) return there;
    }
    const double step = grid_->settings().limits.step_height;
    const auto fl = o.floors(a.x + ux * along, a.y + uy * along, z + step, z - step);
    const bool there = std::any_of(fl.begin(), fl.end(), [&](const Floor& f) { return std::fabs(f.z - z) <= step; });
    felt_.push_back({{along, z}, there});
    return there;
}

bool Planner::limit_jump(WorldOracle& o, uint64_t key, const Node& n, const P3& a, int jx, int jy, double land) {
    const auto& s = grid_->settings();
    const auto& L = s.limits;
    const P3 b{grid_->centre(jx), grid_->centre(jy), land};
    const double dist = flat_distance(a, b), ux = (b.x - a.x) / dist, uy = (b.y - a.y) / dist;
    const double low = land - L.air_mantle_max - n.z;  // the lowest the feet may be when the hands reach it
    const auto t = jump_time(L, low);
    if (!t) return false;
    // The straight run there's room for behind the edge.
    const double full = runup_for(L, L.sprint_speed);
    double room = s.cell / 2;
    for (; room < full + s.cell; room += s.cell) {
        const auto& fl = grid_->column(o, grid_->cell_of(a.x - ux * (room + s.cell / 2)), grid_->cell_of(a.y - uy * (room + s.cell / 2)), n.z);
        if (std::none_of(fl.begin(), fl.end(), [&](double f) { return std::fabs(f - n.z) <= L.step_height; })) break;
    }
    const double top = std::min(L.sprint_speed, speed_after(L, room)), most = top * *t * kLimitMargin;
    if (dist - 2 * s.cell + s.takeoff_early - L.air_mantle_reach > most) return false;
    auto floor_at = [&](double along, double z) { return floor_along(o, a, ux, uy, along, z); };
    // The gap from edge to edge, 10 cm at a time.
    double from = 0, to = dist;
    for (double d = 10; d <= s.cell && floor_at(d, n.z); d += 10) from = d;
    while (to - 10 > from && floor_at(to - 10, land)) to -= 10;
    if (to - from + s.takeoff_early - L.air_mantle_reach > most) return false;
    // The hands only catch a ledge the feet are below when the body gets there. Nearer than that a full sprint sails
    // over it, and off a pillar's top: 3 m across onto one 1.2 m wide it passed 1.7 m above and fell 14 m, every time
    // (Stone Wave Cliffs, 2026-12-28). There it takes a slower run, and steering in the air to come down on the middle.
    const double off = from - s.takeoff_early / 2;  // where the feet leave the ground, about
    const double fast = std::min(L.sprint_speed, speed_after(L, room + 60));  // at the most: play is faster than the curve
    if (n.z + jump_height_at(L, std::max(0.0, to - off - L.air_mantle_reach) / fast) > land - L.air_mantle_min) {
        const auto down = jump_time(L, land - n.z);
        if (!down) return false;
        double end = to;
        const double run_on = off + fast * *down + stop_distance(L, fast) + 40;
        while (end < run_on && floor_at(end + 10, land)) end += 10;
        if (end < run_on) return hop(o, key, n, a, jx, jy, land, kCostHurdle);
    }
    const P3 grip{a.x + ux * (to + 10), a.y + uy * (to + 10), land};
    if (!o.climbable({grip.x, grip.y, land + 60}, {grip.x, grip.y, land - 40})) return false;
    const double reach = to - L.capsule_radius;
    const P3 face{a.x + ux * reach, a.y + uy * reach, n.z + std::max(0.0, low)};
    if (!arc_ok(o, a, face, key, node_key(jx, jy, land))) return false;
    const double over = land + L.step_height + 10;
    if (!o.clear({face.x, face.y, over}, {b.x, b.y, over})) return false;
    push_climb_ = true;
    push_runup_ = std::clamp(room, 30.0, full);
    push(key, jx, jy, land, Move::SprintJump, dist + std::fabs(low) + kCostSprintJump + kCostHurdle, 0, -1);
    push_climb_ = false;
    push_runup_ = 0;
    return true;
}

// A jump over a gap that comes down on the landing's middle, or 80 cm in on a long one: the run-up its speed takes, and
// steering in the air (Waypoint::middle).
bool Planner::hop(WorldOracle& o, uint64_t key, const Node& n, const P3& a, int jx, int jy, double land, double extra) {
    const auto& s = grid_->settings();
    const auto& L = s.limits;
    const P3 b{grid_->centre(jx), grid_->centre(jy), land};
    const double dist = flat_distance(a, b), ux = (b.x - a.x) / dist, uy = (b.y - a.y) / dist;
    const auto down = jump_time(L, land - n.z);
    if (!down || dist - s.cell > L.sprint_speed * *down) return false;
    auto floor_at = [&](double along, double z) { return floor_along(o, a, ux, uy, along, z); };
    double from = 0, to = dist;
    for (double d = 10; d <= s.cell && floor_at(d, n.z); d += 10) from = d;
    while (to - 10 > from && floor_at(to - 10, land)) to -= 10;
    double end = std::max(to, dist);
    while (end < to + 160 && floor_at(end + 10, land)) end += 10;
    const double off = from - s.takeoff_early / 2;
    const double middle = (to + end) / 2, v = std::max(150.0, (middle - off) / *down);
    // Room to stop: half the landing, and what the body may stand out over its edge.
    if ((end - to) / 2 + std::max(0.0, L.capsule_radius - L.perch_threshold) < stop_distance(L, v)) return false;
    const double lead = std::max(s.takeoff_early, v * 0.08);  // it jumps this much before the edge (takeoff_lead)
    const double back = runup_for(L, v) - from + lead;
    // The run-up by the ground there really is: a pillar's top is little more than the run it takes.
    double rear = 0;
    while (rear < back && floor_at(-(rear + 10), n.z)) rear += 10;
    if (v > L.sprint_speed || back > rear + 10) return false;
    const P3 at{a.x + ux * middle, a.y + uy * middle, land};
    // Not onto a corner: ground to either side of the middle too.
    for (const double side : {-20.0, 20.0}) {
        const auto fl = o.floors(at.x - uy * side, at.y + ux * side, land + L.step_height, land - L.step_height);
        if (std::none_of(fl.begin(), fl.end(), [&](const Floor& f) { return std::fabs(f.z - land) <= L.step_height; })) return false;
    }
    if (!arc_ok(o, a, at, key, node_key(jx, jy, land), kEdgeMiddle)) return false;
    push_runup_ = std::max(back, 20.0);
    push_middle_ = middle;
    push(key, jx, jy, land, v > L.run_speed * 0.95 ? Move::SprintJump : Move::Jump, dist + std::fabs(land - n.z) + kCostSprintJump + extra, 0, -1);
    push_runup_ = push_middle_ = 0;
    return true;
}

// From a pillar's top, level hops over to what's near. The other jumps want room to run on, so the way off the last pillar to
// the chest's rock, level with it and 1.6 m off, was a jump 3 m down and two climbs; it went past the rock and fell 10 m
// (Stone Wave Cliffs, 2026-12-28).
void Planner::pillar_hops(WorldOracle& o, uint64_t key) {
    const Node n = nodes_.at(key);  // a copy: push() may rehash
    const auto& s = grid_->settings();
    const auto& L = s.limits;
    if (!L.can_jump || req_.ground_only || req_.strip || wide()) return;
    auto level = [&](int ix, int iy) {
        const auto& fl = grid_->column(o, ix, iy, n.z);
        return std::any_of(fl.begin(), fl.end(), [&](double f) { return std::fabs(f - n.z) <= L.step_height; });
    };
    // A small top: at most 4 cells across both ways.
    for (const auto& [dx, dy] : {std::pair{1, 0}, {0, 1}}) {
        int across = 1;
        for (const int way : {1, -1}) {
            for (int k = 1; k <= 4 && level(n.ix + dx * k * way, n.iy + dy * k * way); ++k) ++across;
        }
        if (across > 4) return;
    }
    const P3 a = pos(n);
    constexpr int kSpan = 7;
    std::vector<std::pair<int, int>> near;
    for (int x = -kSpan; x <= kSpan; ++x) {
        for (int y = -kSpan; y <= kSpan; ++y) {
            if (const int q = x * x + y * y; q > 4 && q <= kSpan * kSpan) near.push_back({x, y});
        }
    }
    std::sort(near.begin(), near.end(), [](auto p, auto q) { return p.first * p.first + p.second * p.second < q.first * q.first + q.second * q.second; });
    int tries = 0;
    for (const auto& [x, y] : near) {
        const int jx = n.ix + x, jy = n.iy + y;
        for (const double f : std::vector<double>(grid_->column(o, jx, jy, n.z))) {
            if (std::fabs(f - n.z) > 60) continue;
            if (const auto it = nodes_.find(node_key(jx, jy, f)); it != nodes_.end() && it->second.closed) continue;
            // Over a gap that's a fall, not a dip or a row of steps.
            bool gap = false, step = false;
            const int parts = std::max(std::abs(x), std::abs(y));
            for (int k = 1; k < parts; ++k) {
                const int cx = grid_->cell_of(a.x + x * s.cell * k / parts), cy = grid_->cell_of(a.y + y * s.cell * k / parts);
                if (level(cx, cy)) continue;
                gap = true;
                for (const double z : grid_->column(o, cx, cy, n.z)) step = step || (z < n.z + L.step_height && z > n.z - 150);
            }
            if (!gap || step) continue;
            try_once(o, key, n, a, jx, jy, f, true);
            if (++tries >= 8) return;
        }
    }
}

double Planner::runup_room(WorldOracle& o, const Node& n, int dx, int dy) {
    const auto& s = grid_->settings();
    const double unit = s.cell * ((dx && dy) ? kSqrt2 : 1.0);
    // Enough cells for a full sprint from standing still; past that more room changes nothing.
    const int most = std::min(12, static_cast<int>(std::ceil(runup_for(s.limits, s.limits.sprint_speed) / unit)) + 1);
    int k = 1;
    for (; k <= most; ++k) {
        const auto& fl = grid_->column(o, n.ix - dx * k, n.iy - dy * k, n.z);
        if (std::none_of(fl.begin(), fl.end(), [&](double f) { return std::fabs(f - n.z) <= s.limits.step_height; })) break;
    }
    return (k - 1 + 0.5) * unit;  // to the far edge of the last cell with floor
}

// Running jumps by the run-up there's room for, not a fixed one: from standing still, the game's
// ground acceleration (ALS's curve: 2500 cm/s^2 up to running speed, easing to 500 at a sprint) reaches
// a sprint's 720 cm/s in about 3 m, 530 in under 1 m. Flying Waters' columns by the Intact Mine are
// 2.7 m across, 3.5-4.8 m apart: a fixed 2 m (4 cells) of run-up behind the take-off cell ruled out
// every hop from a column's top, where a sighted player sprints across it and jumps (2026-12-20).
std::optional<Planner::RunJump> Planner::running_jump(WorldOracle& o, const Node& n, int dx, int dy, double dist, double dz) {
    const auto& L = grid_->settings().limits;
    const auto v = jump_speed_for(L, dist, dz);
    if (!v || *v > L.sprint_speed) return std::nullopt;
    const double room = runup_room(o, n, dx, dy);
    if (*v <= L.run_speed && runup_for(L, *v) > room) return std::nullopt;
    if (*v <= L.run_speed) return RunJump{Move::Jump, 0, L.run_speed};
    // A sprint jump: with room for a full sprint, run in as usual. Otherwise back up only as far as the
    // speed it needs takes (that speed has jump_reach's margin in it already): more sends it past a small
    // landing. Autowalk runs on to 25-40 cm past the take-off cell's centre before it jumps.
    const double full = runup_for(L, L.sprint_speed);
    if (room >= full) return RunJump{Move::SprintJump, 0, L.sprint_speed};
    const double need = runup_for(L, *v);
    if (need > room + 25) return std::nullopt;
    const double take = std::clamp(need - 25, 30.0, room);
    // The speed it leaves at, for how far it carries, at the most: 40 cm past, and 50 cm more of run. In
    // play 98 + 24 cm of run gave 592 cm/s and 117 + 39 cm gave 622, against 575 and 610 from the curve;
    // the faster one carried past a column's rim (2026-12-20).
    return RunJump{Move::SprintJump, take, speed_after(L, take + 90)};
}

void Planner::try_jump(WorldOracle& o, uint64_t key, const Node& n, int dx, int dy) {
    const auto& s = grid_->settings();
    const auto& L = s.limits;
    if (!L.can_jump) return;
    const double apex = jump_apex(L);
    const double unit = s.cell * ((dx && dy) ? kSqrt2 : 1.0);
    // As far as the longest jump goes: down onto the lowest landing allowed. At the level's reach, a sprint
    // jump 4.4 m across onto rocks 1 m lower (5 m with the drop) was never looked at (Flying Waters, 2026-12-20).
    const auto longest = jump_reach(L, L.sprint_speed, -s.max_jump_drop);
    if (!longest) return;
    const int kmax = std::min(16, static_cast<int>(*longest / unit) + 1);
    const P3 a = pos(n);
    // Over the gap, track the highest floor seen down in it (a pit's bottom); the far side is the
    // first floor that rises above that again, within the jump's height.
    constexpr double kNone = -1e18;
    double pit = kNone;
    enum class To { Done, TooFar, RunsOff };  // TooFar: out of any jump's reach
    double far = 0;                          // RunsOff: where the landing's floor ends
    auto jump_to = [&](int k, int jx, int jy, double land) -> To {
        const double dz = land - n.z;
        double dist = k * unit;  // centre to centre: the gap at its widest
        const auto sprint = jump_reach(L, L.sprint_speed, dz);
        const auto stand = stand_jump_reach(L, dz);
        // Out of reach by the cells' centres but maybe not by the edges: find them, 10 cm at a time. Where
        // floors() says the body fits is in from the surface's edge (the floor check's capsule: 0.9 of the
        // radius, moved up to 20 cm), and the body stands, takes off and lands over the edge up to
        // radius - PerchRadiusThreshold; autowalk takes off up to takeoff_early before it. Flying Waters'
        // columns to the rocks by the Intact Mine: 500 cm by the centres, 420 cm edge to edge, 463 cm of
        // reach: the walkthrough's "running jump" (2026-12-20).
        const double best = std::max(stand.value_or(0), sprint.value_or(0));
        if (best < dist && best >= (k - 1) * unit - 30) {
            const uint64_t kb = node_key(jx, jy, land);
            int fits = grid_->edge(key, kb, kEdgeGap);
            if (fits < 0) {
                const double ux = dx / std::hypot(double(dx), double(dy)), uy = dy / std::hypot(double(dx), double(dy));
                auto floor_at = [&](double along, double z) {
                    const auto fl = o.floors(a.x + ux * along, a.y + uy * along, z + L.step_height, z - L.step_height);
                    return std::any_of(fl.begin(), fl.end(), [&](const Floor& f) { return std::fabs(f.z - z) <= L.step_height; });
                };
                double from = 0, to = k * unit;
                for (double d = 10; d <= unit && floor_at(d, n.z); d += 10) from = d;
                for (double d = (k - 1) * unit; d < k * unit; d += 10) {
                    if (floor_at(d, land)) {
                        to = d;
                        break;
                    }
                }
                const double inset = std::max(0.0, L.capsule_radius * 0.9 - 20), perch = std::max(0.0, L.capsule_radius - L.perch_threshold);
                fits = to - from + s.takeoff_early - 2 * inset - perch <= best ? 1 : 0;
                grid_->set_edge(key, kb, kEdgeGap, fits == 1);
            }
            if (fits == 1) dist = best;
        }
        Move m = Move::Jump;
        // The standing jump first: stopped at the edge, its distance hardly depends on the approach
        // (measured 1.26-1.28 m in play against 1.31 m from the maths), where a running jump's
        // depends on the speed at take-off.
        const bool standing = stand && *stand >= dist;
        double runup = 0, speed = 0, roll = 0;
        if (!standing) {
            const auto rj = running_jump(o, n, dx, dy, dist, dz);
            if (!rj) return To::TooFar;  // the nearest landing is out of reach; farther ones are too
            m = rj->move;
            runup = rj->runup;
            speed = rj->speed;
        }
        // A jump carries as far as its speed takes it, not to the nearest floor: a run jump onto a
        // stack 1.5 m away flew 3.8 m, landed on the far side's sloped rim and fell off (Lumière,
        // 2026-12-09). The floor must go on, at the landing's height, for the full flight (no
        // safety margin) plus the take-off pressed a little past the cell's centre.
        if (const auto t = jump_time(L, dz)) {
            // And the slide to a stop after it: a sprint jump onto a column 1.8 m long that way landed at
            // 620 cm/s near its far rim and ran off it (Flying Waters, 2026-12-20). Autowalk lets go of the
            // stick on landing.
            const double carry = standing ? jump_carry(L, 0, L.run_speed, *t) + 20 + stop_distance(L, std::min(L.run_speed, L.air_accel * *t))
                                          : speed * *t + 40 + stop_distance(L, speed);
            const int kend = static_cast<int>(std::ceil(carry / unit));
            for (int kk = k + 1; kk <= kend; ++kk) {
                const auto& fl2 = grid_->column(o, n.ix + dx * kk, n.iy + dy * kk, land);
                if (std::any_of(fl2.begin(), fl2.end(), [&](double f) { return std::fabs(f - land) <= L.step_height; })) continue;
                if (!tight_) return To::Done;
                // Something standing there stops the body before it runs off: a stack of logs 1.5 m off, with a
                // platform's side 1.4 m high right behind it, was taken for one that's run off (Gestral Beach's
                // tower, 2026-12-24).
                const double r = L.capsule_radius * 0.9;
                const auto [lift, half] = body_check(L, 0, r);
                const P3 last = grid_->stand_at(n.ix + dx * (kk - 1), n.iy + dy * (kk - 1), land);
                if (o.sweep({last.x, last.y, land + lift}, {grid_->centre(n.ix + dx * kk), grid_->centre(n.iy + dy * kk), land + lift}, r, half)) {
                    far = (kk - 0.5) * unit;
                    return To::RunsOff;
                }
                break;
            }
            if (!standing && -dz > kRollFall) {
                auto floor = [&](int ix, int iy) {
                    const auto& c = grid_->column(o, ix, iy, land);
                    return std::any_of(c.begin(), c.end(), [&](double f) { return std::fabs(f - land) <= L.step_height; });
                };
                // Beside the way too, as wide as the body and the flight's drift.
                const int sx = dx && dy ? dx : -dy, sy = dx && dy ? 0 : dx, tx = dx && dy ? 0 : dy, ty = dx && dy ? dy : -dx;
                const int first = std::max(k, static_cast<int>(speed * *t / unit)), last = static_cast<int>(std::ceil((speed * *t + kRoll) / unit));
                for (int kk = first; kk <= last && roll < kCostRollOff; ++kk) {
                    const int ix = n.ix + dx * kk, iy = n.iy + dy * kk;
                    if (!floor(ix, iy)) roll = kCostRollOff;
                    else if (!floor(ix + sx, iy + sy) || !floor(ix + tx, iy + ty)) roll = kCostRollSide;
                }
            }
        }
        const P3 b{grid_->centre(jx), grid_->centre(jy), land};
        if (!arc_ok(o, a, b, key, node_key(jx, jy, land))) return To::Done;
        // A gap is empty at shin and knee height; something there is standing in the way.
        auto up = [](const P3& p, double d) { return P3{p.x, p.y, p.z + d}; };
        const bool over = !o.clear(up(a, 30), up(b, 30)) || !o.clear(up(a, L.step_height + 10), up(b, L.step_height + 10));
        push_runup_ = runup;
        push(key, jx, jy, land, m, std::hypot(dist, dz) + (m == Move::Jump ? kCostJump : kCostSprintJump) + (over ? kCostHurdle : 0) + roll, 0, -1, over,
             standing);
        push_runup_ = 0;
        return To::Done;
    };
    bool below = false;
    for (int k = 1; k <= kmax; ++k) {
        const int jx = n.ix + dx * k, jy = n.iy + dy * k;
        const auto& fl = grid_->column(o, jx, jy, n.z);
        bool wall = false;
        double land = kNone, lowest_high = kNone, ledge = kNone;
        for (double f : fl) {
            const double dz = f - n.z;
            if (dz > apex - 20) {
                if (dz <= s.band_up) wall = true;
                if (dz <= climb_max(L) && (ledge == kNone || f < ledge)) ledge = f;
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
        // Past a jump down into the gap, only a ledge above to climb onto is still looked for.
        if (below) {
            if (wall && ledge > kNone) jump_climb(o, key, n, dx, dy, k, ledge);
            if (wall) return;
            continue;
        }
        const bool far_side = land > kNone && land > pit + L.step_height;
        if (!far_side) {
            if (wall && ledge > kNone) jump_climb(o, key, n, dx, dy, k, ledge);
            if (wall) return;  // something tall in the way
            pit = std::max(pit, lowest_high);
            continue;          // still over the gap
        }
        // A ledge above that the jump falls short of can still be grabbed on the way down. Only ledges too
        // high to land on were climbed: 89 cm up and 2.8 m off was given up on (the Ancient Sanctuary's
        // caged chest, 2026-12-24).
        // One that a running jump goes over the far side of may still do with a jump that only just gets there:
        // a cart's side by a cannon's barrel, 70 cm up and a metre wide (Gestral Beach's tower, 2026-12-24).
        const To to = jump_to(k, jx, jy, land);
        if (to != To::Done && land - n.z > L.step_height) jump_climb(o, key, n, dx, dy, k, land, to == To::RunsOff ? far : 1e18);
        // A floor below is maybe the gap's bottom (the first column had no floor to tell): a ledge beyond
        // it may still be climbed onto. By Flying Waters' second wall the jump down was all it found.
        if (land >= n.z - L.step_height) return;
        below = true;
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
        if (wide()) {
            if (const auto z = walk_to(o, key, n, jx, jy, fl)) {
                if (req_.ground_only) stepped_.push_back({key, node_key(jx, jy, *z)});
                push(key, jx, jy, *z, Move::Walk, len + std::fabs(*z - n.z) * 0.5, 0, -1);
                continue;
            }
        } else for (double f : fl) {
            if (std::fabs(f - n.z) <= L.step_height && (!walk || std::fabs(f - n.z) < std::fabs(wz - n.z))) {
                wz = f;
                walk = true;
            }
        }
        if (walk) {
            const P3 b{bx, by, wz};
            if (walk_ok(o, a, b, key, node_key(jx, jy, wz), kEdgeWalk)) {
                if (req_.ground_only) stepped_.push_back({key, node_key(jx, jy, wz)});
                push(key, jx, jy, wz, Move::Walk, len + std::fabs(wz - n.z) * 0.5, 0, -1);
            }
            continue;
        }
        const bool ground_only = req_.ground_only;

        // Mantle up onto a ledge: the lowest floor above a step and within the mantle's reach.
        bool up = false;
        double uz = 0;
        for (double f : fl) {
            const double dz = f - n.z;
            if (L.can_jump && !ground_only && dz > L.step_height && dz <= climb_max(L) && (!up || f < uz)) {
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
        // Nothing within the height a column is looked at in: further down, where no fall resets the player. The shaft to
        // the Chromatic Orphelins in Yellow Harvest goes down 62 m, and was bottomless here (2026-12-28).
        const bool harmless = !L.falls_reset || L.kill_fall > s.band_down;
        for (double under = s.band_down; !down && harmless && under < s.max_drop_look && !ground_only; under += s.band_down) {
            for (double f : grid_->column(o, jx, jy, n.z - under - s.band_up)) {
                if (f < n.z - under + 1 && (!down || f > dzf)) {
                    dzf = f;
                    down = true;
                }
            }
        }
        const double drop = down ? n.z - dzf : -1;
        const Drop cls = classify_drop(L, drop, s.ledge_min_drop);
        const bool survivable = down && cls != Drop::Reset && (!L.falls_reset || L.kill_fall > 0 || drop <= s.max_drop_unknown);
        bool dropped = false;
        if (survivable) {
            const P3 b{bx, by, n.z};  // walking off at our own height
            if (drop_ok(o, a, b, dzf, key, node_key(jx, jy, dzf))) {
                dropped = true;
                push(key, jx, jy, dzf, Move::Drop, len + kCostDrop + drop * kCostDropPerCm, drop, -1);
            }
        }

        // Jump across a gap: nothing to walk onto here.
        if (!ground_only) try_jump(o, key, n, d[0], d[1]);
        if (!ground_only && harmless && (!dropped || drop < s.max_jump_drop)) try_lip(o, key, n, d[0], d[1]);
    }

    // Where the player has walked from here: proof that it can be, whatever the traces say.
    if (const auto* steps = grid_->trail_at(n.ix, n.iy)) {
        const auto trod = *steps;
        for (const auto& t : trod) {
            if (std::fabs(t.at.z - n.z) > L.step_height) continue;
            const int jx = grid_->cell_of(t.next.x), jy = grid_->cell_of(t.next.y);
            double z = t.next.z, best = L.step_height;
            for (double f : grid_->column(o, jx, jy, t.next.z)) {
                if (std::fabs(f - t.next.z) < best) {
                    best = std::fabs(f - t.next.z);
                    z = f;
                }
            }
            push(key, jx, jy, z, Move::Walk, flat_distance(a, {grid_->centre(jx), grid_->centre(jy), z}), 0, -1, false, false, nullptr, &t.next);
        }
    }

    if (req_.ground_only) return;
    // The game's own traversal points that start here.
    for (int li : grid_->links_near(a, s.cell * 2)) {
        const Link l = grid_->links()[static_cast<size_t>(li)];
        if (l.shut && !req_.survey) continue;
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
        // From the rim of a grapple's range only where there's nowhere nearer. A square by a ledge just too high to step
        // onto counts as ground, but the body stops half a metre short of its middle: 4.9 m off a grapple that's offered
        // from 4.4, autowalk stood there and guide said "Now" (Lumière, 2026-12-28). A hop onto that ledge got there.
        const bool rim = l.move == Move::Grapple && l.radius > 2 * kRim && flat_distance(a, l.from) > l.radius - kRim;
        push(key, jx, jy, z, l.move, dist + kCostLink + (rim ? kCostRim : 0) + (l.unsure ? kCostUnsure : 0), 0, l.id, false, false, &l);
    }
}

void Planner::finish(uint64_t last, PlanStatus s) {
    raw_.clear();
    for (uint64_t k = last;;) {
        const Node& n = nodes_.at(k);
        P3 at = pos(n);
        if (n.trod) at = {n.x, n.y, n.z};
        raw_.push_back({at, n.move, n.drop, n.link, n.over, n.standing, n.climb, n.runup, n.middle});
        if (!n.has_parent) break;
        k = n.parent;
    }
    std::reverse(raw_.begin(), raw_.end());
    final_ = s;
    if (req_.raw) {
        route_ = raw_;
        status_ = s;
        return;
    }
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
    if (wide()) {
        const uint64_t ka = node_key(grid_->cell_of(a.pos.x), grid_->cell_of(a.pos.y), a.pos.z);
        const uint64_t kb = node_key(grid_->cell_of(b.pos.x), grid_->cell_of(b.pos.y), b.pos.z);
        int ok = grid_->edge(ka, kb, kEdgeLine);
        if (ok < 0) {
            ok = follow(o, a.pos, b.pos) ? 1 : 0;
            grid_->set_edge(ka, kb, kEdgeLine, ok == 1);
        }
        const int n = static_cast<int>(len / 100);
        for (int i = 1; ok == 1 && i < n; ++i) {
            const double t = static_cast<double>(i) / n;
            const P3 p{a.pos.x + (b.pos.x - a.pos.x) * t, a.pos.y + (b.pos.y - a.pos.y) * t, a.pos.z + (b.pos.z - a.pos.z) * t};
            if (grid_->penalty_at(p) > 0 || exit_at(p) >= 0) ok = 0;
        }
        return ok == 1;
    }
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
        if (exit_at({x, y, z}) >= 0) return false;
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
    if (!grid_ || (!grid_->ready_ && !grid_->noting_facts_)) return search(o);
    Recall r(*grid_, o);
    return search(r);
}

PlanStatus Planner::search(WorldOracle& o) {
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
    while (!open_.empty() || last_resort()) {
        if (o.out_of_time()) return status_;
        if (open_.empty()) {
            if (!resorting_) {
                // The nearest to the goal first, last in the list.
                resorting_ = true;
                if (!req_.survey) {
                    std::sort(resort_.begin(), resort_.end(), [&](uint64_t a, uint64_t b) { return closeness(pos(nodes_.at(a))) > closeness(pos(nodes_.at(b))); });
                }
            }
            const uint64_t key = resort_.back();
            resort_.pop_back();
            limit_jumps(o, key);
            tight_ = true;
            const Node n = nodes_.at(key);
            for (const auto& d : kDirs) try_jump(o, key, n, d[0], d[1]);
            tight_ = false;
            continue;
        }
        std::pop_heap(open_.begin(), open_.end(), std::greater<>());
        const Open top = open_.back();
        open_.pop_back();
        Node& n = nodes_.at(top.key);
        if (n.closed || top.g > n.g + 1e-6) continue;
        if (top.g > req_.max_cost) {  // a survey of the ground close by: done
            clipped_ = true;
            open_.clear();
            break;
        }
        n.closed = true;
        resort_.push_back(top.key);
        // Among pillars already: past where the ordinary ways end, or setting out from one's top. Tried everywhere, they led
        // round by small rocks to a worse jump.
        if (resorting_ || flat_distance(pos(n), req_.start) < 150) pillar_hops(o, top.key);
        frontier_ = n.g;
        const P3 p = pos(n);
        if (const double c = closeness(p); c < best_h_) {
            best_h_ = c;
            best_ = top.key;
        }
        // Across by the plain distance: the weighted estimate made the goal 1.3 times smaller.
        if (!req_.survey && flat_distance(p, req_.goal) <= req_.goal_radius && std::fabs(p.z - req_.goal.z) <= req_.goal_height) {
            finish(top.key, PlanStatus::Found);
            return search(o);
        }
        if (++expansions_ > req_.max_expansions) {
            clipped_ = true;
            break;
        }
        expand(o, top.key);
    }
    if (req_.survey) {
        status_ = open_.empty() ? PlanStatus::Found : PlanStatus::Partial;
        return status_;
    }
    finish(best_, PlanStatus::Partial);
    return search(o);
}

std::vector<Planner::Spot> Planner::spots(std::vector<std::pair<int, int>>& joined) const {
    std::vector<std::pair<double, uint64_t>> order;
    for (const auto& [k, n] : nodes_) {
        if (n.closed) order.push_back({n.g, k});
    }
    std::sort(order.begin(), order.end());
    std::unordered_map<uint64_t, int> index;
    for (const auto& [g, k] : order) index.emplace(k, static_cast<int>(index.size()));
    std::vector<Spot> out;
    joined.clear();
    for (const auto& [g, k] : order) {
        const Node& n = nodes_.at(k);
        const auto parent = n.has_parent ? index.find(n.parent) : index.end();
        out.push_back({pos(n), g, parent == index.end() ? -1 : parent->second, n.move == Move::Drop ? n.drop : 0});
    }
    for (const auto& [a, b] : stepped_) {
        const auto i = index.find(a), j = index.find(b);
        if (i != index.end() && j != index.end()) joined.push_back({i->second, j->second});
    }
    return out;
}

bool Planner::ground(size_t& bucket, size_t count, std::vector<Ground>& out) const {
    for (const size_t end = std::min(nodes_.bucket_count(), bucket + count); bucket < end; ++bucket) {
        for (auto it = nodes_.begin(bucket); it != nodes_.end(bucket); ++it) {
            const Node& n = it->second;
            out.push_back({it->first, n.parent, pos(n), n.g, n.ix, n.iy, n.has_parent, n.move == Move::Walk, n.closed});
        }
    }
    return bucket < nodes_.bucket_count();
}

std::optional<Planner::Reach> Planner::reached(const P3& at, double radius, double height) const {
    const Node* n = reached_node(at, radius, height);
    return n ? std::optional(Reach{n->g, n->shut}) : std::nullopt;
}

std::vector<P3> Planner::way_to(const P3& at, double radius, double height) const {
    std::vector<P3> out;
    for (const Node* n = reached_node(at, radius, height); n && out.size() <= nodes_.size();) {
        out.push_back(pos(*n));
        const auto it = n->has_parent ? nodes_.find(n->parent) : nodes_.end();
        n = it == nodes_.end() ? nullptr : &it->second;
    }
    std::reverse(out.begin(), out.end());
    return out;
}

const Planner::Node* Planner::reached_node(const P3& at, double radius, double height) const {
    if (!grid_) return nullptr;
    const int r = static_cast<int>(std::ceil(radius / grid_->settings().cell));
    const int cx = grid_->cell_of(at.x), cy = grid_->cell_of(at.y);
    const Node* best = nullptr;
    for (int x = cx - r; x <= cx + r; ++x) {
        for (int y = cy - r; y <= cy + r; ++y) {
            const auto it = by_column_.find(column_key(x, y));
            if (it == by_column_.end()) continue;
            for (uint64_t k : it->second) {
                const Node& n = nodes_.at(k);
                if (!n.closed || (best && best->g <= n.g)) continue;
                const P3 p = pos(n);
                if (flat_distance(p, at) <= radius && std::fabs(p.z - at.z) <= height) best = &n;
            }
        }
    }
    return best;
}

}  // namespace e33::core
