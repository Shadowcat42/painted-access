// Explore mode: sounds for the surroundings while walking about without guide (docs/navigation.md,
// "Explore mode"). Two parts:
//
// - The wall hum: a looping hum for each of four directions (ahead, right, behind, left, relative
//   to the camera, as the stick moves), each its own pitch, louder the closer the wall. One straight
//   line each way, so the hum stops the moment the wall beside you ends: an opening.
// - Pings: things a sighted player would see nearby (loot, other things to use, people, exits, and
//   the ladders, ropes, grapples, jump spots and climbing walls guide uses), each panned from where
//   it is and lower when behind you. Only things in sight and within 20 m; the nearest few take
//   turns.
//
// Quiet while guide or autowalk runs (they have their own sounds), in battle, in the mod's text
// prompt, while the game holds the controls (paused, a conversation) and in the air.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <numbers>
#include <set>
#include <string>
#include <vector>

#include "audio/audio.h"
#include "core/explore.h"
#include "core/nav_math.h"
#include "core/strings.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"

namespace e33::ui::explore {

namespace {

using engine::Vec3;
using core::HumDir;

uint64_t now_ms() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// To tune in play.
constexpr double kWallRange = 200;      // cm from the body's edge
constexpr double kPingRange = 2000;     // cm across
constexpr double kPingHeight = 1000;    // cm above or below
// Grapples are seen from further: at least this far, and from anywhere in their throw area
// (TraversalPoint::reach; throw area to grapple 15-30 m in Lumiere and Spring Meadows).
constexpr double kGrappleRange = 3000;  // cm across
constexpr size_t kPingCount = 6;        // the nearest this many in sight take turns
constexpr uint64_t kRefreshMs = 2000;   // how often the list of things is gathered again
constexpr uint64_t kTickMs = 50;
constexpr float kBreakableGain = 0.6f;  // crates and barrels: quieter than things to use

core::Config g_cfg;
bool g_on = false;
bool g_first_config = true;

// ---- Wall hum ----

std::array<bool, core::kHumDirs> g_wall_heard{};  // for the log: a wall there last tick
bool g_loops_live = false;                        // a loop may be sounding
uint64_t g_sample_until = 0;                      // the glossary's sample plays until then

void silence() {
    if (!g_loops_live) return;
    for (size_t i = 0; i < core::kHumDirs; ++i) audio::set_loop(i, audio::Cue::Wall, 0, 0, 1);
    g_wall_heard = {};
    g_loops_live = false;
}

std::string_view dir_word(HumDir d) {
    switch (d) {
        case HumDir::Ahead: return strings::directions[0];
        case HumDir::Right: return strings::directions[2];
        case HumDir::Behind: return strings::directions[4];
        default: return strings::directions[6];
    }
}

void walls_frame(const route::Body& b) {
    for (size_t i = 0; i < core::kHumDirs; ++i) {
        const auto d = static_cast<HumDir>(i);
        const auto dist = route::wall_distance(b, b.yaw + core::hum_dir_bearing(d), kWallRange);
        const float gain = dist ? core::wall_gain(*dist, kWallRange) : 0.0f;
        const auto v = core::wall_voice(d);
        audio::set_loop(i, audio::Cue::Wall, gain, v.pan, v.pitch);
        const bool heard = gain > 0;
        if (heard) g_loops_live = true;
        if (heard != g_wall_heard[i]) {
            g_wall_heard[i] = heard;
            log::write("explore", heard ? std::format("wall {} {:.0f} cm", dir_word(d), *dist) : std::format("wall {} gone", dir_word(d)));
        }
    }
}

// ---- Pings ----

enum class Kind : uint8_t { Loot, Thing, Person, Exit, Jump, Traversal, Breakable };

std::string_view kind_id(Kind k) {
    switch (k) {
        case Kind::Loot: return "loot";
        case Kind::Thing: return "thing";
        case Kind::Person: return "person";
        case Kind::Exit: return "exit";
        case Kind::Breakable: return "breakable";
        case Kind::Jump: return "jump spot";
        default: return "traversal";
    }
}

audio::Cue cue_of(Kind k) {
    switch (k) {
        case Kind::Loot: return audio::Cue::Loot;
        case Kind::Thing: return audio::Cue::Thing;
        case Kind::Person: return audio::Cue::Person;
        case Kind::Exit: return audio::Cue::Exit;
        case Kind::Breakable: return audio::Cue::Breakable;
        case Kind::Jump: return audio::Cue::Jump;
        default: return audio::Cue::Action;
    }
}

struct Thing {
    uint64_t id = 0;
    engine::Ref actor;  // people move: their position is read again at each ping
    bool moves = false;
    Kind kind = Kind::Thing;
    Vec3 at;
    std::string name;
    double distance = 0;
    double range = kPingRange;  // cm across: grapples further
};

std::vector<Thing> g_things;  // the nearest in sight, nearest first
uint64_t g_refreshed = 0;
core::PingSchedule g_schedule{300};
std::set<uint64_t> g_logged;  // ids whose first ping was logged
std::set<uint64_t> g_blocked;  // ids logged as out of sight, until seen again
std::string g_count_logged;

uint64_t id_of(engine::Ref r) { return static_cast<uint64_t>(static_cast<uint32_t>(r.index)); }

// A traversal point has no actor of its own per end: keyed by where it is, to the metre.
uint64_t id_of(const Vec3& at) {
    const auto q = [](double v) { return static_cast<uint64_t>(static_cast<int64_t>(std::floor(v / 100)) & 0xFFFFF); };
    return (1ull << 63) | (q(at.x) << 40) | (q(at.y) << 20) | q(at.z);
}

bool wanted(Kind k) {
    const auto& n = g_cfg.nav;
    switch (k) {
        case Kind::Loot:
        case Kind::Thing: return n.explore_things;
        case Kind::Person: return n.explore_people;
        case Kind::Exit: return n.explore_exits;
        case Kind::Breakable: return n.explore_breakables;
        default: return n.explore_traversal;
    }
}

bool in_range(const route::Body& b, const Vec3& at, double range = kPingRange, double height = kPingHeight) {
    return std::hypot(at.x - b.feet.x, at.y - b.feet.y) <= range && std::fabs(at.z - b.feet.z) <= height;
}

void refresh(const route::Body& b) {
    engine::set_stage("explore: finding things");
    std::vector<Thing> near;
    std::set<void*> seen;
    // The known classes, then anything else the game lets the player interact with (an expedition
    // flag is a plain Actor with the interface, and was missed, Spring Meadows 2026-12-15).
    std::vector<std::pair<Obj, bool>> actors;
    for (const char* cls : nav::pingable_classes()) {
        for (Obj a : engine::actors_of_class(b.pawn, cls)) actors.push_back({a, false});
    }
    for (Obj a : engine::actors_with_interface(b.pawn, "BPI_Interaction_C")) actors.push_back({a, true});
    for (const auto& [a, interactable] : actors) {
        {
            if (!seen.insert(a.p).second || a == b.pawn) continue;
            const auto p = nav::pingable(a, b.feet, interactable);
            if (!p || !in_range(b, p->at)) continue;
            Thing t;
            t.actor = engine::ref(a);
            t.id = id_of(t.actor);
            t.kind = p->kind == nav::PingKind::Loot     ? Kind::Loot
                     : p->kind == nav::PingKind::Person ? Kind::Person
                     : p->kind == nav::PingKind::Exit   ? Kind::Exit
                     : p->kind == nav::PingKind::Breakable ? Kind::Breakable
                                                        : Kind::Thing;
            t.moves = t.kind == Kind::Person;
            t.at = p->at;
            t.name = p->name;
            if (wanted(t.kind)) near.push_back(std::move(t));
        }
    }
    if (g_cfg.nav.explore_traversal) {
        engine::set_stage("explore: traversal points");
        for (const auto& tp : route::traversal_points(b)) {
            const double range = tp.grapple ? std::max(kGrappleRange, tp.reach + 200) : kPingRange;
            const double height = tp.grapple ? std::max(kPingHeight, tp.reach_height + 200) : kPingHeight;
            if (!in_range(b, tp.at, range, height)) {
                // Logged once each within 50 m, so a silent grapple says why.
                static std::set<uint64_t> far_logged;
                const double across = std::hypot(tp.at.x - b.feet.x, tp.at.y - b.feet.y);
                if (tp.grapple && across < 5000 && far_logged.insert(id_of(tp.at)).second) {
                    log::write("explore", std::format("grapple out of range: {:.0f} m across, {:.0f} m up or down (range {:.0f} m, {:.0f} m)",
                                                      across / 100, std::fabs(tp.at.z - b.feet.z) / 100, range / 100, height / 100));
                }
                continue;
            }
            Thing t;
            t.range = range;
            t.actor = tp.actor;
            t.id = id_of(tp.at);
            t.kind = tp.jump ? Kind::Jump : Kind::Traversal;
            t.at = tp.at;
            Obj a = engine::resolve(tp.actor);
            t.name = a ? engine::class_name(a) : std::string("traversal point");
            near.push_back(std::move(t));
        }
    }
    for (auto& t : near) t.distance = std::hypot(t.at.x - b.feet.x, t.at.y - b.feet.y, t.at.z - b.feet.z);
    // Breakables last: the few ping slots go to things to use first, so a chest isn't lost among
    // the crates round it.
    std::sort(near.begin(), near.end(), [](const Thing& x, const Thing& y) {
        const bool bx = x.kind == Kind::Breakable, by = y.kind == Kind::Breakable;
        return bx != by ? by : x.distance < y.distance;
    });
    engine::set_stage("explore: sight checks");
    // Nearest first, until enough are in sight (each check is one line trace).
    g_things.clear();
    size_t checked = 0;
    for (auto& t : near) {
        if (g_things.size() >= kPingCount || checked >= 24) break;
        ++checked;
        std::string blocker;
        // A grapple is seen if the line gets within 3 m: its model stands out past the rock or
        // cliff edge it's set on (lines stopped 1.9-3 m short of it, Spring Meadows 2026-12-17).
        if (route::in_sight(b, t.at, engine::resolve(t.actor), &blocker, t.range > kPingRange ? 300 : 75)) {
            g_blocked.erase(t.id);
            g_things.push_back(std::move(t));
        } else if (g_blocked.insert(t.id).second) {
            log::write("explore", std::format("out of sight: {} {:.0f} m, blocked by {}", t.name, t.distance / 100, blocker));
        }
    }
    const std::string counts = std::format("{} things within {:.0f} m (grapples from their throw area), {} checked, {} in sight", near.size(), kPingRange / 100, checked,
                                           g_things.size());
    if (counts != g_count_logged) {
        g_count_logged = counts;
        log::write("explore", counts);
    }
}

void pings_frame(const route::Body& b, uint64_t now) {
    if (now - g_refreshed >= kRefreshMs || g_refreshed == 0) {
        g_refreshed = now;
        refresh(b);
    }
    std::vector<uint64_t> ids;
    for (const auto& t : g_things) ids.push_back(t.id);
    const auto i = g_schedule.next(now, ids);
    if (!i) return;
    Thing& t = g_things[*i];
    if (t.moves) {
        if (Obj a = engine::resolve(t.actor)) {
            if (const auto p = nav::target_point(a, b.feet)) t.at = *p;
        }
    }
    const double dx = t.at.x - b.feet.x, dy = t.at.y - b.feet.y, rise = t.at.z - b.feet.z;
    const double bearing = core::relative_bearing(dx, dy, b.yaw);
    const double dist = std::hypot(dx, dy, rise);
    const float pan = static_cast<float>(std::sin(bearing * std::numbers::pi / 180.0));
    const float gain = core::ping_gain(dist, t.range) * (t.kind == Kind::Breakable ? kBreakableGain : 1.0f);
    audio::play(cue_of(t.kind), pan, core::ping_pitch(bearing, rise), gain);
    if (g_logged.insert(t.id).second) {
        log::write("explore", std::format("ping {} ({}) {:.0f} m, bearing {:.0f}, rise {:.0f} cm", t.name, kind_id(t.kind), dist / 100,
                                          bearing, rise));
    }
}

// Why explore is quiet now, or empty when it may sound. Logged when it changes.
std::string explore_quiet_reason(const route::Body& b) {
    if (route::active()) return "guide or autowalk is on";
    if (prompt::is_open()) return "text prompt";
    if (auto why = route::quiet_reason(b); !why.empty()) return why;
    if (b.airborne) return "in the air or a traversal move";
    return {};
}

}  // namespace

void set_config(const core::Config& config) {
    // The start state follows the setting only when the setting itself changed, so a toggle by
    // command stays as the player left it (as the ledge guard does).
    if (g_first_config || config.nav.explore != g_cfg.nav.explore) g_on = config.nav.explore;
    g_first_config = false;
    g_cfg = config;
    g_refreshed = 0;  // which kinds are wanted may have changed
}

void toggle() {
    g_on = !g_on;
    log::write("explore", g_on ? "on" : "off");
    speech::speak(g_on ? strings::explore_on : strings::explore_off, speech::Kind::Answer);
    if (g_on && g_cfg.nav.cue_volume == 0) speech::speak(strings::cues_off, speech::Kind::Event);  // follows "on"
    g_refreshed = 0;
    g_schedule.reset();
}

void play_wall_sample(HumDir d) {
    const auto v = core::wall_voice(d);
    for (size_t i = 0; i < core::kHumDirs; ++i) audio::set_loop(i, audio::Cue::Wall, i == static_cast<size_t>(d) ? 0.8f : 0.0f, v.pan, v.pitch);
    g_loops_live = true;
    g_sample_until = now_ms() + 600;
}

void frame() {
    static uint64_t last = 0;
    const uint64_t now = now_ms();
    if (now - last < kTickMs) return;
    last = now;
    if (g_sample_until) {
        if (now < g_sample_until) return;  // the glossary's sample is playing
        g_sample_until = 0;
        silence();
    }
    if (!g_on) {
        silence();
        return;
    }
    const auto b = route::body();
    if (!b) {
        silence();
        return;
    }
    static std::string last_reason = "?";
    const std::string why = explore_quiet_reason(*b);
    if (why != last_reason) {
        log::write("explore", why.empty() ? std::string("sounding") : "quiet: " + why);
        last_reason = why;
    }
    if (!why.empty()) {
        silence();
        g_refreshed = 0;  // look again as soon as it may sound
        return;
    }
    engine::set_stage("explore: wall hum");
    if (g_cfg.nav.explore_walls) walls_frame(*b);
    else silence();
    engine::set_stage("explore: pings");
    pings_frame(*b, now);
}

}  // namespace e33::ui::explore
