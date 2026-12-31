#include "core/ready_map.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <tuple>

namespace e33::core {

namespace {

constexpr char kMagic[8] = {'P', 'A', 'M', 'A', 'P', '0', '0', '5'};
constexpr int kReach = 31;  // columns a step may go in one direction

struct KeyParts {
    int x, y;
    uint64_t z;
};
KeyParts parts(uint64_t node) {
    return {static_cast<int>(node >> 42) - (1 << 21), static_cast<int>((node >> 20) & 0x3FFFFF) - (1 << 21), node & 0xFFFFF};
}
uint64_t pair_key(int x, int y) { return (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32) | static_cast<uint32_t>(y); }

// A step without its answer, or nothing if it goes too far to be kept.
std::optional<uint64_t> step_bits(uint64_t a, uint64_t b, uint8_t kind) {
    const KeyParts p = parts(a), q = parts(b);
    const int dx = q.x - p.x, dy = q.y - p.y;
    if (std::abs(dx) > kReach || std::abs(dy) > kReach) return std::nullopt;
    return (p.z << 41) | (q.z << 21) | (static_cast<uint64_t>(dx + kReach) << 15) | (static_cast<uint64_t>(dy + kReach) << 9) |
           (static_cast<uint64_t>(kind) << 1);
}

uint64_t mix(uint64_t h, uint64_t v) {
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ull;
    h = (h ^ (h >> 27)) * 0x94D049BB133111EBull;
    return h ^ (h >> 31);
}

// The file (docs/navigation.md "Ready-made maps"): a mark, a checksum, then the streams below, each with its length. Like lies
// with like, and what follows from something else is said by its place there: a step goes to the second floor of the square to the
// left, not to a height. That's what makes it pack to an eighth. All lengths are whole centimetres: made from rounded floors.
enum Stream { kHead, kPlace, kCount, kLooked, kHeight, kSide, kSteps, kWay, kTo, kOdd, kTryAt, kTryTo, kTryHow, kTryNumber, kFactHow, kFactHeight, kThing, kAt, kGround,
              kPatches, kFactKey, kThingKey = kFactKey + 5, kStreams = kThingKey + 5 };

struct Pen {
    std::string s;
    void byte(int v) { s += static_cast<char>(v); }
    void number(uint64_t v) {
        for (; v > 127; v >>= 7) byte(static_cast<int>(v & 127) | 128);
        byte(static_cast<int>(v));
    }
    void whole(int64_t v) { number((static_cast<uint64_t>(v) << 1) ^ static_cast<uint64_t>(v >> 63)); }
    void length(double v) { whole(std::llround(v)); }
    template <class T>
    void raw(const T& v) { s.append(reinterpret_cast<const char*>(&v), sizeof v); }
    void text(const std::string& t) { number(t.size()), s += t; }
};
struct Eye {
    std::string_view s;
    size_t at = 0;
    bool ok = true;
    bool done() const { return at >= s.size(); }
    int byte() {
        if (done()) return ok = false, 0;
        return static_cast<unsigned char>(s[at++]);
    }
    uint64_t number() {
        uint64_t v = 0;
        for (int i = 0; i < 64; i += 7) {
            const int b = byte();
            v |= static_cast<uint64_t>(b & 127) << i;
            if (b < 128) return v;
        }
        return ok = false, 0;
    }
    int64_t whole() {
        const uint64_t v = number();
        return static_cast<int64_t>(v >> 1) ^ -static_cast<int64_t>(v & 1);
    }
    double length() { return static_cast<double>(whole()); }
    template <class T>
    T raw() {
        T v{};
        if (s.size() - at < sizeof v) return ok = false, v;
        std::memcpy(&v, s.data() + at, sizeof v);
        at += sizeof v;
        return v;
    }
    std::string text() {
        const uint64_t n = number();
        if (n > s.size() - at) return ok = false, std::string();
        at += n;
        return std::string(s.substr(at - n, n));
    }
};

uint64_t checksum(std::string_view s) {
    uint64_t h = s.size();
    for (; s.size() >= 8; s.remove_prefix(8)) {
        uint64_t v;
        std::memcpy(&v, s.data(), 8);
        h = mix(h, v);
    }
    for (char c : s) h = mix(h, static_cast<unsigned char>(c));
    return h;
}

auto numbers(auto& l) {
    return std::array{&l.step_height, &l.walkable_floor_z, &l.jump_z_velocity, &l.jump_hold_time, &l.gravity, &l.run_speed, &l.sprint_speed, &l.air_accel,
                      &l.mantle_min, &l.mantle_max, &l.air_mantle_min, &l.air_mantle_max, &l.air_mantle_reach, &l.capsule_radius, &l.capsule_half_height,
                      &l.perch_threshold};
}

auto try_order(const NavGrid::Try& t) { return std::tuple(t.a, t.b, t.pillar); }

uint64_t level_of(double z) { return node_key(0, 0, z) & 0xFFFFF; }
uint64_t node_at(int x, int y, uint64_t level) { return (node_key(x, y, 0) & ~0xFFFFFull) | level; }

// A node's height: which of its column's floors it is, or 255 and the height itself.
void put_level(Pen& p, Pen& odd, const ReadyMap::Column* c, uint64_t level, int low = 0) {
    for (size_t i = 0; c && i < std::min<size_t>(c->floors.size(), 100); ++i) {
        if (level_of(c->floors[i].z) == level) return p.byte(static_cast<int>(i) * 2 + low);
    }
    p.byte(254 + low), odd.number(level);
}
uint64_t get_level(Eye& p, Eye& odd, const ReadyMap::Column* c, int* low = nullptr) {
    const int b = p.byte();
    if (low) *low = b & 1;
    if (b >= 254) return odd.number() & 0xFFFFF;
    if (!c || static_cast<size_t>(b / 2) >= c->floors.size()) return p.ok = false, 0;
    return level_of(c->floors[static_cast<size_t>(b / 2)].z);
}

// Columns lie in runs along y.
void put_places(Pen& o, const std::vector<uint64_t>& v) {
    std::vector<std::array<int, 3>> runs;
    for (uint64_t c : v) {
        const auto [x, y] = ReadyMap::patch_xy(c);
        if (!runs.empty() && runs.back()[0] == x && runs.back()[1] + runs.back()[2] == y) ++runs.back()[2];
        else runs.push_back({x, y, 1});
    }
    o.number(runs.size());
    int x = 0, y = 0;
    for (const auto& r : runs) o.whole(r[0] - x), o.whole(r[1] - y), o.number(static_cast<uint64_t>(r[2])), x = r[0], y = r[1];
}
std::vector<uint64_t> get_places(Eye& in) {
    std::vector<uint64_t> v;
    int x = 0, y = 0;
    for (uint64_t n = in.number(); n && in.ok; --n) {
        x += static_cast<int>(in.whole()), y += static_cast<int>(in.whole());
        const uint64_t k = in.number();
        if (k > 100000) in.ok = false;
        for (uint64_t i = 0; i < k && in.ok; ++i) v.push_back(pair_key(x, y + static_cast<int>(i)));
    }
    return v;
}

// Keys in order, as the steps between them, each of their five bytes in a stream of its own.
void put_keys(Pen* to, const std::vector<uint64_t>& keys) {
    uint64_t last = 0;
    for (uint64_t k : keys) {
        for (int i = 0; i < 5; ++i) to[i].byte(static_cast<int>((k - last) >> (8 * i) & 255));
        last = k;
    }
}
struct Keys {
    Eye* from;
    uint64_t last = 0;
    uint64_t next() {
        uint64_t d = 0;
        for (int i = 0; i < 5; ++i) d |= static_cast<uint64_t>(from[i].byte()) << (8 * i);
        return last += d;
    }
};
constexpr float kNoGround = -1e18f;  // as Recall keeps it

// The floors next door, which a column's own are told by: the one before it in y, or else in x.
const ReadyMap::Column* beside(const std::unordered_map<uint64_t, uint32_t>& at, const std::vector<ReadyMap::Column>& all, size_t i, int x, int y) {
    for (const auto& k : {pair_key(x, y - 1), pair_key(x - 1, y)}) {
        const auto it = at.find(k);
        if (it != at.end() && it->second < i && !all[it->second].floors.empty()) return &all[it->second];
    }
    return nullptr;
}

}  // namespace

namespace {
// From each level's own switching rules (BP_ConditionalDataLayersManager), 2026-12-30. A level not here has one map for all
// its states: what the story changes in it is little, or in one place, and the comparison with the game finds it.
// Lumiere: act 1's day and its festival share one map, all but the decorations being the same. Act 3 has the ruined city's
// scenery too, with walls that come with its enemies; the opera, rebuilt near the end, is left to the comparison. The short
// visit between the two (that scenery without the enemies) and the epilogue have none.
// The Manor: other doors, walls and furniture in the interlude late in the story, and the usual ones again after it.
// The beach: each game's course is a layer of its own, by the entrance used. The raft game needs no map.
const std::vector<MapState>& map_states() {
    static const std::vector<MapState> all{
        {"Level_Lumiere_Main_V2", "act1", {"DL_Lumiere_Act01_00SetDressing"}, {"DL_Lumiere_Act03_00SetDressing", "DL_Lumiere_ACT03_OperaClean"}},
        {"Level_Lumiere_Main_V2", "act3", {"DL_Lumiere_Act03_00SetDressing", "DL_Lumiere_ACT03_Enemies"}, {}},
        {"Manor_Main_WP", "normal", {"DL_Manor_ToDeactivateInEpilogueAct3"}, {"DL_Manor_ToActivateInEpilogueAct3"}},
        {"Manor_Main_WP", "epilogue", {"DL_Manor_ToActivateInEpilogueAct3"}, {}},
        {"Level_GestralBeach_Day", "wipeout", {"DL_GestralWipeout"}, {}},
        {"Level_GestralBeach_Day", "onlyup", {"DL_GestralOnlyUp"}, {}},
        {"Level_GestralBeach_Day", "race", {"DL_GestralRace"}, {}},
        {"Level_GestralBeach_Day", "climb", {"DL_GestralClimb"}, {}},
    };
    return all;
}
}  // namespace

bool map_by_state(std::string_view level) {
    return std::any_of(map_states().begin(), map_states().end(), [&](const MapState& s) { return s.level == level; });
}

const MapState* map_state(std::string_view level, const std::function<bool(std::string_view layer)>& active) {
    for (const MapState& s : map_states()) {
        if (s.level == level && std::all_of(s.on.begin(), s.on.end(), active) && std::none_of(s.off.begin(), s.off.end(), active)) return &s;
    }
    return nullptr;
}

uint64_t thing_id(std::string_view actor, std::string_view part) {
    uint64_t h = 1469598103934665603ull;
    const auto eat = [&](std::string_view s) {
        for (char c : s) {
            const char low = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;  // the game's names don't tell case apart
            h = (h ^ static_cast<unsigned char>(low)) * 1099511628211ull;
        }
    };
    eat(actor);
    eat(".");
    eat(part);
    return mix(0, h) >> 24;  // 40 bits tell a level's things apart
}

uint64_t fact_key(Fact kind, const P3& a, const P3& b, double r, double h) {
    uint64_t k = static_cast<uint64_t>(kind) + 1;
    for (double v : {a.x, a.y, a.z, b.x, b.y, b.z, r, h}) k = mix(k, static_cast<uint64_t>(std::llround(v)));
    return k >> 24;  // 40 bits: one unknown question in two million would get an answer to another
}

uint64_t ReadyMap::patch_at(double x, double y) {
    return pair_key(static_cast<int>(std::floor(x / kPatch)), static_cast<int>(std::floor(y / kPatch)));
}

bool ReadyMap::fits(const MoveLimits& l) const {
    const auto a = numbers(limits), b = numbers(l);
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] == &limits.run_speed) continue;
        if (std::fabs(*a[i] - *b[i]) > std::max(0.02, std::fabs(*a[i]) * 0.02)) return false;
    }
    return limits.can_jump == l.can_jump && limits.gravity_while_jumping == l.gravity_while_jumping && limits.falls_reset == l.falls_reset;
}

bool ReadyMap::same_speed(const MoveLimits& l) const { return std::fabs(limits.run_speed - l.run_speed) <= limits.run_speed * 0.02; }

void ReadyMap::add_edge(uint64_t a, uint64_t b, uint8_t kind, bool clear) {
    const auto bits = step_bits(a, b, kind);
    const KeyParts p = parts(a);
    if (bits) loose_.push_back({pair_key(p.x, p.y), *bits | (clear ? 1 : 0)});
}

void ReadyMap::settle() {
    std::sort(border_.begin(), border_.end());
    border_.erase(std::unique(border_.begin(), border_.end()), border_.end());
    std::sort(columns_.begin(), columns_.end(), [](const Column& a, const Column& b) { return a.key < b.key; });
    at_.clear();
    at_.reserve(columns_.size());
    for (size_t i = 0; i < columns_.size(); ++i) at_[columns_[i].key] = static_cast<uint32_t>(i);
    if (!loose_.empty()) {
        std::sort(loose_.begin(), loose_.end());
        edges_.clear();
        edge_from_.assign(columns_.size() + 1, 0);
        size_t i = 0;
        for (size_t c = 0; c < columns_.size(); ++c) {
            while (i < loose_.size() && loose_[i].first < columns_[c].key) ++i;  // from a column that isn't kept
            for (; i < loose_.size() && loose_[i].first == columns_[c].key; ++i) edges_.push_back(loose_[i].second);
            edge_from_[c + 1] = static_cast<uint32_t>(edges_.size());
        }
        loose_ = {};
    }
    edge_from_.resize(columns_.size() + 1, static_cast<uint32_t>(edges_.size()));
    std::sort(tries_.begin(), tries_.end(), [](const auto& a, const auto& b) { return try_order(a) < try_order(b); });
    std::sort(facts_.begin(), facts_.end());
}

const ReadyMap::Column* ReadyMap::column(uint64_t key) const {
    const auto it = at_.find(key);
    return it == at_.end() ? nullptr : &columns_[it->second];
}

int ReadyMap::edge(uint64_t a, uint64_t b, uint8_t kind) const {
    const KeyParts p = parts(a);
    const auto it = at_.find(pair_key(p.x, p.y));
    if (it == at_.end()) return -1;
    const auto bits = step_bits(a, b, kind);
    if (!bits) return -1;
    const auto from = edges_.begin() + edge_from_[it->second], to = edges_.begin() + edge_from_[it->second + 1];
    const auto e = std::lower_bound(from, to, *bits);
    return e == to || (*e & ~1ull) != *bits ? -1 : static_cast<int>(*e & 1);
}

const NavGrid::Try* ReadyMap::tried(uint64_t a, uint64_t b, bool pillar) const {
    const auto it = std::lower_bound(tries_.begin(), tries_.end(), std::tuple(a, b, pillar), [](const NavGrid::Try& t, const auto& k) { return try_order(t) < k; });
    return it == tries_.end() || try_order(*it) != std::tuple(a, b, pillar) ? nullptr : &*it;
}

bool ReadyMap::on_border(uint64_t key, double z) const {
    for (auto it = std::lower_bound(border_.begin(), border_.end(), key, [](const auto& b, uint64_t k) { return b.first < k; }); it != border_.end() && it->first == key; ++it) {
        if (std::fabs(it->second - z) <= 2) return true;
    }
    return false;
}

const float* ReadyMap::fact(uint64_t key) const {
    const auto it = std::lower_bound(facts_.begin(), facts_.end(), key, [](const auto& f, uint64_t k) { return f.first < k; });
    return it == facts_.end() || it->first != key ? nullptr : &it->second;
}

std::string ReadyMap::pack() const {
    std::array<Pen, kStreams> o;
    Pen& head = o[kHead];
    head.text(level);
    for (const double* d : numbers(limits)) head.raw(*d);
    head.byte(limits.can_jump), head.byte(limits.gravity_while_jumping), head.byte(limits.falls_reset);
    head.number(bare.size());
    for (double b : bare) head.raw(b);
    head.number(border_.size());
    {
        int lx = 0, ly = 0;
        double lz = 0;
        for (const auto& [k, z] : border_) {
            const auto [x, y] = patch_xy(k);
            head.whole(x - lx), head.whole(y - ly), head.length(z - lz);
            lx = x, ly = y, lz = std::round(z);
        }
    }
    head.number(columns_.size());
    head.number(ways.size());
    for (const Way& w : ways) {
        head.text(w.actor), head.byte(static_cast<int>(w.move)), head.byte(w.unsure), head.length(w.radius);
        for (double v : {w.from.x, w.from.y, w.from.z, w.to.x, w.to.y, w.to.z}) head.length(v);
    }
    int lx = 0, ly = 0;
    for (size_t i = 0; i < columns_.size(); ++i) {
        const Column& c = columns_[i];
        const auto [x, y] = patch_xy(c.key);
        o[kPlace].whole(x - lx), o[kPlace].whole(y - ly), lx = x, ly = y;
        o[kCount].number(c.looked.size()), o[kCount].number(c.floors.size());
        const double top = c.floors.empty() ? 0 : std::round(c.floors[0].z);
        for (const auto& [b, t] : c.looked) o[kLooked].whole(std::llround(std::ceil(b) - top)), o[kLooked].whole(std::llround(std::floor(t) - top));
        const Column* near = beside(at_, columns_, i, x, y);
        double from = 0;
        for (const Floor& f : c.floors) {
            if (near) {
                from = near->floors[0].z;
                for (const Floor& g : near->floors) {
                    if (std::fabs(g.z - f.z) < std::fabs(from - f.z)) from = g.z;
                }
            }
            // By which floor next door it's told, then how far from it.
            int by = 0;
            for (size_t k = 0; near && k < near->floors.size(); ++k) {
                if (near->floors[k].z == from) by = static_cast<int>(k);
            }
            if (near) o[kHeight].number(static_cast<uint64_t>(by));
            o[kHeight].whole(std::llround(f.z) - std::llround(from));
            from = f.z;
            o[kSide].length(f.dx), o[kSide].length(f.dy);
        }
        // Its steps, by the height they start at.
        for (uint32_t e = edge_from_[i]; e < edge_from_[i + 1];) {
            const uint64_t z = edges_[e] >> 41;
            uint32_t end = e;
            while (end < edge_from_[i + 1] && edges_[end] >> 41 == z) ++end;
            o[kSteps].number(end - e);
            put_level(o[kTo], o[kOdd], &c, z);
            std::vector<uint32_t> order;  // by where they go, so the same eight follow each other
            for (uint32_t k = e; k < end; ++k) order.push_back(k);
            std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return (edges_[a] >> 1 & 0xFFFFF) < (edges_[b] >> 1 & 0xFFFFF); });
            for (uint32_t k : order) {
                const uint64_t v = edges_[k];
                const int dx = static_cast<int>(v >> 15 & 63) - kReach, dy = static_cast<int>(v >> 9 & 63) - kReach, kind = static_cast<int>(v >> 1 & 255);
                if (kind == 0 && std::abs(dx) <= 1 && std::abs(dy) <= 1) o[kWay].byte((dx + 1) * 3 + dy + 1);
                else o[kWay].byte(9), o[kWay].byte(kind), o[kWay].byte(dx + kReach), o[kWay].byte(dy + kReach);
                put_level(o[kTo], o[kOdd], column(pair_key(x + dx, y + dy)), v >> 21 & 0xFFFFF, static_cast<int>(v & 1));
            }
            e = end;
        }
        o[kSteps].number(0);
    }
    lx = ly = 0;
    for (const auto& t : tries_) {
        const KeyParts a = parts(t.a), b = parts(t.b);
        o[kTryAt].whole(a.x - lx), o[kTryAt].whole(a.y - ly), lx = a.x, ly = a.y;
        put_level(o[kTryTo], o[kOdd], column(pair_key(a.x, a.y)), a.z);
        o[kTryAt].whole(b.x - a.x), o[kTryAt].whole(b.y - a.y);
        put_level(o[kTryTo], o[kOdd], column(pair_key(b.x, b.y)), b.z);
        o[kTryHow].byte((t.pillar ? 1 : 0) | (t.works ? 2 : 0) | (t.climb ? 4 : 0)), o[kTryHow].byte(static_cast<int>(t.move));
        for (double v : {t.cost, t.runup, t.middle}) o[kTryNumber].length(v);
    }
    std::vector<uint64_t> keys;
    for (const auto& [k, v] : facts_) {
        keys.push_back(k);
        const int how = v == 0 ? 0 : v == 1 ? 1 : v < kNoGround / 2 ? 2 : 3;
        o[kFactHow].byte(how);
        if (how == 3) o[kFactHeight].length(v);
    }
    put_keys(&o[kFactKey], keys);
    std::vector<const Thing*> list;
    for (const Thing& t : things) list.push_back(&t);
    std::sort(list.begin(), list.end(), [](const Thing* a, const Thing* b) { return a->id < b->id; });
    keys.clear();
    for (const Thing* t : list) {
        keys.push_back(t->id);
        const bool placed = t->placed && !t->columns.empty();
        o[kThing].byte(placed);
        if (placed) o[kAt].length(t->at.x / 10), o[kAt].length(t->at.y / 10), o[kAt].length(t->at.z / 10);  // told apart at 30 cm
        put_places(o[kGround], t->columns), put_places(o[kPatches], t->patches);
    }
    put_keys(&o[kThingKey], keys);
    std::string all(reinterpret_cast<const char*>(&rules), 4);
    for (const Pen& p : o) {
        const auto n = static_cast<uint32_t>(p.s.size());
        all.append(reinterpret_cast<const char*>(&n), 4);
    }
    for (const Pen& p : o) all += p.s;
    const uint64_t sum = checksum(all);
    return std::string(kMagic, sizeof kMagic) + std::string(reinterpret_cast<const char*>(&sum), 8) + all;
}

std::optional<ReadyMap> ReadyMap::read(std::string_view bytes) {
    constexpr size_t kSummed = sizeof kMagic + 8, kStart = kSummed + 4, kLengths = 4 * kStreams;
    if (bytes.size() < kStart + kLengths || std::memcmp(bytes.data(), kMagic, sizeof kMagic) != 0) return std::nullopt;
    uint64_t sum;
    std::memcpy(&sum, bytes.data() + sizeof kMagic, 8);
    if (sum != checksum(bytes.substr(kSummed))) return std::nullopt;
    std::array<Eye, kStreams> in;
    size_t at = kStart + kLengths;
    for (size_t i = 0; i < kStreams; ++i) {
        uint32_t n;
        std::memcpy(&n, bytes.data() + kStart + 4 * i, 4);
        if (n > bytes.size() - at) return std::nullopt;
        in[i].s = bytes.substr(at, n);
        at += n;
    }
    const auto ok = [&] { return std::all_of(in.begin(), in.end(), [](const Eye& e) { return e.ok; }); };
    ReadyMap m;
    std::memcpy(&m.rules, bytes.data() + kSummed, 4);
    Eye& head = in[kHead];
    m.level = head.text();
    for (double* d : numbers(m.limits)) *d = head.raw<double>();
    m.limits.can_jump = head.byte(), m.limits.gravity_while_jumping = head.byte(), m.limits.falls_reset = head.byte();
    for (uint64_t n = head.number(); n && head.ok; --n) m.bare.push_back(head.raw<double>());
    {
        int x = 0, y = 0;
        double z = 0;
        for (uint64_t n = head.number(); n && head.ok; --n) {
            x += static_cast<int>(head.whole()), y += static_cast<int>(head.whole()), z += head.length();
            m.border_.push_back({pair_key(x, y), static_cast<float>(z)});
        }
    }
    const uint64_t columns = head.number();
    if (!head.ok || columns > in[kPlace].s.size()) return std::nullopt;
    for (uint64_t n = head.number(); n && head.ok; --n) {
        Way w;
        w.actor = head.text(), w.move = static_cast<Move>(head.byte()), w.unsure = head.byte(), w.radius = head.length();
        for (double* v : {&w.from.x, &w.from.y, &w.from.z, &w.to.x, &w.to.y, &w.to.z}) *v = head.length();
        m.ways.push_back(std::move(w));
    }
    m.columns_.resize(columns);
    m.at_.reserve(columns);
    int x = 0, y = 0;
    for (size_t i = 0; i < columns; ++i) {
        Column& c = m.columns_[i];
        x += static_cast<int>(in[kPlace].whole()), y += static_cast<int>(in[kPlace].whole());
        c.key = pair_key(x, y);
        const uint64_t looked = in[kCount].number(), floors = in[kCount].number();
        if (!ok() || looked > in[kLooked].s.size() || floors > in[kHeight].s.size()) return std::nullopt;
        const Column* near = beside(m.at_, m.columns_, i, x, y);
        double from = 0;
        for (uint64_t k = 0; k < floors; ++k) {
            if (near) {
                const uint64_t by = in[kHeight].number();
                if (by >= near->floors.size()) return std::nullopt;
                from = near->floors[by].z;
            }
            Floor f;
            f.z = from = from + in[kHeight].length();
            f.dx = in[kSide].length(), f.dy = in[kSide].length();
            c.floors.push_back(f);
        }
        const double top = c.floors.empty() ? 0 : c.floors[0].z;
        for (uint64_t k = 0; k < looked; ++k) {
            const double b = top + in[kLooked].length(), t = top + in[kLooked].length();
            c.looked.push_back({static_cast<float>(b), static_cast<float>(t)});
        }
        m.at_[c.key] = static_cast<uint32_t>(i);
    }
    if (!ok()) return std::nullopt;
    for (size_t i = 0; i < columns; ++i) {
        const Column& c = m.columns_[i];
        const auto [cx, cy] = patch_xy(c.key);
        while (uint64_t n = in[kSteps].number()) {
            const uint64_t a = node_at(cx, cy, get_level(in[kTo], in[kOdd], &c));
            for (; n && ok(); --n) {
                int way = in[kWay].byte(), kind = 0, dx = way / 3 - 1, dy = way % 3 - 1, clear = 0;
                if (way == 9) kind = in[kWay].byte(), dx = in[kWay].byte() - kReach, dy = in[kWay].byte() - kReach;
                const uint64_t b = get_level(in[kTo], in[kOdd], m.column(pair_key(cx + dx, cy + dy)), &clear);
                m.add_edge(a, node_at(cx + dx, cy + dy, b), static_cast<uint8_t>(kind), clear);
            }
            if (!ok()) return std::nullopt;
        }
    }
    x = y = 0;
    while (!in[kTryAt].done() && ok()) {
        NavGrid::Try t{};
        x += static_cast<int>(in[kTryAt].whole()), y += static_cast<int>(in[kTryAt].whole());
        t.a = node_at(x, y, get_level(in[kTryTo], in[kOdd], m.column(pair_key(x, y))));
        const int bx = x + static_cast<int>(in[kTryAt].whole()), by = y + static_cast<int>(in[kTryAt].whole());
        t.b = node_at(bx, by, get_level(in[kTryTo], in[kOdd], m.column(pair_key(bx, by))));
        const int f = in[kTryHow].byte();
        t.pillar = f & 1, t.works = f & 2, t.climb = f & 4;
        t.move = static_cast<Move>(in[kTryHow].byte());
        t.cost = in[kTryNumber].length(), t.runup = in[kTryNumber].length(), t.middle = in[kTryNumber].length();
        m.tries_.push_back(t);
    }
    for (Keys k{&in[kFactKey]}; !in[kFactHow].done() && ok();) {
        const int how = in[kFactHow].byte();
        const uint64_t key = k.next();
        m.facts_.push_back({key, how < 2 ? static_cast<float>(how) : how == 2 ? kNoGround : static_cast<float>(in[kFactHeight].length())});
    }
    for (Keys k{&in[kThingKey]}; !in[kThing].done() && ok();) {
        Thing t;
        t.id = k.next();
        t.placed = in[kThing].byte();
        if (t.placed) t.at.x = in[kAt].length() * 10, t.at.y = in[kAt].length() * 10, t.at.z = in[kAt].length() * 10;
        t.columns = get_places(in[kGround]), t.patches = get_places(in[kPatches]);
        m.things.push_back(std::move(t));
    }
    if (!ok()) return std::nullopt;
    m.settle();
    return m;
}

}  // namespace e33::core
