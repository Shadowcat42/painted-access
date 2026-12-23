// Pétanks in the explorable world: what they and their bases are called, and the chase. Read from the
// game's scripts (docs/navigation.md, Pétanks):
// - it notices the player within DetectionDistance and runs to one of the points linked to the one it's
//   at (BP_FleePoint), the one most directly away from the player;
// - touching it starts the fight only at the end point, which lies on the glowing base. Strikes never do.
// So guide and autowalk lead not to it but to where it can be sent the right way from, then at it.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <string>
#include <vector>

#include "core/herd.h"
#include "core/strings.h"
#include "log.h"
#include "ui/modules.h"

namespace e33::ui::petank {

namespace {

using engine::Vec3;

constexpr std::string_view kClass = "BP_EnemyWorld_Petank_Parent_C";
constexpr std::string_view kAlpha = "BP_EnemyWorld_Petank_Alpha_C";
constexpr std::string_view kBase = "BP_PetankBase_C";
constexpr uint8_t kFleeing = 3;        // E_AiStates
constexpr double kSureStart = 0.15;    // herd_margin to walk at it from...
constexpr double kSureKeep = 0.03;     // ...and to go on once doing so
constexpr uint64_t kLookMs = 100;

uint64_t now_ms() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::optional<Vec3> location(Obj a) {
    engine::Call c(a, "K2_GetActorLocation");
    if (c && c.invoke()) return c.vec();
    return std::nullopt;
}

core::P3 p3(const Vec3& v) { return {v.x, v.y, v.z}; }
Vec3 vec(const core::P3& p) { return {p.x, p.y, p.z}; }
double flat(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }

Obj flee_point(Obj pet) { return engine::obj_prop(engine::obj_prop(pet, "BT_FleeAiComponent"), "CurrentFleePoint"); }

// The points it can get to, from the one it's at (index 0). Those not loaded yet are left out; with the
// end among them, the point nearest the base stands in for it.
std::vector<core::HerdPoint> read_points(Obj pet, Obj from) {
    std::vector<Obj> found{from};
    std::vector<core::HerdPoint> points;
    for (size_t i = 0; i < found.size() && i < 200; ++i) {
        core::HerdPoint p;
        const auto at = location(found[i]);
        if (at) p.at = p3(*at);
        p.end = engine::bool_prop(found[i], "IsEndLocation").value_or(false);
        for (Obj l : engine::obj_array_prop(found[i], "LinkedFleePoints")) {
            if (!l) continue;
            auto it = std::find(found.begin(), found.end(), l);
            if (it == found.end()) it = found.insert(found.end(), l);
            p.links.push_back(static_cast<int>(it - found.begin()));
        }
        points.push_back(std::move(p));
    }
    if (std::none_of(points.begin(), points.end(), [](const auto& p) { return p.end; })) {
        size_t best = 0;
        double best_d = 1e18;
        for (Obj b : engine::actors_of_class(pet, kBase)) {
            const auto at = location(b);
            if (!at) continue;
            for (size_t i = 0; i < points.size(); ++i) {
                const double d = flat(*at, vec(points[i].at));
                if (d < best_d) best_d = d, best = i;
            }
        }
        if (best > 0) points[best].end = true;
        log::write("nav", std::format("Pétank: none of its {} loaded points is the end; the one nearest its base is {:.0f} m from it", points.size(), best_d / 100));
    }
    return points;
}

struct State {
    engine::Ref pet, point;
    std::vector<core::HerdPoint> points;
    int want = -1;
    Chase chase;
    uint64_t looked = 0, read = 0;
    bool lost = false;  // no known way to its base (points not loaded)
    bool have_spot = false;
    Vec3 spot;
} g;

// Where to go round to: the surest spot that can be walked to, not much further than another.
Vec3 pick_spot(const Vec3& feet, double sight, double offset) {
    std::optional<Vec3> best, unknown;
    double best_score = -1e18;
    for (double times : {1.5, 1.25, 1.0}) {
        for (const auto& s : core::herd_spots(g.points, 0, g.want, sight * times + offset)) {
            if (s.margin < kSureStart) break;
            const Vec3 at = vec(s.at);
            const auto r = route::reach_of({}, at);
            if (r.reach == route::Reach::Unknown && !unknown) unknown = at;
            if (r.reach != route::Reach::Yes) continue;
            const double score = s.margin - flat(feet, at) / (sight * 8);
            if (score > best_score) best_score = score, best = at;
        }
        if (best) break;
    }
    if (best) return *best;
    if (unknown) return *unknown;
    const auto any = core::herd_spots(g.points, 0, g.want, sight * 1.5 + offset);
    return any.empty() ? vec(g.points[0].at) : vec(any.front().at);
}

}  // namespace

bool is(Obj a) { return engine::is_a(a, kClass); }
bool is_base(Obj a) { return engine::is_a(a, kBase); }

// E_PetankType, as GetPetankColor lights them. The chromatic one has a name of its own instead.
std::string_view colour(Obj a) {
    if (engine::is_a(a, kAlpha)) return {};
    const size_t t = engine::byte_prop(a, "PetankType").value_or(0);
    return t < strings::petank_colours.size() ? strings::petank_colours[t] : std::string_view();
}

// The base goes dark once its Pétank is beaten (Set Petank Base Visual: type 0, light 0).
bool base_lit(Obj base) { return engine::byte_prop(base, "PetankType").value_or(0) != 0; }

bool on_base(Obj pet) {
    Obj p = flee_point(pet);
    return p && engine::bool_prop(p, "IsEndLocation").value_or(false);
}

bool running(Obj pet) { return engine::byte_prop(pet, "CurrentAiState").value_or(0) == kFleeing; }

std::optional<Chase> chase(Obj pet, const Vec3& feet) {
    const uint64_t now = now_ms();
    const auto r = engine::ref(pet);
    if (r == g.pet && g.looked && now - g.looked < kLookMs) return g.lost ? std::nullopt : std::optional(g.chase);
    if (!(r == g.pet)) {
        g = State{};
        g.pet = r;
    }
    Obj at_point = flee_point(pet);
    const auto pos = location(pet);
    if (!at_point || !pos) return std::nullopt;
    g.looked = now;
    const bool moved = !(engine::ref(at_point) == g.point);
    if (moved || (g.lost && now - g.read > 5000)) {
        g.read = now;
        g.point = engine::ref(at_point);
        g.points = read_points(pet, at_point);
        g.want = core::herd_way(g.points, 0);
        g.have_spot = false;
        g.lost = !g.points[0].end && g.want < 0;
        if (moved) ++g.chase.hop;
        log::write("nav", std::format("Pétank at {} ({:.0f} {:.0f} {:.0f}), {} points, {}", engine::name(at_point), pos->x, pos->y, pos->z, g.points.size(),
                                      g.points[0].end ? std::string("its end point")
                                      : g.want < 0    ? std::string("no way to its base")
                                                      : std::format("to go to {:.0f} {:.0f}", g.points[g.want].at.x, g.points[g.want].at.y)));
    }
    Chase& c = g.chase;
    c.avoid = std::nullopt;
    c.goal = *pos;
    if (running(pet)) {
        c.stage = Stage::Running;
        return c;
    }
    if (g.lost) return std::nullopt;
    if (g.points[0].end) {
        c.stage = Stage::OnBase;
        return c;
    }
    const double sight = std::max(engine::number_prop(pet, "DetectionDistance").value_or(500), 300.0);
    const Vec3 point = vec(g.points[0].at);
    const double offset = std::min(flat(*pos, point), sight);  // where it was placed, up to 6 m from its first point
    const double sure = core::herd_margin(g.points, 0, g.want, p3(feet));
    const double off = flat(feet, point);
    const bool pushing = c.stage == Stage::Push;
    // At the spot it was sent to, a little off it is still good enough.
    const bool there = g.have_spot && flat(feet, g.spot) < 250;
    if (sure > (pushing || there ? kSureKeep : kSureStart) && off < sight * (pushing ? 3.0 : 2.2) + offset) {
        c.stage = Stage::Push;
        c.goal = point;
        return c;
    }
    if (!g.have_spot) {
        g.spot = pick_spot(feet, sight, offset);
        g.have_spot = true;
        log::write("nav", std::format("Pétank: go round to {:.0f} {:.0f}, {:.0f} m from it", g.spot.x, g.spot.y, flat(g.spot, *pos) / 100));
    }
    c.stage = Stage::Behind;
    c.goal = g.spot;
    c.avoid = *pos;
    c.avoid_radius = sight * 1.2;
    return c;
}

void forget() { g = State{}; }

}  // namespace e33::ui::petank
