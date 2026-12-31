#include "core/explored.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <numeric>
#include <queue>
#include <sstream>

namespace e33::core {
namespace {

constexpr std::string_view kHead = "# Painted Access: explored ground, 1";
constexpr std::string_view kSlotHead = "# Painted Access: playthrough, 1";

double apart(const P3& a, const P3& b) { return std::hypot(a.x - b.x, a.y - b.y); }

// The parts something falls into.
struct Joined {
    std::vector<int> up;
    explicit Joined(size_t n) : up(n) { std::iota(up.begin(), up.end(), 0); }
    int of(int i) {
        while (up[i] != i) i = up[i] = up[up[i]];
        return i;
    }
    void join(int a, int b) { up[of(a)] = of(b); }
};

std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> out;
    while (!text.empty()) {
        const size_t n = text.find('\n');
        std::string_view l = text.substr(0, n);
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        out.push_back(l);
        if (n == std::string_view::npos) break;
        text.remove_prefix(n + 1);
    }
    return out;
}

}  // namespace

uint64_t Explored::key(const P3& p) {
    const auto q = [](double v) { return static_cast<uint64_t>(static_cast<int64_t>(std::floor(v / kStep)) & 0x1FFFFF); };
    return (q(p.x) << 42) | (q(p.y) << 21) | q(p.z);
}

bool Explored::walk(const P3& feet) {
    bool news = false;
    if (squares_.try_emplace(key(feet), static_cast<int>(walked_.size())).second) {
        walked_.push_back(feet);
        news = true;
    }
    for (size_t i = spots_.size(); i-- > 0;) {
        const Spot& s = spots_[i];
        if (!s.thing.empty() || apart(s.at, feet) > 250 || std::fabs(s.at.z - feet.z) > 200) continue;
        // Got to, though its square may already have a point: so a look never brings it back.
        if (!s.hidden) walked_.push_back(s.at);
        spots_.erase(spots_.begin() + static_cast<ptrdiff_t>(i));
        news = true;
    }
    return news;
}

bool Explored::walked_near(const P3& p, double range) const {
    return std::any_of(walked_.begin(), walked_.end(), [&](const P3& w) { return apart(w, p) <= range && std::fabs(w.z - p.z) <= 300; });
}

bool Explored::add_thing(const std::string& id, const P3& at) {
    if (id.empty() || std::any_of(spots_.begin(), spots_.end(), [&](const Spot& s) { return s.thing == id; })) return false;
    spots_.push_back({at, false, id});
    return true;
}

bool Explored::remove_thing(const std::string& id) {
    return !id.empty() && std::erase_if(spots_, [&](const Spot& s) { return s.thing == id; }) > 0;
}

bool Explored::has(const P3& at) const {
    return std::any_of(spots_.begin(), spots_.end(), [&](const Spot& s) { return apart(s.at, at) <= 10 && std::fabs(s.at.z - at.z) <= 10; });
}

std::optional<bool> Explored::hide(const P3& at) {
    for (Spot& s : spots_) {
        if (apart(s.at, at) > 10 || std::fabs(s.at.z - at.z) > 10) continue;
        s.hidden = !s.hidden;
        return s.hidden;
    }
    return std::nullopt;
}

void Explored::look(const Look& l) {
    const int n = static_cast<int>(l.ground.size());
    if (!n) return;
    std::unordered_map<uint64_t, int> index;
    std::unordered_map<uint64_t, std::vector<int>> columns;
    index.reserve(l.ground.size() * 2);
    columns.reserve(l.ground.size() * 2);
    const auto column = [](int x, int y) { return (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32) | static_cast<uint32_t>(y); };
    std::vector<char> open(l.ground.size());  // it goes on from there, or may
    for (int i = 0; i < n; ++i) {
        const auto& g = l.ground[i];
        index.emplace(g.key, i);
        if (g.done) columns[column(g.ix, g.iy)].push_back(i);
        if (apart(g.at, l.start) > l.range - 300 || (g.cost < 1e7 && g.cost > l.cost - 300)) open[i] = 1;
    }
    // The places a step from each. Two squares side by side with a wall between can't both be stood in: the body is wider.
    const double rise = 1.5 * l.cell;
    const auto next = [&](int i, auto&& fn) {
        const auto& g = l.ground[i];
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dy = -1; dy <= 1; ++dy) {
                const auto it = dx || dy ? columns.find(column(g.ix + dx, g.iy + dy)) : columns.end();
                if (it == columns.end()) continue;
                for (int j : it->second) {
                    if (std::fabs(l.ground[j].at.z - g.at.z) <= rise) fn(j);
                }
            }
        }
    };
    std::unordered_map<int, std::vector<int>> across;  // jumps, drops, climbs and the like
    for (int i = 0; i < n; ++i) {
        const auto& g = l.ground[i];
        const auto from = g.has_from ? index.find(g.from) : index.end();
        if (from == index.end()) continue;
        if (!g.done) open[from->second] = 1;
        else if (!g.walk) across[from->second].push_back(i);
    }

    // How far each place is from walked ground.
    std::vector<double> far_off(l.ground.size(), 1e18);
    using Turn = std::pair<double, int>;
    std::priority_queue<Turn, std::vector<Turn>, std::greater<>> turns;
    const int reach = static_cast<int>(std::ceil(100 / l.cell));
    for (const P3& w : walked_) {
        const int cx = static_cast<int>(std::floor(w.x / l.cell)), cy = static_cast<int>(std::floor(w.y / l.cell));
        for (int dx = -reach; dx <= reach; ++dx) {
            for (int dy = -reach; dy <= reach; ++dy) {
                const auto it = columns.find(column(cx + dx, cy + dy));
                if (it == columns.end()) continue;
                for (int j : it->second) {
                    if (far_off[j] == 0 || std::fabs(l.ground[j].at.z - w.z) > 150) continue;
                    far_off[j] = 0;
                    turns.push({0, j});
                }
            }
        }
    }
    while (!turns.empty()) {
        const auto [d, i] = turns.top();
        turns.pop();
        if (d > far_off[i] || d > kSee) continue;
        const auto to = [&](int j, double by) {
            if (d + by >= far_off[j]) return;
            far_off[j] = d + by;
            turns.push({d + by, j});
        };
        next(i, [&](int j) { to(j, apart(l.ground[i].at, l.ground[j].at)); });
        if (const auto it = across.find(i); it != across.end()) {
            for (int j : it->second) to(j, kCross);
        }
    }
    const auto seen = [&](int i) { return l.ground[i].done && far_off[i] <= kSee; };

    // The joined ground in each square of 15 m.
    Joined in_square(l.ground.size());
    const auto square = [](const P3& p) { return std::pair(std::floor(p.x / kArea), std::floor(p.y / kArea)); };
    for (int i = 0; i < n; ++i) {
        if (!seen(i)) continue;
        next(i, [&](int j) {
            if (j < i && seen(j) && square(l.ground[i].at) == square(l.ground[j].at)) in_square.join(i, j);
        });
    }
    struct Piece {
        double size = 0;  // m2
        bool been = false;
        bool out = false;  // by an exit, or hidden
    };
    std::unordered_map<int, Piece> pieces;
    for (int i = 0; i < n; ++i) {
        if (!seen(i)) continue;
        Piece& p = pieces[in_square.of(i)];
        p.size += l.cell * l.cell / 10000;
        p.been = p.been || far_off[i] <= 250;
        const auto close = [&](const P3& at, double by) { return apart(at, l.ground[i].at) <= by && std::fabs(at.z - l.ground[i].at.z) <= 500; };
        p.out = p.out || std::any_of(l.exits.begin(), l.exits.end(), [&](const P3& e) { return close(e, kExit); });
        for (const Spot& s : spots_) p.out = p.out || (s.hidden && s.thing.empty() && close(s.at, kHide));
    }
    const auto left = [&](int i) {
        const Piece& p = pieces.at(in_square.of(i));
        return !p.been && !p.out && p.size >= kSmall;
    };
    // Those side by side are one spot.
    Joined groups(l.ground.size());
    for (int i = 0; i < n; ++i) {
        if (!seen(i) || !left(i)) continue;
        groups.join(i, in_square.of(i));
        next(i, [&](int j) {
            if (j < i && seen(j) && left(j)) groups.join(i, j);
        });
    }
    struct Group {
        double nearest = 1e18, deepest = 0;
        int first = -1;     // where it begins, as seen from the walked ground
        bool open = false;  // it goes on past what's seen
        std::optional<Spot> old;
        std::vector<int> all;
    };
    std::unordered_map<int, Group> found;
    for (int i = 0; i < n; ++i) {
        if (!seen(i) || !left(i)) continue;
        Group& g = found[groups.of(i)];
        g.all.push_back(i);
        if (far_off[i] < g.nearest) g.nearest = far_off[i], g.first = i;
        g.deepest = std::max(g.deepest, far_off[i]);
        g.open = g.open || open[i] || far_off[i] > kSee - 200;
    }

    // What becomes of the spots there were.
    std::vector<Spot> now;
    for (Spot& s : spots_) {
        if (s.hidden || !s.thing.empty()) {
            now.push_back(std::move(s));
            continue;
        }
        int at = -1;
        double best = 150;
        const int cx = static_cast<int>(std::floor(s.at.x / l.cell)), cy = static_cast<int>(std::floor(s.at.y / l.cell));
        for (int dx = -2; dx <= 2; ++dx) {
            for (int dy = -2; dy <= 2; ++dy) {
                const auto it = columns.find(column(cx + dx, cy + dy));
                if (it == columns.end()) continue;
                for (int j : it->second) {
                    const double d = std::hypot(apart(l.ground[j].at, s.at), l.ground[j].at.z - s.at.z);
                    if (d < best && seen(j)) best = d, at = j;
                }
            }
        }
        if (at < 0) {
            now.push_back(std::move(s));  // not looked at this time
            continue;
        }
        const Piece& p = pieces.at(in_square.of(at));
        if (p.been || p.out) continue;
        if (!left(at)) {  // too little of it seen this time
            now.push_back(std::move(s));
            continue;
        }
        Group& g = found.at(groups.of(at));
        if (!g.old) g.old = std::move(s);  // the first there was stays: one picked doesn't move about
    }
    for (auto& [_, g] : found) {
        if (!g.open && g.deepest <= kNook) continue;
        if (g.old) {
            now.push_back(std::move(*g.old));
            continue;
        }
        // A few metres into its first piece of ground, so that getting there is being in it.
        const int piece = in_square.of(g.first);
        int at = g.first;
        for (int i : g.all) {
            if (in_square.of(i) != piece) continue;
            const double want = g.nearest + 300;
            if (std::fabs(far_off[i] - want) < std::fabs(far_off[at] - want)) at = i;
        }
        now.push_back({l.ground[at].at, false, {}});
    }
    std::sort(now.begin(), now.end(), [](const Spot& a, const Spot& b) { return std::tie(a.at.x, a.at.y, a.at.z) < std::tie(b.at.x, b.at.y, b.at.z); });
    spots_ = std::move(now);
}

std::optional<P3> Explored::to_check(const P3& from, double range) {
    const Spot* best = nullptr;
    size_t walked_by = 0;
    for (const Spot& s : spots_) {
        if (s.hidden || !s.thing.empty() || apart(s.at, from) > range || (best && apart(s.at, from) >= apart(best->at, from))) continue;
        const auto by = static_cast<size_t>(std::count_if(walked_.begin(), walked_.end(), [&](const P3& w) { return apart(w, s.at) <= kSee + 500; }));
        if (const auto it = checked_.find(key(s.at)); it != checked_.end() && by < it->second + 4) continue;
        best = &s;
        walked_by = by;
    }
    if (!best) return std::nullopt;
    checked_[key(best->at)] = walked_by;
    return best->at;
}

bool Explored::take(const Explored& looked) {
    std::vector<Spot> now;
    for (const Spot& s : spots_) {
        if (s.hidden || !s.thing.empty()) now.push_back(s);
    }
    for (const Spot& s : looked.spots_) {
        if (s.hidden || !s.thing.empty()) continue;
        const bool gone = std::any_of(now.begin(), now.end(), [&](const Spot& o) { return o.hidden && o.thing.empty() && apart(o.at, s.at) <= 10 && std::fabs(o.at.z - s.at.z) <= 10; });
        // Walked to since the copy was made.
        const bool been = std::any_of(walked_.begin() + static_cast<ptrdiff_t>(std::min(looked.walked_.size(), walked_.size())), walked_.end(),
                                      [&](const P3& w) { return apart(w, s.at) <= 250 && std::fabs(w.z - s.at.z) <= 200; });
        if (!gone && !been) now.push_back(s);
    }
    const auto same = [&] {
        if (now.size() != spots_.size()) return false;
        for (const Spot& s : now) {
            if (std::none_of(spots_.begin(), spots_.end(), [&](const Spot& o) { return o.at.x == s.at.x && o.at.y == s.at.y && o.at.z == s.at.z; })) return false;
        }
        return true;
    }();
    spots_ = std::move(now);
    return !same;
}

std::string Explored::text() const {
    std::string out(kHead);
    out += "\n# walked, spot, hidden: x y z in cm; shut: the same, and what's in the way\n";
    for (const P3& p : walked_) out += std::format("w {:.0f} {:.0f} {:.0f}\n", p.x, p.y, p.z);
    for (const Spot& s : spots_) {
        out += std::format("{} {:.0f} {:.0f} {:.0f}", !s.thing.empty() ? (s.hidden ? "shut_hidden" : "shut") : s.hidden ? "hidden" : "spot", s.at.x, s.at.y, s.at.z);
        out += (s.thing.empty() ? "" : " " + s.thing) + "\n";
    }
    return out;
}

std::optional<Explored> Explored::parse(std::string_view text) {
    const auto lines = lines_of(text);
    if (lines.empty() || lines[0] != kHead) return std::nullopt;
    Explored out;
    for (std::string_view l : lines) {
        std::istringstream in{std::string(l)};
        std::string kind, thing;
        P3 p;
        if (!(in >> kind >> p.x >> p.y >> p.z)) continue;
        std::getline(in >> std::ws, thing);
        if (kind == "w") {
            out.squares_.try_emplace(key(p), static_cast<int>(out.walked_.size()));
            out.walked_.push_back(p);
        } else if (kind == "spot" || kind == "hidden") {
            out.spots_.push_back({p, kind == "hidden", {}});
        } else if ((kind == "shut" || kind == "shut_hidden") && !thing.empty()) {
            out.spots_.push_back({p, kind == "shut_hidden", thing});
        }
    }
    return out;
}

std::string Playthrough::text() const { return std::format("{}\nplayed {:.0f}\nfinished {}\n", kSlotHead, played, finished); }

std::optional<Playthrough> Playthrough::parse(std::string_view text) {
    const auto lines = lines_of(text);
    if (lines.empty() || lines[0] != kSlotHead) return std::nullopt;
    Playthrough out;
    for (std::string_view l : lines) {
        std::istringstream in{std::string(l)};
        std::string kind;
        double v = 0;
        if (!(in >> kind >> v)) continue;
        if (kind == "played") out.played = v;
        else if (kind == "finished") out.finished = static_cast<int>(v);
    }
    return out;
}

}  // namespace e33::core
