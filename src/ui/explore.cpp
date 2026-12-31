// Explore mode: sounds for the surroundings while walking about (docs/navigation.md,
// "Explore mode"). Two parts:
//
// - The wall hum: a looping hum for each of four directions (ahead, right, behind, left, relative
//   to the camera, as the stick moves), each its own pitch, louder the closer the wall. One straight
//   line each way, so the hum stops the moment the wall beside you ends: an opening.
// - Pings: things a sighted player would see nearby (loot, other things to use, people, exits, enemies, and
//   the ladders, ropes, grapples, jump spots and climbing walls guide uses), each panned from where
//   it is and lower when behind you. Only things in sight and within 20 m; the nearest dozen ping
//   together, or the nearest few in turn (explore_pings).
//
// - Forks: on reaching one, a sound towards each way on in sight, once, one after another, from left to
//   right and the way the player came last (route::ways_on; docs/navigation.md, "Ways on").
//
// - Pétanks and their bases, each on its own beat, so one can be driven to its base by ear.
//
// They go on with guide and autowalk, so loot passed on the way is heard. Quiet in battle, in the mod's text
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
#include "core/ways.h"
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
constexpr size_t kTurnCount = 6;        // the nearest this many in sight take turns...
constexpr size_t kTogetherCount = 12;   // ...or ping together
constexpr uint64_t kRefreshMs = 2000;   // how often the list of things is gathered again
constexpr uint64_t kPingMs = 600;       // how often each thing pings; in turn, at most this often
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

std::string_view wall_word(core::Past p) {
    return p == core::Past::None ? "wall" : p == core::Past::Rough ? "rough ground" : "water";
}

audio::Cue wall_cue(core::Past p) {
    return p == core::Past::None ? audio::Cue::Wall : p == core::Past::Rough ? audio::Cue::WallRough : audio::Cue::WallWater;
}

void walls_frame(const route::Body& b) {
    static std::array<core::Past, core::kHumDirs> kinds{};
    for (size_t i = 0; i < core::kHumDirs; ++i) {
        const auto d = static_cast<HumDir>(i);
        const auto near = route::wall_near(b, b.yaw + core::hum_dir_bearing(d), kWallRange);
        const float gain = near ? core::wall_gain(near->distance, kWallRange) : 0.0f;
        const auto v = core::wall_voice(d);
        const bool other = near && near->kind != kinds[i];
        if (near) kinds[i] = near->kind;
        audio::set_loop(i, wall_cue(kinds[i]), gain, v.pan, v.pitch);
        const bool heard = gain > 0;
        if (heard) g_loops_live = true;
        if (heard != g_wall_heard[i] || (heard && other)) {
            g_wall_heard[i] = heard;
            log::write("explore", heard ? std::format("{} {} {:.0f} cm", wall_word(kinds[i]), dir_word(d), near->distance) : std::format("wall {} gone", dir_word(d)));
        }
    }
}

// ---- Pings ----

enum class Kind : uint8_t { Loot, Thing, Person, Exit, Enemy, Jump, Traversal, Breakable };

std::string_view kind_id(Kind k) {
    switch (k) {
        case Kind::Loot: return "loot";
        case Kind::Thing: return "thing";
        case Kind::Person: return "person";
        case Kind::Exit: return "exit";
        case Kind::Enemy: return "enemy";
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
        case Kind::Enemy: return audio::Cue::Strike;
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
core::PingChorus g_chorus{kPingMs};
bool g_sounding = false;  // nothing kept explore quiet at the last tick

bool together() { return g_cfg.nav.explore_pings == core::ExplorePings::Together; }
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
        case Kind::Enemy: return n.explore_enemies;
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
            if (!p || !in_range(b, p->at) || nav::hidden_by_player(a)) continue;
            Thing t;
            t.actor = engine::ref(a);
            t.id = id_of(t.actor);
            t.kind = p->kind == nav::PingKind::Loot     ? Kind::Loot
                     : p->kind == nav::PingKind::Person ? Kind::Person
                     : p->kind == nav::PingKind::Exit   ? Kind::Exit
                     : p->kind == nav::PingKind::Enemy  ? Kind::Enemy
                     : p->kind == nav::PingKind::Breakable ? Kind::Breakable
                                                        : Kind::Thing;
            t.moves = t.kind == Kind::Person || t.kind == Kind::Enemy;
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
            if (nav::hidden_by_player(engine::resolve(tp.actor))) continue;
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
        if (g_things.size() >= (together() ? kTogetherCount : kTurnCount) || checked >= 24) break;
        ++checked;
        std::string blocker;
        // A grapple is seen if the line gets within 3 m: its model stands out past the rock or
        // cliff edge it's set on (lines stopped 1.9-3 m short of it, Spring Meadows 2026-12-17).
        Obj a = engine::resolve(t.actor);
        if (t.kind == Kind::Exit ? route::exit_in_sight(b, t.at, a, &blocker) : route::in_sight(b, t.at, a, &blocker, t.range > kPingRange ? 300 : 75)) {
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

// An enemy beaten since the last look, or one the strike range ping is sounding for (the same sound, quicker).
bool silent(const Thing& t) {
    if (t.kind != Kind::Enemy) return false;
    Obj a = engine::resolve(t.actor);
    return !a || engine::bool_prop(a, "bHidden").value_or(false) || assists::pinging(t.actor);
}

void ping(Thing& t, const route::Body& b, float pitch) {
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
    audio::play(cue_of(t.kind), pan, core::ping_pitch(bearing, rise) + pitch, gain);
    if (g_logged.insert(t.id).second) {
        log::write("explore", std::format("ping {} ({}) {:.0f} m, bearing {:.0f}, rise {:.0f} cm", t.name, kind_id(t.kind), dist / 100,
                                          bearing, rise));
    }
}

void look(const route::Body& b, uint64_t now) {
    if (now - g_refreshed < kRefreshMs && g_refreshed != 0) return;
    g_refreshed = now;
    refresh(b);
}

// One thing after another.
void turns_frame(const route::Body& b, uint64_t now) {
    std::vector<uint64_t> ids;
    std::vector<size_t> of;
    for (size_t k = 0; k < g_things.size(); ++k) {
        if (!g_schedule.rested(now, g_things[k].id, kPingMs) || silent(g_things[k])) continue;
        ids.push_back(g_things[k].id);
        of.push_back(k);
    }
    if (const auto i = g_schedule.next(now, ids)) ping(g_things[of[*i]], b, 0);
}

// All together. Every engine tick, not every kTickMs: the gaps between things of a kind are short.
void together_frame(uint64_t now) {
    if (g_things.empty()) return;
    std::vector<core::ChorusThing> all;
    for (const auto& t : g_things) all.push_back({t.id, static_cast<int>(cue_of(t.kind)), t.at.x, t.at.y, t.at.z});
    const auto due = g_chorus.due(now, all);
    if (due.empty()) return;
    const auto b = route::body();
    if (!b) return;
    for (const auto& d : due) {
        if (!silent(g_things[d.index])) ping(g_things[d.index], *b, d.pitch);
    }
}

// ---- Pétanks ----
// For driving one to its base unaided (docs/navigation.md, Pétanks): it and its base each keep their own
// beat, outside the pings' turns, as far off as it's worth seeing. Nothing says where to stand.

constexpr double kPetankRange = 5000;        // cm; twice its own sight if that's more (the world map's)
constexpr uint64_t kPetankMs = 600;          // standing
constexpr uint64_t kPetankRunningMs = 300;   // running
constexpr uint64_t kPetankBaseMs = 600;
constexpr uint64_t kPetankBaseLateMs = 300;  // between two of the Pétank's, so on its base they don't blur into one

struct Beat {
    engine::Ref actor;
    bool base = false;
    uint64_t beat = 0;
    bool seen = false;     // in sight at the last beat
    bool on_base = false;  // already told
};
std::vector<Beat> g_beats;
uint64_t g_beats_refreshed = 0;

void petanks_frame(const route::Body& b, uint64_t now) {
    if (now - g_beats_refreshed >= kRefreshMs || g_beats_refreshed == 0) {
        g_beats_refreshed = now;
        std::vector<Beat> found;
        for (const bool base : {false, true}) {
            for (Obj a : engine::actors_of_class(b.pawn, base ? "BP_PetankBase_C" : "BP_EnemyWorld_Petank_Parent_C")) {
                const auto r = engine::ref(a);
                const auto it = std::find_if(g_beats.begin(), g_beats.end(), [&](const Beat& x) { return x.actor == r; });
                if (it != g_beats.end()) found.push_back(*it);
                else found.push_back({r, base});
            }
        }
        g_beats = std::move(found);
    }
    for (Beat& beat : g_beats) {
        Obj a = engine::resolve(beat.actor);
        if (!a || engine::bool_prop(a, "bHidden").value_or(false)) continue;  // beaten
        if (beat.base && !petank::base_lit(a)) continue;
        const bool running = !beat.base && petank::running(a);
        const uint64_t n = beat.base ? (now + kPetankBaseMs - kPetankBaseLateMs) / kPetankBaseMs : now / (running ? kPetankRunningMs : kPetankMs);
        if (n == beat.beat) continue;
        beat.beat = n;
        const auto at = nav::target_point(a, b.feet);
        if (!at) continue;
        const double dx = at->x - b.feet.x, dy = at->y - b.feet.y, rise = at->z - b.feet.z;
        const double dist = std::hypot(dx, dy, rise);
        const double range = beat.base ? kPetankRange : std::max(kPetankRange, 2 * engine::number_prop(a, "DetectionDistance").value_or(0));
        const bool seen = dist <= range && route::in_sight(b, *at, a);
        if (seen != beat.seen) {
            beat.seen = seen;
            log::write("explore", std::format("{} {} {:.0f} m", engine::name(a), seen ? "in sight" : "out of sight", dist / 100));
        }
        if (!seen) continue;
        const double bearing = core::relative_bearing(dx, dy, b.yaw);
        audio::play(beat.base ? audio::Cue::PetankBase : audio::Cue::Petank, static_cast<float>(std::sin(bearing * std::numbers::pi / 180.0)),
                    core::ping_pitch(bearing, rise), core::ping_gain(dist, range));
        if (beat.base) continue;
        const bool on_base = !running && petank::on_base(a);
        if (on_base && !beat.on_base) speech::speak(strings::petank_reached_base, speech::Kind::Event);
        beat.on_base = on_base;
    }
}

// ---- Forks ----

constexpr uint64_t kWayGapMs = 280;     // between two ways' sounds
constexpr double kWayRange = 3500;      // cm: the ways are worked out this far
constexpr double kWayStale = 400;       // cm from where they were worked out: a fork passed at a run isn't told late

core::ForkWatch g_forks;
uint64_t g_ways_heard = 0;     // the serial of the last ones looked at
std::vector<Vec3> g_way_queue;  // still to sound
uint64_t g_way_next = 0;

void ways_frame(const route::Body& b, uint64_t now) {
    route::want_ways();
    const route::WaysOn* w = route::ways_on();
    if (w && w->serial != g_ways_heard) {
        g_ways_heard = w->serial;
        std::vector<core::Way> ways;
        for (const auto& o : w->ways) ways.push_back(o.way);
        if (std::hypot(w->from.x - b.feet.x, w->from.y - b.feet.y) < kWayStale && g_forks.reached({w->from.x, w->from.y, w->from.z}, ways)) {
            std::vector<std::pair<double, Vec3>> order;
            for (const auto& o : w->ways) {
                const Vec3 at{o.way.mouth.x, o.way.mouth.y, o.way.mouth.z};
                order.push_back({o.came_from ? 360 : core::relative_bearing(at.x - b.feet.x, at.y - b.feet.y, b.yaw), at});
            }
            std::sort(order.begin(), order.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
            g_way_queue.clear();
            for (const auto& o : order) g_way_queue.push_back(o.second);
            g_way_next = now;
            log::write("explore", std::format("fork: {} ways", g_way_queue.size()));
        }
    }
    if (g_way_queue.empty() || now < g_way_next) return;
    g_way_next = now + kWayGapMs;
    const Vec3 at = g_way_queue.front();
    g_way_queue.erase(g_way_queue.begin());
    const double dx = at.x - b.feet.x, dy = at.y - b.feet.y, rise = at.z - b.feet.z;
    const double bearing = core::relative_bearing(dx, dy, b.yaw);
    audio::play(audio::Cue::Way, static_cast<float>(std::sin(bearing * std::numbers::pi / 180.0)), core::ping_pitch(bearing, rise),
                core::ping_gain(std::hypot(dx, dy, rise), kWayRange));
}

// Why explore is quiet now, or empty when it may sound. Logged when it changes.
std::string explore_quiet_reason(const route::Body& b) {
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
    g_chorus.reset();
    g_forks.reset();
    g_way_queue.clear();
}

void play_wall_sample(HumDir d, core::Past kind) {
    const auto v = core::wall_voice(d);
    for (size_t i = 0; i < core::kHumDirs; ++i) audio::set_loop(i, wall_cue(kind), i == static_cast<size_t>(d) ? 0.8f : 0.0f, v.pan, v.pitch);
    g_loops_live = true;
    g_sample_until = now_ms() + 600;
}

void frame() {
    static uint64_t last = 0;
    const uint64_t now = now_ms();
    if (g_sounding && together()) {
        engine::set_stage("explore: pings");
        together_frame(now);
    }
    if (now - last < kTickMs) return;
    last = now;
    g_sounding = false;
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
        g_way_queue.clear();
        g_refreshed = 0;  // look again as soon as it may sound
        return;
    }
    engine::set_stage("explore: wall hum");
    if (g_cfg.nav.explore_walls) walls_frame(*b);
    else silence();
    engine::set_stage("explore: pings");
    look(*b, now);
    if (!together()) turns_frame(*b, now);
    g_sounding = true;
    engine::set_stage("explore: ways on");
    if (g_cfg.nav.explore_ways) ways_frame(*b, now);
    engine::set_stage("explore: Pétanks");
    petanks_frame(*b, now);
}

}  // namespace e33::ui::explore
