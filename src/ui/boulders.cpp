// Gestral Beach's climb: the boulders that fall down it (docs/minigames.md, Climb). BP_GPE_FallingBoulderManager
// drops one or two at a time, each down one of its SplineList's paths, one path to a column of holds. A
// sighted player sees them come, burning; here each lane has a sound of its own, from its side of the climber,
// falling in pitch until the lane's next boulder is there, then a thump as it goes past. A silent lane has
// none above the climber.
//
// The manager drops the next ones by timer, which passes through the hook (SpawnBoulder): only then, and once
// on getting on the wall, are they looked for.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <numbers>
#include <vector>

#include "audio/audio.h"
#include "core/boulders.h"
#include "core/strings.h"
#include "log.h"
#include "ui/modules.h"

namespace e33::ui::boulders {

namespace {

using engine::Vec3;

constexpr std::string_view kManager = "BP_GPE_FallingBoulderManager_C";
constexpr std::string_view kBoulder = "BP_GPE_FallingBoulder_C";
constexpr size_t kSlot = 5, kLanes = 3;  // loop slots, after the balance tone's
constexpr uint64_t kFrameMs = 30;
constexpr uint64_t kSampleMs = 1800;
constexpr int kPathPoints = 60;

struct Lane {
    engine::Ref spline;
    core::BoulderPath path;
};
struct Falling {
    engine::Ref actor;
    size_t lane = 0;
    double rate = core::kBoulderMeanRate;
    bool timed = false;  // its own time and rate can be read
    bool coming = false;  // it has been heard above the climber
};

engine::Ref g_manager;
bool g_looked = false;    // for a manager, since getting on this wall
bool g_spawned = false;   // the game dropped some since the last look
uint64_t g_scanned = 0;
uint8_t g_state = 0;      // the climbing component's CurrentState, last frame
uint64_t g_hit_near = 0;  // when a boulder last met the climber, by the sums
uint64_t g_sample = 0;    // the glossary's sample began
bool g_sounding = false;
std::vector<Lane> g_lanes;
std::vector<Falling> g_falling;

uint64_t now_ms() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::optional<Vec3> location(Obj a) {
    engine::Call c(a, "K2_GetActorLocation");
    if (c && c.invoke()) return c.vec();
    return std::nullopt;
}

std::optional<double> number_of(Obj o, std::string_view function) {
    if (!o) return std::nullopt;
    engine::Call c(o, function);
    if (!c || !c.invoke()) return std::nullopt;
    return c.number();
}

void silence() {
    if (!g_sounding) return;
    g_sounding = false;
    for (size_t i = 0; i < kLanes; ++i) audio::set_loop(kSlot + i, audio::Cue::Boulder, 0, 0, 1);
}

void leave() {
    silence();
    g_manager = {};
    g_looked = false;
    g_spawned = false;
    g_scanned = 0;
    g_lanes.clear();
    g_falling.clear();
}

core::BoulderPath read_path(Obj spline) {
    core::BoulderPath out;
    const auto length = number_of(spline, "GetSplineLength");
    if (!length || *length <= 0) return out;
    for (int i = 0; i <= kPathPoints; ++i) {
        engine::Call c(spline, "GetLocationAtDistanceAlongSpline");
        if (!c || !c.number_arg("Distance", *length * i / kPathPoints).number_arg("CoordinateSpace", 1).invoke()) return {};
        const auto at = c.vec();
        if (!at) return {};
        out.points.push_back({at->x, at->y, at->z});
    }
    return out;
}

void find_manager(Obj pawn) {
    g_looked = true;
    // Only there.
    if (engine::name(engine::world()).find("GestralBeach") == std::string::npos) return;
    const auto found = engine::actors_of_class(pawn, kManager);
    if (found.empty()) return;
    g_manager = engine::ref(found.front());
    for (Obj s : engine::obj_array_prop(found.front(), "SplineList")) {
        if (g_lanes.size() == kLanes) break;
        Lane l{engine::ref(s), read_path(engine::obj_prop(s, "Spline"))};
        const auto& p = l.path.points;
        if (p.empty()) log::write("boulders", std::format("lane {}: its path can't be read", g_lanes.size()));
        else log::write("boulders", std::format("lane {}: from {:.0f} {:.0f} {:.0f} to {:.0f} {:.0f} {:.0f}", g_lanes.size(), p.front().x, p.front().y, p.front().z, p.back().x, p.back().y, p.back().z));
        g_lanes.push_back(std::move(l));
    }
    g_spawned = true;  // those already falling
}

void find_boulders(Obj pawn) {
    for (Obj b : engine::actors_of_class(pawn, kBoulder)) {
        const auto r = engine::ref(b);
        if (std::any_of(g_falling.begin(), g_falling.end(), [&](const Falling& f) { return f.actor == r; })) continue;
        const auto way = engine::ref(engine::obj_prop(b, "TrajectoryToFollow"));
        const auto l = std::find_if(g_lanes.begin(), g_lanes.end(), [&](const Lane& x) { return x.spline == way; });
        if (l == g_lanes.end() || l->path.points.empty()) continue;
        Falling f{r, static_cast<size_t>(l - g_lanes.begin())};
        Obj timeline = engine::obj_prop(b, "Timeline");
        const auto rate = number_of(timeline, "GetPlayRate");
        f.timed = rate && *rate > 0 && number_of(timeline, "GetPlaybackPosition");
        if (f.timed) f.rate = *rate;
        else log::write("boulders", "a boulder's time can't be read: worked out from where it is, at the middle rate");
        g_falling.push_back(f);
    }
}

// How far to the climber's right a point is, along the wall; the wall's own direction, but left and right as on
// screen, as the stick has them.
double across_of(const route::Body& b, const core::P3& at) {
    double yaw = b.yaw;
    engine::Call c(b.pawn, "K2_GetActorRotation");
    if (c && c.invoke()) yaw = engine::number_field(c.struct_out("ReturnValue"), "Yaw").value_or(yaw);
    if (std::cos((yaw - b.yaw) * std::numbers::pi / 180) < 0) yaw += 180;
    const double right = (yaw + 90) * std::numbers::pi / 180;
    return (at.x - b.feet.x) * std::cos(right) + (at.y - b.feet.y) * std::sin(right);
}

void sample_frame(uint64_t now) {
    const uint64_t since = now - g_sample;
    if (since >= kSampleMs) {
        g_sample = 0;
        audio::set_loop(kSlot, audio::Cue::Boulder, 0, 0, 1);
        audio::play(audio::Cue::BoulderPast);
        return;
    }
    const auto t = core::boulder_tone(static_cast<double>(kSampleMs - since) / 1000, 0);
    audio::set_loop(kSlot, audio::Cue::Boulder, t.gain, t.pan, t.pitch);
}

}  // namespace

void on_spawn(Obj manager) {
    if (g_manager.p && engine::ref(manager) == g_manager) g_spawned = true;
}

void play_sample() { g_sample = now_ms(); }

void frame() {
    static uint64_t last = 0;
    const uint64_t now = now_ms();
    if (now - last < kFrameMs) return;
    last = now;
    if (g_sample) sample_frame(now);

    Obj pawn = engine::player_pawn();
    Obj climb = pawn ? engine::obj_prop(pawn, "BP_ClimbingComponent") : Obj{};
    const uint8_t state = climb ? engine::byte_prop(climb, "CurrentState").value_or(0) : 0;
    const uint8_t was = g_state;
    g_state = state;
    if (state == 0) {
        // Off the wall without getting off it (5): StopClimbing, which is what a boulder's hit calls.
        if (was != 0 && was != 5 && g_manager.p) {
            const bool hit = g_hit_near && now - g_hit_near < 500;
            log::write("boulders", hit ? "off the wall, as a boulder came by" : "off the wall, with no boulder due");
            if (hit) speech::speak(strings::knocked_off, speech::Kind::Event);
        }
        if (g_looked) leave();
        return;
    }
    if (!g_looked) find_manager(pawn);
    if (!g_manager.p) return;  // any other wall
    Obj manager = engine::resolve(g_manager);
    const auto b = route::body();
    // Near the top they stop for good (BP_GPE_FallingBoulder_EndZone), and those in the air burst.
    if (!manager || !b || !engine::bool_prop(manager, "ShouldSpawnBoulder").value_or(true)) {
        silence();
        g_falling.clear();
        return;
    }
    // At least every three seconds, in case the timer's call isn't seen: they come at most 2.2 s apart.
    if (g_spawned || now - g_scanned > 3000) {
        if (!g_spawned) log::write("boulders", "looked for boulders without the game's word of any");
        g_spawned = false;
        g_scanned = now;
        find_boulders(pawn);
    }

    const bool quiet = !route::quiet_reason(*b).empty();
    struct Next {
        double reaches = 0, across = 0;
        bool any = false;
    };
    std::array<Next, kLanes> next;
    std::erase_if(g_falling, [&](Falling& f) {
        Obj a = engine::resolve(f.actor);
        // One that burst stays a second longer, unseen, its time still running.
        if (!a || !engine::bool_prop(engine::obj_prop(a, "StaticMesh"), "bVisible").value_or(true)) return true;
        const auto& path = g_lanes[f.lane].path;
        std::optional<double> time;
        const auto at = location(a);
        if (f.timed) time = number_of(engine::obj_prop(a, "Timeline"), "GetPlaybackPosition");
        else if (at) time = core::boulder_time(core::covered_at(path, {at->x, at->y, at->z}));
        if (!time) return true;
        const auto pass = core::boulder_pass(path, b->feet.z, b->feet.z + 2 * b->half_height, *time, f.rate);
        if (!pass) return true;
        const double across = across_of(*b, pass->at);
        if (core::in_my_lane(across) && pass->reaches < 0.1 && pass->clear > -0.1) g_hit_near = now;
        if (pass->clear < 0) {
            const auto t = core::boulder_tone(0, across);
            if (f.coming && !quiet && t.gain > 0) audio::play(audio::Cue::BoulderPast, t.pan, 1, t.gain);
            if (f.coming) {
                log::write("boulders", std::format("past in lane {}, {:.0f} cm across, rate {:.2f}; it's at z {:.0f}, by its time {:.0f}% along and by its place {:.0f}%, the climber at z {:.0f}", f.lane,
                                                   across, f.rate, at ? at->z : 0.0, 100 * core::boulder_covered(*time), at ? 100 * core::covered_at(path, {at->x, at->y, at->z}) : 0.0,
                                                   b->feet.z + b->half_height));
            }
            return true;
        }
        f.coming = true;
        Next& n = next[f.lane];
        if (!n.any || pass->reaches < n.reaches) n = {pass->reaches, across, true};
        return false;
    });

    if (quiet) {
        silence();
        return;
    }
    if (g_sample) return;
    for (size_t i = 0; i < kLanes; ++i) {
        const auto t = next[i].any ? core::boulder_tone(next[i].reaches, next[i].across) : core::BoulderTone{};
        audio::set_loop(kSlot + i, audio::Cue::Boulder, t.gain, t.pan, t.pitch);
        if (t.gain > 0) g_sounding = true;
    }
}

}  // namespace e33::ui::boulders
