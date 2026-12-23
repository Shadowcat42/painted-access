// Assists: optional help beyond what a sighted player gets, all off by default (docs/assists.md).
// Each changes one of the game's own values, read from its scripts (2026-12-17):
//
// - Wider windows. A battle character's dodge and parry windows are DodgeImmuneDuration and
//   ParryImmuneDuration, which its ApplyDifficultySettings takes from DT_Balancing_BattleDifficultySettings
//   by the battle's difficulty (dodge 0.5 s on Story, 0.22 s otherwise; parry 0.35 / 0.15). While on,
//   each party member's is raised to Story's; turning it off runs ApplyDifficultySettings again.
// - Strike reach. The world strike (GenerateExplorationAttack) sweeps a box of half size
//   "DashAttackHitBoxHalf Size" from the ExploAtkArrow component, DashAtkHitBoxSize forward, in the
//   stick's direction (or the way the character faces). While on, the length and the box's width
//   are doubled. Its height stays the game's: the box starts 20 cm above the character's centre, so
//   a doubled one (120 cm down) would reach into flat ground, and ground that blocks the sweep's
//   channel would end it at the start (likely why strikes missed, log of 2026-12-19).
// - Strike ping. A ping from the nearest enemy that sweep could reach, from its direction as the
//   camera sees it. The strike itself ignores the camera: with the stick at rest it goes the way the
//   character faces, so a centred ping could still miss (log of 2026-12-19). So with the ping on, a
//   strike aimed within kAimAssist of the enemy (by the stick, or by the camera with the stick at
//   rest) turns the character to it. The sweep runs 0.22 to 0.61 s after the start, each frame along
//   the character's facing, so the turn is kept up until it hits.
// - Enemies don't wander. Roaming (E_AiStates 0 and 1) walks at RoamingSpeed, which SetAiState copies
//   to the movement component's MaxWalkSpeed. Both are set to 0 while roaming; a chase sets its own
//   speed (MovementSpeed), so it isn't affected.
// - Enemy awareness. A world enemy notices the player within DetectionDistancePeripheral, or within
//   DetectionDistance in its vision cone with a clear line; DetectionProgress then fills over
//   DetectionProgressDuration; AggroVisionRange keeps a chase going. EnableDetection false makes
//   ShouldReactToCharacter refuse (no chase). Reduced: half the distances, twice the time. None:
//   the distances 0 and detection off. Walking into an enemy (its EncounterCapsuleRange) and
//   striking it don't depend on any of these, so both still start the battle.
//
// The game's own values are remembered per object before the first change, and put back when the
// assist is turned off.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include "audio/audio.h"
#include "core/explore.h"
#include "core/nav_math.h"
#include "log.h"
#include "ui/modules.h"

namespace e33::ui::assists {

namespace {

using engine::Vec3;

uint64_t now_ms() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// Story difficulty's windows (DT_Balancing_BattleDifficultySettings, ImmuneDuration_*_Easy).
constexpr double kStoryDodge = 0.5;
constexpr double kStoryParry = 0.35;
constexpr double kReachScale = 2.0;        // strike reach: length and box width
constexpr double kReducedSight = 0.5;      // reduced awareness: detection distances
constexpr double kReducedSlowness = 2.0;   // reduced awareness: time to notice
// The strike ping. An enemy's own body adds to the sweep's reach; to tune in play.
constexpr double kEnemyRadius = 50;        // cm
constexpr double kEnemyHalfHeight = 100;   // cm
constexpr uint64_t kTickMs = 100;
constexpr uint64_t kRefreshMs = 250;       // how often the world's enemies are listed again
constexpr uint64_t kPingMs = 300;          // ping interval while an enemy is in reach: twice explore's
constexpr double kAimAssist = 45;          // degrees either side
constexpr const char* kEnemyClass = "BP_jRPG_Enemy_World_Base_Seamless_C";
constexpr const char* kHalfSize = "DashAttackHitBoxHalf Size";

core::AssistConfig g_cfg;
uint64_t g_last_tick = 0;

// ---- Wider windows ----

std::vector<engine::Ref> g_widened;  // battle characters whose windows were raised

void windows_frame() {
    Obj manager = battle::manager();
    if (g_cfg.wider_windows && manager) {
        for (Obj c : engine::obj_array_prop(manager, "PlayerCharacters")) {
            if (!c) continue;
            const auto dodge = engine::number_prop(c, "DodgeImmuneDuration");
            const auto parry = engine::number_prop(c, "ParryImmuneDuration");
            if (!dodge || !parry) continue;
            if (*dodge >= kStoryDodge && *parry >= kStoryParry) continue;
            // ApplyDifficultySettings may run again (a new battle, a difficulty change): checked every tick.
            if (*dodge < kStoryDodge) engine::set_number_prop(c, "DodgeImmuneDuration", kStoryDodge);
            if (*parry < kStoryParry) engine::set_number_prop(c, "ParryImmuneDuration", kStoryParry);
            const auto r = engine::ref(c);
            if (std::find(g_widened.begin(), g_widened.end(), r) == g_widened.end()) {
                g_widened.push_back(r);
                log::write("assists", std::format("windows: {} dodge {:.2f} -> {:.2f} s, parry {:.2f} -> {:.2f} s", engine::name(c),
                                                  *dodge, std::max(*dodge, kStoryDodge), *parry, std::max(*parry, kStoryParry)));
            }
        }
        return;
    }
    if (g_cfg.wider_windows || g_widened.empty()) return;
    for (const auto& r : g_widened) {
        if (Obj c = engine::resolve(r)) {
            const bool ok = engine::call(c, "ApplyDifficultySettings");
            log::write("assists", std::format("windows: {} back to the difficulty's{}", engine::name(c), ok ? "" : " (call failed)"));
        }
    }
    g_widened.clear();
}

// ---- Strike reach ----

struct Reach {
    engine::Ref pawn;
    double size = 0;
    double half[3] = {};
    bool scaled = false;
};
Reach g_reach;

std::optional<std::array<double, 3>> half_size(Obj pawn) {
    const auto s = engine::struct_prop(pawn, kHalfSize);
    if (!s) return std::nullopt;
    const auto x = engine::number_field(s, "X"), y = engine::number_field(s, "Y"), z = engine::number_field(s, "Z");
    if (!x || !y || !z) return std::nullopt;
    return std::array<double, 3>{*x, *y, *z};
}

void write_reach(Obj pawn, double scale) {
    engine::set_number_prop(pawn, "DashAtkHitBoxSize", g_reach.size * scale);
    const auto s = engine::struct_prop(pawn, kHalfSize);
    if (!s) return;
    engine::set_number_field(s, "X", g_reach.half[0] * scale);
    engine::set_number_field(s, "Y", g_reach.half[1] * scale);
    engine::set_number_field(s, "Z", g_reach.half[2]);  // never scaled: see the top of the file
}

void reach_frame(Obj pawn) {
    if (!pawn || !engine::is_a(pawn, "BP_jRPG_Character_World_C")) return;
    const auto r = engine::ref(pawn);
    if (r != g_reach.pawn) {
        // A new character: its values are the game's.
        const auto size = engine::number_prop(pawn, "DashAtkHitBoxSize");
        const auto half = half_size(pawn);
        if (!size || !half) return;
        g_reach = {r, *size, {(*half)[0], (*half)[1], (*half)[2]}, false};
    }
    if (g_cfg.strike_reach == g_reach.scaled) return;
    write_reach(pawn, g_cfg.strike_reach ? kReachScale : 1.0);
    g_reach.scaled = g_cfg.strike_reach;
    log::write("assists", std::format("strike reach: {:.0f} cm, box {:.0f} cm wide, {:.0f} cm high{}", g_reach.size * (g_reach.scaled ? kReachScale : 1.0),
                                      g_reach.half[0] * 2 * (g_reach.scaled ? kReachScale : 1.0), g_reach.half[2] * 2, g_reach.scaled ? " (doubled)" : " (the game's)"));
}

// ---- Enemy awareness ----

struct Watched {
    engine::Ref enemy;
    double distance = 0, peripheral = 0, aggro = 0, duration = 0;  // the game's values
    bool detection = true;
    core::Awareness applied = core::Awareness::Normal;
    double applied_distance = 0;  // what was written, to see when the game sets it again
};
std::vector<Watched> g_watched;

double sight_scale(core::Awareness a) {
    return a == core::Awareness::None ? 0.0 : a == core::Awareness::Reduced ? kReducedSight : 1.0;
}

void apply_awareness(Obj e, Watched& w, core::Awareness a) {
    const double sight = sight_scale(a);
    engine::set_number_prop(e, "DetectionDistance", w.distance * sight);
    engine::set_number_prop(e, "DetectionDistancePeripheral", w.peripheral * sight);
    engine::set_number_prop(e, "AggroVisionRange", w.aggro * sight);
    engine::set_number_prop(e, "DetectionProgressDuration", w.duration * (a == core::Awareness::Reduced ? kReducedSlowness : 1.0));
    engine::set_bool_prop(e, "EnableDetection", a == core::Awareness::None ? false : w.detection);
    w.applied = a;
    w.applied_distance = w.distance * sight;
}

void awareness_refresh(const std::vector<Obj>& enemies) {
    std::erase_if(g_watched, [](const Watched& w) { return !engine::resolve(w.enemy); });
    for (Obj e : enemies) {
        const auto r = engine::ref(e);
        auto it = std::find_if(g_watched.begin(), g_watched.end(), [&](const Watched& w) { return w.enemy == r; });
        const auto distance = engine::number_prop(e, "DetectionDistance");
        if (!distance) continue;
        // A Pétank that doesn't notice the player never runs, and it can only be fought once it has run
        // onto its base: with awareness none there was no way to fight one.
        const core::Awareness want = petank::is(e) ? core::Awareness::Normal : g_cfg.awareness;
        // New, or the game wrote its own value again (or the slot holds another enemy now): take the
        // current values as the game's.
        if (it == g_watched.end() || std::abs(*distance - it->applied_distance) > 0.5) {
            if (it == g_watched.end() && want == core::Awareness::Normal) continue;  // nothing to change
            Watched w;
            w.enemy = r;
            w.distance = *distance;
            w.peripheral = engine::number_prop(e, "DetectionDistancePeripheral").value_or(0);
            w.aggro = engine::number_prop(e, "AggroVisionRange").value_or(0);
            w.duration = engine::number_prop(e, "DetectionProgressDuration").value_or(0);
            w.detection = engine::bool_prop(e, "EnableDetection").value_or(true);
            w.applied_distance = *distance;
            if (it == g_watched.end()) it = g_watched.insert(g_watched.end(), w);
            else *it = w;
        }
        if (it->applied == want) continue;
        apply_awareness(e, *it, want);
        log::write("assists", std::format("awareness {}: {} sees {:.0f} / {:.0f} cm (was {:.0f} / {:.0f}), notices in {:.1f} s", core::awareness_id(want),
                                          engine::name(e), it->distance * sight_scale(want), it->peripheral * sight_scale(want),
                                          it->distance, it->peripheral, engine::number_prop(e, "DetectionProgressDuration").value_or(0)));
    }
}

// ---- Enemies don't wander ----

struct Held {
    engine::Ref enemy;
    double speed = 0;  // the game's RoamingSpeed
    Vec3 at;           // where it was held
    bool drifted = false;
};
std::vector<Held> g_held;

std::optional<Vec3> location_of(Obj actor) {
    engine::Call loc(actor, "K2_GetActorLocation");
    return loc.invoke() ? loc.vec() : std::nullopt;
}

bool roaming(Obj e) { return engine::byte_prop(e, "CurrentAiState").value_or(255) <= 1; }

void stay_refresh(const std::vector<Obj>& enemies) {
    std::erase_if(g_held, [](const Held& h) { return !engine::resolve(h.enemy); });
    if (!g_cfg.enemies_stay) {
        for (const Held& h : g_held) {
            Obj e = engine::resolve(h.enemy);
            engine::set_number_prop(e, "RoamingSpeed", h.speed);
            if (roaming(e)) engine::set_number_prop(engine::obj_prop(e, "CharacterMovement"), "MaxWalkSpeed", h.speed);
        }
        if (!g_held.empty()) log::write("assists", std::format("enemies wander again: {}", g_held.size()));
        g_held.clear();
        return;
    }
    for (Obj e : enemies) {
        if (petank::is(e)) continue;  // it has to run; it stands still until it notices the player anyway
        const auto r = engine::ref(e);
        auto it = std::find_if(g_held.begin(), g_held.end(), [&](const Held& h) { return h.enemy == r; });
        const auto speed = engine::number_prop(e, "RoamingSpeed");
        const auto at = location_of(e);
        if (!speed || !at) continue;
        if (it == g_held.end()) it = g_held.insert(g_held.end(), Held{r, *speed, *at});
        if (*speed > 0) {  // new, or the game reset it
            it->speed = *speed;
            engine::set_number_prop(e, "RoamingSpeed", 0);
            log::write("assists", std::format("stays put: {} (roams at {:.0f} cm/s, state {})", engine::name(e), *speed,
                                              engine::byte_prop(e, "CurrentAiState").value_or(255)));
        }
        if (!roaming(e)) {  // chasing, waiting: wherever that leaves it is its place now
            it->at = *at;
            continue;
        }
        Obj move = engine::obj_prop(e, "CharacterMovement");
        if (engine::number_prop(move, "MaxWalkSpeed").value_or(0) > 0) engine::set_number_prop(move, "MaxWalkSpeed", 0);
        if (!it->drifted && std::hypot(at->x - it->at.x, at->y - it->at.y) > 150) {
            it->drifted = true;
            log::write("assists", std::format("stays put: {} moved anyway, 1.5 m from its place", engine::name(e)));
        }
    }
}

// ---- Strike ping ----

std::vector<engine::Ref> g_enemies;
uint64_t g_refreshed = 0;
uint64_t g_last_ping = 0;
bool g_in_reach = false;

// How far from the character's centre the strike reaches across, and up or down: the arrow's offset,
// the sweep's length and the box's half size, as they are now (strike reach included).
struct StrikeShape {
    double reach = 0, height = 0;
};
std::optional<StrikeShape> strike_shape(Obj pawn, const Vec3& centre) {
    const auto size = engine::number_prop(pawn, "DashAtkHitBoxSize");
    const auto half = half_size(pawn);
    if (!size || !half) return std::nullopt;
    double offset = 0;
    if (Obj arrow = engine::obj_prop(pawn, "ExploAtkArrow")) {
        engine::Call at(arrow, "K2_GetComponentLocation");
        if (at.invoke()) {
            if (const auto a = at.vec()) offset = std::hypot(a->x - centre.x, a->y - centre.y);
        }
    }
    return StrikeShape{offset + *size + (*half)[0] + kEnemyRadius, (*half)[2] + kEnemyHalfHeight};
}

bool strikable(Obj e) {
    if (engine::bool_prop(e, "bHidden").value_or(false)) return false;
    if (!engine::bool_prop(e, "CanBeAttacked").value_or(true)) return false;
    return !engine::bool_prop(e, "IsAlreadyHitByWorldStrike").value_or(false);
}

// The nearest enemy the strike can reach from `centre`, if any.
struct Target {
    Obj enemy;
    Vec3 at;
    double across = 1e18;
};
Target nearest_in_reach(const StrikeShape& shape, const Vec3& centre) {
    Target t;
    for (const auto& r : g_enemies) {
        Obj e = engine::resolve(r);
        if (!e || !strikable(e)) continue;
        engine::Call el(e, "K2_GetActorLocation");
        if (!el.invoke()) continue;
        const auto p = el.vec();
        if (!p) continue;
        const double across = std::hypot(p->x - centre.x, p->y - centre.y);
        if (across > shape.reach || std::abs(p->z - centre.z) > shape.height || across >= t.across) continue;
        t = {e, *p, across};
    }
    return t;
}

engine::Ref g_pinged;  // the enemy in reach at the last look

void ping_frame(const route::Body& b, uint64_t now) {
    const Vec3 centre = location_of(b.pawn).value_or(b.feet);
    const auto shape = strike_shape(b.pawn, centre);
    if (!shape) return;
    const auto [nearest, at, best] = nearest_in_reach(*shape, centre);
    const bool in_reach = static_cast<bool>(nearest);
    g_pinged = in_reach ? engine::ref(nearest) : engine::Ref{};
    if (in_reach != g_in_reach) {
        g_in_reach = in_reach;
        if (in_reach) log::write("assists", std::format("strike ping: {} in reach, {:.1f} m (reach {:.1f} m)", engine::name(nearest), best / 100, shape->reach / 100));
        else log::write("assists", "strike ping: no enemy in reach");
    }
    if (!in_reach || now - g_last_ping < kPingMs) return;
    g_last_ping = now;
    const double bearing = core::relative_bearing(at.x - centre.x, at.y - centre.y, b.yaw);
    const float pan = static_cast<float>(std::sin(bearing * std::numbers::pi / 180.0));
    audio::play(audio::Cue::Strike, pan, core::ping_pitch(bearing, at.z - centre.z));
}

// ---- Strike log ----

// Whether each world strike hit, for checking the reach and the ping against the log. The game sets
// IsInExplorationAttack for the strike's length and ExploAtkHitSomething when its sweep hits
// something strikable (an enemy or a breakable); both are cleared together at the end.
struct Strike {
    engine::Ref pawn;
    bool active = false;
    bool stale = false;  // the hit flag was already set when the strike began
    bool hit = false;
    std::string nearest;
    engine::Ref target;  // the enemy it is turned to (strike ping on)
};
Strike g_strike;

// The nearest strikable enemy, from the character: distance, height and angle off the way it faces.
std::string nearest_enemy_text(Obj pawn) {
    engine::Call loc(pawn, "K2_GetActorLocation"), fwd(pawn, "GetActorForwardVector");
    if (!loc.invoke() || !fwd.invoke()) return "position unknown";
    const auto c = loc.vec(), f = fwd.vec();
    if (!c || !f) return "position unknown";
    const double yaw = std::atan2(f->y, f->x) * 180.0 / std::numbers::pi;
    double best = 1e18;
    std::string text = "no strikable enemy loaded";
    for (const auto& r : g_enemies) {
        Obj e = engine::resolve(r);
        if (!e || !strikable(e)) continue;
        engine::Call el(e, "K2_GetActorLocation");
        if (!el.invoke()) continue;
        const auto p = el.vec();
        if (!p) continue;
        const double across = std::hypot(p->x - c->x, p->y - c->y);
        if (across >= best) continue;
        best = across;
        text = std::format("nearest strikable enemy {:.1f} m, {:+.1f} m up, {:.0f} degrees off", across / 100, (p->z - c->z) / 100,
                           core::relative_bearing(p->x - c->x, p->y - c->y, yaw));
    }
    return text;
}

// The heading the player aims the strike along: the stick, or the camera with the stick at rest, both
// as the game noted them when the strike began.
std::optional<double> aimed_yaw(Obj pawn) {
    for (const char* prop : {"DashAtkInputVector", "DashAtkCamForwardVector"}) {
        const auto v = engine::struct_prop(pawn, prop);
        const auto x = v ? engine::number_field(v, "X") : std::nullopt, y = v ? engine::number_field(v, "Y") : std::nullopt;
        if (x && y && std::hypot(*x, *y) > 1e-3) return std::atan2(*y, *x) * 180.0 / std::numbers::pi;
    }
    return std::nullopt;
}

void aim_strike(Obj pawn) {
    if (!g_cfg.strike_ping) return;
    const auto centre = location_of(pawn);
    const auto aimed = aimed_yaw(pawn);
    const auto shape = centre ? strike_shape(pawn, *centre) : std::nullopt;
    if (!shape || !aimed) return;
    const Target t = nearest_in_reach(*shape, *centre);
    if (!t.enemy) return;
    const double off = core::relative_bearing(t.at.x - centre->x, t.at.y - centre->y, *aimed);
    const bool turn = std::abs(off) <= kAimAssist;
    if (turn) g_strike.target = engine::ref(t.enemy);
    g_strike.nearest += std::format(", {:.0f} degrees off your aim{}", off, turn ? ", turned to it" : "");
}

void face_target(Obj pawn) {
    Obj enemy = engine::resolve(g_strike.target);
    if (!enemy) return;
    const auto from = location_of(pawn), to = location_of(enemy);
    if (!from || !to) return;
    engine::Call turn(pawn, "K2_SetActorRotation");
    turn.rot_arg("NewRotation", 0, std::atan2(to->y - from->y, to->x - from->x) * 180.0 / std::numbers::pi, 0);
    turn.invoke();
}

// Every frame, not every tick: the hit flag can be set for a short time only.
void strike_log_frame() {
    if (!g_cfg.strike_reach && !g_cfg.strike_ping) {
        g_strike = {};
        return;
    }
    Obj pawn = engine::player_pawn();
    if (!pawn || !engine::is_a(pawn, "BP_jRPG_Character_World_C")) {
        g_strike = {};
        return;
    }
    const auto r = engine::ref(pawn);
    if (r != g_strike.pawn) {
        g_strike = {};
        g_strike.pawn = r;
    }
    const bool active = engine::bool_prop(pawn, "IsInExplorationAttack").value_or(false);
    const bool hit = engine::bool_prop(pawn, "ExploAtkHitSomething").value_or(false);
    if (active && !g_strike.active) {
        g_strike.active = true;
        g_strike.stale = hit;
        g_strike.hit = false;
        g_strike.nearest = nearest_enemy_text(pawn);
        g_strike.target = {};
        aim_strike(pawn);
    }
    if (!g_strike.active) return;
    if (active && !g_strike.hit) face_target(pawn);
    if (!hit) g_strike.stale = false;
    if (hit && !g_strike.stale && !g_strike.hit) {
        g_strike.hit = true;
        log::write("assists", std::format("strike hit: {}", g_strike.nearest));
    }
    if (!active) {
        if (!g_strike.hit) log::write("assists", std::format("strike {}: {}", g_strike.stale ? "result unknown" : "missed", g_strike.nearest));
        g_strike.active = false;
    }
}

}  // namespace

void set_config(const core::Config& config) {
    g_cfg = config.assists;
    g_refreshed = 0;  // apply a new awareness at once
}

bool pinging(engine::Ref enemy) { return engine::resolve(g_pinged) && g_pinged == enemy; }

void frame() {
    strike_log_frame();
    const uint64_t now = now_ms();
    if (now - g_last_tick < kTickMs) return;
    g_last_tick = now;

    windows_frame();
    if (battle::active()) {
        g_in_reach = false;
        return;
    }
    Obj pawn = engine::player_pawn();
    reach_frame(pawn);

    const bool want_enemies = g_cfg.enemies_stay || !g_held.empty() || g_cfg.strike_ping || g_cfg.strike_reach || g_cfg.awareness != core::Awareness::Normal || !g_watched.empty();
    if (want_enemies && (g_refreshed == 0 || now - g_refreshed >= kRefreshMs)) {
        g_refreshed = now;
        const auto enemies = engine::actors_of_class(engine::world(), kEnemyClass);
        g_enemies.clear();
        for (Obj e : enemies) g_enemies.push_back(engine::ref(e));
        awareness_refresh(enemies);
        stay_refresh(enemies);
        // Back to normal and every enemy put back: nothing more to watch.
        if (g_cfg.awareness == core::Awareness::Normal)
            std::erase_if(g_watched, [](const Watched& w) { return w.applied == core::Awareness::Normal; });
    }

    if (!g_cfg.strike_ping) {
        g_in_reach = false;
        g_pinged = {};
        return;
    }
    const auto b = route::body();
    if (!b || prompt::is_open() || !route::quiet_reason(*b).empty()) return;
    ping_frame(*b, now);
}

}  // namespace e33::ui::assists
