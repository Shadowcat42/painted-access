#include "core/ways.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <set>

#include "core/message.h"
#include "core/strings.h"

namespace e33::core {

namespace {

constexpr double kCellArea = 0.25;  // square metres: the map's 50 cm columns
constexpr double kStrip = 1.2;      // metres

struct Piece {
    int level = 0;
    std::vector<int> spots;
    std::vector<int> out;  // pieces further on
    std::vector<int> in;   // and nearer ones that lead here
    double width() const { return static_cast<double>(spots.size()) * kCellArea; }  // slices are 1 m deep
};

// What has been reached at one level: its pieces, and those a drop leads to that lie further out.
struct Front {
    int level = 0;
    std::set<int> now, later;
    bool alive() const { return !now.empty() || !later.empty(); }
};

struct Finder {
    const std::vector<Planner::Spot>& spots;
    const WaySettings& s;
    const std::function<bool(const P3&)>& visible;
    std::vector<Piece> pieces{};
    int last = 0;  // the outermost level

    Front next(const Front& f) const {
        Front n;
        n.level = f.level + 1;
        for (int p : f.later) (pieces[static_cast<size_t>(p)].level <= n.level ? n.now : n.later).insert(p);
        for (int p : f.now) {
            for (int q : pieces[static_cast<size_t>(p)].out) (pieces[static_cast<size_t>(q)].level <= n.level ? n.now : n.later).insert(q);
        }
        return n;
    }
    double width(const Front& f) const {
        double w = 0;
        for (int p : f.now) w += pieces[static_cast<size_t>(p)].width();
        return w;
    }

    // The width round level `i` of an arm, over three slices: one alone can be a sliver where the slices
    // bend round a corner.
    template <class Run>
    double width_at(const Run& run, size_t i) const {
        double w = 0;
        int n = 0;
        for (size_t k = i ? i - 1 : 0; k <= i + 1 && k < run.size(); ++k) {
            if (run[k].now.empty()) continue;
            w += width(run[k]);
            ++n;
        }
        return n ? w / n : 0;
    }

    // One of the ways a front divides into, followed to its end.
    struct Arm {
        Front first;
        std::vector<Front> run;  // from the level after the division on
        int end = 0;             // the last level it reaches
    };
    Arm follow(Front f) const {
        Arm a;
        a.first = f;
        a.end = f.level - 1;
        while (f.alive() && f.level <= last) {
            if (!f.now.empty()) a.end = f.level;
            a.run.push_back(f);
            f = next(f);
        }
        return a;
    }
    static Front join(const Front& a, const Front& b) {
        Front f = a;
        f.now.insert(b.now.begin(), b.now.end());
        f.later.insert(b.later.begin(), b.later.end());
        return f;
    }

    // Goes on far enough, and is a passage at some point: longer from there on than it's wide. The
    // corner of a room narrows too, but only as much as it's nearly over.
    bool goes_on(const Arm& a, int from) const {
        if (a.end - from < s.depth) return false;
        if (a.end >= last) return true;
        for (size_t i = 0; i < a.run.size(); ++i) {
            const double rest = a.end - a.run[i].level;
            if (rest < s.depth) break;
            if (!a.run[i].now.empty() && width_at(a.run, i) <= 0.8 * rest) return true;
        }
        return false;
    }

    // Where a way begins, for its direction: the narrowest place within 10 m, the nearer the better.
    const Front* mouth(const Arm& a) const {
        const Front* best = nullptr;
        double best_w = 0;
        const int first = std::max(a.first.level, 3);
        for (size_t i = 0; i < a.run.size(); ++i) {
            const Front& f = a.run[i];
            if (f.now.empty() || (f.level < first && a.end > first)) continue;
            if (best && f.level > first + 10) break;
            const double w = width_at(a.run, i) + 0.3 * (f.level - first);
            if (!best || w < best_w) {
                best = &f;
                best_w = w;
            }
        }
        return best;
    }
    P3 middle(const Front& f) const {
        double x = 0, y = 0, z = 0, n = 0;
        for (int p : f.now) {
            for (int i : pieces[static_cast<size_t>(p)].spots) {
                const P3& a = spots[static_cast<size_t>(i)].at;
                x += a.x, y += a.y, z += a.z, n += 1;
            }
        }
        const P3 c{x / n, y / n, z / n};
        P3 best{};
        double d = 1e18;
        for (int p : f.now) {
            for (int i : pieces[static_cast<size_t>(p)].spots) {
                const P3& a = spots[static_cast<size_t>(i)].at;
                const double e = flat_distance(a, c) + std::fabs(a.z - c.z);
                if (e < d) d = e, best = a;
            }
        }
        return best;
    }

    Way describe(const Arm& a) const {
        Way w;
        w.length = a.end >= last ? s.range : a.end;
        const Front* m = mouth(a);
        if (!m) return w;
        w.mouth = middle(*m);
        w.distance = m->level;
        w.width = width_at(a.run, static_cast<size_t>(m - a.run.data()));
        const Front* past = m;
        for (const Front& f : a.run) {
            if (f.now.empty() || f.level < m->level) continue;
            if (f.level <= m->level + 5) past = &f;
            if (f.level > m->level + 6) break;
            for (int p : f.now) {
                for (int i : pieces[static_cast<size_t>(p)].spots) w.ground.push_back({spots[static_cast<size_t>(i)].at, f.level - m->level});
            }
        }
        w.rise = middle(*past).z - spots.front().at.z;
        for (int i = *std::min_element(pieces[static_cast<size_t>(*m->now.begin())].spots.begin(), pieces[static_cast<size_t>(*m->now.begin())].spots.end()); i > 0;
             i = spots[static_cast<size_t>(i)].parent) {
            w.drop = std::max(w.drop, spots[static_cast<size_t>(i)].drop);
        }
        return w;
    }

    void ways(Front f, std::vector<Arm>& out) const {
        const Arm whole = follow(f);
        while (f.alive() && f.level < s.see) {
            const Front n = next(f);
            if (n.now.size() + n.later.size() == 1) {
                if (whole.end - f.level < s.depth) break;
                f = n;
                continue;
            }
            std::vector<Arm> arms;
            for (int p : n.now) arms.push_back(follow({n.level, {p}, {}}));
            for (int p : n.later) arms.push_back(follow({n.level, {}, {p}}));
            // Those that soon meet again are one.
            for (bool merged = true; merged;) {
                merged = false;
                for (size_t i = 0; i < arms.size() && !merged; ++i) {
                    for (size_t j = i + 1; j < arms.size() && !merged; ++j) {
                        if (!meet(arms[i], arms[j])) continue;
                        arms[i] = follow(join(arms[i].first, arms[j].first));
                        arms.erase(arms.begin() + static_cast<std::ptrdiff_t>(j));
                        merged = true;
                    }
                }
            }
            std::erase_if(arms, [&](const Arm& a) { return !goes_on(a, f.level); });
            if (arms.empty()) break;
            if (arms.size() > 1) {
                std::vector<const Arm*> seen;
                for (const Arm& a : arms) {
                    const Front* m = mouth(a);
                    if (m && m->level <= s.see && visible(middle(*m))) seen.push_back(&a);
                }
                if (seen.size() < 2 && f.level > 3) break;
                for (const Arm* a : seen) ways(a->first, out);
                return;
            }
            f = arms.front().first;
        }
        out.push_back(whole);
    }

    // Whether an arm that ends runs beside or back into ground reached another way, not into a dead end.
    bool comes_back(const Arm& a) const {
        if (a.end >= last) return false;
        std::set<int> own;
        for (const Front& f : a.run) own.insert(f.now.begin(), f.now.end());
        const Front* m = mouth(a);
        for (const Front& f : a.run) {
            if (!m || f.level <= m->level) continue;
            for (int p : f.now) {
                for (int q : pieces[static_cast<size_t>(p)].in) {
                    if (!own.contains(q)) return true;
                }
            }
        }
        return false;
    }

    // The same way found twice: from two sides of something, or as strips of one passage. They have the
    // same mouth, or the ground past both mouths is soon the same.
    bool same(const Arm& a, const Arm& b) const {
        const Front *ma = mouth(a), *mb = mouth(b);
        if (!ma || !mb) return false;
        if (ma->now == mb->now) return true;
        const int from = std::max(ma->level, mb->level);
        for (const Front& f : a.run) {
            if (f.level < from || f.level > from + s.depth) continue;
            for (const Front& g : b.run) {
                if (g.level != f.level) continue;
                for (int p : f.now) {
                    if (g.now.contains(p)) return true;
                }
            }
        }
        return false;
    }
    std::vector<Way> distinct(const std::vector<Arm>& arms) const {
        std::vector<const Arm*> kept;
        auto wide = [&](const Arm& a) {
            const Front* m = mouth(a);
            return m ? width_at(a.run, static_cast<size_t>(m - a.run.data())) : 0;
        };
        for (const Arm& a : arms) {
            // A strip where the ways round something close up again: a rock in a field, not a passage.
            if (arms.size() > 1 && wide(a) < kStrip && comes_back(a)) continue;
            const auto it = std::find_if(kept.begin(), kept.end(), [&](const Arm* k) { return same(*k, a); });
            if (it == kept.end()) kept.push_back(&a);
            else if (wide(a) > wide(**it)) *it = &a;
        }
        std::vector<Way> out;
        for (const Arm* a : kept) out.push_back(describe(*a));
        return out;
    }
    bool meet(const Arm& a, const Arm& b) const {
        const size_t n = std::min({a.run.size(), b.run.size(), static_cast<size_t>(s.rejoin)});
        for (size_t i = 0; i < n; ++i) {
            for (int p : a.run[i].now) {
                if (b.run[i].now.contains(p)) return true;
            }
        }
        return false;
    }
};

}  // namespace

std::vector<Way> find_ways(const std::vector<Planner::Spot>& spots, const std::vector<std::pair<int, int>>& joined, const WaySettings& s,
                           const std::function<bool(const P3&)>& visible) {
    if (spots.size() < 2) return {};
    Finder f{spots, s, visible};
    f.last = static_cast<int>(s.range) - 1;
    auto level = [&](int i) { return static_cast<int>(spots[static_cast<size_t>(i)].cost / 100); };

    std::vector<int> root(spots.size());
    std::iota(root.begin(), root.end(), 0);
    auto find = [&](int i) {
        while (root[static_cast<size_t>(i)] != i) i = root[static_cast<size_t>(i)] = root[static_cast<size_t>(root[static_cast<size_t>(i)])];
        return i;
    };
    for (const auto& [a, b] : joined) {
        if (level(a) == level(b)) root[static_cast<size_t>(find(a))] = find(b);
    }
    std::vector<int> piece(spots.size(), -1);
    for (int i = 0; i < static_cast<int>(spots.size()); ++i) {
        if (level(i) > f.last) continue;
        int& p = piece[static_cast<size_t>(find(i))];
        if (p < 0) {
            p = static_cast<int>(f.pieces.size());
            f.pieces.push_back({level(i), {}, {}});
        }
        f.pieces[static_cast<size_t>(p)].spots.push_back(i);
    }
    auto lead = [&](int a, int b) {
        if (level(a) > level(b)) std::swap(a, b);
        if (level(a) == level(b) || level(b) > f.last) return;
        f.pieces[static_cast<size_t>(piece[static_cast<size_t>(find(a))])].out.push_back(piece[static_cast<size_t>(find(b))]);
    };
    for (const auto& [a, b] : joined) lead(a, b);
    for (int i = 0; i < static_cast<int>(spots.size()); ++i) {
        if (spots[static_cast<size_t>(i)].parent >= 0) lead(spots[static_cast<size_t>(i)].parent, i);
    }
    for (Piece& p : f.pieces) {
        std::sort(p.out.begin(), p.out.end());
        p.out.erase(std::unique(p.out.begin(), p.out.end()), p.out.end());
    }
    for (int i = 0; i < static_cast<int>(f.pieces.size()); ++i) {
        for (int q : f.pieces[static_cast<size_t>(i)].out) f.pieces[static_cast<size_t>(q)].in.push_back(i);
    }
    std::vector<Finder::Arm> arms;
    f.ways({0, {piece[static_cast<size_t>(find(0))]}, {}}, arms);
    return f.distinct(arms);
}

bool ForkWatch::reached(const P3& feet, const std::vector<Way>& ways) {
    std::erase_if(told_, [&](const P3& p) { return flat_distance(p, feet) > kAway || std::fabs(p.z - feet.z) > kAway; });
    if (ways.size() < 3) return false;
    std::vector<double> d;
    for (const Way& w : ways) d.push_back(w.distance);
    std::sort(d.begin(), d.end());
    if (d[2] > kReach) return false;
    for (const P3& p : told_) {
        if (flat_distance(p, feet) < kNear) return false;
    }
    told_.push_back(feet);
    return true;
}

std::string describe_way(const Way& w, const WayWords& words) {
    // The width is where the body's middle can be: a gap that just lets it through has next to none.
    constexpr double kNarrow = 2, kWide = 8;  // metres
    constexpr double kSlope = 150;            // cm, by 5 m past the mouth
    MessageBuilder mb;
    mb.add(words.direction);
    mb.add_if(words.low, strings::way_low);
    if (!words.low) mb.add_if(w.width < kNarrow, strings::way_narrow);
    mb.add_if(w.width >= kWide, strings::way_wide);
    if (w.drop >= 100) mb.add(strings::way_drop);
    else if (std::fabs(w.rise) >= kSlope) mb.add(w.rise > 0 ? strings::way_up : strings::way_down);
    if (words.came_from) mb.add(strings::way_back);
    else mb.add_if(words.walked, strings::way_walked);
    return mb.build();
}

}  // namespace e33::core
