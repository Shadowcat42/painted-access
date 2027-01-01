// Routes on the mod's own map, the moves along them, navigation sound cues, the
// ledge guard, and the [navprobe] measurements. See docs/navigation.md.
//
// The map: core::NavGrid, sampled through collision traces that use the player capsule's own
// collision profile (engine::Tracer). The route: core::Planner, run a couple of milliseconds per
// frame until done. The game's own traversal points (short jumps, grapple points, ropes, ladders) are
// links in the map. Guide mode names each move ahead of time; auto-walk performs it (auto_moves).
//
// Not yet tested in the game: docs/navigation.md has the checklist. The probes only log.
#include <algorithm>
#include <atomic>
#include <array>
#include <limits>
#include <map>
#include <tuple>
#include <chrono>
#include <deque>
#include <cmath>
#include <format>
#include <fstream>
#include <memory>
#include <sstream>
#include <numbers>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "audio/audio.h"
#include "core/explore.h"
#include "core/aim.h"
#include "core/ascent.h"
#include "core/climb.h"
#include "core/ledge_guard.h"
#include "core/level_north.h"
#include "core/message.h"
#include "core/moving.h"
#include "core/nav_math.h"
#include "core/navgrid.h"
#include "core/play_state.h"
#include "core/places.h"
#include "core/scout.h"
#include "core/race.h"
#include "core/riding.h"
#include "core/strings.h"
#include "core/ways.h"
#include "input/input.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"
#include "ui/ready_file.h"

#ifdef PA_DEV
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef near
#undef far
#undef small
#include <filesystem>
#include <fstream>
#endif

namespace e33::ui::route {

namespace {

using engine::Vec3;
using core::Move;
using core::P3;
using Clock = std::chrono::steady_clock;

core::Config g_cfg;

P3 p3(const Vec3& v) { return {v.x, v.y, v.z}; }

uint64_t now_ms() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
}

double flat(const Vec3& a, const P3& b) { return std::hypot(b.x - a.x, b.y - a.y); }
double flat(const P3& a, const P3& b) { return core::flat_distance(a, b); }

std::optional<Vec3> component_location(Obj c) {
    engine::Call k(c, "K2_GetComponentLocation");
    if (k && k.invoke()) return k.vec();
    return std::nullopt;
}

// ---- The player ----

// Platforms the player rides from one end of their track to the other: elevators, the Reacher's balloons,
// the locomotives in Verso's Drafts, Sirene's jellyfish (a child class).
constexpr std::string_view kRide = "BP_GPE_InteractibleMovingPlatform_C";

struct Me {
    Obj pawn, controller, movement;
    bool riding = false;  // on Esquie: the game swaps the pawn for his (BP_WorldMapCharacter), 5.6 m wide and 6 m tall
    bool flying = false;  // his movement mode (E_WorldMap_MovementMode: 0 walking, 1 boat, 2 fly)
    Vec3 pos;   // the capsule's centre
    Vec3 feet;  // the bottom of the capsule
    double yaw = 0;  // what the game's movement follows (movement_yaw): the camera, or its saved facing
    double half_height = 90, radius = 35;
    Vec3 velocity;
    bool falling = false;
    bool custom = false;  // a ladder, climb, rope, grapple, short jump or ride is moving us
    Obj ride;             // the platform we're attached to, riding it
    Obj base;             // the component stood on
    Obj climb;               // the character's BP_ClimbingComponent
    uint8_t climb_state = 0; // its CurrentState: 0 not climbing, 1 getting on, 2 on a hold (the stick moves on), 3 moving, 5 getting off
};

std::optional<bool> call_bool(Obj o, std::string_view fn) {
    engine::Call c(o, fn);
    if (!c || c.takes_inputs() || !c.invoke()) return std::nullopt;
    return c.boolean();
}

using bindings::Deed;

using drive::press;

// The game's option: sprint while its button is held (default), or a press starts it. Read at each route's
// start, since it can change in the options menu. Unreadable: the default.
bool g_sprint_hold = true;
// The game's option for how much of each stick axis counts as nothing (IMC_Locomotion_Default_ALS's
// InputModifierUserConfigurableDeadZone, one per axis). 0.2 as the game comes.
double g_stick_dead = 0.2;

void read_sprint_mode() {
    engine::Call c = engine::Call::on_class("GameUserSettings", "GetGameUserSettings");
    Obj settings = c && c.invoke() ? c.obj() : Obj{};
    const auto hold = settings ? call_bool(settings, "GetEnableHoldInputToSprint") : std::nullopt;
    if (!hold) log::write("nav", "sprint option not readable; assuming hold to sprint");
    else if (*hold != g_sprint_hold) log::write("nav", std::format("sprint option: {}", *hold ? "hold" : "press"));
    g_sprint_hold = hold.value_or(true);
    const auto dead = settings ? engine::call_number(settings, "GetSticksDeadzone", "ReturnValue") : std::nullopt;
    if (!dead) log::write("nav", "stick dead zone not readable; assuming 0.2");
    else if (std::fabs(*dead - g_stick_dead) > 0.001) log::write("nav", std::format("stick dead zone: {:.2f}", *dead));
    g_stick_dead = dead.value_or(0.2);
    input::set_stick_dead(g_stick_dead);
}

std::optional<Me> me() {
    Me m;
    m.pawn = engine::player_pawn();
    if (!m.pawn) return std::nullopt;
    m.riding = engine::is_a(m.pawn, "BP_WorldMapCharacter_C");
    m.flying = m.riding && engine::byte_prop(m.pawn, "CurrentMovementMode").value_or(0) == 2;
    m.controller = engine::player_controller();
    engine::Call loc(m.pawn, "K2_GetActorLocation");
    if (!loc.invoke()) return std::nullopt;
    const auto pos = loc.vec();
    if (!pos) return std::nullopt;
    m.pos = *pos;
    Obj cap = engine::obj_prop(m.pawn, "CapsuleComponent");
    m.half_height = engine::call_number(cap, "GetScaledCapsuleHalfHeight", "ReturnValue").value_or(90);
    m.radius = engine::call_number(cap, "GetScaledCapsuleRadius", "ReturnValue").value_or(35);
    m.feet = {m.pos.x, m.pos.y, m.pos.z - m.half_height};
    m.yaw = movement_yaw(m.pawn, m.controller);
    m.movement = engine::obj_prop(m.pawn, "CharacterMovement");
    engine::Call vel(m.pawn, "GetVelocity");
    if (vel.invoke()) m.velocity = vel.vec().value_or(Vec3{});
    m.falling = call_bool(m.movement, "IsFalling").value_or(false);
    m.climb = engine::obj_prop(m.pawn, "BP_ClimbingComponent");
    m.climb_state = m.climb ? engine::byte_prop(m.climb, "CurrentState").value_or(0) : 0;
    m.custom = engine::bool_prop(m.pawn, "IsUsingShortJump").value_or(false) ||
               engine::bool_prop(m.pawn, "IsClimbing").value_or(false) ||
               call_bool(m.pawn, "IsInCustomMovement").value_or(false) || m.climb_state != 0;
    // A ride attaches the player to its platform from the button until it arrives (AttachPlayerToPlatform).
    if (engine::Call p(m.pawn, "GetAttachParentActor"); p && p.invoke()) {
        if (Obj a = p.obj(); a && engine::is_a(a, kRide)) m.ride = a;
    }
    m.custom = m.custom || m.ride;
    if (!m.falling) m.base = engine::obj_field(engine::struct_prop(m.pawn, "BasedMovement"), "MovementBase");
    return m;
}

double speed(const Me& m) { return std::hypot(m.velocity.x, m.velocity.y); }

// Camera-relative bearing to a point, degrees, right positive.
double bearing_to(const Me& m, const P3& p) { return core::relative_bearing(p.x - m.feet.x, p.y - m.feet.y, m.yaw); }

// [navigation] directions = compass: directions are spoken as the level's compass points. Sound
// pans stay camera-relative either way, since that's how the stick moves.
// Not while the game holds the camera: the player can't turn to a compass point then, only push the stick.
bool compass() { return g_cfg.nav.directions == core::DirectionWords::Compass && !camera_fixed(); }

// Bearing to a point for the spoken word: from the level's north in compass words, else camera-relative.
double word_bearing(const Me& m, const P3& p) {
    return compass() ? core::relative_bearing(p.x - m.feet.x, p.y - m.feet.y, north_yaw()) : bearing_to(m, p);
}

// Left stick (x right, y forward) pointing at a world direction given as a camera-relative bearing.
// Through the game's dead zone, or nothing under some 11 degrees off the camera's way was ever steered: autowalk slid
// off Wipeout's beams going the camera's way instead of its own (2026-12-25).
void stick_towards(double bearing_deg, double scale = 1.0) {
    const double rad = bearing_deg * std::numbers::pi / 180.0;
    const auto p = core::through_dead_zone(std::sin(rad) * scale, std::cos(rad) * scale, input::pad_live() ? g_stick_dead : 0);  // fed to the action itself, it meets no dead zone
    input::set_walk_stick(true, static_cast<float>(p.x), static_cast<float>(p.y));
}

// ---- Movement values ----

// The body standing, whatever it does now. Crouched under a lintel, its 53 cm were taken for the
// standing half height: while crouched, places outside the crouch box that only a crouched body fits
// were mapped as open. Found by reading (2026-12-20), not seen in play.
double standing_half_height(const Me& m) {
    static double standing = 90;
    const double crouched = engine::number_prop(m.movement, "CrouchedHalfHeight").value_or(0);
    if (m.half_height > crouched + 1) standing = m.half_height;
    return standing;
}

bool guiding();  // guide is on, not autowalk

core::MoveLimits read_limits(const Me& m) {
    core::MoveLimits l;
    Obj cm = m.movement;
    l.step_height = engine::number_prop(cm, "MaxStepHeight").value_or(l.step_height);
    l.walkable_floor_z = engine::number_prop(cm, "WalkableFloorZ").value_or(l.walkable_floor_z);
    l.jump_z_velocity = engine::number_prop(cm, "JumpZVelocity").value_or(l.jump_z_velocity);
    // On the world map on foot it's 0: the game's jump, and the climb that goes with it, do nothing.
    // Riding, the jump button is for something else, though Esquie's own count is 1.
    l.can_jump = !m.riding && engine::int_prop(m.pawn, "JumpMaxCount").value_or(1) > 0;
    l.jump_hold_time = engine::number_prop(m.pawn, "JumpMaxHoldTime").value_or(l.jump_hold_time);
    l.gravity_while_jumping = engine::bool_prop(cm, "bApplyGravityWhileJumping").value_or(l.gravity_while_jumping);
    if (auto g = engine::call_number(cm, "GetGravityZ", "ReturnValue"); g && *g < 0) l.gravity = -*g;
    // Speeds from the game's movement table (MovementModelTable_SF, row Normal, VelocityDirection,
    // Standing: walk 175, run 350, sprint 720), all three matched in play. Reading the pawn's
    // CurrentMovementSettings never worked (the old defaults 375 and 600 showed in every log).
    // The top speed with the stick over is read live: story sections can hold the player to a walk
    // (175 in Lumière's opening, both by hand and in auto-walk). Above 500 it's a sprint: keep 350.
    l.run_speed = 350;
    l.sprint_speed = 720;
    // Ground acceleration from the same row's MovementCurve (ResponsiveMovement_Default, X by mapped
    // speed: 2500 to running, a cubic down to 500 at a sprint), sampled. ALS uses it on the ground in
    // place of MaxAcceleration (the 600 read there is what holds in the air).
    l.ground_accel = {{0, 2500}, {350, 2500}, {387, 1969}, {424, 1541}, {461, 1206}, {498, 952}, {535, 767},
                      {572, 641}, {609, 563}, {646, 520}, {683, 503}, {720, 500}};
    // Braking with the stick let go: its Y (2000 to running, a cubic down to 800 at a sprint) plus its Z
    // (ground friction: 10, down to 5 at a sprint) times the speed, since the player's movement component
    // sets BrakingFrictionFactor 1 (BP_jRPG_Character_World). From 620 cm/s: about 40 cm.
    l.ground_brake = {{0, 2000}, {175, 3750}, {350, 5500}, {387, 5562}, {424, 5547}, {461, 5454}, {498, 5290}, {535, 5073},
                      {572, 4828}, {609, 4591}, {646, 4404}, {683, 4320}, {720, 4400}};
    if (m.riding) l.sprint_speed = 2000;  // MovementModelTable_Esquie, row Normal: run 350, sprint 2000
    // Not the pace the player or the game has set to walking (DesiredGait 0): autowalk sets it back to running before it
    // sets off, and a map's jumps are for running. With 175 it asked for every one again: 11 s for a route (Yellow
    // Harvest, 2026-12-29). Guide goes by the pace there is.
    const bool set_to_walk = !guiding() && !m.riding && engine::byte_prop(m.pawn, "DesiredGait").value_or(1) == 0;
    if (auto v = engine::number_prop(cm, "MaxWalkSpeed"); v && *v > 50 && *v < 500 && !set_to_walk) l.run_speed = *v;
    // Air control: this game has it at full strength (1.0) with MaxAcceleration 600, which fits the
    // measured standing jumps (1.26-1.28 m against 1.31 m).
    l.air_accel = engine::number_prop(cm, "MaxAcceleration").value_or(0) * engine::number_prop(cm, "AirControl").value_or(0);
    const auto mantle = engine::struct_prop(engine::obj_prop(m.pawn, "MantleComponent"), "GroundedTraceSettings");
    // Mantling from a jump uses its own range, measured from where the character is in the air.
    if (const auto air = engine::struct_prop(engine::obj_prop(m.pawn, "MantleComponent"), "FallingTraceSettings")) {
        l.air_mantle_min = engine::number_field(air, "MinLedgeHeight").value_or(0);
        l.air_mantle_max = engine::number_field(air, "MaxLedgeHeight").value_or(0);
        l.air_mantle_reach = engine::number_field(air, "ReachDistance").value_or(0);
    }
    if (auto v = engine::number_field(mantle, "MinLedgeHeight"); v && *v > 0) l.mantle_min = *v;
    if (auto v = engine::number_field(mantle, "MaxLedgeHeight"); v && *v > 0) l.mantle_max = *v;
    // Climbs above jump height go only onto climbable ledges (see WorldOracle::climbable): six
    // auto-walk climbs at 188-197 cm failed in play, and the game's mantle only grabs those.
    l.capsule_radius = m.radius;
    if (const auto p = engine::number_prop(cm, "PerchRadiusThreshold")) l.perch_threshold = *p;
    l.capsule_half_height = standing_half_height(m);
    Obj detector = engine::obj_prop(m.pawn, "BP_FallDetectorComponent");
    if (auto v = engine::number_prop(detector, "KillDistance"); v && *v > 0) l.kill_fall = *v;
    if (auto v = engine::number_prop(detector, "KillTime"); v && *v > 0) l.kill_time = *v;
    // Off in every level so far (2026-12-20): drops of any height are taken. A drop limit of 6 m for want
    // of a known kill distance shut the player in on a grapple island at Flying Waters.
    if (detector && !engine::bool_prop(detector, "EnableKillDetection").value_or(true)) l.falls_reset = false;
    return l;
}

std::string describe(const core::MoveLimits& l) {
    return std::format("step {:.0f}, walkable normal z {:.2f}, jump z velocity {:.0f} held up to {:.2f} s{}, gravity {:.0f}, run {:.0f}, sprint {:.0f}, "
                       "mantle {:.0f}-{:.0f} (in the air {:.0f}-{:.0f}, so climbs up to {:.0f}), capsule r {:.0f} half height {:.0f}, kill fall {:.0f}; jump apex {:.0f}, "
                       "reach run {:.0f} sprint {:.0f} standing {:.0f}, air control {:.0f} cm/s2",
                       l.step_height, l.walkable_floor_z, l.jump_z_velocity, l.jump_hold_time,
                       l.gravity_while_jumping ? "" : " without gravity", l.gravity, l.run_speed, l.sprint_speed,
                       l.mantle_min, l.mantle_max, l.air_mantle_min, l.air_mantle_max, core::climb_max(l), l.capsule_radius, l.capsule_half_height, l.falls_reset ? l.kill_fall : 0.0, core::jump_apex(l),
                       core::jump_reach(l, l.run_speed, 0).value_or(0), core::jump_reach(l, l.sprint_speed, 0).value_or(0),
                       core::stand_jump_reach(l, 0).value_or(0), l.air_accel);
}

// ---- The world, as the map sees it ----

bool is_pawn(Obj a) { return a && engine::is_a(a, "Pawn"); }

// ---- People ----
// Characters walk off, so the remembered map must not hold them: every trace looks through them
// (a companion standing on a walkway was stored as a wall, and routes "jumped" a gap that was flat
// ground, Lumière 2026-12-14). Routes still go round where they stand when planned (people_cost).
// The list is gathered at most once a second and kept as references, checked each tick.
std::vector<engine::Ref> g_people;
uint64_t g_people_at = 0;

std::vector<Obj> people(const Me& m) {
    const uint64_t now = now_ms();
    if (now - g_people_at > 1000 || g_people_at == 0) {
        g_people_at = now;
        g_people.clear();
        for (Obj a : engine::actors_of_class(m.pawn, "Character")) {
            if (a != m.pawn) g_people.push_back(engine::ref(a));
        }
        static size_t logged = static_cast<size_t>(-1);
        if (logged == static_cast<size_t>(-1) || g_people.size() > logged + 10 || g_people.size() + 10 < logged) {
            logged = g_people.size();
            log::write("nav", std::format("people looked through by traces: {}", logged));
        }
    }
    std::vector<Obj> out;
    out.reserve(g_people.size());
    for (const auto& r : g_people) {
        if (Obj a = engine::resolve(r)) out.push_back(a);
    }
    return out;
}

// ---- Riding Esquie (core/riding.h) ----

// His body's collision channel, WorldMapCharacter (ECC_GameTraceChannel11): no profile has it, so traces go by
// the Pawn profile and look through what isn't solid to it, the zones that stop a walker among others.
constexpr int kEsquieChannel = 24;
std::vector<engine::Ref> g_ride_through;
constexpr uint8_t kZoneObjects = 11;  // TriggerWorldMapZone, as an EObjectTypeQuery

// The zones' kinds, whichever body: his script tells zones apart by them.
std::optional<core::Zone> zone_kind(Obj a) {
    if (!engine::is_a(a, "BP_WorldMapZoneBase_C")) return std::nullopt;
    const auto k = engine::byte_prop(a, "ZoneType");
    return k && *k <= 4 ? std::optional(static_cast<core::Zone>(*k)) : std::nullopt;
}

struct Riding {
    bool on = false;
    bool zones = false;  // his script's rule fits where he stands: used for the map
    core::RideSkills skills;
    std::vector<engine::Ref> inside;  // the zones he was in when the map was begun: only new ones stop him
};
Riding g_ride;
bool g_aloft = false;  // flying, until he's back on the ground: no map, no routes, no ledges

bool ride_skill(const Me& m, int which) {
    engine::Call c = engine::Call::on_class("BP_GlobalVariablesFunctionLibrary_C", "HasWorldMapCapacity");
    if (!c) return false;
    c.number_arg("Capacity", which).obj_arg("__WorldContext", m.pawn);
    return c.invoke() && c.boolean("Result").value_or(false);
}

// The part of his body that finds zones: CapsuleZoneDetection, radius 50, half height 300.
std::vector<Obj> ride_zones(engine::Overlap& o, const P3& feet) { return o.at({feet.x, feet.y, feet.z + 300}, 50, 300); }

bool ride_ground(engine::Overlap& o, const P3& feet, const core::RideSkills& skills = g_ride.skills) {
    std::vector<core::Zone> kinds;
    for (Obj a : ride_zones(o, feet)) {
        const auto k = zone_kind(a);
        if (!k) continue;
        if (!core::rideable(*k, skills) && std::find(g_ride.inside.begin(), g_ride.inside.end(), engine::ref(a)) != g_ride.inside.end()) continue;
        kinds.push_back(*k);
    }
    return core::rideable(kinds, skills);
}

// He got on standing in a zone he couldn't enter: passed over for now, but not for the next time.
bool in_closed_zone() {
    return std::any_of(g_ride.inside.begin(), g_ride.inside.end(), [](const engine::Ref& r) {
        const auto k = zone_kind(engine::resolve(r));
        return k && !core::rideable(*k, g_ride.skills);
    });
}

void read_riding(const Me& m) {
    g_ride = {};
    g_ride_through.clear();
    g_ride.on = m.riding;
    if (!m.riding) return;
    g_ride.skills = {ride_skill(m, 3), ride_skill(m, 4)};
    engine::Overlap o(m.pawn, kZoneObjects);
    std::string kinds;
    for (Obj a : ride_zones(o, p3(m.feet))) {
        g_ride.inside.push_back(engine::ref(a));
        const auto k = zone_kind(a);
        kinds += std::format(" {}({})", engine::name(a), k ? static_cast<int>(*k) : -1);
    }
    g_ride.zones = ride_ground(o, p3(m.feet));
    log::write("nav", std::format("riding: body radius {:.0f}, half height {:.0f}; water {}, deep water {}; zones here:{}", m.radius, m.half_height,
                                  g_ride.skills.water ? "yes" : "no", g_ride.skills.deep_water ? "yes" : "no", kinds.empty() ? " none" : kinds));
    if (!g_ride.zones) log::warn("nav: riding on ground the zones wouldn't allow; the map goes by collision alone");
}

engine::Tracer tracer(const Me& m) {
    engine::Tracer t(m.pawn);
    t.ignore(people(m));
    if (m.riding) t.as_channel(kEsquieChannel, g_ride_through);
    return t;
}

// The game's crouch boxes in this level (BP_GPE_StanceVolume set to crouch), and the body's half
// height crouched (the movement component's CrouchedHalfHeight); read with the links.
std::vector<core::CrouchZone> g_crouch;
double g_crouched_half = 0;
std::vector<core::CrouchZone> g_crouch_changed;  // came or went since the map was last put right

double crouch_half_at(const P3& feet) {
    if (g_crouched_half <= 0) return 0;
    for (const auto& z : g_crouch) {
        if (core::inside(z, feet)) return g_crouched_half;
    }
    return 0;
}

// ---- Floors that move ----
// Wheels that turn under the player and platforms that go to and fro (Gestral Beach). The map's own traces look
// through them and it gets their floors from here: a wheel's ring, which stays where it is, and a platform where
// it is at each end of its way. Found with the links; where they are now is read every tick (moving_frame).

struct Wheel {
    engine::Ref actor, comp;
    core::Disc disc;  // rate: as measured from how it turns
    double yaw = 0;
    uint64_t yaw_at = 0;
    double posts_at = 0;  // one of its posts, by its own forward direction
};
struct Raft {
    engine::Ref actor, comp;
    core::Slab at_start;  // its floor at the start of its way
    P3 way;               // from there to the other end
    P3 off;               // how far it is from the start now
    double to_end[2] = {0, 0};  // cm from its start, from its finish
    int heading = -1;           // the end it's going to (0 the start, 1 the finish), or -1 before it's known
    core::Slab at(int end) const { return end ? core::moved(at_start, way) : at_start; }
    core::Slab now() const { return core::moved(at_start, off); }
};
std::vector<Wheel> g_wheels;
std::vector<Raft> g_rafts;
std::vector<P3> g_moving_changed;  // ground to map again: such a floor came or went there
constexpr double kWheelInset = 20, kRaftInset = 40;  // the body's middle this far from the edge, for the map

// Boxes that send the player back to a spawn point when they fall in (BP_DeadZone: the sea round the beach's
// games). Nothing in one, or under its top, is ground.
std::vector<core::CrouchZone> g_falls;

bool in_fall(double x, double y, double z) {
    return std::any_of(g_falls.begin(), g_falls.end(), [&](const auto& f) { return z < f.centre.z + f.extent.z && core::inside(f, {x, y, f.centre.z}); });
}

const Wheel* wheel_under(const Me& m) {
    if (!m.base) return nullptr;
    const auto b = engine::ref(m.base);
    for (const auto& w : g_wheels) {
        if (w.comp == b) return &w;
    }
    return nullptr;
}

const Raft* raft_under(const Me& m) {
    if (!m.base) return nullptr;
    const auto b = engine::ref(m.base);
    for (const auto& r : g_rafts) {
        if (r.comp == b) return &r;
    }
    return nullptr;
}

bool on_wheel(const Wheel& w, const P3& p) {
    const auto z = core::floor_at(w.disc, p.x, p.y);
    return z && std::fabs(*z - p.z) < 60;
}

// The end of the platform's way at which a place is on it, or -1.
int raft_end(const Raft& r, const P3& p) {
    for (int e = 0; e < 2; ++e) {
        const auto z = core::floor_at(r.at(e), p.x, p.y);
        if (z && std::fabs(*z - p.z) < 60) return e;
    }
    return -1;
}

// For the map: looks through people and moving floors, which it gets from g_wheels and g_rafts.
engine::Tracer map_tracer(const Me& m, const std::vector<engine::Ref>& also = {}) {
    engine::Tracer t(m.pawn);
    auto look_through = people(m);
    for (const auto& r : also) look_through.push_back(engine::resolve(r));
    for (const auto& w : g_wheels) look_through.push_back(engine::resolve(w.actor));
    for (const auto& r : g_rafts) look_through.push_back(engine::resolve(r.actor));
    t.ignore(look_through);
    if (m.riding) t.as_channel(kEsquieChannel, g_ride_through);
    return t;
}

// What the map is made of: each thing a trace met, and the columns it was met for. Asked now and then
// whether they're all still there (things_frame): the manor's way out was closed by an invisible wall
// the game takes away after the Curator's training, and the map kept it (2026-12-20). Nothing needs to
// say that it went.
core::NavGrid g_grid;

struct Thing {
    engine::Ref ref;
    std::unordered_set<uint64_t> columns;
    bool breakable = false;  // a painted boulder, a crate: broken, it lets the player through before it's gone
    std::vector<uint32_t> made = {};  // the ready-made map's things that are parts of it (g_ready)
};
constexpr const char* kSmashable = "BP_EnviroDestructible_Props_C";  // crates, barrels: a blow or a shot breaks them
bool breakable(Obj a) { return engine::is_a(a, "BP_DamageableLevelElement_Parent_C") || engine::is_a(a, kSmashable); }
std::vector<Thing> g_things;
std::unordered_map<void*, size_t> g_thing_at;  // by address, into g_things
std::unordered_set<uint64_t> g_stale;  // columns that held something now gone, until the player is near

// The level's ready-made map (core/ready_map.h), under the walking map. It's compared with the game in patches round the
// player: ground that something gone, moved or new bears on is forgotten in it, and looked at in the game.
struct Ready {
    enum class State : uint8_t { Unknown, Here, Gone };
    std::shared_ptr<core::ReadyMap> map;
    bool on = false;       // it lies under the walking map
    bool refused = false;  // made for another body, or not to be used here
    std::string story;       // the level's state it's for (core::MapState), where it has several
    uint64_t story_at = 0;   // when that was last looked at
    std::unordered_map<uint64_t, uint32_t> by_id;                 // into map->things
    std::unordered_map<uint64_t, std::vector<uint32_t>> in_patch;  // those to be found in each patch
    std::vector<State> state;
    std::vector<uint64_t> missed;                  // when each was first not found
    std::vector<engine::Ref> part;                 // the game's own, once found
    std::unordered_map<uint64_t, uint64_t> due;    // patches looked at: when again
    std::set<std::pair<void*, uint64_t>> strangers;  // parts it doesn't know, by patch: seen to
};
Ready g_ready;
std::atomic<bool> g_maps_changed{false};  // one was downloaded
uint64_t g_maps_seen = 0;                 // when that was last seen to

void note_thing(const engine::Hit& h, double x, double y) {
    if (!h.actor) return;
    const auto [it, fresh] = g_thing_at.try_emplace(h.actor.p, g_things.size());
    if (fresh) {
        g_things.push_back({engine::ref(h.actor), {}, breakable(h.actor), {}});
    } else if (Thing& t = g_things[it->second]; !engine::resolve(t.ref)) {
        // Another one at the address of one that went.
        g_stale.insert(t.columns.begin(), t.columns.end());
        t = {engine::ref(h.actor), {}, breakable(h.actor), {}};
    }
    g_things[it->second].columns.insert(g_grid.column_at({x, y, 0}));
}

// Esquie's map has bigger squares: he's 5.6 m wide, and 50 cm ones took most of a minute to look round the world map
// with (2026-12-27).
constexpr double kRideCell = 150;
core::NavSettings ride_settings() {
    core::NavSettings s;
    s.cell = kRideCell;
    return s;
}

// The map of the body the player isn't in now (on foot, or riding Esquie), kept for when they're back in it. Thrown
// away on every swap, the same ground was looked at from the start each time (2026-12-27).
struct OtherMap {
    core::NavGrid grid{ride_settings()};
    std::vector<Thing> things;
    std::unordered_map<void*, size_t> thing_at;
    std::unordered_set<uint64_t> stale;
    bool riding = true;  // whose it is
};
OtherMap g_other;

// The ground in big squares, on foot: guide's quick way (core/scout.h) and the scanner's first look share it.
core::Scout g_scout;
bool g_scout_off = false;  // it had its go at this target: the whole search decides
bool g_lead = false;       // the route being followed is its own; g_more goes on behind it
bool g_lead_back = false;  // off that route: its next stretch is from the feet

void swap_maps() {
    std::swap(g_grid, g_other.grid);
    g_things.swap(g_other.things);
    g_thing_at.swap(g_other.thing_at);
    g_stale.swap(g_other.stale);
    g_other.riding = !g_other.riding;
}

void forget_other_map() {
    g_other.grid.clear();
    g_other.grid.clear_trail();
    g_other.things.clear();
    g_other.thing_at.clear();
    g_other.stale.clear();
    g_scout.map().clear();
    g_scout.stop();
    g_lead = false;
}

void forget_things() {
    g_things.clear();
    g_thing_at.clear();
    g_stale.clear();
}

// Floors and line checks through the engine's traces, within a time budget.
// What a route search's time went on, by kind of check, since it began (start_plan): logged with the route.
enum Check : uint8_t { kFloorLine, kZone, kFit, kNoFit, kAside, kGround, kLine, kSweep, kChecks };
struct CheckCost {
    int n = 0;
    Clock::duration time{};
};
using CheckCosts = std::array<CheckCost, kChecks>;
CheckCosts g_check_cost;
CheckCosts g_survey_cost;  // the same for the survey under way
std::string check_costs(const CheckCosts& costs) {
    static constexpr const char* kNames[] = {"floor lines", "zones", "body fits", "bodies that didn't fit", "bodies moved aside", "ground", "lines", "sweeps"};
    std::string out;
    for (int i = 0; i < kChecks; ++i) {
        const auto& c = costs[static_cast<size_t>(i)];
        if (!c.n) continue;
        const double us = std::chrono::duration<double, std::micro>(c.time).count();
        out += std::format("{}{} {} in {:.0f} ms ({:.0f} us each)", out.empty() ? "" : ", ", c.n, kNames[i], us / 1000, us / c.n);
    }
    return out;
}
class Timed {
public:
    explicit Timed(Check k) : c_(g_check_cost[k]), t0_(Clock::now()) {}
    ~Timed() { ++c_.n, c_.time += Clock::now() - t0_; }
    Timed(const Timed&) = delete;
    Timed& operator=(const Timed&) = delete;

private:
    CheckCost& c_;
    Clock::time_point t0_;
};

// What the game is asked decides what's in the ready-made maps too: with other answers here, raise kMapRules (core/ready_map.h).
class Probe final : public core::WorldOracle {
public:
    Probe(engine::Tracer& t, const core::MoveLimits& l, Clock::time_point deadline) : t_(t), l_(l), deadline_(deadline) {
        if (g_ride.on && g_ride.zones) zones_.emplace(engine::player_pawn(), kZoneObjects);
    }
    // For a map that isn't the player's own (beyond_frame): what it meets isn't kept with the map's things, and
    // Esquie is taken to have these skills.
    void what_if(const core::RideSkills& skills) {
        aside_ = true;
        skills_ = skills;
    }

    std::vector<core::Floor> floors(double x, double y, double top, double bottom) override {
        std::vector<core::Floor> out;
        auto moving = [&](std::optional<double> f) {
            if (f && *f <= top && *f >= bottom) out.push_back({*f});
        };
        for (const auto& w : g_wheels) moving(core::floor_at(w.disc, x, y, kWheelInset));
        for (const auto& r : g_rafts) {
            moving(core::floor_at(r.at(0), x, y, kRaftInset));
            moving(core::floor_at(r.at(1), x, y, kRaftInset));
        }
        double z = top, upper = std::numeric_limits<double>::max();
        for (int layer = 0; layer < core::kFloorLayers && z > bottom; ++layer) {
            ++queries;
            const auto hit = [&] {
                const Timed timed(kFloorLine);
                return t_.line({x, y, z}, {x, y, bottom});
            }();
            if (!hit || !hit->blocking) break;
            if (!is_pawn(hit->actor)) met(*hit, x, y);
            const double fz = hit->impact.z;
            // Something standing there (a companion, an NPC): look past it. Below a surface the next
            // trace starts inside the object, and a trace that starts inside a solid "hits" right
            // there: step further down past it instead of testing a floor that isn't one (it was
            // two wasted traces per 20 cm under every prop).
            if (hit->start_penetrating) {
                z -= 60;
                continue;
            }
            z = fz - 20;
            if (in_fall(x, y, fz)) break;  // falls back to a spawn point before getting there
            if (is_pawn(hit->actor) || hit->normal.z < l_.walkable_floor_z) continue;
            // Autowalk pushed at a 46 cm rock whose buried ground the route ran over (below Stone Wave Cliffs, 2026-12-28).
            if (core::buried(upper, fz, l_.step_height)) continue;
            // The body's room, from a step up to head height: anything lower is stepped onto, as
            // the character does. Tested from 5 cm up, a 15 cm curb beside the cell rejected a
            // street, and routes "dropped" through it to a hollow below (Lumière, 2026-12-12).
            // Crouched where the game crouches the player (its crouch boxes).
            const double r = l_.capsule_radius * 0.9;
            if (zones_) {
                ++queries;
                const Timed timed(kZone);
                if (!ride_ground(*zones_, {x, y, fz}, skills_)) continue;
            }
            const auto [lift, half] = core::body_check(l_, crouch_half_at({x, y, fz}), r);
            const Vec3 c{x, y, fz + lift};
            ++queries;
            const auto t0 = Clock::now();
            const auto fit = t_.capsule(c, c, r, half);
            auto& cost = g_check_cost[fit && !fit->blocking ? kFit : kNoFit];
            ++cost.n, cost.time += Clock::now() - t0;
            const size_t before = out.size();
            if (fit && !fit->blocking) out.push_back({fz});
            else if (fit) {
                if (!is_pawn(fit->actor)) met(*fit, x, y);
                if (const auto at = room_nearby(*fit, c, r, half)) out.push_back({fz, at->first, at->second});
            }
            if (out.size() > before) upper = fz;
        }
        return out;
    }

    // The body didn't fit at the cell's centre: try it moved 20 cm, away from what it touched (or
    // each way along the axes when the touch has no direction). Standing against a wall puts the
    // centre of the 50 cm cell closer to the wall than the body's radius, and the cell was lost
    // (invisible wall boxes along walkways, Lumière 2026-12-14). A slot too narrow for the body
    // still fails every way. Only blocked cells pay for these traces.
    // Returns how far it moved (x, y), or nothing if it fits nowhere.
    std::optional<std::pair<double, double>> room_nearby(const engine::Hit& touch, const Vec3& c, double r, double half) {
        std::vector<std::pair<double, double>> dirs;
        const double nl = std::hypot(touch.normal.x, touch.normal.y);
        if (nl > 0.5) dirs.push_back({touch.normal.x / nl, touch.normal.y / nl});
        else dirs = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (const auto& [dx, dy] : dirs) {
            ++queries;
            const Vec3 at{c.x + dx * 20, c.y + dy * 20, c.z};
            const Timed timed(kAside);
            const auto again = t_.capsule(at, at, r, half);
            if (again && !again->blocking) return std::pair{dx * 20, dy * 20};
        }
        return std::nullopt;
    }

    std::optional<double> ground(double x, double y, double top, double bottom) override {
        ++queries;
        const Timed timed(kGround);
        const auto hit = t_.line({x, y, top}, {x, y, bottom});
        if (!hit || !hit->blocking) return std::nullopt;
        if (!is_pawn(hit->actor)) met(*hit, x, y);
        if (hit->start_penetrating || is_pawn(hit->actor) || hit->normal.z < l_.walkable_floor_z || in_fall(x, y, hit->impact.z)) return std::nullopt;
        return hit->impact.z;
    }

    bool clear(const P3& a, const P3& b) override {
        ++queries;
        const Timed timed(kLine);
        const auto hit = t_.line({a.x, a.y, a.z}, {b.x, b.y, b.z});
        if (!hit || !hit->blocking || is_pawn(hit->actor)) return true;
        met(*hit, a.x, a.y);
        return false;
    }

    bool climbable(const P3& a, const P3& b) override {
        ++queries;
        const auto hit = t_.climbable({a.x, a.y, a.z}, {b.x, b.y, b.z});
        return hit && hit->blocking;
    }

    bool sweep(const P3& a, const P3& b, double radius, double half_height) override {
        ++queries;
        const Timed timed(kSweep);
        const auto hit = t_.capsule({a.x, a.y, a.z}, {b.x, b.y, b.z}, radius, half_height);
        if (!hit || !hit->blocking || is_pawn(hit->actor)) return true;
        met(*hit, a.x, a.y);
        return false;
    }

    bool out_of_time() override { return Clock::now() >= deadline_; }

    void too_narrow(const P3& a, const P3& b) override;

    double crouch_half_height(const P3& feet) override { return crouch_half_at(feet); }

    int queries = 0;

private:
    void met(const engine::Hit& h, double x, double y) {
        if (!aside_) note_thing(h, x, y);
    }

    engine::Tracer& t_;
    const core::MoveLimits& l_;
    Clock::time_point deadline_;
    std::optional<engine::Overlap> zones_;
    core::RideSkills skills_ = g_ride.skills;
    bool aside_ = false;
};

// ---- The game's own traversal points ----

struct LinkInfo {
    engine::Ref actor;
    core::Link link;
    // A climbing wall: its holds in order from the one climbed onto to the one got off at, and
    // where each is; whether the last one is got off by pushing up.
    std::vector<std::pair<engine::Ref, P3>> holds;
    bool exit_up = false;
    std::string far = {};  // its actor's name, while the game has it unloaded: from the ready-made map, no actor
};

std::vector<LinkInfo> g_links;
// A link keeps its number while the level lasts: routes being followed hold it, and the game loads and unloads them.
std::unordered_map<std::string, int> g_link_ids;
// Ropes, grapples, walls and jump spots as last seen in this level, by actor: none for a rope that couldn't be used.
std::unordered_map<std::string, std::vector<core::Link>> g_links_seen;
uint64_t g_links_at = 0;
bool g_links_changed = false;  // since the survey last began: it starts again
bool g_falls_changed = false;  // the zones that send the player back: the map was made without them

void add_link(std::vector<LinkInfo>& out, Obj actor, Move m, const Vec3& from, const Vec3& to, double radius = 100) {
    core::Link l;
    l.from = p3(from);
    l.to = p3(to);
    l.move = m;
    l.radius = radius;
    l.id = static_cast<int>(out.size());
    out.push_back({engine::ref(actor), l});
}

std::optional<Vec3> out_vec(Obj o, std::string_view fn, std::string_view param, Obj character = {}) {
    engine::Call c(o, fn);
    if (!c) return std::nullopt;
    if (character) c.obj_arg("Character", character);
    if (!c.invoke()) return std::nullopt;
    return c.vec(param);
}

std::optional<Vec3> actor_location(Obj a) {
    engine::Call c(a, "K2_GetActorLocation");
    if (!c || !c.invoke()) return std::nullopt;
    return c.vec();
}

// This level's climbing-wall handholds (BP_Holds), with their links as indices.
struct WallHold {
    engine::Ref actor;
    core::Hold hold;
};

std::vector<WallHold> read_holds(const Me& m) {
    std::vector<WallHold> out;
    std::vector<Obj> actors;
    for (Obj a : engine::actors_of_class(m.pawn, "BP_Holds_C")) {
        const auto pos = actor_location(a);
        if (!pos) continue;
        WallHold h;
        h.actor = engine::ref(a);
        h.hold.pos = p3(*pos);
        h.hold.exit = p3(component_location(engine::obj_prop(a, "EnterExitLocation")).value_or(*pos));
        h.hold.top = engine::bool_prop(a, "IsTopHold").value_or(false);
        h.hold.bottom = engine::bool_prop(a, "IsBottomHold").value_or(false);
        out.push_back(std::move(h));
        actors.push_back(a);
    }
    for (size_t i = 0; i < actors.size(); ++i) {
        for (Obj l : engine::obj_array_prop(actors[i], "LinkedHolds")) {
            const auto it = std::find(actors.begin(), actors.end(), l);
            if (it != actors.end()) out[i].hold.links.push_back(static_cast<int>(it - actors.begin()));
        }
    }
    return out;
}

// The game's crouch boxes: BP_GPE_StanceVolume with ForcedStance crouching (its default; 0 is
// standing), its "Box" component's place, turn and scaled extent. Spring Meadows has two, Lumiere
// one (level data, 2026-12-16).
void collect_crouch_zones(const Me& m) {
    std::vector<core::CrouchZone> zones;
    for (Obj a : engine::actors_of_class(m.pawn, "BP_GPE_StanceVolume_C")) {
        if (engine::byte_prop(a, "ForcedStance").value_or(1) != 1) continue;
        Obj box = engine::obj_prop(a, "Box");
        const auto centre = component_location(box);
        engine::Call e(box, "GetScaledBoxExtent");
        engine::Call r(box, "K2_GetComponentRotation");
        if (!centre || !e || !e.invoke() || !r || !r.invoke()) continue;
        const auto ext = e.vec();
        const auto yaw = engine::number_field(r.struct_out("ReturnValue"), "Yaw");
        if (!ext || !yaw) continue;
        zones.push_back({p3(*centre), *yaw, p3(*ext)});
    }
    // From the pawn, not m.movement: explore's callers fill in only the pawn.
    g_crouched_half = engine::number_prop(engine::obj_prop(m.pawn, "CharacterMovement"), "CrouchedHalfHeight").value_or(0);
    std::string sig = std::format("{:.0f};", g_crouched_half);
    for (const auto& z : zones) sig += std::format("{:.0f} {:.0f} {:.0f};", z.centre.x, z.centre.y, z.centre.z);
    static std::string logged;
    if (sig != logged) {
        logged = sig;
        // Ground mapped before in a zone that came or went is stale. Only that: both of the manor's
        // load a minute in, and starting over cost a second 47 s survey (2026-12-20).
        auto has = [](const std::vector<core::CrouchZone>& in, const core::CrouchZone& z) {
            return std::any_of(in.begin(), in.end(), [&](const core::CrouchZone& o) { return flat(o.centre, z.centre) < 1 && std::fabs(o.centre.z - z.centre.z) < 1; });
        };
        for (const auto& z : zones) {
            if (!has(g_crouch, z)) g_crouch_changed.push_back(z);
        }
        for (const auto& z : g_crouch) {
            if (!has(zones, z)) g_crouch_changed.push_back(z);
        }
        log::write("nav", std::format("{} crouch zones, crouched half height {:.0f}", zones.size(), g_crouched_half));
        for (const auto& z : zones) {
            log::write("nav", std::format("  crouch zone at {:.0f} {:.0f} {:.0f}, yaw {:.0f}, half size {:.0f} {:.0f} {:.0f}", z.centre.x,
                                          z.centre.y, z.centre.z, z.yaw_deg, z.extent.x, z.extent.y, z.extent.z));
        }
    }
    g_crouch = std::move(zones);
}

// The boxes that leave the level when touched (BP_jRPG_MapTeleportPoint: its overlap runs
// ProcessChangeMap). Not the world map's entrances, which ask first. Routes went through one and out
// round the level to a chest kept outside it (The Small Bourgeon, 2026-12-21).
void collect_exits(const Me& m) {
    std::vector<core::CrouchZone> exits;
    std::string sig;
    for (Obj a : engine::actors_of_class(m.pawn, "BP_jRPG_MapTeleportPoint_C")) {
        if (engine::is_a(a, "BP_jRPG_MapTeleportPoint_Interactible_C")) continue;
        Obj box = engine::obj_prop(a, "TeleportBox");
        const auto centre = component_location(box);
        engine::Call e(box, "GetScaledBoxExtent");
        engine::Call r(box, "K2_GetComponentRotation");
        if (!centre || !e || !e.invoke() || !r || !r.invoke()) continue;
        const auto ext = e.vec();
        const auto yaw = engine::number_field(r.struct_out("ReturnValue"), "Yaw");
        if (!ext || !yaw) continue;
        exits.push_back({p3(*centre), *yaw, p3(*ext)});
        sig += std::format("; {:.0f} {:.0f} {:.0f}, yaw {:.0f}, half size {:.0f} {:.0f} {:.0f}", centre->x, centre->y, centre->z, *yaw, ext->x, ext->y, ext->z);
    }
    static std::string logged;
    if (sig != logged) {
        logged = sig;
        g_links_changed = true;
        log::write("nav", std::format("{} level exits kept out of routes{}", exits.size(), sig));
    }
    g_scout.map().set_exits(exits);
    g_grid.set_exits(std::move(exits));
}

// Heights of a turning mesh's floor, met by lines down through the mesh itself, ring by ring from its middle.
std::optional<core::Disc> wheel_shape(Obj comp, const Vec3& middle, double radius, double half_height) {
    constexpr double kStep = 20;
    constexpr int kAngles = 20;
    std::vector<std::vector<std::optional<double>>> rings;
    engine::Call c(comp, "K2_LineTraceComponent");
    if (!c) return std::nullopt;
    for (double r = kStep; r <= radius + kStep; r += kStep) {
        auto& ring = rings.emplace_back();
        for (int i = 0; i < kAngles; ++i) {
            const double a = 2 * std::numbers::pi * i / kAngles, x = middle.x + std::cos(a) * r, y = middle.y + std::sin(a) * r;
            c.vec_arg("TraceStart", {x, y, middle.z + half_height + 50}).vec_arg("TraceEnd", {x, y, middle.z - half_height - 50}).bool_arg("bTraceComplex", true);
            if (!c.invoke()) return std::nullopt;
            const auto at = c.vec("HitLocation");
            ring.push_back(c.boolean().value_or(false) && at ? std::optional(at->z) : std::nullopt);
        }
    }
    auto d = core::disc_shape(rings, kStep);
    if (d) {
        d->centre.x = middle.x;
        d->centre.y = middle.y;
    }
    return d;
}

struct Extent {
    Vec3 middle, half;
};
std::optional<Extent> solid_bounds(Obj a) {
    engine::Call b(a, "GetActorBounds");
    if (!b || !b.bool_arg("bOnlyCollidingComponents", true).invoke()) return std::nullopt;
    const auto o = b.vec("Origin"), e = b.vec("BoxExtent");
    return o && e ? std::optional(Extent{*o, *e}) : std::nullopt;
}

std::optional<Vec3> comp_vec(Obj comp, std::string_view fn) {
    engine::Call c(comp, fn);
    return c && c.invoke() ? c.vec() : std::nullopt;
}

std::optional<double> wheel_yaw(Obj comp) {
    const auto f = comp_vec(comp, "GetForwardVector");
    return f ? std::optional(std::atan2(f->y, f->x) * 180.0 / std::numbers::pi) : std::nullopt;
}

// The wheel with its posts where they are this moment.
core::Disc disc_now(const Wheel& w) {
    core::Disc d = w.disc;
    if (d.posts.count > 0) {
        if (const auto yaw = wheel_yaw(engine::resolve(w.comp))) d.posts.at = *yaw + w.posts_at;
        else d.posts.count = 0;
    }
    return d;
}

// Posts standing on a wheel, by lines down at knee to head height: Wipeout's first and third have 16 round the rim.
void read_posts(Obj comp, Wheel& w) {
    engine::Call c(comp, "K2_LineTraceComponent");
    const auto yaw = wheel_yaw(comp);
    if (!c || !yaw) return;
    auto& d = w.disc;
    auto high = [&](double r, double deg) {
        const double a = deg * std::numbers::pi / 180.0, x = d.centre.x + std::cos(a) * r, y = d.centre.y + std::sin(a) * r;
        c.vec_arg("TraceStart", {x, y, d.centre.z + 400}).vec_arg("TraceEnd", {x, y, d.centre.z + 120}).bool_arg("bTraceComplex", true);
        return c.invoke() && c.boolean().value_or(false);
    };
    double most = 0, met = 0;
    for (double r = d.inner + 10; r <= d.outer; r += 10) {
        int n = 0;
        for (int i = 0; i < 72; ++i) n += high(r, i * 5);
        if (n > met) {
            met = n;
            most = r;
        }
    }
    if (met == 0) return;
    std::vector<bool> round(360);
    for (int i = 0; i < 360; ++i) round[static_cast<size_t>(i)] = high(most, i);
    const auto ring = core::post_ring(round);
    if (ring.count == 0) {
        log::write("nav", std::format("wheel: something stands on it {:.0f} cm out, but not an even ring of posts", most));
        return;
    }
    double in = most, out = most;
    while (in - 2.5 > d.inner && high(in - 2.5, ring.at)) in -= 2.5;
    while (out + 2.5 <= d.outer + 20 && high(out + 2.5, ring.at)) out += 2.5;
    const double middle = (in + out) / 2;
    d.posts = {middle, std::max((out - in) / 2, ring.half * std::numbers::pi / 180.0 * most), ring.count, ring.at};
    w.posts_at = ring.at - *yaw;
    log::write("nav", std::format("wheel: {} posts {:.0f} cm out, {:.0f} cm in radius", ring.count, middle, d.posts.radius));
}

// BP_RotatingMesh turns its mesh (RotatingMovement); only one that lies flat is a floor (the Ancient Sanctuary's
// is a windmill, upright, and stays an ordinary obstacle).
std::optional<Wheel> read_wheel(Obj a) {
    Obj turn = engine::obj_prop(a, "RotatingMovement");
    const auto rate = engine::struct_prop(turn, "RotationRate");
    if (!turn || std::fabs(engine::number_field(rate, "Yaw").value_or(0)) < 1 || std::fabs(engine::number_field(rate, "Pitch").value_or(0)) > 0.1 ||
        std::fabs(engine::number_field(rate, "Roll").value_or(0)) > 0.1) {
        return std::nullopt;
    }
    const auto at = actor_location(a);
    const auto size = solid_bounds(a);
    if (!at || !size || std::max(size->half.x, size->half.y) < 150 || std::max(size->half.x, size->half.y) > 2000) return std::nullopt;
    for (Obj c : engine::components_of(a, "StaticMeshComponent")) {
        if (!engine::obj_prop(c, "StaticMesh")) continue;
        const auto up = comp_vec(c, "GetUpVector");
        if (!up || std::fabs(up->z) < 0.95) continue;
        // The box round it is wider than the wheel when it stands askew; past its rim nothing is met.
        const auto d = wheel_shape(c, {at->x, at->y, size->middle.z}, std::max(size->half.x, size->half.y), size->half.z);
        if (!d) continue;
        Wheel w{engine::ref(a), engine::ref(c), *d, 0, 0};
        // Turning in its own frame: the other way round when it lies upside down. Measured as it goes (moving_frame).
        w.disc.rate = engine::number_field(rate, "Yaw").value_or(0) * (up->z < 0 ? -1 : 1);
        read_posts(c, w);
        return w;
    }
    return std::nullopt;
}

// BP_GPE_MovingPlatform moves MeshPlatform from its Start to its Finish and back, without a stop.
std::optional<Raft> read_raft(Obj a) {
    Obj c = engine::obj_prop(a, "MeshPlatform");
    const auto at = component_location(c), start = component_location(engine::obj_prop(a, "Start")), finish = component_location(engine::obj_prop(a, "Finish"));
    const auto ax = comp_vec(c, "GetForwardVector"), ay = comp_vec(c, "GetRightVector"), az = comp_vec(c, "GetUpVector"), scale = comp_vec(c, "K2_GetComponentScale");
    engine::Call b(c, "GetLocalBounds");
    if (!at || !start || !finish || !ax || !ay || !az || !scale || !b || !b.invoke()) return std::nullopt;
    const auto lo = b.vec("Min"), hi = b.vec("Max");
    if (!lo || !hi) return std::nullopt;
    auto axis = [](const Vec3& d, double half) { return P3{d.x * half, d.y * half, d.z * half}; };
    P3 half[3] = {axis(*ax, (hi->x - lo->x) / 2 * scale->x), axis(*ay, (hi->y - lo->y) / 2 * scale->y), axis(*az, (hi->z - lo->z) / 2 * scale->z)};
    P3 mid = p3(*start);
    const double off[3] = {(hi->x + lo->x) / 2 * scale->x, (hi->y + lo->y) / 2 * scale->y, (hi->z + lo->z) / 2 * scale->z};
    const Vec3* dir[3] = {&*ax, &*ay, &*az};
    for (int i = 0; i < 3; ++i) mid = {mid.x + dir[i]->x * off[i], mid.y + dir[i]->y * off[i], mid.z + dir[i]->z * off[i]};
    int up = 0;
    for (int i = 1; i < 3; ++i) {
        if (std::fabs(dir[i]->z) > std::fabs(dir[up]->z)) up = i;
    }
    if (std::fabs(dir[up]->z) < 0.9) return std::nullopt;  // on edge: no floor
    const double side = half[up].z < 0 ? -1 : 1;
    Raft r;
    r.actor = engine::ref(a);
    r.comp = engine::ref(c);
    r.at_start = {{mid.x + side * half[up].x, mid.y + side * half[up].y, mid.z + side * half[up].z}, half[(up + 1) % 3], half[(up + 2) % 3]};
    r.way = {finish->x - start->x, finish->y - start->y, finish->z - start->z};
    r.off = {at->x - start->x, at->y - start->y, at->z - start->z};
    // Its boards may lie lower than the top of the box round it.
    const P3 now = r.now().centre;
    engine::Call t(c, "K2_LineTraceComponent");
    if (t && t.vec_arg("TraceStart", {now.x, now.y, now.z + 100}).vec_arg("TraceEnd", {now.x, now.y, now.z - 300}).bool_arg("bTraceComplex", false).invoke() &&
        t.boolean().value_or(false)) {
        if (const auto h = t.vec("HitLocation")) r.at_start.centre.z += h->z - now.z;
    }
    return r;
}

void collect_moving(const Me& m) {
    std::vector<Wheel> wheels;
    static std::vector<engine::Ref> not_floors;  // looked at, and no floor to stand on
    for (Obj a : engine::actors_of_class(m.pawn, "BP_RotatingMesh_C")) {
        const auto id = engine::ref(a);
        const auto known = std::find_if(g_wheels.begin(), g_wheels.end(), [&](const Wheel& w) { return w.actor == id && engine::resolve(w.comp); });
        if (known != g_wheels.end()) {
            wheels.push_back(*known);
            continue;
        }
        if (std::find(not_floors.begin(), not_floors.end(), id) != not_floors.end()) continue;
        if (auto w = read_wheel(a)) {
            log::write("nav", std::format("wheel {}: middle {:.0f} {:.0f}, floor at {:.0f}, from {:.0f} to {:.0f} cm out, {:.0f} degrees a second", engine::name(a),
                                          w->disc.centre.x, w->disc.centre.y, w->disc.centre.z, w->disc.inner, w->disc.outer, w->disc.rate));
            g_moving_changed.push_back(w->disc.centre);
            wheels.push_back(*w);
        } else {
            log::write("nav", std::format("{} turns, but isn't a floor", engine::name(a)));
            if (not_floors.size() > 200) not_floors.clear();
            not_floors.push_back(id);
        }
    }
    for (const auto& w : g_wheels) {
        if (std::none_of(wheels.begin(), wheels.end(), [&](const Wheel& o) { return o.actor == w.actor; })) g_moving_changed.push_back(w.disc.centre);
    }
    g_wheels = std::move(wheels);
    std::vector<Raft> rafts;
    for (Obj a : engine::actors_of_class(m.pawn, "BP_GPE_MovingPlatform_C")) {
        const auto id = engine::ref(a);
        const auto known = std::find_if(g_rafts.begin(), g_rafts.end(), [&](const Raft& r) { return r.actor == id && engine::resolve(r.comp); });
        if (known != g_rafts.end()) {
            rafts.push_back(*known);
            continue;
        }
        const auto r = read_raft(a);
        if (!r) {
            log::write("nav", std::format("moving platform {}: not readable", engine::name(a)));
            continue;
        }
        const auto &s = r->at_start;
        log::write("nav", std::format("moving platform {}: starts at {:.0f} {:.0f} {:.0f}, half sides {:.0f} {:.0f} {:.0f} and {:.0f} {:.0f} {:.0f}, goes {:.0f} {:.0f} {:.0f}",
                                      engine::name(a), s.centre.x, s.centre.y, s.centre.z, s.u.x, s.u.y, s.u.z, s.v.x, s.v.y, s.v.z, r->way.x, r->way.y, r->way.z));
        for (int e = 0; e < 2; ++e) g_moving_changed.push_back(r->at(e).centre);
        rafts.push_back(*r);
    }
    for (const auto& r : g_rafts) {
        if (std::any_of(rafts.begin(), rafts.end(), [&](const Raft& o) { return o.actor == r.actor; })) continue;
        for (int e = 0; e < 2; ++e) g_moving_changed.push_back(r.at(e).centre);
    }
    g_rafts = std::move(rafts);
}

void collect_falls(const Me& m) {
    std::vector<core::CrouchZone> falls;
    std::string sig;
    auto add = [&](std::string_view cls, std::string_view part) {
        for (Obj a : engine::actors_of_class(m.pawn, cls)) {
            Obj box = engine::obj_prop(a, part);
            if (!box || !call_bool(box, "K2_IsCollisionEnabled").value_or(true)) continue;
            const auto centre = component_location(box);
            const auto ext = comp_vec(box, "GetScaledBoxExtent");
            engine::Call r(box, "K2_GetComponentRotation");
            if (!centre || !ext || !r || !r.invoke()) continue;
            const auto yaw = engine::number_field(r.struct_out("ReturnValue"), "Yaw");
            if (!yaw) continue;
            falls.push_back({p3(*centre), *yaw, p3(*ext)});
            sig += std::format("; {:.0f} {:.0f} {:.0f}, yaw {:.0f}, half size {:.0f} {:.0f} {:.0f}", centre->x, centre->y, centre->z, *yaw, ext->x, ext->y, ext->z);
        }
    };
    add("BP_DeadZone_C", "TriggerBox");
    add("BP_GPE_GestralRace_DeadZone_C", "DeadZone");
    static std::string logged;
    if (sig != logged) {
        logged = sig;
        g_links_changed = g_falls_changed = true;
        log::write("nav", std::format("{} zones that send the player back{}", falls.size(), sig));
    }
    g_falls = std::move(falls);
}

// The ready-made map's ways that the game has unloaded, as they were when last seen. Not close by, where it would have them.
void add_far_links(const Me& m, std::vector<LinkInfo>& out) {
    std::unordered_set<std::string> loaded;
    for (const char* c : {"BP_ShortJumper_C", "BP_GrapplePoint_C", "BP_GPE_Rope_C", "BP_Holds_C"}) {
        for (Obj a : engine::actors_of_class(m.pawn, c)) loaded.insert(engine::name(a));
    }
    for (const auto& n : loaded) g_links_seen[n].clear();
    for (const auto& l : out) {
        if (const auto it = g_links_seen.find(engine::name(engine::resolve(l.actor))); it != g_links_seen.end()) it->second.push_back(l.link);
    }
    if (!g_ready.on) return;
    std::unordered_set<std::string> done;
    const auto add = [&](const std::string& actor, core::Link l) {
        if (flat(m.feet, l.from) < 3000 && std::fabs(m.feet.z - l.from.z) < 3000) return;
        out.push_back({{}, l});
        out.back().far = actor;
    };
    for (const auto& w : g_ready.map->ways) {
        if (loaded.contains(w.actor)) continue;
        if (const auto it = g_links_seen.find(w.actor); it != g_links_seen.end()) {
            if (!done.insert(w.actor).second) continue;
            for (const auto& l : it->second) add(w.actor, l);
            continue;
        }
        core::Link l;
        l.from = w.from, l.to = w.to, l.move = w.move, l.radius = w.radius, l.unsure = w.unsure;
        add(w.actor, l);
    }
}

void collect_links(const Me& m) {
    std::vector<LinkInfo> out;
    engine::set_stage("links: short jumps");
    for (Obj a : engine::actors_of_class(m.pawn, "BP_ShortJumper_C")) {
        const auto from = component_location(engine::obj_prop(a, "Box"));
        const auto to = component_location(engine::obj_prop(a, "JumpLandingLocationArrow"));
        if (from && to) add_link(out, a, Move::ShortJump, *from, *to);
    }
    engine::set_stage("links: grapples");
    for (Obj a : engine::actors_of_class(m.pawn, "BP_GrapplePoint_C")) {
        // Usable from anywhere in its interaction range; the landing spot is where it takes you.
        Obj range = engine::obj_prop(a, "InteractionRange");
        const auto centre = component_location(range);
        const auto to = component_location(engine::obj_prop(a, "LandingSpot"));
        const double r = engine::call_number(range, "GetScaledSphereRadius", "ReturnValue").value_or(300);
        // The game offers it once the capsule touches the sphere: its radius and the body's, less a margin.
        // At 80% of the sphere alone, a grapple used 2.5 m from the middle wasn't a way on (Flying Waters).
        if (centre && to) add_link(out, a, Move::Grapple, *centre, *to, std::max(100.0, r + m.radius - 20));
    }
    engine::set_stage("links: ropes");
    for (Obj a : engine::actors_of_class(m.pawn, "BP_GPE_Rope_C")) {
        const auto top = component_location(engine::obj_prop(a, "TopInteractionPromptLocation"));
        const auto bottom = component_location(engine::obj_prop(a, "BottomInteractionPromptLocation"));
        if (!top || !bottom) {
            log::write("nav", std::format("rope {}: ends not readable", engine::name(a)));
            continue;
        }
        const auto rope = nav::rope_state(a);
        const bool from_top = rope.from_top, from_bottom = rope.from_bottom;
        if (from_bottom) add_link(out, a, Move::Rope, *bottom, *top, core::kRopeReach);
        if (from_top) add_link(out, a, Move::Rope, *top, *bottom, core::kRopeReach);
        if (!from_bottom && !from_top) {
            static std::string said;  // once per rope, not every re-read
            if (said != engine::name(a)) {
                said = engine::name(a);
                log::write("nav", std::format("rope {}: not activated, and not by the player", said));
            }
        }
    }
    engine::set_stage("links: ladders");
    for (Obj a : engine::actors_with_interface(m.pawn, "BPI_CustomMoveZone_Ladder_C")) {
        const auto bottom = out_vec(a, "GetBottomEnterLocation", "Bottom_Enter_Location", m.pawn);
        const auto top = out_vec(a, "GetTopEnterLocation", "Top_Enter_Location", m.pawn);
        if (!top || !bottom) {
            log::write("nav", std::format("ladder {} [{}]: enter locations not readable", engine::name(a), engine::class_name(a)));
            continue;
        }
        add_link(out, a, Move::Ladder, *bottom, *top);
        add_link(out, a, Move::Ladder, *top, *bottom);
    }
    // Climbing walls with a single way through, from the spot at one end where the climber gets
    // on to the spot at the other where they get off. Walls that fork are the player's: on any
    // wall, each hold's ways on are said (climb_guide_frame).
    engine::set_stage("links: climbing walls");
    const auto holds = read_holds(m);
    std::vector<core::Hold> hs;
    for (const auto& h : holds) hs.push_back(h.hold);
    const auto climbs = core::single_path_climbs(hs);
    for (const auto& c : climbs) {
        const auto& first = holds[c.holds.front()].hold;
        const auto& last = holds[c.holds.back()].hold;
        Obj start = engine::resolve(holds[c.holds.front()].actor);
        if (!start) continue;
        add_link(out, start, Move::Climb, {first.exit.x, first.exit.y, first.exit.z}, {last.exit.x, last.exit.y, last.exit.z});
        for (int i : c.holds) out.back().holds.push_back({holds[i].actor, holds[i].hold.pos});
        out.back().exit_up = core::exits_up(last);
    }
    // Rides, from the end the platform is at to the other. Only while the game offers it: not as it moves,
    // nor while a locomotive waits for the player to walk off so it can turn round.
    engine::set_stage("links: rides");
    for (Obj a : engine::actors_of_class(m.pawn, kRide)) {
        engine::Call free(a, "IsInteractionAvailable");
        if (!free || !free.invoke() || !free.boolean("Available").value_or(false)) continue;
        Obj spline = engine::obj_prop(a, "MovingSpline"), range = engine::obj_prop(a, "InteractionRange");
        const int last = static_cast<int>(engine::call_number(spline, "GetNumberOfSplinePoints", "ReturnValue").value_or(0)) - 1;
        auto end = [&](int i) -> std::optional<Vec3> {
            engine::Call c(spline, "GetLocationAtSplinePoint");
            if (!c) return std::nullopt;
            c.number_arg("PointIndex", i).number_arg("CoordinateSpace", 1);  // 1: world
            return c.invoke() ? c.vec() : std::nullopt;
        };
        const auto at = component_location(engine::obj_prop(a, "AttachPoint")), board = component_location(range);
        const auto e0 = last > 0 ? end(0) : std::nullopt, e1 = last > 0 ? end(last) : std::nullopt;
        if (!at || !board || !e0 || !e1) {
            log::write("nav", std::format("ride {} [{}]: its track isn't readable", engine::name(a), engine::class_name(a)));
            continue;
        }
        auto gap = [&](const Vec3& e) { return std::hypot(e.x - at->x, e.y - at->y, e.z - at->z); };
        const Vec3& here = gap(*e0) <= gap(*e1) ? *e0 : *e1;
        const Vec3& there = gap(*e0) <= gap(*e1) ? *e1 : *e0;
        const Vec3 to{there.x + board->x - here.x, there.y + board->y - here.y, there.z + board->z - here.z};
        const double r = engine::call_number(range, "GetScaledSphereRadius", "ReturnValue").value_or(100);
        // Offered once the body touches the sphere, and half a metre more: auto-walk goes on until it is. On a
        // jellyfish the dancer in the middle leaves a ring 86 to 131 cm out, which the map's 50 cm columns can miss.
        add_link(out, a, Move::Ride, *board, to, r + m.radius + 50);
    }
    engine::set_stage("links: moving floors");
    collect_moving(m);
    for (const auto& r : g_rafts) {
        // From about its middle at one end to the same place at the other.
        for (int e = 0; e < 2; ++e) {
            const P3 a = r.at(e).centre, b = r.at(1 - e).centre;
            add_link(out, engine::resolve(r.actor), Move::Platform, {a.x, a.y, a.z}, {b.x, b.y, b.z}, 200);
        }
    }
    collect_falls(m);
    // Doors that aren't open. From the side it opens from, a door is a way on; from the other, or one
    // a switch works, only a survey looks past it, to say what's behind it.
    engine::set_stage("links: doors");
    for (Obj a : doors::all(m.pawn)) {
        for (const auto& w : doors::ways(a)) {
            add_link(out, a, Move::Door, w.from, w.to);
            out.back().link.shut = w.shut;
        }
    }
    add_far_links(m, out);
    std::unordered_map<std::string, int> of_actor;
    for (auto& l : out) {
        const auto key = std::format("{} {}", l.far.empty() ? engine::name(engine::resolve(l.actor)) : l.far, core::move_id(l.link.move));
        l.link.id = g_link_ids.try_emplace(std::format("{} {}", key, of_actor[key]++), static_cast<int>(g_link_ids.size())).first->second;
    }
    std::sort(out.begin(), out.end(), [](const LinkInfo& a, const LinkInfo& b) { return a.link.id < b.link.id; });
    static size_t logged_holds = SIZE_MAX;
    if (holds.size() != logged_holds) {
        logged_holds = holds.size();
        log::write("nav", std::format("{} climbing-wall handholds loaded; {} walls with a single way through", holds.size(), climbs.size() / 2));
    }
    g_links = std::move(out);
    engine::set_stage("links: crouch zones");
    collect_crouch_zones(m);
    engine::set_stage("links: exits");
    collect_exits(m);
    engine::set_stage("links: log");
    // Logged when the set changes, not only its size: one link coming as another goes kept the count.
    std::string sig;
    for (const auto& l : g_links) sig += std::format("{} {:.0f} {:.0f} {};", core::move_id(l.link.move), l.link.from.x, l.link.from.y, l.link.shut);
    static std::string logged;
    if (logged != sig) {
        logged = sig;
        g_links_changed = true;
        log::write("nav", std::format("{} traversal links in this level, {} of them not loaded", g_links.size(), std::count_if(g_links.begin(), g_links.end(), [](const LinkInfo& l) { return !l.far.empty(); })));
        for (const auto& l : g_links) {
            log::write("nav", std::format("  link {} {}{} [{}] {:.0f} {:.0f} {:.0f} -> {:.0f} {:.0f} {:.0f}, radius {:.0f}", l.link.id,
                                          core::move_id(l.link.move), l.link.shut ? " (shut)" : l.link.unsure ? " (may be rolled up)" : "", l.far.empty() ? engine::class_name(engine::resolve(l.actor)) : "not loaded", l.link.from.x,
                                          l.link.from.y, l.link.from.z, l.link.to.x, l.link.to.y, l.link.to.z, l.link.radius));
        }
    }
}

// ---- The map ----

// How long auto-walk holds Cross: JumpMaxHoldTime plus a little. Not needed for height: every jump rises
// 99 cm, tap or hold (measured 2026-12-10, and in every log since).
unsigned jump_press_ms() {
    return static_cast<unsigned>(std::lround(g_grid.settings().limits.jump_hold_time * 1000)) + 60;
}
engine::Ref g_map_world;
bool g_map_cleared = false;  // since the survey last began: what it knew may not hold
core::Planner g_plan;
bool g_planning = false;
// The search behind a route that stopped at the time limit, carried on while the player follows that
// route. Ends with the route (stop), and with any new search.
core::Planner g_more;
bool g_plan_timer = false;  // this search is the regular check on a route being followed
bool g_gave_up = false;     // this search ran out of time: it hasn't been everywhere
uint64_t g_plan_took = 0;   // ms the last search of a whole route took
// A search only as far as a point of the route some way ahead (start_local): what comes from there on.
bool g_local = false;
std::vector<core::Waypoint> g_rest;
int g_local_failed = 0;     // in a row
P3 g_plan_target;           // where the target was when it began
bool g_looking_on = false;
uint64_t g_plan_started = 0;
core::PlanRequest g_plan_request;
Vec3 g_plan_feet;     // where the feet were when the search began
int g_stale_restarts = 0;
int g_plan_queries = 0;
// Walking steps the body check ruled out as too narrow, this search: how many, and the first few.
int g_narrow_count = 0;
std::string g_narrow_examples;

// The level's data layers (parts the story turns on and off) that are active now, by name. WorldDataLayers' own list
// (RepEffectiveActiveDataLayerNames) only has those on from the start.
std::vector<std::string> active_layers(const Me& m) {
    std::vector<std::string> out;
    engine::Call get = engine::Call::on_class("WorldPartitionBlueprintLibrary", "GetDataLayerManager");
    if (!get || !get.obj_arg("WorldContextObject", m.pawn).invoke()) return out;
    Obj manager = get.obj();
    if (!manager) return out;
    engine::Call all(manager, "GetDataLayerInstances"), state(manager, "GetDataLayerInstanceEffectiveRuntimeState");
    if (!all || !state || !all.invoke()) return out;
    for (Obj layer : all.obj_array("ReturnValue")) {
        Obj asset = engine::obj_prop(layer, "DataLayerAsset");
        if (!asset || !state.obj_arg("InDataLayerInstance", layer).invoke()) continue;
        if (state.number().value_or(0) == 2) out.push_back(engine::name(asset));  // Activated
    }
    return out;
}

// A level the story rebuilds has a map per state: the one for how it is now, none where none was made for that. Looked at
// again now and then, as the story can switch it while the player's in it.
void choose_map(const Me& m, uint64_t now) {
    if (g_ready.story_at && now - g_ready.story_at < (g_ready.story.empty() ? 2000 : 10000)) return;
    const bool first = g_ready.story_at == 0;
    g_ready.story_at = now;
    const std::string level = engine::name(engine::world());
    if (!core::map_by_state(level)) return;
    const auto on = active_layers(m);
    const auto* state = core::map_state(level, [&](std::string_view layer) { return std::find(on.begin(), on.end(), layer) != on.end(); });
    const std::string story = state ? std::string(state->name) : std::string();
    if (first || story != g_ready.story) {
        std::string names;
        for (const auto& n : on) names += " " + n;
        log::write("nav", std::format("{} is in state \"{}\" for its ready-made map; active layers:{}", level, story.empty() ? "none" : story, names.empty() ? " none" : names));
    }
    if (story == g_ready.story) return;
    if (!g_ready.story.empty()) {  // it was another's: nothing of that holds
        g_grid.clear();
        g_other.grid.clear();
        g_scout.map().clear();
        g_ready = {};
        g_ready.story_at = now;
        g_map_cleared = true;
    }
    g_ready.story = story;
    read_ready_file(story.empty() ? std::string() : level, story);
}

// A new level: a new map. Links are re-read every 10 s (doors and lifts can move them).
void keep_map(const Me& m) {
    Obj w = engine::world();
    const uint64_t now = now_ms();
    if (engine::ref(w) != g_map_world) {
        g_map_world = engine::ref(w);
        g_grid.clear();
        g_grid.clear_trail();
        forget_things();
        forget_other_map();
        g_ready = {};
        g_link_ids.clear();
        g_links_seen.clear();
        const std::string level = engine::name(w);
        read_ready_file(core::map_by_state(level) ? std::string() : level);  // by its state: choose_map
        g_map_cleared = true;
        g_links_at = 0;
        g_maps_changed = false;
    }
    // One downloaded meanwhile may be this level's. Only where it has none: one in use stays until the level is loaded again.
    if (!g_ready.map && now - g_maps_seen > 5000 && g_maps_changed.exchange(false)) {
        g_maps_seen = now;
        const std::string level = engine::name(w);
        if (!core::map_by_state(level)) read_ready_file(level);
        else if (!g_ready.story.empty()) read_ready_file(level, g_ready.story);
    }
    choose_map(m, now);
    if (now - g_links_at > 10000) {
        g_links_at = now;
        collect_links(m);
        for (const auto& z : g_crouch_changed) {
            g_grid.forget_near(z.centre, std::hypot(z.extent.x, z.extent.y) + 100);
            g_other.grid.forget_near(z.centre, std::hypot(z.extent.x, z.extent.y) + 100);
            g_scout.map().forget_near(z.centre, std::hypot(z.extent.x, z.extent.y) + 100);
            g_map_cleared = true;
        }
        g_crouch_changed.clear();
        for (const auto& p : g_moving_changed) {
            g_grid.forget_near(p, 1000);
            g_other.grid.forget_near(p, 1000);
            g_scout.map().forget_near(p, 1000);
            g_map_cleared = true;
        }
        g_moving_changed.clear();
        if (g_falls_changed) {
            g_falls_changed = false;
            g_grid.clear();
            g_other.grid.clear();
            g_ready.on = false;
            g_scout.map().clear();
            g_map_cleared = true;
        }
        std::vector<core::Link> links;
        if (!m.riding) {  // ladders, ropes and the like are for a person
            for (const auto& l : g_links) links.push_back(l.link);
            auto big = links;
            const auto crawls = core::crawl_links(g_crouch);
            big.insert(big.end(), crawls.begin(), crawls.end());
            g_scout.map().set_links(std::move(big));
        }
        g_grid.set_links(std::move(links));
    }
}

// ---- What can be walked to ----
// A search with no goal from where the player stands, over the same map, in the time no route is using:
// everywhere the player could go, and how far it is. The last finished one answers until the next is
// done. The scanner sorts by it, and guide and autowalk say what's in the way before setting off.

constexpr int kSurveyBudgetMs = 4;  // of every 10 (2 until 2026-12-25: the village took 214 s; the user chose more, all the time)
// Less what the look for newly loaded classes is taking, so the two together stay within it.
std::chrono::milliseconds survey_budget() { return std::chrono::milliseconds(kSurveyBudgetMs - (engine::classes_walking() ? 1 : 0)); }
constexpr double kSurveyRange = 16000;  // the scanner lists 150 m
core::Planner g_survey, g_known;        // the one under way, the last one finished
std::vector<engine::Ref> g_survey_links, g_known_links;  // Link::id -> its actor, as they were then
bool g_surveying = false, g_has_known = false;
bool g_known_holds = false;  // nothing has opened, shut or loaded since it
uint64_t g_survey_at = 0;

// The empty edges the ready-made map leaves out: no way leads over them, and a search that finds none went on across the
// whole sea bed, square by square (Stone Wave Cliffs, 2026-12-29). Unless that's where the player or the goal is.
void skip_bare(core::PlanRequest& r) {
    if (!g_ready.on || (g_ready.map->bare.empty() && !g_ready.map->has_border())) return;
    const auto on_it = [&](const P3& p) { return (g_ready.map->has_border() || g_ready.map->is_bare(p.z, 300)) && !g_ready.map->column(g_grid.column_at(p)); };
    if (on_it(r.start) || (!r.survey && on_it(r.goal))) return;
    r.leave_out = [map = g_ready.map](const P3& p) { return map->left_out(g_grid.column_at(p), p.z); };
}

std::string column_why(const Me& m, double cx, double cy, double top, double bottom);

// The last survey saw everything there is. Not if it began from a spot the map had no floor for, or
// found next to nothing: then the map is wrong there, and "no way" would be said of everything.
bool sound(const core::Planner& p) { return !p.start_guessed() && p.expansions() > 30; }
// Done, and not stopped at its size limit: what it didn't reach within its range can't be reached.
bool saw_all() { return g_has_known && g_known_holds && g_known.open_seen() && sound(g_known); }
// Nor does the one under way have to finish: past the open ground it only tells which door is in the way.
bool saw_open() { return g_surveying && g_survey.open_seen() && sound(g_survey); }

uint64_t g_part_changed = 0;  // when the game last put in or took out a part of the level

// ---- Ways on ----
// A second, short survey: only walked ground, 35 m, for core::find_ways. It takes the big survey's turns
// (2 ms every 10 ms), so the map never costs more for it. The sorting afterwards takes 10-50 ms (offline,
// the Sanctuary Maze, 2026-12-23): on a thread of its own, which touches nothing of the engine or the map.
// What it needs to know from here, whether a mouth is in sight, it lists, and is run again with the answers.

struct WaysJob {
    core::Planner survey;  // finished; the thread's while it runs
    bool sorted = false;   // spots and joined are filled
    std::vector<core::Planner::Spot> spots;
    std::vector<std::pair<int, int>> joined;
    std::vector<std::pair<P3, bool>> sight;  // answers so far
    std::vector<P3> unknown;                 // asked by the last run
    std::vector<core::Way> ways;
    bool failed = false;
    std::atomic<bool> done{false};
};

enum class WaysStage : uint8_t { Idle, Survey, Sort };
WaysStage g_ways_stage = WaysStage::Idle;
core::Planner g_ways_survey;
std::shared_ptr<WaysJob> g_ways_job;  // shared with its thread, which may outlive the wish for it
int g_ways_rounds = 0;
Vec3 g_ways_from;
uint64_t g_ways_wanted = 0, g_ways_began = 0;
std::optional<WaysOn> g_ways;

// Where the player has walked this visit, to the metre, and the last 60 m of it in order. The trail
// (g_grid) won't do: it's forgotten whenever a part of the level loads.
std::unordered_set<uint64_t> g_been;
std::deque<Vec3> g_path;
uint64_t been_key(const P3& p, int dz = 0) {
    const auto q = [](double v, double by) { return static_cast<uint64_t>(static_cast<int64_t>(std::floor(v / by)) & 0x1FFFFF); };
    return (q(p.x, 100) << 42) | (q(p.y, 100) << 21) | ((q(p.z, 200) + static_cast<uint64_t>(dz)) & 0x1FFFFF);
}
bool been(const P3& p) { return g_been.contains(been_key(p)) || g_been.contains(been_key(p, 1)) || g_been.contains(been_key(p, -1)); }

void walked_to(const Vec3& feet) {
    if (!g_path.empty() && flat(feet, p3(g_path.back())) < 100 && std::fabs(feet.z - g_path.back().z) < 100) return;
    g_been.insert(been_key(p3(feet)));
    g_path.push_back(feet);
    if (g_path.size() > 60) g_path.pop_front();
}

void drop_ways() {
    g_ways_stage = WaysStage::Idle;
    g_ways_survey = {};
    g_ways_job.reset();
    g_ways.reset();
}

void sort_ways() {
    g_ways_stage = WaysStage::Sort;
    g_ways_job->done = false;
    std::thread([job = g_ways_job] {
        try {
            if (!job->sorted) job->spots = job->survey.spots(job->joined);
            job->sorted = true;
            job->unknown.clear();
            job->ways = core::find_ways(job->spots, job->joined, {}, [&](const P3& p) {
                for (const auto& [at, seen] : job->sight) {
                    if (at.x == p.x && at.y == p.y && at.z == p.z) return seen;
                }
                job->unknown.push_back(p);
                return true;
            });
        } catch (...) {
            job->failed = true;
        }
        job->done = true;
    }).detach();
}

// What the ways are like, beyond their shape: walked, low, and which the player came by.
WaysOn finish_ways(const std::vector<core::Way>& ways) {
    static uint64_t serial = 0;
    WaysOn out;
    out.from = g_ways_from;
    out.serial = ++serial;
    size_t latest = 0;
    int came = -1;
    for (const auto& w : ways) {
        WaysOn::One o;
        o.way = w;
        // Along it, not only across its mouth.
        std::set<int> trod;
        for (const auto& g : w.ground) {
            if (been(g.at)) trod.insert(g.past);
        }
        o.walked = trod.size() >= 4;
        o.low = std::any_of(w.ground.begin(), w.ground.end(), [](const auto& g) { return crouch_half_at(g.at) > 0; });
        if (o.walked) {
            // Come by the way whose ground was walked last, before getting here.
            for (size_t i = g_path.size(); i-- > latest;) {
                const bool on = std::any_of(w.ground.begin(), w.ground.end(), [&](const auto& g) {
                    return flat(g_path[i], g.at) < 100 && std::fabs(g.at.z - g_path[i].z) < 150;
                });
                if (!on) continue;
                latest = i + 1;
                came = static_cast<int>(out.ways.size());
                break;
            }
        }
        out.ways.push_back(std::move(o));
    }
    if (came >= 0) out.ways[static_cast<size_t>(came)].came_from = true;
    return out;
}

void log_ways(const WaysOn& w, uint64_t took) {
    std::string line = std::format("ways on from {:.0f} {:.0f} {:.0f}: {} in {} ms, {} looks", w.from.x, w.from.y, w.from.z, w.ways.size(), took,
                                   g_ways_job ? g_ways_job->sight.size() : 0);
    for (const auto& o : w.ways) {
        line += std::format("; {:.0f} {:.0f} {:.0f} at {:.0f} m, {:.1f} wide, rise {:.0f}, drop {:.0f}, {:.0f} long{}{}{}", o.way.mouth.x, o.way.mouth.y,
                            o.way.mouth.z, o.way.distance, o.way.width, o.way.rise, o.way.drop, o.way.length, o.low ? ", low" : "",
                            o.walked ? ", walked" : "", o.came_from ? ", came from" : "");
    }
    log::write("nav", line);
}

bool ways_surveying() { return g_ways_stage == WaysStage::Survey; }

// ---- For the unexplored spots (unexplored.cpp) ----
std::string held_why(const Me& m);
// A finished survey's ground is read in parts, since a big one has 60,000 places and the scanner still asks the big one.
uint64_t g_known_serial = 0;           // counts the big surveys finished
std::shared_ptr<WaysJob> g_ground_next;  // the latest short one, not read yet
std::shared_ptr<WaysJob> g_spot_ground;  // the one from an unexplored spot (spot_frame)
struct GroundRead {
    std::shared_ptr<WaysJob> job;  // the short one being read, or null: the big one
    uint64_t serial = 0;
    size_t bucket = 0;
    core::Explored::Look look;
};
std::optional<GroundRead> g_ground_read;
std::optional<core::Explored::Look> g_ground;

void ground_frame(const Me& m) {
    static uint64_t read = 0;  // the last big one
    if (!g_ground_read) {
        if (g_ground || m.riding) return;
        const bool big = g_has_known && g_known_serial != read && sound(g_known);
        if (!big && !g_ground_next && !g_spot_ground) return;
        GroundRead r;
        if (big) read = r.serial = g_known_serial;
        else r.job = std::exchange(g_ground_next ? g_ground_next : g_spot_ground, nullptr);
        const core::Planner& p = big ? g_known : r.job->survey;
        r.look.start = p.from();
        // Of a ready-made map its size alone ends it (survey_frame), and the places it didn't get to are known.
        r.look.range = big ? (g_grid.ready() ? 1e6 : kSurveyRange) : 3500;
        r.look.cost = big ? 1e18 : 3600;
        r.look.cell = g_grid.settings().cell;
        for (const auto& e : g_grid.exits()) r.look.exits.push_back(e.centre);
        r.look.ground.reserve(big ? 70000 : 10000);
        g_ground_read = std::move(r);
    }
    GroundRead& r = *g_ground_read;
    if (!r.job && (!g_has_known || r.serial != g_known_serial)) {  // another has taken its place
        g_ground_read.reset();
        return;
    }
    if ((r.job ? r.job->survey : g_known).ground(r.bucket, 4000, r.look.ground)) return;
    g_ground = std::move(r.look);
    g_ground_read.reset();
}

// The short look from an unexplored spot. Without a ready-made map the big survey takes minutes and begins again as the player
// walks on: one finished in ten minutes of Lumière, and took 11 spots of 21 off as seen to their end (2026-12-30).
core::Planner g_spot_survey;
bool g_spot_looking = false;
uint64_t g_spot_began = 0;

void drop_spot_look() {
    g_spot_looking = false;
    g_spot_survey = {};
    g_spot_ground.reset();
}

// True if it used this turn's time on the map: every other turn at most.
bool spot_frame(const Me& m, uint64_t now) {
    static bool last = false;
    if (!g_spot_looking || (last = !last)) return false;
    engine::Tracer t = map_tracer(m);
    if (!t) return false;
    Probe probe(t, g_grid.settings().limits, Clock::now() + survey_budget());
    const auto st = g_spot_survey.run(probe);
    if (st == core::PlanStatus::Searching) return true;
    g_spot_looking = false;
    const P3 at = g_spot_survey.from();
    const bool seen = st != core::PlanStatus::Failed && !g_spot_survey.start_guessed();
    log::write("explored", std::format("a look from the spot at {:.0f} {:.0f} {:.0f}: {} places in {} ms{}", at.x, at.y, at.z, g_spot_survey.expansions(),
                                       now - g_spot_began, seen ? "" : ", no floor there"));
    if (seen) {
        g_spot_ground = std::make_shared<WaysJob>();
        g_spot_ground->survey = std::move(g_spot_survey);
    }
    g_spot_survey = {};
    return true;
}

// The short look round, from the player or from a spot.
core::PlanRequest short_look(const P3& from) {
    core::PlanRequest r;
    r.start = from;
    r.survey = true;
    r.ground_only = true;
    r.max_range = 3500;
    r.max_cost = 3600;
    r.max_expansions = 20000;
    return r;
}

// True if it used this turn's time on the map.
bool ways_frame(const Me& m, uint64_t now) {
    if (g_ways_stage == WaysStage::Sort) {
        if (!g_ways_job->done) return false;
        if (g_ways_job->failed) {
            log::error("nav: working out the ways on failed");
            drop_ways();
            return false;
        }
        if (!g_ways_job->unknown.empty() && ++g_ways_rounds <= 6) {
            Body b;
            b.pawn = m.pawn;
            b.controller = m.controller;
            b.feet = g_ways_from;
            for (const P3& p : g_ways_job->unknown) g_ways_job->sight.push_back({p, in_sight(b, {p.x, p.y, p.z + 70}, {})});
            sort_ways();
            return true;
        }
        g_ways = finish_ways(g_ways_job->ways);
        log_ways(*g_ways, now - g_ways_began);
        g_ways_job.reset();
        g_ways_stage = WaysStage::Idle;
        return false;
    }
    if (g_ways_stage == WaysStage::Survey) {
        engine::Tracer t = map_tracer(m);
        if (!t) return false;
        Probe probe(t, g_grid.settings().limits, Clock::now() + survey_budget());
        const auto st = g_ways_survey.run(probe);
        if (st == core::PlanStatus::Searching) return true;
        if (st == core::PlanStatus::Failed || g_ways_survey.start_guessed()) {  // no floor under the feet, as the map has it
            const bool had = g_ways.has_value();
            drop_ways();
            g_ways_began = now;
            if (had) log::write("nav", "ways on: the map has no floor here");
            return true;
        }
        g_ways_job = std::make_shared<WaysJob>();
        g_ways_job->survey = std::move(g_ways_survey);
        g_ways_survey = {};
        g_ways_rounds = 0;
        sort_ways();
        g_ground_next = g_ways_job;
        return true;
    }
    if (now - g_ways_wanted > 1000 || m.falling || m.custom || on_world_map(m.controller)) return false;
    if (g_ways && flat(g_ways->from, p3(m.feet)) < 300 && std::fabs(g_ways->from.z - m.feet.z) < 200) return false;
    if (!g_ways && now - g_ways_began < 500) return false;
    g_ways_from = m.feet;
    g_ways_began = now;
    g_ways_survey.start(g_grid, short_look(p3(m.feet)));
    g_ways_stage = WaysStage::Survey;
    return false;
}

// The race's course, mapped before it's run: a first search for the way takes some 720,000 traces, about 20 s of
// standing at the start with the clock running (docs/minigames.md, Race). Found once, the next takes a moment.
core::Planner g_course_plan;
bool g_course_mapping = false;
engine::Ref g_course_line;  // the finish it was last mapped to
uint64_t g_course_began = 0;

void set_goal(core::PlanRequest& r, const Vec3& target, const std::optional<nav::TargetShape>& s);

// One turn of it. False if there's nothing to do.
bool course_frame(const Me& m, uint64_t now) {
    const auto& c = race::course();
    Obj line = c ? engine::resolve(c->finish) : Obj{};
    if (!line) {
        g_course_mapping = false;
        g_course_line = {};
        return false;
    }
    if (!g_course_mapping) {
        // Mapped, and nothing has cleared the map since.
        if (g_course_line == engine::ref(line) && g_grid.cached_column(g_grid.cell_of(c->start.x), g_grid.cell_of(c->start.y))) return false;
        const auto at = nav::target_point(line, c->start);
        if (!at) return false;
        core::PlanRequest r;
        r.start = p3(c->start);
        set_goal(r, *at, nav::target_shape(line));
        r.max_range = std::clamp(flat(r.start, r.goal) + 3000, r.max_range, 20000.0);
        r.max_expansions = 120000;
        g_course_plan = {};
        g_course_plan.start(g_grid, r);
        g_course_line = engine::ref(line);
        g_course_mapping = true;
        g_course_began = now;
    }
    engine::Tracer t = map_tracer(m);
    if (!t) return false;
    Probe probe(t, g_grid.settings().limits, Clock::now() + survey_budget());
    const auto st = g_course_plan.run(probe);
    if (st == core::PlanStatus::Searching) return true;
    g_course_mapping = false;
    log::write("race", std::format("course mapped in {} ms: route {}, {} steps, {} expansions", now - g_course_began, core::status_id(st),
                                   g_course_plan.route().size(), g_course_plan.expansions()));
    g_course_plan = {};
    return true;
}

// From a battle's start until the player is back from its arena and free to move (fight_frame).
bool g_fighting = false;

bool survey_running() { return (g_surveying || ways_surveying() || g_spot_looking || g_course_mapping) && !g_planning && !g_fighting && !battle::active(); }

// ---- What's in the way, on the world map ----
// Rough ground and water are solid to someone on foot, like any wall, so a place past them was only "no way found".
// Surveys of their own look round as if they were open: rough ground first, then water too; riding, the water he
// can't cross yet. Where one of them gets to such a place, the zones along its way say what's in the way. Their maps
// have Esquie's big squares: a rough answer, but soon. A narrow way can be missed; then it stays "no way found".
struct Beyond {
    core::Past past;
    bool riding;
    core::NavGrid grid{ride_settings()};
    core::Planner plan;
    core::RideSkills skills;  // his, when it began
    bool running = false, done = false;
    uint64_t at = 0;
    std::map<std::tuple<long, long, long>, core::Past> told;  // by place asked about
};
std::array<Beyond, 3> g_beyond{{{core::Past::Rough, false}, {core::Past::Water, false}, {core::Past::Water, true}}};

// The same for the one place guide or autowalk is after, asked for by their search when it takes long or finds nothing.
// The searches above go everywhere, 40 s and more, and wait for the route's own: at the edge of rough ground guide said
// "still looking" for a minute and "no way found" (world map, 2026-12-28). Straight to one place it's about 1000 squares.
struct Crossing {
    core::PlanRequest request;
    core::RideSkills skills;
    bool riding = false;
    core::NavGrid grid{ride_settings()};
    core::Planner plan;
    size_t which = 0;  // of g_beyond: the one it's at
    bool begun = false, running = false, done = false;
    uint64_t at = 0;
    core::Past past = core::Past::None;
};
Crossing g_crossing;
constexpr uint64_t kCrossingMaxMs = 10000;

void forget_crossing() { g_crossing = {}; }

void forget_beyond() {
    forget_crossing();
    for (Beyond& b : g_beyond) {
        b.running = b.done = false;
        b.plan = {};
        b.grid.clear();
        b.told.clear();
    }
}

bool beyond_wanted(const Me& m, const Beyond& b) {
    return b.riding == m.riding && !(m.riding && (!g_ride.zones || (g_ride.skills.water && g_ride.skills.deep_water)));
}

// Whether its answers are for here: it began within 50 m, and got to where the player stands.
bool beyond_holds(const Me& m, const Beyond& b) {
    return (b.done || b.running) && b.skills == g_ride.skills && b.plan.expansions() > 30 && flat(m.feet, b.plan.from()) < 5000 && b.plan.reached(p3(m.feet), 300, 300);
}

// The map as if what `b` leaves out were open.
engine::Tracer beyond_tracer(const Me& m, const Beyond& b) {
    engine::Tracer t = map_tracer(m);
    if (t && !m.riding) {
        t.see_through([&b](Obj a) {
            const auto k = zone_kind(a);
            return k && core::left_out(b.past, *k);
        });
    }
    return t;
}

void ready_beyond(const Me& m, core::NavGrid& grid) {
    grid.set_limits(read_limits(m));
    grid.set_exits(g_grid.exits());
    std::vector<core::Link> links;
    if (!m.riding) {
        for (const auto& l : g_links) links.push_back(l.link);
    }
    grid.set_links(std::move(links));
    grid.forget_empty();
}

// What such a way crosses. None: nothing the player couldn't, so the map only missed it.
core::Past crossed_on(const Me& m, const std::vector<P3>& way) {
    engine::Overlap o(m.pawn, kZoneObjects);
    std::vector<core::Zone> zones;
    for (const P3& p : way) {
        bool any = false;
        for (Obj a : o.at({p.x, p.y, p.z + 100}, 100, 150)) {
            const auto k = zone_kind(a);
            any = any || k;
            if (k && std::find(zones.begin(), zones.end(), *k) == zones.end()) zones.push_back(*k);
        }
        // The open sea has no zones of its own, only its edges do.
        if (!any && p.z < core::kSeaLevel - 100 && std::find(zones.begin(), zones.end(), core::Zone::Water) == zones.end()) zones.push_back(core::Zone::Water);
    }
    return core::crossed(zones, m.riding, g_ride.skills);
}

bool same_goal(const core::PlanRequest& a, const core::PlanRequest& b) { return flat(a.goal, b.goal) < 200 && std::fabs(a.goal.z - b.goal.z) < 150; }

// Whether its answer is for this place, from about here.
bool crossing_holds(const Me& m, const core::PlanRequest& r) {
    const Crossing& c = g_crossing;
    return c.begun && c.riding == m.riding && c.skills == g_ride.skills && same_goal(c.request, r) && flat(m.feet, c.request.start) < 3000;
}

// A piece of it, for the route's search `r`. False when there's nothing (more) to do.
bool crossing_frame(const Me& m, const core::PlanRequest& r, int budget_ms) {
    if (g_aloft || m.falling || m.custom || !on_world_map(m.controller)) return false;
    Crossing& c = g_crossing;
    if (!crossing_holds(m, r)) {
        c = {};
        c.begun = true;
        c.request = r;
        c.request.start = p3(m.feet);
        c.request.goal_radius = std::max(r.goal_radius, kRideCell) + 100;
        c.request.loose_start = true;
        c.riding = m.riding;
        c.skills = g_ride.skills;
    }
    if (c.done) return false;
    for (; c.which < g_beyond.size(); ++c.which) {
        const Beyond& b = g_beyond[c.which];
        if (!beyond_wanted(m, b)) continue;
        if (!c.running) {
            c.grid.clear();
            ready_beyond(m, c.grid);
            c.plan.start(c.grid, c.request);
            c.running = true;
            c.at = now_ms();
        }
        engine::Tracer t = beyond_tracer(m, b);
        if (!t) return false;
        Probe probe(t, c.grid.settings().limits, Clock::now() + std::chrono::milliseconds(budget_ms));
        probe.what_if({true, true});
        const auto st = c.plan.run(probe);
        const uint64_t took = now_ms() - c.at;
        if (st == core::PlanStatus::Searching && took < kCrossingMaxMs) return true;
        c.running = false;
        if (st == core::PlanStatus::Found) {
            std::vector<P3> way;
            for (const auto& w : c.plan.route()) {
                const P3 a = way.empty() ? w.pos : way.back();
                const int n = std::max(1, static_cast<int>(std::ceil(flat(a, w.pos) / 100)));
                for (int i = 1; i <= n; ++i) {
                    const double f = static_cast<double>(i) / n;
                    way.push_back({a.x + (w.pos.x - a.x) * f, a.y + (w.pos.y - a.y) * f, a.z + (w.pos.z - a.z) * f});
                }
            }
            c.past = crossed_on(m, way);
        }
        log::write("nav", std::format("with {} left out: {} in {} ms, {} places, from {:.0f} {:.0f} {:.0f} to {:.0f} {:.0f} {:.0f}; {}",
                                      b.past == core::Past::Rough ? "rough ground" : "water", core::status_id(st), took, c.plan.expansions(), c.request.start.x,
                                      c.request.start.y, c.request.start.z, c.request.goal.x, c.request.goal.y, c.request.goal.z,
                                      c.past != core::Past::None ? past_words(c.past) : st == core::PlanStatus::Found ? "crossing neither" : "nothing found"));
        if (st == core::PlanStatus::Found) break;
    }
    c.done = true;
    return false;
}

// A piece of them, on the survey's turn. False when there's nothing to do.
bool beyond_frame(const Me& m, uint64_t now) {
    if (g_aloft || m.falling || m.custom || !on_world_map(m.controller)) return false;
    for (Beyond& b : g_beyond) {
        if (!beyond_wanted(m, b)) continue;
        if (b.running) {
            engine::Tracer t = beyond_tracer(m, b);
            if (!t) return false;
            Probe probe(t, b.grid.settings().limits, Clock::now() + survey_budget());
            probe.what_if({true, true});
            if (b.plan.run(probe) == core::PlanStatus::Searching) return true;
            b.running = false;
            b.done = true;
            log::write("nav", std::format("beyond {}: {} places in {} ms from {:.0f} {:.0f} {:.0f}", b.past == core::Past::Rough ? "rough ground" : "water",
                                          b.plan.expansions(), now - b.at, b.plan.from().x, b.plan.from().y, b.plan.from().z));
            return true;
        }
        // Not again within 10 s: standing where its map has no floor, it would never hold.
        if (b.at && now - b.at < 10000) continue;
        static uint64_t checked = 0;
        if (b.done && now - checked < 1000) continue;
        checked = now;
        if (beyond_holds(m, b)) continue;
        if (!(b.skills == g_ride.skills)) b.grid.clear();
        b.skills = g_ride.skills;
        ready_beyond(m, b.grid);
        core::PlanRequest r;
        r.start = p3(m.feet);
        r.loose_start = true;
        r.survey = true;
        r.max_range = kSurveyRange;
        r.max_expansions = 60000;
        b.plan.start(b.grid, r);
        b.told.clear();
        b.running = true;
        b.done = false;
        b.at = now;
        return true;
    }
    return false;
}

// What's in the way to a place the survey couldn't get to. None: not known (yet), or nothing the game marks.
core::Past past_to(const Me& m, const core::PlanRequest& r) {
    if (g_aloft || !on_world_map(m.controller)) return core::Past::None;
    if (g_crossing.done && g_crossing.past != core::Past::None && crossing_holds(m, r)) return g_crossing.past;
    for (Beyond& b : g_beyond) {
        if (!beyond_wanted(m, b) || !beyond_holds(m, b)) continue;
        const double radius = r.goal_radius + 100;
        if (!b.plan.reached(r.goal, radius, r.goal_height)) continue;
        const auto [it, fresh] = b.told.try_emplace({std::lround(r.goal.x / 50), std::lround(r.goal.y / 50), std::lround(r.goal.z / 50)}, core::Past::None);
        if (fresh) {
            const auto way = b.plan.way_to(r.goal, radius, r.goal_height);
            it->second = crossed_on(m, way);
            log::write("nav", std::format("the way to {:.0f} {:.0f} {:.0f} with {} left out: {} points, {}", r.goal.x, r.goal.y, r.goal.z,
                                          b.past == core::Past::Rough ? "rough ground" : "water", way.size(),
                                          it->second == core::Past::None ? "crossing neither, so one the map missed" : past_words(it->second)));
        }
        if (it->second != core::Past::None) return it->second;
    }
    return core::Past::None;
}

// The scanner's first look, in big squares, for ground the whole survey hasn't got to yet: what it reaches can be
// reached. What it doesn't is still unknown, since it misses narrow ways and doesn't jump or climb.
core::Planner g_quick;
bool g_quick_on = false, g_quick_done = false;

void forget_quick() {
    g_quick = {};
    g_quick_on = g_quick_done = false;
}

// A piece of it. False when there's nothing to do.
bool quick_frame(const Me& m, uint64_t now) {
    constexpr double kNear = 5000;
    static uint64_t began = 0;
    if (m.riding || g_aloft) return false;
    if (!g_quick_on) {
        if (m.falling || m.custom || (g_quick_done && (flat(m.feet, g_quick.from()) < kNear || now - began < 5000))) return false;
        if (g_has_known && flat(m.feet, g_known.from()) < kNear) return false;  // the whole one was here
        core::PlanRequest r;
        r.start = p3(m.feet);
        r.loose_start = true;
        r.survey = true;
        r.max_range = kSurveyRange;
        r.max_expansions = 8000;
        g_scout.set_limits(read_limits(m));
        g_quick.start(g_scout.map(), r);
        g_quick_on = true;
        g_quick_done = false;
        began = now;
    }
    engine::Tracer t = map_tracer(m);
    if (!t) return false;
    Probe probe(t, g_scout.map().settings().limits, Clock::now() + survey_budget());
    if (g_quick.run(probe) == core::PlanStatus::Searching) return true;
    g_quick_on = false;
    g_quick_done = true;
    log::write("nav", std::format("quick look round: {} big squares in {} ms from {:.0f} {:.0f} {:.0f}", g_quick.expansions(), now - began, g_quick.from().x,
                                  g_quick.from().y, g_quick.from().z));
    return true;
}

#ifdef PA_DEV
// Test builds: the live map to paintedaccess\\dev\\dev_map_<level>.bin, every two minutes at most, to check copies of levels
// made from the game's files against. The level's name, the map (NavGrid::raw), then each thing it met and where.
void dump_map() {
    static uint64_t at = 0;
    if (at && now_ms() - at < 120000) return;
    at = now_ms();
    const auto t0 = Clock::now();
    const std::string level = engine::name(engine::world());
    std::string out = "PAMAP1\n" + level + "\n" + g_grid.raw();
    const auto put = [&](uint32_t v) { out.append(reinterpret_cast<const char*>(&v), sizeof v); };
    put(static_cast<uint32_t>(g_things.size()));
    for (const auto& t : g_things) {
        out += engine::name(engine::resolve(t.ref)) + "\n";
        put(static_cast<uint32_t>(t.columns.size()));
        for (uint64_t c : t.columns) out.append(reinterpret_cast<const char*>(&c), sizeof c);
    }
    wchar_t exe[1024]{};
    GetModuleFileNameW(nullptr, exe, 1023);
    const auto path = std::filesystem::path(exe).parent_path() / "paintedaccess" / "dev" / ("dev_map_" + level + ".bin");
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    log::write("nav", std::format("the map written out: {} columns, {} bytes, gathered in {} ms", g_grid.column_count(), out.size(),
                                  std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count()));
    std::thread([path, out = std::move(out)] {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f.write(out.data(), static_cast<std::streamsize>(out.size()));
    }).detach();
}
#endif

void survey_frame(const Me& m) {
    if (g_fighting || battle::active()) return;
    static engine::Ref world;
    static core::WarpWatch warp;
    if (const auto w = engine::ref(engine::world()); !(w == world)) {
        world = w;
        warp.reset();
        g_surveying = g_has_known = g_known_holds = g_course_mapping = false;
        g_survey = g_known = {};
        g_ground_next.reset();
        g_ground_read.reset();
        g_ground.reset();
        drop_spot_look();
        drop_ways();
        g_been.clear();
        g_path.clear();
        forget_beyond();
        forget_quick();
    }
    const uint64_t now = now_ms();
    // What could be walked to from there says nothing about here. Golgra's warp to the arena came in the middle of a
    // survey that took 214 s: the scanner went on listing what was near the old place first (2026-12-25).
    if (warp.update(p3(m.feet), now)) {
        log::write("nav", std::format("moved without walking, now at {:.0f} {:.0f} {:.0f}: surveying from here", m.feet.x, m.feet.y, m.feet.z));
        g_surveying = g_has_known = g_known_holds = false;
        g_survey = g_known = {};
        drop_ways();
        forget_quick();
    }
    static uint64_t looked = 0;
    const bool look = now - looked >= 1000;
    if (look) {
        looked = now;
        const auto t0 = Clock::now();
        keep_map(m);
        const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
        static int64_t worst = 4;
        if (took > worst) {
            worst = took;
            log::write("nav", std::format("reading the level's links took {} ms", took));
        }
    }
    if (g_map_cleared || g_links_changed) {  // begun on other ground
        g_surveying = g_known_holds = false;
        if (g_course_mapping) g_course_mapping = false, g_course_line = {};
        if (ways_surveying()) drop_ways();
        if (g_spot_looking) drop_spot_look();
    }
    if (g_planning) return;  // the route comes first
    // The game ticks every 5 ms or so: every other tick is left alone.
    static uint64_t ran = 0;
    const bool turn = now - ran >= 10;
    if (turn && (g_has_known || g_surveying) && !g_map_cleared && !g_links_changed) {
        if (ways_frame(m, now)) {
            ran = now;
            return;
        }
    }
    if (turn && (g_has_known || g_surveying) && !g_map_cleared && !g_links_changed && spot_frame(m, now)) {
        ran = now;
        return;
    }
    // Two turns of three while it's at it.
    static int quick = 0;
    if (turn && (g_has_known || g_surveying) && !g_map_cleared && !g_links_changed && ++quick % 3 && !(look && !g_surveying) && quick_frame(m, now)) {
        ran = now;
        return;
    }
    // Every third turn while the survey is at it, else every one.
    static int turns = 0;
    if (turn && (g_has_known || g_surveying) && !g_map_cleared && !g_links_changed && (!g_surveying || ++turns % 3 == 0) && !(look && !g_surveying) && beyond_frame(m, now)) {
        ran = now;
        return;
    }
    // By turns with the survey, which begins again every few metres the player walks.
    static bool course_last = false;
    if (turn && g_has_known && !g_map_cleared && !g_links_changed && !(course_last && g_surveying) && course_frame(m, now)) {
        course_last = true;
        ran = now;
        return;
    }
    if (g_surveying) {
        if (!turn) return;
        course_last = false;
        ran = now;
        engine::Tracer t = map_tracer(m);
        if (!t) return;
        Probe probe(t, g_grid.settings().limits, Clock::now() + survey_budget());
        const bool open_before = g_survey.open_seen();
        const auto route_cost = std::exchange(g_check_cost, g_survey_cost);
        const auto st = g_survey.run(probe);
        g_survey_cost = std::exchange(g_check_cost, route_cost);
        if (!open_before && g_survey.open_seen()) {
            log::write("nav", std::format("survey: the open ground seen in {} ms, {} places", now - g_survey_at, g_survey.expansions()));
        }
        if (st == core::PlanStatus::Searching) return;
        g_surveying = false;
        g_known = std::move(g_survey);
        g_survey = {};
        g_known_links = std::move(g_survey_links);
        g_has_known = g_known_holds = true;
        ++g_known_serial;
        log::write("nav", std::format("survey from {:.0f} {:.0f} {:.0f}: {} places in {} ms, {}; {} steps of walked ground, {} things", g_known.from().x,
                                      g_known.from().y, g_known.from().z, g_known.expansions(), now - g_survey_at,
                                      g_known.exhausted() ? "all there is" : "stopped at its limit", g_grid.trail_size(), g_things.size()));
        log::write("nav", "the survey's time: " + check_costs(g_survey_cost));
#ifdef PA_DEV
        if (!m.riding) dump_map();
#endif
        return;
    }
    if (!look || m.falling || m.custom) return;
    const bool changed = g_map_cleared || g_links_changed || !g_has_known;
    if (!changed) {
        if (now - g_survey_at < 5000) return;
        // Every 5 m, so the list's distances are walks from about here (they're straight lines until it gets there).
        const bool moved = flat(m.feet, g_known.from()) > 500 || std::fabs(m.feet.z - g_known.from().z) > 200;
        // Somewhere it didn't get to: off a ledge, or past something the map has wrong.
        const double about = std::max(100.0, g_grid.settings().cell);
        if (!moved && g_known.reached(p3(m.feet), about, about)) return;
    }
    static uint64_t emptied = 0;
    if (g_links_changed || now - emptied > 30000) {
        emptied = now;
        g_grid.forget_empty();  // the level loads in pieces as the player goes
        g_scout.map().forget_empty();
    }
    g_map_cleared = g_links_changed = false;
    g_grid.set_limits(read_limits(m));
    core::PlanRequest r;
    r.start = p3(m.feet);
    r.survey = true;
    // On a ready-made map only its size ends it, and then what it didn't reach isn't known. Ended by its range, a way that
    // leaves that and comes back counted as no way at all: an enemy 63 m off (Ancient Sanctuary, 2026-12-30).
    r.max_range = g_grid.ready() ? 1e6 : kSurveyRange;
    r.max_expansions = 60000;
    skip_bare(r);
    g_survey.start(g_grid, r);
    g_survey_cost = {};
    g_survey_links.clear();
    for (const auto& l : g_links) {
        g_survey_links.resize(std::max(g_survey_links.size(), static_cast<size_t>(l.link.id) + 1));
        g_survey_links[static_cast<size_t>(l.link.id)] = l.actor;
    }
    g_survey_at = now;
    g_surveying = true;
}

size_t g_remapped = 0;  // how often ground was mapped again because something on it went

// Whether a thing the map met is still there and solid.
bool still_there(const Thing& t) {
    Obj a = engine::resolve(t.ref);
    if (a && t.breakable && engine::bool_prop(a, "IsDestroyed").value_or(false)) return false;
    return a && !engine::bool_prop(a, "bActorIsBeingDestroyed").value_or(false) && engine::bool_prop(a, "bActorEnableCollision").value_or(true);
}

// The big squares over these columns.
void forget_big(const std::vector<uint64_t>& columns) {
    std::unordered_set<uint64_t> big;
    for (uint64_t c : columns) big.insert(g_scout.map().column_at(g_grid.column_centre(c)));
    g_scout.map().forget_columns({big.begin(), big.end()});
}

// A few of them each tick. The ground that held one that's gone is mapped again once the player is
// near: far off, it may only be a part of the level that unloaded, and its floor with it.
void things_frame(const Me& m) {
    if (battle::active() || engine::ref(engine::world()) != g_map_world) return;
    static size_t next = 0;
    static uint64_t looked = 0;
    static size_t gone = 0;
    const size_t n = std::min<size_t>(g_things.size(), 200);
    for (size_t k = 0; k < n && !g_things.empty(); ++k) {
        if (next >= g_things.size()) next = 0;
        Thing& t = g_things[next];
        if (still_there(t)) {
            ++next;
            continue;
        }
        ++gone;
        g_stale.insert(t.columns.begin(), t.columns.end());
        // Unloaded, maybe: the ready-made map's ground holds until it's found missing close by (ready_frame).
        const bool there = static_cast<bool>(engine::resolve(t.ref));
        for (uint32_t i : t.made) {
            const auto& made = g_ready.map->things[i];
            g_ready.state[i] = there ? Ready::State::Gone : Ready::State::Unknown;
            if (there) g_stale.insert(made.columns.begin(), made.columns.end());
            else for (uint64_t p : made.patches) g_ready.due.erase(p);
        }
        g_thing_at.erase(t.ref.p);
        if (next + 1 < g_things.size()) {
            t = std::move(g_things.back());
            g_thing_at[t.ref.p] = next;
        }
        g_things.pop_back();
    }
    if (g_stale.empty() || now_ms() - looked < 1000) return;
    looked = now_ms();
    std::vector<uint64_t> near;
    for (uint64_t c : g_stale) {
        if (flat(m.feet, g_grid.column_centre(c)) < 5000) near.push_back(c);
    }
    if (near.empty()) return;
    for (uint64_t c : near) g_stale.erase(c);
    log::write("nav", std::format("{} things gone since last time: {} columns mapped again, {} too far off yet", gone, near.size(), g_stale.size()));
    gone = 0;
    g_grid.forget_columns(near);
    if (!m.riding) forget_big(near);
    g_map_cleared = true;
    ++g_remapped;
}

// Puts the ready-made map under the walking one, once it's read. False when there's none to use.
bool ready_attach(const Me& m) {
    if (g_ready.on) return true;
    if (g_ready.refused || g_links_at == 0) return false;
    if (!g_ready.map) {
        g_ready.map = take_ready_file();
        if (!g_ready.map) return false;
        for (uint32_t i = 0; i < g_ready.map->things.size(); ++i) {
            const auto& t = g_ready.map->things[i];
            g_ready.by_id[t.id] = i;
            for (uint64_t p : t.patches) g_ready.in_patch[p].push_back(i);
        }
    }
    const auto l = read_limits(m);
    if (!g_ready.map->fits(l)) {
        g_ready.refused = true;
        log::write("nav", std::format("the ready-made map isn't for this body: step {:.0f}, jump {:.0f}, run {:.0f}, sprint {:.0f}, radius {:.0f}, half height {:.0f}", l.step_height,
                                      l.jump_z_velocity, l.run_speed, l.sprint_speed, l.capsule_radius, l.capsule_half_height));
        return false;
    }
    // What it was made without: zones that send the player back, low passages, floors that move.
    std::vector<uint64_t> without;
    const auto add = [&](const P3& c, double r) {
        for (double x = c.x - r; x <= c.x + r; x += 50) {
            for (double y = c.y - r; y <= c.y + r; y += 50) without.push_back(g_grid.column_at({x, y, 0}));
        }
    };
    // Of a zone that sends the player back, only the squares with ground in it: one far below a whole level, 800 m across, has
    // none (2026-12-30).
    if (!g_falls.empty()) {
        for (const auto& c : g_ready.map->columns()) {
            const auto [i, j] = core::ReadyMap::patch_xy(c.key);
            const double x = g_grid.centre(i), y = g_grid.centre(j);
            if (std::any_of(c.floors.begin(), c.floors.end(), [&](const core::Floor& f) { return in_fall(x, y, f.z); })) without.push_back(c.key);
        }
    }
    for (const auto& z : g_crouch) add(z.centre, std::hypot(z.extent.x, z.extent.y) + 100);
    g_grid.set_ready(g_ready.map.get());
    g_grid.forget_columns(without);
    g_ready.state.assign(g_ready.map->things.size(), Ready::State::Unknown);
    g_ready.missed.assign(g_ready.map->things.size(), 0);
    g_ready.part.assign(g_ready.map->things.size(), {});
    g_ready.due.clear();
    g_ready.strangers.clear();
    for (auto& t : g_things) t.made.clear();
    g_ready.on = true;
    g_links_at = 0;  // with the ways it knows
    g_map_cleared = true;
    log::write("nav", std::format("the ready-made map is in use: {} squares, {} looked at in the game instead", g_ready.map->column_count(), without.size()));
    return true;
}

// Whether this part of something still stops anything.
bool part_solid(Obj c) {
    Obj a = c ? engine::outer(c) : Obj{};
    if (!a || !still_there({engine::ref(a), {}, breakable(a), {}})) return false;
    engine::Call on(c, "GetCollisionEnabled");
    if (!on || !on.invoke()) return false;
    const int kind = static_cast<int>(on.number().value_or(0));  // 1 query only, 3 both
    return kind == 1 || kind == 3;
}

// Whether something not found in a patch is there after all. The game's list of what lies in a box leaves out some big
// flat sheets and pieces of fence: one sheet came and went every few seconds, and each time the ground round it was
// looked at again (Spring Meadows, 2026-12-29). So it's asked itself, by way of the things found in its patches.
class Absent {
public:
    Absent(const Me& m, uint64_t patch, const std::vector<Obj>& parts) : m_(m) { take(patch, parts); }

    bool there(uint32_t i) {
        if (part_solid(engine::resolve(g_ready.part[i]))) return true;
        const auto& t = g_ready.map->things[i];
        if (found(i, t)) return true;
        for (uint64_t p : t.patches) {
            if (looked_.contains(p) || looked_.size() > 4) continue;
            const auto [x, y] = core::ReadyMap::patch_xy(p);
            const double size = core::ReadyMap::kPatch;
            take(p, engine::parts_in_box(m_.pawn, {(x + 0.5) * size, (y + 0.5) * size, m_.feet.z}, {size / 2 + 60, size / 2 + 60, 20000}));
            if (found(i, t)) return true;
        }
        return false;
    }

private:
    void take(uint64_t patch, const std::vector<Obj>& parts) {
        looked_.insert(patch);
        for (Obj c : parts) {
            Obj a = engine::outer(c);
            if (!a || a == m_.pawn || is_pawn(a) || !actors_.insert(a.p).second) continue;
            const std::string actor = engine::name(a);
            for (Obj x : engine::components_of(a, "PrimitiveComponent")) parts_.try_emplace(core::thing_id(actor, engine::name(x)), engine::ref(x));
        }
    }
    bool found(uint32_t i, const core::ReadyMap::Thing& t) {
        const auto it = parts_.find(t.id);
        if (it == parts_.end()) return false;
        Obj c = engine::resolve(it->second);
        if (!part_solid(c)) return false;
        const auto at = t.placed ? component_location(c) : std::nullopt;
        if (at && std::hypot(at->x - t.at.x, at->y - t.at.y, at->z - t.at.z) > 30) return false;
        g_ready.part[i] = it->second;
        return true;
    }

    const Me& m_;
    std::unordered_set<uint64_t> looked_;
    std::unordered_set<void*> actors_;
    std::unordered_map<uint64_t, engine::Ref> parts_;
};

// Compares one patch of it with what the game has there. Missing counts only close by, where the level is loaded, and
// only twice in a row: things load a moment after their part of the level does.
void ready_frame(const Me& m) {
    if (m.riding || g_aloft || battle::active() || engine::ref(engine::world()) != g_map_world || !ready_attach(m)) return;
    constexpr double kFound = 10000, kMissing = 5000;
    constexpr uint64_t kAgain = 10000, kSureMs = 3000;
    using State = Ready::State;
    const uint64_t now = now_ms();
    const auto [px, py] = core::ReadyMap::patch_xy(core::ReadyMap::patch_at(m.feet.x, m.feet.y));
    const double size = core::ReadyMap::kPatch;
    const int span = static_cast<int>(kFound / size);
    uint64_t patch = 0;
    double nearest = kFound;
    Vec3 centre{};
    for (int x = px - span; x <= px + span; ++x) {
        for (int y = py - span; y <= py + span; ++y) {
            const Vec3 c{(x + 0.5) * size, (y + 0.5) * size, m.feet.z};
            const double d = std::hypot(c.x - m.feet.x, c.y - m.feet.y);
            if (d >= nearest) continue;
            const uint64_t p = core::ReadyMap::patch_at(c.x, c.y);
            if (const auto it = g_ready.due.find(p); it != g_ready.due.end() && (now < it->second || d > kMissing)) continue;
            nearest = d;
            patch = p;
            centre = c;
        }
    }
    static uint64_t told = 0;
    static size_t patches = 0, found = 0;
    if (nearest >= kFound) return;
    const auto t0 = Clock::now();
    const bool close = nearest < kMissing;
    if (close) g_ready.due[patch] = now + kAgain;
    std::unordered_set<uint32_t> seen;
    std::unordered_set<uint64_t> changed;
    std::string names;
    size_t gone = 0, back = 0, fresh = 0, unlisted = 0;
    const auto name_it = [&](std::string_view how, const std::string& what) {
        if (names.size() < 400) names += std::format("{} {} {}", names.empty() ? "" : ",", how, what);
    };
    const auto parts = engine::parts_in_box(m.pawn, centre, {size / 2 + 60, size / 2 + 60, 20000});
    for (Obj c : parts) {
        Obj a = engine::outer(c);
        if (!a || a == m.pawn || is_pawn(a)) continue;
        const std::string actor = engine::name(a);
        const auto it = g_ready.by_id.find(core::thing_id(actor, engine::name(c)));
        const auto ref = engine::ref(a);
        const bool moving = std::any_of(g_wheels.begin(), g_wheels.end(), [&](const Wheel& w) { return w.actor == ref; }) ||
                            std::any_of(g_rafts.begin(), g_rafts.end(), [&](const Raft& f) { return f.actor == ref; });
        if (it != g_ready.by_id.end() && !moving) {
            const uint32_t i = it->second;
            const auto& t = g_ready.map->things[i];
            const auto at = t.placed ? component_location(c) : std::nullopt;
            const bool moved = at && std::hypot(at->x - t.at.x, at->y - t.at.y, at->z - t.at.z) > 30;
            if (!moved && still_there({ref, {}, breakable(a), {}})) {
                seen.insert(i);
                ++found;
                if (g_ready.state[i] == State::Here) continue;
                if (g_ready.state[i] == State::Gone) {
                    ++back;
                    name_it("back", actor);
                    changed.insert(t.columns.begin(), t.columns.end());
                }
                g_ready.state[i] = State::Here;
                g_ready.missed[i] = 0;
                g_ready.part[i] = engine::ref(c);
                if (t.columns.empty()) continue;
                const auto [k, first] = g_thing_at.try_emplace(a.p, g_things.size());
                if (first) g_things.push_back({ref, {}, breakable(a), {}});
                g_things[k->second].made.push_back(i);
                continue;
            }
            if (!moved) continue;  // broken or let through: missing, below
        }
        // Not in the files, or not where they have it.
        if (moving || !close || !g_ready.strangers.insert({c.p, patch}).second) continue;
        engine::Call on(c, "GetCollisionEnabled"), block(c, "GetCollisionResponseToChannel");
        if (!on || !on.invoke() || !block) continue;
        const int kind = static_cast<int>(on.number().value_or(0));  // 1 query only, 3 both
        if (kind != 1 && kind != 3) continue;
        block.number_arg("Channel", 2);  // ECC_Pawn
        if (!block.invoke() || block.number().value_or(0) != 2) continue;
        if (engine::class_name(c).find("Landscape") != std::string::npos) continue;  // the ground: always in the files
        engine::Call b = engine::Call::on_class("KismetSystemLibrary", "GetComponentBounds");
        if (!b || !b.obj_arg("Component", c).invoke()) continue;
        const auto o = b.vec("Origin"), e = b.vec("BoxExtent");
        if (!o || !e) continue;
        ++fresh;
        name_it(it == g_ready.by_id.end() ? "new" : "moved", actor + "." + engine::name(c));
        const double half = size / 2;
        for (double x = std::max(o->x - e->x - 50, centre.x - half) + 1; x < std::min(o->x + e->x + 50, centre.x + half); x += 50) {
            for (double y = std::max(o->y - e->y - 50, centre.y - half) + 1; y < std::min(o->y + e->y + 50, centre.y + half); y += 50) {
                changed.insert(g_grid.column_at({x, y, 0}));
            }
        }
    }
    if (close) {
        if (const auto it = g_ready.in_patch.find(patch); it != g_ready.in_patch.end()) {
            std::optional<Absent> absent;
            for (uint32_t i : it->second) {
                if (seen.contains(i) || g_ready.state[i] == State::Gone) continue;
                if (part_solid(engine::resolve(g_ready.part[i]))) continue;
                if (!g_ready.missed[i]) g_ready.missed[i] = now;
                if (now - g_ready.missed[i] < kSureMs) {
                    g_ready.due[patch] = now + kSureMs;
                    continue;
                }
                if (!absent) absent.emplace(m, patch, parts);
                if (absent->there(i)) {
                    ++unlisted;
                    continue;
                }
                g_ready.state[i] = State::Gone;
                ++gone;
                const auto& t = g_ready.map->things[i];
                name_it("missing", std::format("{:010x} at {:.0f} {:.0f} {:.0f}", t.id, t.at.x, t.at.y, t.at.z));  // names: assetdump's things.tsv
                changed.insert(t.columns.begin(), t.columns.end());
            }
        }
    } else {
        g_ready.due[patch] = now;  // looked at from far off: again once it's close
    }
    if (unlisted) log::write("nav", std::format("ready-made map: {} things there though the game's list left them out", unlisted));
    ++patches;
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - t0).count();
    static int64_t worst = 3000;
    if (us > worst) {
        worst = us;
        log::write("nav", std::format("comparing a patch with the ready-made map took {} us, {} parts", us, parts.size()));
    }
    if (now - told > 30000) {
        told = now;
        log::write("nav", std::format("ready-made map: {} patches compared, {} things found", patches, found));
    }
    if (changed.empty()) return;
    const std::vector<uint64_t> columns(changed.begin(), changed.end());
    log::write("nav", std::format("ready-made map differs: {} missing, {} back, {} new or moved, {} squares looked at again;{}", gone, back, fresh, columns.size(), names));
    g_grid.forget_columns(columns);
    forget_big(columns);
    g_map_cleared = true;
    ++g_remapped;
}

// Ground the player has walked, step by step: it can be walked, whatever the traces say. Not on
// something that moves (a lift, a platform): that ground goes elsewhere.
std::optional<std::pair<double, double>> to_middle();

void trail_frame(const Me& m) {
    static std::optional<P3> last;
    bool grounded = !m.falling && !m.custom && !battle::active();
    if (grounded) {
        Obj base = engine::obj_field(engine::struct_prop(m.pawn, "BasedMovement"), "MovementBase");
        grounded = base && engine::byte_prop(base, "Mobility").value_or(0) != 2;
    }
    if (!grounded || engine::ref(engine::world()) != g_map_world) {
        last.reset();
        return;
    }
    P3 feet = p3(m.feet);
    walked_to(m.feet);
    if (!m.riding && held_why(m).empty()) unexplored::walked(m.feet);
    // Kept by the middle of narrow ground: walked along its edge once, routes led along the edge ever after, and each
    // walk a little further out (Wipeout, 2026-12-25).
    if (const auto mid = to_middle()) feet = {feet.x + mid->first, feet.y + mid->second, feet.z};
    if (last && flat(*last, feet) < 100 && std::fabs(last->z - feet.z) < 50) g_grid.add_trail(*last, feet);
    const bool walked = last && flat(*last, feet) > 1;
    last = feet;
    // Walking where the map shows no way: logged with what's there, to find what the map has wrong.
    static uint64_t logged = 0;
    if (walked && saw_all() && g_known.rules_out(feet) && now_ms() - logged > 5000 && !g_known.reached(feet, 100, 100)) {
        logged = now_ms();
        const double cx = g_grid.centre(g_grid.cell_of(feet.x)), cy = g_grid.centre(g_grid.cell_of(feet.y));
        log::write("nav", std::format("walking where the survey found no way: {:.0f} {:.0f} {:.0f}{}", feet.x, feet.y, feet.z,
                                      column_why(m, cx, cy, feet.z + 300, feet.z - 100)));
    }
}

// ---- Cues ----

void cue(audio::Cue c, float pan = 0, float pitch = 1) { audio::play(c, pan, pitch); }

float pan_for(double bearing_deg) { return static_cast<float>(std::sin(bearing_deg * std::numbers::pi / 180.0)); }

// The edge warning at a drop that would reset the player to a checkpoint: an octave lower (0.25
// would be two).
constexpr float kResetPitch = 0.5f;
// How long to keep pushing at an edge before the ledge guard lets you drop (as in TLOU).
constexpr uint64_t kLedgeGuardDelayMs = 2000;
// World-sampling time the map may take per frame.
constexpr int kMapBudgetMs = 2;
constexpr int kWaitBudgetMs = 6;  // with no route yet
// How long one route search may run (wall time) before it settles for the best partial route.
constexpr uint64_t kSearchLimitMs = 15000;
// ...and at most this long when the best route so far goes nowhere: the player is already at its end.
constexpr uint64_t kSearchMaxMs = 60000;
constexpr int kMoreBudgetMs = 4;  // for a search carried on while walking

// ---- Route state ----

enum class Act : uint8_t { None, Pressed, InMove };

struct Route {
    bool active = false;
    bool walking = false;
    // The survey saw no way: the words for it, said once a fresh look round here and there agrees.
    std::string doubt;
    engine::Ref target;
    std::optional<Vec3> point;         // a fixed spot (a mark) instead of an actor
    bool unexplored = false;           // the point is an unexplored spot (unexplored.cpp)
    std::optional<double> face_yaw;    // autowalk's facing on arrival (a mark's saved camera yaw)
    std::string name;
    std::vector<core::Waypoint> wps;
    size_t next = 1;
    bool straight = false;  // no route: pointing straight at the target
    bool partial = false;
    bool said_none = false, said_partial = false, said_past = false, said_no_further = false;
    bool announce_shorter = false;  // the whole search found a shorter way than the one being followed
    bool announce_found = false;  // a carried-on search found the full way: say so with the new route
    uint64_t said_searching = 0;  // when "still looking" was last said
    uint64_t last_plan = 0;
    P3 route_target;  // where the target was when the current route was planned
    // Where a search last found no way further (the player's feet), and where the target was then.
    // No search again from there until one of them moves: each found the same dead end, and guide
    // searched every 0.6 s for as long as the player stood there (Spring Meadows, 2026-12-15).
    P3 dead_end{1e18, 0, 0}, dead_end_target;
    // The route stops at something to smash (PastCrates): what, whether it was said there, and g_remapped then.
    engine::Ref blocker;
    engine::Ref told_blocker;
    engine::Ref warned_blocker;  // "the way there is blocked" was said of it
    P3 blocker_at;
    core::Pinned pinned;
    size_t blocked_map = 0;
    core::DirectionGate gate;
    bool gate_compass = false;  // the gate's last word was a compass point
    core::DistanceCountdown countdown;
    uint64_t landed_at = 0;  // when the player was last airborne or in a traversal move
    core::FlightTalk flight;
    core::AirTalk air;
    core::AirWay air_way;
    uint64_t air_at = 0, air_since = 0;  // the last look ahead, and the first
    bool said_distance = false;  // the first direction comes with the distance
    // The last move named ahead and at its take-off, by where it starts: a replan keeps them.
    P3 ahead_at{1e18, 0, 0}, now_at{1e18, 0, 0};
    uint64_t last_beacon = 0;
    // Progress, for stuck detection.
    P3 progress_at{};
    uint64_t last_progress = 0;
    int stuck = 0;
    P3 stuck_at;  // where the last stall was: the count resets 2 m from it
    uint64_t step_jump_at = 0;  // held up at a step: jump pressed then, not yet known if it helped
    bool step_jumped = false;   // that was tried where it's stuck now
    bool stuck_plan = false;    // the search under way is for a way out of where it's stuck
    P3 askew{1e18, 0, 0};       // the take-off given up on, for coming in too far off its line
    std::vector<P3> nudges;     // wedged: places to push towards, one after the other, the last one first
    uint64_t nudge_until = 0;
    bool anew = false;         // once pushed free, another route: the last one led into where it was wedged
    uint64_t still_since = 0, still_asked = 0;  // held_still()
    uint64_t step_said = 0;    // when guide last said to jump up a step
    uint64_t now_said = 0;     // ...and when it last named the move the player is at
    double least_left = 1e18;  // guide: the least of the route there has been left to go, and since when
    uint64_t least_at = 0;
    // Where guide points (clear_aim), kept for a moment.
    P3 aim{};
    uint64_t aim_at = 0;
    size_t aim_next = 0;
    bool aim_shut = false;     // no way straight to anything on the route from here: looked for again sooner
    bool aim_short = false;    // the way to the usual point isn't clear: at something closer
    // A Pétank being driven to its base: what was last being done about it.
    petank::Stage chase = petank::Stage::None;
    int chase_hop = 0;
    // Auto-moves.
    Act act = Act::None;
    size_t act_index = SIZE_MAX;
    uint64_t act_at = 0;
    int presses = 0;
    bool saw_air = false, saw_custom = false;
    bool lined = false;  // at a running jump's run-up start (Waypoint::runup)
    uint64_t look_at = 0;      // when the camera was last turned to a grapple point
    P3 backed_at{1e18, 0, 0};  // the take-off whose run-up was last checked for ground (ground_behind), and how long it may be
    double backed_run = 0;
    uint64_t brake_until = 0;  // after a running jump's landing: stick let go until then, or slow
    uint64_t custom_ended = 0;
    int failures = 0;
    // On a climbing wall: the hold the climber is on, as an index into the link's holds, and since when.
    int climb_hold = -1;
    uint64_t climb_since = 0;
    // Press-to-sprint option: whether auto-walk's press started a sprint it hasn't ended yet.
    bool sprint_on = false;
    uint64_t sprint_pressed = 0;
    // The jump or climb the player was last cleared to start (ready_for_jump), and since when it waited.
    size_t ready_index = SIZE_MAX, waiting_index = SIZE_MAX;
    uint64_t waiting_since = 0;
    // The jump assist (guide): the move being done for the player, else 0; then coming to rest.
    size_t assist = 0;
    uint64_t assist_landed = 0;
    // Floors that move: the jump on or off a platform that's under way (by route index, and since when), when
    // guide last said to leave one, and the step it has named aboard; and how often the player fell and was sent back.
    size_t raft_go = SIZE_MAX;
    uint64_t raft_go_at = 0;
    bool gap_run = false;  // running out through a gap to jump to the next wheel (core::gap_jump)
    int gap = -1;  // between which of a wheel's posts it's going out (core::disc_walk)
    bool gated = false;       // this run up to a wheel with posts has been judged
    int turned_down = 0;      // runs broken off in a row, as no gap was coming
    uint64_t inward_until = 0;  // after one, on a wheel: back from the edge
    uint64_t said_leave = 0;
    size_t said_aboard = SIZE_MAX;
    int falls = 0;
    bool race_sprint = false;  // a race: sprinting on walking legs too
} g_r;

bool guiding() { return g_r.active && !g_r.walking; }

// The last target refused as out of reach, and when: asked again soon, it goes as far as it can.
engine::Ref refused;
std::optional<Vec3> refused_at;
uint64_t refused_when = 0;

std::string button(Deed d) { return bindings::for_deed(d); }

const LinkInfo* link_info(int id);

// now: the words at the take-off itself, where it's too late to back up for a run.
std::string move_words(size_t i, bool now = false) {
    const auto& w = g_r.wps[i];
    const auto& from = g_r.wps[i - 1];
    const std::string_view dir = w.pos.z > from.pos.z ? strings::going_up : strings::going_down;
    switch (w.move) {
        case Move::Drop: {
            const int m = std::max(1, static_cast<int>(std::lround(w.drop / 100)));
            const int run = static_cast<int>(std::lround(core::run_off(g_r.wps, i, g_grid.settings().limits, g_grid.settings().cell) / 100));
            return run > m + 1 ? strings::drop_ledge(m, run) : strings::drop_down(m);
        }
        case Move::Mantle: return strings::climb_ledge(button(Deed::Jump));
        case Move::Jump:
            if (w.climb) return strings::jump_climb(button(Deed::Jump), w.standing);
            return w.standing ? strings::stand_jump(button(Deed::Jump), w.over) : strings::jump_gap(button(Deed::Jump), w.over);
        case Move::SprintJump: {
            const std::string first = w.runup > 0 && !now ? strings::runup_back(std::max(1, static_cast<int>(std::lround(w.runup / 100)))) : "";
            if (w.climb) return std::format("{}{}", first, strings::sprint_jump_climb(button(Deed::Sprint), button(Deed::Jump), g_sprint_hold));
            return std::format("{}{}", first, strings::sprint_jump_gap(button(Deed::Sprint), button(Deed::Jump), g_sprint_hold, w.over));
        }
        case Move::ShortJump: return std::string(strings::jump_spot);
        case Move::Ladder: return strings::use_point(strings::ladder, dir, button(Deed::Interact));
        case Move::Rope: return strings::use_point(strings::rope, dir, button(Deed::Interact));
        case Move::Grapple: return strings::use_point(strings::grapple_point, "", button(Deed::Interact));
        case Move::Climb: return strings::use_point(strings::climbing_wall, dir, button(Deed::Interact));
        case Move::Door: return strings::open_door(button(Deed::Interact));
        case Move::Platform: return std::string(strings::ride_across);
        case Move::Ride: {
            const LinkInfo* li = link_info(w.link);
            return strings::use_point(ride_name(li ? engine::resolve(li->actor) : Obj{}), dir, button(Deed::Interact));
        }
        default: return {};
    }
}

audio::Cue cue_for(Move m) {
    if (m == Move::Drop) return audio::Cue::Edge;
    if (m == Move::Jump || m == Move::SprintJump || m == Move::Mantle) return audio::Cue::Jump;
    return audio::Cue::Action;
}

void release_controls() {
    input::set_walk_stick(false);
    drive::release();
}

void reset_act() {
    g_r.act = Act::None;
    g_r.act_index = SIZE_MAX;
    g_r.presses = 0;
    g_r.saw_air = g_r.saw_custom = g_r.lined = g_r.gated = false;
    g_r.custom_ended = 0;
    drive::release();
}

// The target's shape, if it's an actor that has one (a zone, a grapple's range).
std::optional<nav::TargetShape> target_shape_now() {
    if (g_r.point) return std::nullopt;
    Obj t = engine::resolve(g_r.target);
    return t ? nav::target_shape(t) : std::nullopt;
}

// A character's place is its body's middle. A body taller than a person's puts that out of reach over
// the very ground it stands on: a Luster (1.3 times the size, 1.93 m up) was searched for through
// everything in range, 15 s at a time (world map, 2026-12-21). So: as high as a person's middle.
Vec3 at_person_height(Obj a, Vec3 at) {
    if (!a || !engine::is_a(a, "Character")) return at;
    if (nav::talk_spot(a)) return at;  // where to stand for it, not the body
    const double half = engine::call_number(engine::obj_prop(a, "CapsuleComponent"), "GetScaledCapsuleHalfHeight", "ReturnValue").value_or(0);
    if (half > 90) at.z -= half - 90;
    return at;
}

// A character's own radius; 0 for anything else.
double body_radius(Obj a) {
    if (!a || !engine::is_a(a, "Character")) return 0;
    return engine::call_number(engine::obj_prop(a, "CapsuleComponent"), "GetScaledCapsuleRadius", "ReturnValue").value_or(0);
}

// A character as the goal: as near as their body and the player's allow, or for one to talk to, in their sphere. A few
// have that in front of them or to the side, and then that's where to go.
void set_character_goal(core::PlanRequest& r, Obj a) {
    const double own = g_grid.settings().limits.capsule_radius;
    r.goal_radius = std::max(r.goal_radius, core::reach_radius(body_radius(a), own));
    if (!a || !engine::is_a(a, "BP_jRPG_NPC_Base_C")) return;
    Obj range = engine::obj_prop(a, "InteractionRange");
    const double sphere = engine::call_number(range, "GetScaledSphereRadius", "ReturnValue").value_or(0);
    engine::Call c(range, "K2_GetComponentLocation");
    if (sphere < 50 || !c || !c.invoke()) return;
    const auto at = c.vec();
    if (!at) return;
    const double radius = core::talk_radius(sphere, own);
    if (flat(*at, r.goal) < 50) {
        r.goal_radius = std::max(r.goal_radius, radius);
        return;
    }
    r.goal.x = at->x;
    r.goal.y = at->y;
    r.goal_radius = radius;
}

std::optional<Vec3> target_pos(const Me& m) {
    if (g_r.point) return g_r.point;
    Obj t = engine::resolve(g_r.target);
    if (t && petank::is(t)) {
        if (const auto c = petank::chase(t, m.feet)) return c->stage == petank::Stage::OnBase ? at_person_height(t, c->goal) : c->goal;
    }
    const auto at = t ? nav::target_point(t, m.pos) : std::nullopt;
    return at ? std::optional(at_person_height(t, *at)) : std::nullopt;
}

// Once per target that can't be reached: the ground as the map sees it within 4 m of the target,
// one line per 50 cm column that has anything above the player's feet. Each surface: its height
// above the feet, and "no room" if the capsule doesn't fit centred there (not a floor to the map),
// "slope" if too steep, "climbable" if the game's mantle would grab it. Shows which step up the map
// is missing.
std::string g_area_logged;
void log_area(const Me& m, const Vec3& target) {
    if (g_area_logged == g_r.name) return;
    g_area_logged = g_r.name;
    engine::Tracer t = tracer(m);
    if (!t) return;
    const auto& l = g_grid.settings().limits;
    const double cell = g_grid.settings().cell;
    log::write("nav", std::format("area round {} (heights above the player's feet at {:.0f} {:.0f} {:.0f}):", g_r.name, m.feet.x, m.feet.y, m.feet.z));
    int lines = 0;
    for (int i = -8; i <= 8; ++i) {
        for (int j = -8; j <= 8; ++j) {
            const double x = g_grid.centre(g_grid.cell_of(target.x)) + i * cell, y = g_grid.centre(g_grid.cell_of(target.y)) + j * cell;
            std::string row;
            double z = m.feet.z + 600;
            for (int layer = 0; layer < 4 && z > m.feet.z - 100; ++layer) {
                const auto hit = t.line({x, y, z}, {x, y, m.feet.z - 100});
                if (!hit || !hit->blocking) break;
                const double fz = hit->impact.z;
                if (hit->start_penetrating) {
                    z -= 60;
                    continue;
                }
                z = fz - 20;
                if (fz < m.feet.z + 30) break;  // the ground the player is on
                std::string what;
                if (hit->normal.z < l.walkable_floor_z) what = " slope";
                else {
                    const Vec3 c{x, y, fz + l.capsule_half_height + 5};
                    const auto fit = t.capsule(c, c, l.capsule_radius * 0.9, l.capsule_half_height);
                    if (fit && fit->blocking) what = " no room";
                }
                const auto cl = t.climbable({x, y, fz + 40}, {x, y, fz - 20});
                if (cl && cl->blocking) what += " climbable";
                row += std::format("{}{:.0f}{}", row.empty() ? "" : ", ", fz - m.feet.z, what);
            }
            if (row.empty()) continue;
            log::write("nav", std::format("  {:.0f} {:.0f}: {}", x, y, row));
            if (++lines >= 200) return;
        }
    }
}

// Where a search for a target has to get to. A zone or a range: reached once the body is in it. Feet
// from (bottom - body height) to the top touch it, so that span is the goal's height. A trigger zone
// 3.5 m up was "unreachable" to the 2.5 m height window, and the search went through everything
// (13.8 s, Lumière 2026-12-11).
void set_goal(core::PlanRequest& r, const Vec3& target, const std::optional<nav::TargetShape>& s) {
    r.set_target(p3(target));
    // Esquie's middle stays 2.8 m off whatever he stands beside.
    const double wider = std::max(0.0, g_grid.settings().limits.capsule_radius - 50);
    r.goal_radius += wider;
    if (!s) return;
    const double body = 2 * g_grid.settings().limits.capsule_half_height;
    r.goal = {s->centre.x, s->centre.y, s->centre.z - body / 2};
    r.goal_radius = std::max(75.0, s->radius) + wider;
    r.goal_height = s->half_height + body / 2;
}

// ---- Ways past crates ----
// Crates and barrels are solid, and the game shuts passages with them: a chest over Gestral Village is on a path
// closed by four stacks, so "can't find a way" was all the player heard (2026-12-25). When a search has gone
// everywhere without getting there and met some on the way, it looks once more as if they were gone. Such a route
// ends in front of the first one that stands in it, which is named.
constexpr uint64_t kPastLimitMs = 10000;
constexpr double kBeforeCrate = 150;
struct PastCrates {
    bool on = false;
    bool first = false;  // before the ordinary search (g_shut_off)
    uint64_t since = 0;
    std::vector<engine::Ref> crates;
    std::vector<core::Block> boxes;  // of the same
    engine::Ref blocker;             // found: the first one in the way, and the route up to it
    std::vector<core::Waypoint> route;
    bool open = false;               // found a way none of them stands in: it's in g_plan
};
PastCrates g_past;
// Where the target was that crates last shut off. The ordinary search finds that out by going everywhere, 5 to 18 s each
// time, and it was run again at every crate smashed and every step off the route (Gestral Village, 2026-12-25). Smashing
// only opens ways, so from then on the look past the crates, under a second, comes first.
P3 g_shut_off{1e18, 0, 0};
core::NavGrid g_past_grid;
core::Planner g_past_plan;

// Starts it, if the map has met any that still stand.
bool look_past_crates(const Me& m, bool first = false) {
    g_past = {};
    if (m.riding) return false;
    std::vector<uint64_t> columns;
    for (const auto& t : g_things) {
        if (t.breakable && still_there(t) && engine::is_a(engine::resolve(t.ref), kSmashable)) {
            columns.insert(columns.end(), t.columns.begin(), t.columns.end());
            for (uint32_t i : t.made) columns.insert(columns.end(), g_ready.map->things[i].columns.begin(), g_ready.map->things[i].columns.end());
        }
    }
    if (columns.empty()) return false;
    for (Obj a : engine::actors_of_class(m.pawn, kSmashable)) {
        if (engine::bool_prop(a, "IsDestroyed").value_or(false)) continue;
        engine::Call b(a, "GetActorBounds");
        if (b) b.bool_arg("bOnlyCollidingComponents", true);
        if (!b || !b.invoke()) continue;
        const auto at = b.vec("Origin"), e = b.vec("BoxExtent");
        if (!at || !e) continue;
        g_past.crates.push_back(engine::ref(a));
        g_past.boxes.push_back({p3(*at), p3(*e)});
    }
    if (g_past.crates.empty()) return false;
    g_past_grid.over(g_grid, columns);
    g_past_plan.start(g_past_grid, g_plan_request);
    g_past.on = true;
    g_past.first = first;
    g_past.since = now_ms();
    log::write("nav", std::format("{} as if {} crates were gone ({} columns)", first ? "crates shut it off before: looking first" : "no way; looking again", g_past.crates.size(), columns.size()));
    return true;
}

// A piece of that search. True when it's over; g_past.blocker is set if it found a way past one, g_past.open if none is in it.
bool past_crates_frame(const Me& m, int budget_ms) {
    engine::Tracer t = map_tracer(m, g_past.crates);
    auto st = core::PlanStatus::Failed;
    if (t && now_ms() - g_past.since < kPastLimitMs) {
        Probe probe(t, g_grid.settings().limits, Clock::now() + std::chrono::milliseconds(budget_ms));
        st = g_past_plan.run(probe);
        if (st == core::PlanStatus::Searching) return false;
    }
    g_past.on = false;
    std::string found = "none";
    if (st == core::PlanStatus::Found) {
        const auto& l = g_grid.settings().limits;
        if (auto b = core::blocked_by(g_past_plan.route(), g_past.boxes, l.capsule_radius, 2 * l.capsule_half_height, l.step_height, kBeforeCrate)) {
            g_past.blocker = g_past.crates[b->block];
            g_past.route = std::move(b->route);
            const P3& e = g_past.route.back().pos;
            found = std::format("{} at {:.0f} {:.0f} {:.0f} is in it, up to {:.0f} {:.0f} {:.0f}", engine::name(engine::resolve(g_past.blocker)), b->at.x, b->at.y,
                                b->at.z, e.x, e.y, e.z);
        } else {
            g_past.open = true;
        }
    }
    log::write("nav", std::format("the way without crates: {} in {} ms, {} expansions; {}", core::status_id(st), now_ms() - g_past.since,
                                  g_past_plan.expansions(), found));
    if (g_past.open) g_plan = std::move(g_past_plan);
    g_past_plan = {};
    g_past_grid = core::NavGrid{};
    return true;
}

std::string crate_name(engine::Ref r) {
    Obj a = engine::resolve(r);
    return std::string(a ? core::world_target_word(engine::class_name(a)) : strings::world_target_unknown);
}

// A target close by can need a way that goes far off first. Fallen from a high path in Esquie's Nest, the player was
// 45 m from a journal up on it, and the way back began at a grapple point 109 m off: past the 80 m a search looks
// round, so it went through all of that and led to the foot of the shelf (2026-12-27). A search that ends with
// nothing and left ground out past its range looks again over the widest one. The target it did that for keeps it:
// planning again every few seconds would go through the near ground first each time.
// With a ready-made map the whole level is known: the way to a mark 414 m off in Stone Wave Cliffs is 748 m long
// (2026-12-29).
double widest_range() { return g_grid.ready() ? 100000 : 20000; }
P3 g_wide_goal{1e18, 0, 0};
bool can_widen(const Me& m) {
    return g_plan_request.max_range < widest_range() && g_plan.clipped() && !wheel_under(m) && !raft_under(m);
}
bool widen_search(const Me& m) {
    if (!can_widen(m)) return false;
    log::write("nav", std::format("nothing within {:.0f} m, {} expansions; looking up to {:.0f} m off", g_plan_request.max_range / 100, g_plan.expansions(), widest_range() / 100));
    g_wide_goal = g_plan_request.goal;
    g_plan_request.max_range = widest_range();
    g_plan_request.start = p3(m.feet);
    g_plan_request.grounded = !m.falling && !m.custom;
    // Along the way, like a search out of time: the route as far as it goes isn't kept waiting for it.
    g_more.start(g_grid, g_plan_request);
    g_looking_on = true;
    return true;
}

// The search that went on along a partial route, once that route has nothing more to give (its end, or stuck on it):
// carried on standing still, with the bigger share of each frame, up to kSearchMaxMs. Begun again each time instead,
// it never got through a big level (Esquie's Nest, 2026-12-27).
bool g_wait_here = false;
bool resume_search() {
    if (!g_looking_on || g_more.status() != core::PlanStatus::Searching) return false;
    log::write("nav", std::format("the route so far is used up; waiting for the search, {} expansions so far", g_more.expansions()));
    if (g_lead) g_scout_off = true;
    g_lead = false;
    g_plan = std::move(g_more);
    g_more = {};
    g_plan_feet = {g_plan_request.start.x, g_plan_request.start.y, g_plan_request.start.z};
    g_plan_started = now_ms();
    g_planning = true;
    g_looking_on = false;
    g_plan_timer = g_gave_up = g_local = false;
    g_rest.clear();
    g_wait_here = true;
    g_past = {};
    g_r.wps.clear();
    return true;
}

void start_plan(const Me& m, const Vec3& target) {
    g_wait_here = false;
    if (g_aloft) {  // fly_frame points straight at it
        g_planning = g_looking_on = false;
        return;
    }
    keep_map(m);
    g_grid.set_limits(read_limits(m));
    core::PlanRequest r;
    r.start = p3(m.feet);
    if (const Raft* raft = raft_under(m)) {
        // Aboard a platform: from the same place on it at the end it's going to, where the map has it.
        const P3 end = raft->heading == 1 ? raft->way : P3{};
        r.start = {r.start.x - raft->off.x + end.x, r.start.y - raft->off.y + end.y, r.start.z - raft->off.z + end.z};
    }
    r.grounded = !m.falling && !m.custom;
    const auto shape = target_shape_now();
    set_goal(r, target, shape);
    if (!shape && !g_r.point) set_character_goal(r, engine::resolve(g_r.target));
    // Far enough to reach the target, with room to go round: a grapple point 96 m off was beyond the
    // fixed 80 m, and the route stopped at that edge with "no full route" (Lumière, 2026-12-12).
    r.max_range = std::clamp(flat(m.feet, r.goal) + 3000, r.max_range, widest_range());
    if (flat(g_wide_goal, r.goal) < 200 && std::fabs(g_wide_goal.z - r.goal.z) < 150) r.max_range = widest_range();
    // The range reaches round the goal too (PlanRequest::in_range), so up to twice the ground: the range
    // round the start alone took 36,000 steps to search through (Flying Waters, 2026-12-20). The time
    // limit still holds; past it the search goes on along the way.
    r.max_expansions = g_grid.ready() ? 1000000 : 120000;
    skip_bare(r);
    // Where people stand right now: gone round if there's a way. Not the one being walked to.
    std::vector<core::P3> feet;
    for (Obj a : people(m)) {
        engine::Call loc(a, "K2_GetActorLocation");
        if (!loc.invoke()) continue;
        const auto at = loc.vec();
        if (!at) continue;
        const core::P3 f{at->x, at->y, at->z - 90};
        if (flat(f, r.goal) < r.goal_radius + 150) continue;
        if (!r.in_range(f)) continue;
        feet.push_back(f);
    }
    g_grid.set_people(feet, 75);
    g_grid.set_keep_away({}, 0);
    if (Obj t = g_r.point ? Obj{} : engine::resolve(g_r.target); t && petank::is(t)) {
        if (const auto c = petank::chase(t, m.feet); c && c->avoid) g_grid.set_keep_away(p3(*c->avoid), c->avoid_radius);
    }
    g_plan.start(g_grid, r);
    g_plan_request = r;
    g_lead = false;
    g_scout.map().set_people(feet, 75);
    // Its line holds for as long as the target stays: a new search from elsewhere takes it up again where it is.
    if (!same_goal(g_scout.request(), r) || g_scout.stage() == core::Scout::Stage::Sweep) g_scout.stop();
    g_scout.rest();
    g_past = {};
    g_planning = true;
    g_looking_on = false;
    g_plan_timer = g_gave_up = g_local = false;
    g_rest.clear();
    g_plan_target = p3(target);
    g_plan_feet = m.feet;
    g_plan_started = now_ms();
    g_plan_queries = 0;
    g_check_cost = {};
    g_narrow_count = 0;
    g_narrow_examples.clear();
    g_r.last_plan = g_plan_started;
    if (flat(g_shut_off, r.goal) < 200 && std::fabs(g_shut_off.z - r.goal.z) < 150) look_past_crates(m, true);
}

// What the floor check meets going down a column, for the log: each surface a line hits (what, how
// high, how steep) and whether the character fits standing on it.
std::string column_why(const Me& m, double cx, double cy, double top, double bottom) {
    engine::Tracer t = tracer(m);
    if (!t) return " | no traces";
    const auto& l = g_grid.settings().limits;
    std::string why;
    double z = top;
    for (int i = 0; i < 6 && z > bottom; ++i) {
        const auto h = t.line({cx, cy, z}, {cx, cy, bottom});
        if (!h || !h->blocking) {
            why += " | nothing more";
            break;
        }
        why += std::format(" | line hit {} at {:.0f}, normal z {:.2f}{}", engine::name(h->actor), h->impact.z, h->normal.z,
                           h->start_penetrating ? ", started inside" : "");
        if (h->start_penetrating) {
            z -= 60;
            continue;
        }
        // As the floor check (Probe::floors): the body's room from a step up to head height.
        const auto [lift, half] = core::body_check(l, crouch_half_at({cx, cy, h->impact.z}), l.capsule_radius * 0.9);
        const Vec3 c{cx, cy, h->impact.z + lift};
        if (const auto f = t.capsule(c, c, l.capsule_radius * 0.9, half); f && f->blocking) {
            why += std::format(", standing there touches {}", engine::name(f->actor));
        }
        z = h->impact.z - 20;
    }
    return why;
}

// Each drop in a new route, once per place: the columns at its edge, where it lands, and 50 and
// 100 cm further on. Guide told the player to drop 6 m at four edges in upper Lumière, each with an
// invisible wall 1-2 m past the drop (the game puts those along real edges), so the upper floor
// likely goes on past where the map ends it; this shows what the floor check meets there.
void log_drops(const Me& m) {
    static std::set<std::pair<long, long>> logged;
    const auto& w = g_plan.route();
    for (size_t i = 1; i < w.size(); ++i) {
        const auto& a = w[i - 1].pos;
        const auto& b = w[i].pos;
        // Jumps: every 50 cm from take-off to landing, to show whether the gap the map jumped is one
        // (false jumps in Lumière lined up with spots next to curbs and steps, 2026-12-12).
        if (w[i].move == core::Move::Jump || w[i].move == core::Move::SprintJump) {
            if (!logged.insert({std::lround(b.x / 50) + 1000000, std::lround(b.y / 50)}).second) continue;
            const double len = std::hypot(b.x - a.x, b.y - a.y);
            const int steps = std::clamp(static_cast<int>(std::lround(len / 50)), 1, 12);
            log::write("nav", std::format("{} {:.0f} {:.0f} {:.0f} -> {:.0f} {:.0f} {:.0f}{}:", core::move_id(w[i].move), a.x, a.y, a.z, b.x, b.y, b.z,
                                          w[i].standing ? " (standing)" : ""));
            const double top = std::max(a.z, b.z) + 300, bottom = std::min(a.z, b.z) - 300;
            for (int k = 0; k <= steps; ++k) {
                const double f = static_cast<double>(k) / steps;
                const double x = a.x + (b.x - a.x) * f, y = a.y + (b.y - a.y) * f;
                log::write("nav", std::format("  {} {:.0f} {:.0f}{}", k == 0 ? "take-off" : k == steps ? "lands" : "gap", x, y, column_why(m, x, y, top, bottom)));
            }
            continue;
        }
        if (w[i].move != core::Move::Drop) continue;
        if (!logged.insert({std::lround(b.x / 50), std::lround(b.y / 50)}).second) continue;
        const double len = std::max(1.0, std::hypot(b.x - a.x, b.y - a.y));
        const double ux = (b.x - a.x) / len, uy = (b.y - a.y) / len;
        log::write("nav", std::format("drop {:.0f} {:.0f} {:.0f} -> {:.0f} {:.0f} {:.0f}:", a.x, a.y, a.z, b.x, b.y, b.z));
        const struct { const char* what; double x, y; } cols[] = {
            {"edge", a.x, a.y}, {"lands", b.x, b.y}, {"+50", b.x + ux * 50, b.y + uy * 50}, {"+100", b.x + ux * 100, b.y + uy * 100}};
        for (const auto& c : cols) {
            log::write("nav", std::format("  {} {:.0f} {:.0f}{}", c.what, c.x, c.y, column_why(m, c.x, c.y, a.z + 300, b.z - 100)));
        }
    }
}

// What the game's own zones have at the end of a way that stops short, on the world map: rough ground or water,
// both of which show. Looked for from there 2 m towards the target.
std::string_view barrier(const Me& m, const P3& end, const Vec3& target) {
    if (!on_world_map(m.controller)) return {};
    if (const auto known = past_words(past_to(m, g_plan_request)); !known.empty()) return known;
    engine::Overlap o(m.pawn, kZoneObjects);
    const double d = std::max(1.0, flat(end, p3(target))), step = std::min(d, 200.0) + (m.riding ? m.radius : 0);
    bool rough = false, water = false, deep = false;
    for (Obj a : o.at({end.x + (target.x - end.x) / d * step, end.y + (target.y - end.y) / d * step, end.z + 100}, 100, 150)) {
        const auto k = zone_kind(a);
        rough = rough || k == core::Zone::Rough;
        water = water || k == core::Zone::Water;
        deep = deep || k == core::Zone::DeepWater;
    }
    if (rough && !m.riding) return strings::rough_ground;
    if ((water || deep) && !(m.riding && g_ride.skills.water)) return strings::water_ahead;
    if (deep && !core::rideable(core::Zone::DeepWater, g_ride.skills)) return strings::deep_water_ahead;
    return {};
}

// In front of what stands in the way: name it, once for each.
void at_blocker(const Me& m, const Vec3& target) {
    g_r.dead_end = p3(m.feet);
    g_r.dead_end_target = p3(target);
    if (g_r.told_blocker == g_r.blocker && !g_r.walking) return;
    g_r.told_blocker = g_r.blocker;
    Obj a = engine::resolve(g_r.blocker);
    engine::Call loc(a, "K2_GetActorLocation");
    const auto at = loc && loc.invoke() ? loc.vec() : std::nullopt;
    if (at) {  // which way and how far is in what's said: guide_frame needn't say it again
        g_r.gate.update(now_ms(), word_bearing(m, p3(*at)));
        g_r.countdown.reset();
        g_r.countdown.said(static_cast<int>(std::lround(flat(m.feet, p3(*at)) / 100)));
        g_r.said_distance = true;
    }
    const std::string say = strings::blocks_the_way(crate_name(g_r.blocker), at ? nav::offset_to(*at) : std::string());
    if (g_r.walking) stop(say, speech::Kind::Event);
    else speech::speak(say, speech::Kind::Event);
}

// How the search for a route is going ([speech] say_search).
void say_search(std::string_view news) {
    if (g_cfg.say_search) speech::speak(news, speech::Kind::Event);
    else log::write("nav", std::format("not said, turned off: {}", news));
}

void adopt_route(const Me& m, const Vec3& target, core::PlanStatus st) {
    std::string pts;
    for (const auto& w : g_past.blocker.p ? g_past.route : g_plan.route()) pts += std::format(" {}({:.0f} {:.0f} {:.0f})", core::move_id(w.move), w.pos.x, w.pos.y, w.pos.z);
    log::write("nav", std::format("route {} in {} ms, {} expansions, {} world queries, {} columns mapped:{}", core::status_id(st),
                                  now_ms() - g_plan_started, g_plan.expansions(), g_plan_queries, g_grid.column_count(), pts));
    if (const std::string costs = check_costs(g_check_cost); !costs.empty() && now_ms() - g_plan_started > 1000) log::write("nav", "the search's time: " + costs);
    g_check_cost = {};
    if (g_narrow_count > 0) {
        log::write("nav", std::format("too narrow for the body: {} steps the thin lines allowed:{}{}", g_narrow_count, g_narrow_examples,
                                      g_narrow_count > 4 ? " ..." : ""));
    }
    // Once per column: standing still, every replan would log the same lines again.
    static uint64_t last_start_column = 0;
    const uint64_t start_column = (static_cast<uint64_t>(static_cast<uint32_t>(g_grid.cell_of(m.feet.x))) << 32) |
                                  static_cast<uint32_t>(g_grid.cell_of(m.feet.y));
    if (g_plan.start_guessed() && start_column != last_start_column) {
        last_start_column = start_column;
        // What the map has under the feet, to find what it missed.
        std::string fl;
        if (const auto* c = g_grid.cached_column(g_grid.cell_of(m.feet.x), g_grid.cell_of(m.feet.y))) {
            for (double f : *c) fl += std::format(" {:.0f}", f);
        }
        log::write("nav", std::format("route start: no floor mapped at the feet ({:.0f}); floors in that column:{}", m.feet.z, fl.empty() ? " none" : fl));
        // Why: trace that column again and name what the floor check meets.
        const double cx = g_grid.centre(g_grid.cell_of(m.feet.x)), cy = g_grid.centre(g_grid.cell_of(m.feet.y));
        log::write("nav", std::format("route start: column {:.0f} {:.0f}{}", cx, cy, column_why(m, cx, cy, m.feet.z + 300, m.feet.z - 300)));
    }
    log_drops(m);
    // The 4 s to get on by begin with the way out, not with the search for it: autowalk gave up 0.1 s after it was found
    // (Yellow Harvest, 2026-12-29).
    if (g_r.stuck_plan) g_r.last_progress = now_ms();
    g_r.stuck_plan = false;
    g_r.straight = st == core::PlanStatus::Failed || g_plan.route().size() < 2;
    g_r.partial = st == core::PlanStatus::Partial;
    g_r.blocker = g_past.blocker;
    g_r.blocked_map = g_remapped;
    if (g_r.blocker.p) {
        g_r.straight = false;
        g_shut_off = g_plan_request.goal;
        engine::Call loc(engine::resolve(g_r.blocker), "K2_GetActorLocation");
        const auto at = loc && loc.invoke() ? loc.vec() : std::nullopt;
        g_r.blocker_at = at ? p3(*at) : g_past.route.back().pos;
    } else if (st == core::PlanStatus::Found) {
        g_shut_off = {1e18, 0, 0};
    }
    if (g_r.straight) {
        g_r.wps = {core::Waypoint{p3(m.feet)}, core::Waypoint{p3(target)}};
        if (!g_r.said_none) {
            g_r.said_none = true;
            speech::speak(strings::route_none, speech::Kind::Event);
        }
    } else {
        g_r.wps = g_r.blocker.p ? g_past.route : g_plan.route();
        g_r.wps.insert(g_r.wps.end(), g_rest.begin(), g_rest.end());
        g_rest.clear();
        if (g_r.blocker.p) {
            if (!(g_r.told_blocker == g_r.blocker) && !(g_r.warned_blocker == g_r.blocker) && flat(m.feet, g_r.wps.back().pos) >= 150) {
                g_r.warned_blocker = g_r.blocker;
                speech::speak(strings::way_blocked(crate_name(g_r.blocker)), speech::Kind::Event);
            }
        } else if (g_r.partial && !g_r.said_partial && !g_lead) {
            g_r.said_partial = true;
            core::MessageBuilder mb;
            const std::string_view news = g_looking_on ? strings::route_partial_looking : strings::route_partial;
            if (g_cfg.say_search) mb.add(news);
            else log::write("nav", std::format("not said, turned off: {}", news));
            const bool at_end = flat(m.feet, g_r.wps.back().pos) < 150;  // said below, then
            if (const auto what = past_words(past_to(m, g_plan_request)); !what.empty() && !g_r.said_past && !at_end) {
                g_r.said_past = true;
                mb.add(strings::route_past(what));
            }
            if (const std::string text = mb.build(); !text.empty()) speech::speak(text, speech::Kind::Event);
        }
        if ((g_r.announce_shorter || g_r.announce_found) && st == core::PlanStatus::Found) say_search(g_r.announce_shorter ? strings::route_shorter : strings::route_full_found);
    }
    g_r.announce_found = g_r.announce_shorter = false;
    g_r.next = 1;
    reset_act();
    // A partial route that ends where the player already is: nowhere further to go.
    g_r.dead_end = {1e18, 0, 0};
    if (g_r.blocker.p) {
        if (flat(m.feet, g_r.wps.back().pos) < 150) at_blocker(m, target);
    } else if (g_r.partial && !g_lead && flat(m.feet, g_r.wps.back().pos) < 150) {
        g_r.dead_end = p3(m.feet);
        g_r.dead_end_target = p3(target);
        log::write("nav", "the route can't get any closer from here; searching again once you or the target move 2 m");
        if (flat(m.feet, p3(target)) < 1000) log_area(m, target);
        // Say where the target is from here, if it's overhead or underfoot: a ledge the route
        // couldn't find a way onto.
        core::MessageBuilder mb;
        mb.add(strings::route_no_further);
        const double rise = target.z - m.feet.z;
        if (std::fabs(rise) >= 200 && flat(m.feet, p3(target)) < 1000) {
            mb.add(strings::target_height(static_cast<int>(std::lround(std::fabs(rise) / 100)), rise > 0));
        }
        mb.add(barrier(m, p3(m.feet), target));
        if (const auto shut = doors::shut_near(m.feet, m.pawn); shut && !(shut->ref == g_r.target)) {
            log::write("nav", std::format("the route ends by a shut door: {}", shut->words));
            mb.add(shut->words);
        }
        if (g_r.walking) {
            stop(mb.build(), speech::Kind::Event);
        } else if (!g_r.said_no_further) {
            g_r.said_no_further = true;
            speech::speak(mb.build(), speech::Kind::Event);
        }
    }
}

void Probe::too_narrow(const P3& a, const P3& b) {
    if (++g_narrow_count <= 4) g_narrow_examples += std::format(" ({:.0f} {:.0f} {:.0f})->({:.0f} {:.0f})", a.x, a.y, a.z, b.x, b.y);
}

// The walking leg of `route` the player stands beside, if any: as wide off it as the route check allows Esquie, and a metre on foot.
std::optional<size_t> leg_beside(const Me& m, const std::vector<core::Waypoint>& route) {
    std::optional<size_t> best;
    double nearest = m.riding ? 600 : 100;
    const double high = m.riding ? 300 : g_grid.settings().limits.step_height + 15;
    for (size_t i = 1; i < route.size(); ++i) {
        if (route[i].move != Move::Walk) continue;
        const P3 &a = route[i - 1].pos, &b = route[i].pos;
        const double lx = b.x - a.x, ly = b.y - a.y, l2 = std::max(1.0, lx * lx + ly * ly);
        const double t = std::clamp(((m.feet.x - a.x) * lx + (m.feet.y - a.y) * ly) / l2, 0.0, 1.0);
        const double off = std::hypot(m.feet.x - (a.x + lx * t), m.feet.y - (a.y + ly * t));
        if (off <= nearest && std::fabs(m.feet.z - (a.z + (b.z - a.z) * t)) <= high) nearest = off, best = i;
    }
    return best;
}

// Every few seconds the route is looked for again from where the player is: they never walk it exactly, and guide has to
// lead on from there. All the way to a target 300 m off that took 4 to 10 s, came too late and was thrown away, so guide
// pointed from beside the old route, into walls (Yellow Harvest, 2026-12-28). Only as far as a point of the route some
// 15 m ahead it takes milliseconds. False if too little of the route is left for that.
constexpr double kRejoinAhead = 1500, kRejoinBeyond = 1000;
constexpr uint64_t kRejoinMs = 3000;
bool start_local(const Me& m, const Vec3& target) {
    if (g_r.partial || g_r.straight || g_r.blocker.p || flat(p3(target), g_r.route_target) > 100) return false;
    const auto k = core::rejoin_at(g_r.wps, g_r.next, p3(m.feet), m.riding ? 4000 : kRejoinAhead, kRejoinBeyond);
    if (!k) return false;
    std::vector<core::Waypoint> rest(g_r.wps.begin() + static_cast<std::ptrdiff_t>(*k), g_r.wps.end());
    start_plan(m, target);
    if (!g_planning || g_past.on) return true;
    core::PlanRequest r = g_plan_request;
    r.goal = rest.front().pos;
    r.goal_radius = std::max(60.0, g_grid.settings().cell);
    r.goal_height = 60;
    r.max_range = flat(r.start, r.goal) + 2000;
    r.max_expansions = 8000;
    g_plan.start(g_grid, r);
    g_rest = std::move(rest);
    g_local = true;
    return true;
}

// ---- The quick way ----
// While the whole search in small squares is at it, turns go to a sweep in big ones and a strip along the way that finds
// (core/scout.h). Guide sets off on its first stretch; the next ones are looked at along the way, and the whole search
// goes on behind it for a shorter one.
constexpr uint64_t kScoutAfterMs = 300;     // known ground is quicker without it
constexpr uint64_t kScoutDetourMs = 6000;   // a long way round waits this long for a better one

double left_of(const std::vector<core::Waypoint>& w, size_t from) {
    double d = 0;
    for (size_t i = from + 1; i < w.size(); ++i) d += flat(w[i - 1].pos, w[i].pos);
    return d;
}

bool scout_wanted(const Me& m, uint64_t searching) {
    return !g_scout_off && !g_grid.made(g_grid.column_at(g_plan_request.goal)) && searching > kScoutAfterMs && !g_plan_timer && !g_past.on && g_r.doubt.empty() && g_r.wps.empty() && !m.riding && !g_aloft &&
           !m.falling && !m.custom && g_r.chase == petank::Stage::None && !race::counting() && !race::running() && !wheel_under(m) && !raft_under(m) &&
           g_plan.status() == core::PlanStatus::Searching && g_scout.stage() != core::Scout::Stage::None;
}

void adopt_route(const Me& m, const Vec3& target, core::PlanStatus st);

// A turn of it for a route that isn't there yet. False when it has nothing to do.
bool scout_frame(const Me& m, const Vec3& target, uint64_t searching, engine::Tracer& t, int budget_ms) {
    using Stage = core::Scout::Stage;
    static uint64_t began = 0;
    if (g_scout.stage() == Stage::Idle) {
        g_scout.set_limits(read_limits(m));
        core::PlanRequest r = g_plan_request;
        r.start = p3(m.feet);
        g_scout.start(r);
        began = now_ms();
    }
    Probe probe(t, g_grid.settings().limits, Clock::now() + std::chrono::milliseconds(budget_ms));
    if (g_scout.stage() == Stage::Sweep && !g_scout.zooming()) {
        if (g_scout.sweep(probe) == Stage::Sweep) return true;
        log::write("nav", std::format("quick look for {}: {} in {} ms, {} big squares, {:.0f} m", g_r.name, g_scout.stage() == Stage::Line ? "a way" : "none",
                                      now_ms() - began, g_scout.places(), g_scout.length() / 100));
        return true;
    }
    if (searching < kScoutDetourMs && g_scout.length() > 1.5 * flat(m.feet, g_plan_request.goal) + 2000) return false;
    if (!g_scout.zooming()) g_scout.zoom(g_grid, p3(m.feet));
    const auto st = g_scout.run(probe);
    if (st == core::PlanStatus::Searching) return true;
    if (st != core::PlanStatus::Found) {
        log::write("nav", "quick look: that way isn't there in small squares; the whole search decides");
        return false;
    }
    if (flat(m.feet, g_scout.from()) > 150 || std::fabs(m.feet.z - g_scout.from().z) > 60) return true;  // moved on meanwhile: again from here
    log::write("nav", std::format("quick look: setting off after {} ms, {:.0f} m of it seen, {:.0f} m to come; the whole search goes on, {} expansions so far", searching,
                                  left_of(g_scout.route(), 0) / 100, g_scout.left() / 100, g_plan.expansions()));
    g_more = std::move(g_plan);
    g_plan = g_scout.zoomed();
    g_planning = false;
    g_looking_on = g_lead = true;
    g_lead_back = false;
    g_plan_took = kScoutDetourMs;  // a regular check goes only a little way ahead
    g_stale_restarts = 0;
    g_r.route_target = g_plan_target;
    adopt_route(m, target, g_scout.to_goal() ? core::PlanStatus::Found : core::PlanStatus::Partial);
    return true;
}

// The next stretch, while the player is on the way. True if it took this turn.
bool lead_frame(const Me& m, const Vec3& target) {
    if (!g_lead || g_planning) return false;
    if (flat(p3(target), g_r.route_target) > 200) {  // it went elsewhere
        g_lead = false;
        g_r.wps.clear();
        start_plan(m, target);
        return true;
    }
    if (!g_lead_back && !g_r.partial) {  // all of it seen
        if (!g_looking_on) g_lead = false;
        return false;
    }
    static bool ours = false;
    ours = !ours;
    if (!ours && g_looking_on && g_more.status() == core::PlanStatus::Searching) return false;
    if (g_r.wps.empty() || (g_lead_back && (m.falling || m.custom))) return false;
    if (!g_scout.zooming()) g_scout.zoom(g_grid, g_lead_back ? p3(m.feet) : g_r.wps.back().pos);
    engine::Tracer t = map_tracer(m);
    if (!t) return false;
    Probe probe(t, g_grid.settings().limits, Clock::now() + std::chrono::milliseconds(kMoreBudgetMs));
    const auto st = g_scout.run(probe);
    if (st == core::PlanStatus::Searching) return true;
    if (st != core::PlanStatus::Found) {
        // The route so far stays, and the whole search takes over at its end.
        log::write("nav", "quick look: the way ahead isn't there in small squares; the whole search decides");
        g_lead = false;
        g_scout_off = true;
        if (g_lead_back) {
            g_lead_back = false;
            if (!resume_search()) {
                g_r.wps.clear();
                start_plan(m, target);
            }
        }
        return true;
    }
    const auto& w = g_scout.route();
    if (g_lead_back) {
        if (flat(m.feet, g_scout.from()) > 150) return true;  // again from here
        g_lead_back = false;
        g_r.wps = w;
        g_r.next = 1;
        reset_act();
    } else {
        g_r.wps.insert(g_r.wps.end(), w.begin() + (w.empty() ? 0 : 1), w.end());
    }
    g_r.partial = !g_scout.to_goal();
    g_r.last_plan = now_ms();
    log::write("nav", std::format("quick look: {:.0f} m more seen, {:.0f} m to come", left_of(w, 0) / 100, g_scout.left() / 100));
    return true;
}

double along_route(const Me& m, size_t to);

// The whole search found its way while guide leads along the quick one: taken only if it's clearly shorter from here.
bool shorter_way(const Me& m) {
    const auto& w = g_more.route();
    // From its start, or a point of it close by. From any of them, one across a gap from the player made a way of 160 m
    // look like 108 (Yellow Harvest, 2026-12-28).
    double best = 1e18;
    for (size_t i = 0; i < w.size(); ++i) {
        if (i && (flat(m.feet, w[i].pos) > 500 || std::fabs(m.feet.z - w[i].pos.z) > 200)) continue;
        best = std::min(best, flat(m.feet, w[i].pos) + left_of(w, i));
    }
    const double ours = along_route(m, g_r.wps.size() - 1) + (g_r.partial ? g_scout.left() : 0);
    log::write("nav", std::format("the whole search is done, {} expansions: {:.0f} m that way, {:.0f} m this way", g_more.expansions(), best / 100, ours / 100));
    return best + 1000 < ours && best < 0.8 * ours;
}

void local_frame(const Me& m, const Vec3& target, engine::Tracer& t) {
    Probe probe(t, g_grid.settings().limits, Clock::now() + std::chrono::milliseconds(kMapBudgetMs));
    const auto st = g_plan.run(probe);
    g_plan_queries += probe.queries;
    const uint64_t took = now_ms() - g_plan_started;
    if (st == core::PlanStatus::Searching && took < kRejoinMs) return;
    g_planning = g_local = false;
    // One point only: the place ahead is right here, the route having come round to it.
    if (st == core::PlanStatus::Found && g_plan.route().size() >= 2) {
        g_local_failed = 0;
        const double moved = flat(m.feet, p3(g_plan_feet)), rose = std::fabs(m.feet.z - g_plan_feet.z);
        const bool off = moved > 300 || rose > g_grid.settings().limits.step_height + 15;
        const auto joined = off ? leg_beside(m, g_plan.route()) : std::nullopt;
        if (m.falling || m.custom || (off && !joined)) {  // from somewhere else by now: the next look is soon
            g_rest.clear();
            return;
        }
        adopt_route(m, target, st);
        if (joined && *joined < g_r.wps.size()) g_r.next = *joined;
        return;
    }
    g_rest.clear();
    ++g_local_failed;
    log::write("nav", std::format("no way back to the route ahead: {} in {} ms, {} expansions", core::status_id(st), took, g_plan.expansions()));
    if (!g_plan_timer) start_plan(m, target);  // off the route: all of it, then
}

void plan_frame(const Me& m, const Vec3& target) {
    if (!g_planning) return;
    engine::Tracer t = map_tracer(m);
    if (!t) {
        log::warn("nav: collision traces unavailable; pointing straight");
        g_planning = false;
        adopt_route(m, target, core::PlanStatus::Failed);
        return;
    }
    if (g_local) return local_frame(m, target, t);
    // A long search (a far target, or one the map can't reach) stops after kSearchLimitMs with the best
    // route so far. With no route yet, the player hears that it's still looking rather than silence.
    const uint64_t searching = now_ms() - g_plan_started;
    // The player is moving on meanwhile (guide has nothing to stop them with): its partial route would begin where they no
    // longer are. So it isn't cut short and begun again, three times 15 s each before (riding, 2026-12-27).
    if (searching > kSearchLimitMs && !g_wait_here && !g_plan_timer && g_plan.status() == core::PlanStatus::Searching && flat(m.feet, p3(g_plan_feet)) > 300) {
        g_wait_here = true;
        log::write("nav", std::format("the player is on the move: the search goes on, {} expansions so far", g_plan.expansions()));
    }
    // A regular check of a route being followed: that route stays. The check's own, as far as it got, took its place.
    if (searching > kSearchLimitMs && g_plan_timer && !g_past.on && g_plan.status() == core::PlanStatus::Searching && g_r.next < g_r.wps.size()) {
        log::write("nav", std::format("timed search out of time, {} expansions: route kept", g_plan.expansions()));
        g_planning = g_plan_timer = false;
        g_plan_took = searching;
        g_r.last_plan = now_ms();
        return;
    }
    // But not while the player is already at the end of that route: then it goes on up to kSearchMaxMs.
    if (g_plan.status() == core::PlanStatus::Searching && !g_looking_on &&
        (searching > kSearchMaxMs || (searching > kSearchLimitMs && !g_wait_here && flat(m.feet, g_plan.best_spot()) >= 150))) {
        if (searching <= kSearchMaxMs) {
            g_more = g_plan;
            g_looking_on = true;
            log::write("nav", "search out of time; going on with it along the way");
        }
        g_plan.give_up();
        g_gave_up = true;  // its route so far may take more frames to straighten
    }
    const bool asked = !g_r.doubt.empty();
    if (searching > 4000 && !asked && !g_r.said_past && g_r.wps.empty() && g_crossing.done) {
        if (const auto what = past_words(past_to(m, g_plan_request)); !what.empty()) {
            g_r.said_past = true;
            g_r.said_searching = now_ms();
            speech::speak(strings::route_past_looking(what), speech::Kind::Event);
        }
    }
    if (searching > 2000 && g_r.wps.empty() && (g_r.said_searching == 0 || now_ms() - g_r.said_searching > 15000)) {
        g_r.said_searching = now_ms();
        say_search(strings::route_searching);
    }
    // While there's no route yet the player is waiting on it, so the search gets more of each frame.
    const int budget = g_r.wps.empty() ? kWaitBudgetMs : kMapBudgetMs;
    // Whether rough ground or water is in the way: before a place already known as out of reach is refused, so the
    // refusal can say it, and by turns with a search that takes long.
    static bool ours = false;
    ours = !ours;
    // Riding, his own search needs all the turns at first: a step on new ground takes him some 5 ms, and with half of them
    // it hadn't got there after 13 s (2026-12-28).
    if (!g_plan_timer && ((asked && searching < 4000) || (searching > (m.riding ? 15000u : 1000u) && ours)) && crossing_frame(m, g_plan_request, budget)) return;
    static bool scouts = false;
    scouts = !scouts;
    if (scouts && scout_wanted(m, searching) && scout_frame(m, target, searching, t, budget)) return;
    auto st = g_plan.status();
    if (g_past.on) {
        const bool first = g_past.first;
        if (!past_crates_frame(m, budget)) return;
        if (first && !g_past.blocker.p && !g_past.open) {  // no crate in the way any more: the ordinary search
            g_past = {};
            g_plan_started = now_ms();
            return;
        }
        // A way with no crate in it is the way, whatever the ordinary search ran out of. It was thrown away for that
        // one's dead end, with "no full route yet" (Yellow Harvest, 2026-12-28).
        st = g_past.open ? core::PlanStatus::Found : core::PlanStatus::Partial;
    } else {
        Probe probe(t, g_grid.settings().limits, Clock::now() + std::chrono::milliseconds(budget));
        st = g_plan.run(probe);
        g_plan_queries += probe.queries;
        if (st == core::PlanStatus::Searching) return;
        // Everywhere has been looked at, not cut short. With a ready-made map further off comes first: that's quicker than
        // supposing the crates gone, which took 5 s before a way with none in it was found (Ancient Sanctuary, 2026-12-30).
        const bool wider = g_grid.ready() && !m.falling && !m.custom && can_widen(m);
        if (st == core::PlanStatus::Partial && !g_gave_up && !wider && look_past_crates(m)) return;
    }
    if (st == core::PlanStatus::Partial && !g_gave_up && !g_past.blocker.p && !m.falling && !m.custom && widen_search(m)) {
        // Already where that route ends, or asked for although no way was known: wait for it here. That answered from the
        // search before, the moment the wider one began (Ancient Sanctuary, 2026-12-30).
        if ((flat(m.feet, g_plan.best_spot()) < 150 || !g_r.doubt.empty()) && resume_search()) {
            g_plan_feet = m.feet;
            return;
        }
    }
    g_planning = false;
    g_plan_took = now_ms() - g_plan_started;
    // The player moved on while it searched: a route from where they were is wrong from where they
    // are. A 4.7 s search began on a ledge 90 cm up; they'd jumped off by the time guide said
    // "drop down, about 1 metre" (Lumière 2026-12-10). Search again from here (the map is kept, so
    // it's quicker), at most twice in a row so a player who keeps moving still gets a route.
    const double moved = std::hypot(m.feet.x - g_plan_feet.x, m.feet.y - g_plan_feet.y), rose = m.feet.z - g_plan_feet.z;
    // A check on the timer whose answer comes too late: the route being followed still goes to the same
    // place, so keep it. Taking the late one would lead back to where the search began.
    if (g_plan_timer && moved > 300 && !g_r.wps.empty() && flat(g_plan_target, g_r.route_target) < 100) {
        log::write("nav", std::format("timed search took {} ms and the player moved {:.0f} cm: route kept", now_ms() - g_plan_started, moved));
        g_stale_restarts = 0;
        g_r.last_plan = now_ms();
        return;
    }
    // Unless they went the same way: then it's joined where they are.
    const auto joined = st == core::PlanStatus::Found && moved > 300 && !g_past.blocker.p ? leg_beside(m, g_plan.route()) : std::nullopt;
    if (!joined && st != core::PlanStatus::Failed && g_stale_restarts < 2 && !m.falling && !m.custom && !wheel_under(m) && !raft_under(m) &&
        (moved > 300 || std::fabs(rose) > g_grid.settings().limits.step_height + 15)) {
        ++g_stale_restarts;
        log::write("nav", std::format("route out of date: moved {:.0f} cm, {:+.0f} cm in height while searching; searching again", moved, rose));
        const bool waiting = g_wait_here;
        start_plan(m, target);
        g_wait_here = waiting;
        return;
    }
    g_stale_restarts = 0;
    if (!g_r.doubt.empty()) {
        if (st != core::PlanStatus::Found && !g_past.blocker.p) {
            std::string why = g_r.doubt;
            const auto past = past_words(past_to(m, g_plan_request));
            if (const auto i = why.find(strings::no_way); i != std::string::npos && !past.empty()) why.replace(i, strings::no_way.size(), past);
            refused = g_r.target;
            refused_at = g_r.point;
            refused_when = now_ms();
            log::write("nav", std::format("still no way, {} expansions", g_plan.expansions()));
            core::MessageBuilder mb;
            mb.add(why);
            if (const auto what = barrier(m, g_plan.best_spot(), target); why.find(what) == std::string::npos) mb.add(what);
            stop(mb.build(), speech::Kind::Answer);
            return;
        }
        g_r.doubt.clear();
        if (!g_past.blocker.p) {
            log::write("nav", "there is a way now: the survey starts again");
            g_map_cleared = true;
        }
        speech::speak(g_r.walking ? strings::walking_to(g_r.name) : strings::guiding_to(g_r.name), speech::Kind::Answer);
    }
    if (st != core::PlanStatus::Partial) g_looking_on = false;  // it finished just as its time ran out
    g_r.route_target = g_plan_target;
    adopt_route(m, target, st);
    if (joined && *joined < g_r.wps.size()) {
        g_r.next = *joined;
        log::write("nav", std::format("moved {:.0f} cm while searching: joined the route at its leg {}", moved, *joined));
    }
}

// The search that ran out of time, carried on while the player follows its partial route. Once it
// finds the way, the route is planned again from where the player is now: the ground is mapped by
// then, so that's quick.
void look_on_frame(const Me& m, const Vec3& target, bool in_move) {
    if (lead_frame(m, target)) return;
    if (!g_looking_on || g_planning) return;
    if (g_more.status() == core::PlanStatus::Searching) {
        engine::Tracer t = map_tracer(m);
        if (!t) return;
        Probe probe(t, g_grid.settings().limits, Clock::now() + std::chrono::milliseconds(kMoreBudgetMs));
        g_more.run(probe);
        return;
    }
    if (g_more.status() == core::PlanStatus::Found) {
        if (in_move) return;  // after the jump, climb or rope
        if (g_lead && !shorter_way(m)) {
            g_looking_on = false;
            return;
        }
        if (g_lead) {
            g_scout_off = true;
            g_r.announce_shorter = true;
            g_r.wps.clear();
            start_plan(m, target);
            return;
        }
        log::write("nav", std::format("the search found the full way, {} expansions; planning from here", g_more.expansions()));
        g_r.announce_found = true;
        g_r.wps.clear();  // autowalk waits for it, and the search gets the bigger share of each frame
        start_plan(m, target);
    } else {
        log::write("nav", std::format("the search ended without a full way, {} expansions", g_more.expansions()));
        if (g_lead) {  // it has one
            g_looking_on = false;
            return;
        }
        // It went everywhere: is it crates?
        g_plan = g_more;
        g_plan_target = p3(target);
        g_plan_feet = m.feet;
        g_plan_started = now_ms();
        g_plan_request.start = p3(m.feet);
        g_plan_request.grounded = !m.falling && !m.custom;
        if (look_past_crates(m)) g_planning = true, g_plan_timer = false;
        else if (!in_move && widen_search(m)) return;
    }
    g_looking_on = false;
}

// Distance along the route from the player to waypoint `to` (to >= next).
// Where guide's direction points: about 5 m along the route rather than at the next corner point.
// Walking straight past a corner point a little to one side swung its bearing from "ahead" to
// "ahead right" and back as the route moved on to the next point (Lumière, 2026-12-10). It stops
// short at a turn sharper than 45 degrees and at a move (jump, climb, drop), so those still get
// pointed at.
P3 guide_aim(const Me& m) {
    constexpr double kTurnDeg = 45, kNearCm = 200;
    const double kLookM = race::running() ? 800 : 500;  // sprinted: about as long ahead
    const auto& w = g_r.wps;
    size_t i = g_r.next;
    auto kept = [&](size_t k) { return core::tight_corner(w, k) || w[k].corner == core::Waypoint::Corner::Strips; };
    // Walking points under the feet are passed over: a new route starts at the point the player
    // stands on, and advance() moves past it only once the player moves. Aimed at, it kept guide
    // under its 2 m quiet distance, words and beacon both, until the stick moved (2026-12-15). A
    // move's take-off point (the next step isn't a walk) is kept.
    // So is a tight corner, until it's reached: passed over, the aim led past the low part of a step.
    while (i + 1 < w.size() && w[i + 1].move == Move::Walk && flat(m.feet, w[i].pos) < kNearCm && !kept(i)) ++i;
    double dx = w[i].pos.x - m.feet.x, dy = w[i].pos.y - m.feet.y;
    double dist = std::hypot(dx, dy);
    while (dist < kLookM && i + 1 < w.size() && w[i + 1].move == Move::Walk && !kept(i)) {
        const double lx = w[i + 1].pos.x - w[i].pos.x, ly = w[i + 1].pos.y - w[i].pos.y, len = std::hypot(lx, ly);
        if (len < 1) {
            ++i;
            continue;
        }
        const double hl = std::hypot(dx, dy);
        if (hl > 1) {
            const double cosang = (dx * lx + dy * ly) / (hl * len);
            if (cosang < std::cos(kTurnDeg * std::numbers::pi / 180.0)) break;  // a corner: point at it
        }
        if (dist + len >= kLookM) {
            const double f = (kLookM - dist) / len;
            const P3& a = w[i].pos;
            return {a.x + lx * f, a.y + ly * f, a.z + (w[i + 1].pos.z - a.z) * f};
        }
        dist += len;
        dx = lx;
        dy = ly;
        ++i;
    }
    return w[i].pos;
}

double along_route(const Me& m, size_t to) {
    if (g_r.next >= g_r.wps.size()) return 0;
    double d = flat(m.feet, g_r.wps[g_r.next].pos);
    for (size_t i = g_r.next; i < to && i + 1 < g_r.wps.size(); ++i) d += flat(g_r.wps[i].pos, g_r.wps[i + 1].pos);
    return d;
}

// Moves the route on past waypoints reached. Walking legs count as reached a little early, and as
// passed once the player is beyond them towards the next one; a move's landing only once the move
// is over.
// Landed from a jump at the landing's height, level with it or past it along the jump, and not far
// off to the side. Jumps often go further than planned (the plan assumes a short one: sprint jumps
// planned over 2.5 m flew 4.2-4.4 m and landed fine, but were judged "landed short").
bool landed_past(const Me& m, const P3& from, const P3& to) {
    const double dx = to.x - from.x, dy = to.y - from.y, len = std::max(1.0, std::hypot(dx, dy));
    const double along = ((m.feet.x - from.x) * dx + (m.feet.y - from.y) * dy) / len;
    const double side = std::fabs((m.feet.x - from.x) * dy - (m.feet.y - from.y) * dx) / len;
    return along > len - 120 && side < 150 && std::fabs(m.feet.z - to.z) < 120 && !m.falling && !m.custom;
}

bool straight_on(const P3& from, const P3& to, const P3& next);

// Whether the player can walk straight there from here.
bool clear_way(const Me& m, const P3& to) {
    engine::Tracer t = map_tracer(m);
    if (!t) return true;
    Probe probe(t, g_grid.settings().limits, Clock::now() + std::chrono::seconds(1));
    probe.what_if({});  // only a look: what it meets isn't the map's
    return core::straight_way(probe, g_grid.settings().limits, p3(m.feet), to);
}

// guide_aim, where the player can walk to it in a straight line. It lies up to 5 m along the route, past corners it
// passes over, and with the player beside the route a wall can stand between: guide led into it (2026-12-28). Then the
// next point of the route, or the route itself beside the player.
P3 clear_aim(const Me& m) {
    const uint64_t now = now_ms();
    const auto& w = g_r.wps;
    const P3 usual = guide_aim(m);
    if (m.riding || m.falling || m.custom || g_r.straight || g_r.next == 0 || w[g_r.next].move != Move::Walk) {
        g_r.aim_short = g_r.aim_shut = false;
        return usual;
    }
    if (g_r.aim_next == g_r.next && now - g_r.aim_at < 200) return g_r.aim_short ? g_r.aim : usual;
    g_r.aim_at = now;
    g_r.aim_next = g_r.next;
    g_r.aim = usual;
    g_r.aim_short = g_r.aim_shut = false;
    if (clear_way(m, usual)) return usual;
    const P3 &a = w[g_r.next - 1].pos, &b = w[g_r.next].pos;
    const double lx = b.x - a.x, ly = b.y - a.y, len = std::max(1.0, std::hypot(lx, ly));
    const double along = ((m.feet.x - a.x) * lx + (m.feet.y - a.y) * ly) / len;
    for (const double at : {len, along + 200, along + 100, along}) {
        const double f = std::clamp(at / len, 0.0, 1.0);
        const P3 p{a.x + lx * f, a.y + ly * f, a.z + (b.z - a.z) * f};
        if (flat(m.feet, p) < 40 || !clear_way(m, p)) continue;
        g_r.aim = p;
        g_r.aim_short = true;
        break;
    }
    g_r.aim_shut = !g_r.aim_short;
    return g_r.aim;
}

// A corner is behind the player once they can walk straight on from here to the next leg. By its middle alone a small
// one had to be met within 40 cm, and guide sent the player round and round it (12 s at one rock, 2026-12-28).
bool narrow_lately();

bool past_corner(const Me& m) {
    static uint64_t looked = 0;
    const auto& w = g_r.wps;
    const size_t i = g_r.next;
    if (g_r.walking || m.riding || m.falling || m.custom || i == 0 || i + 1 >= w.size() || w[i].move != Move::Walk || w[i + 1].move != Move::Walk) return false;
    if (flat(m.feet, w[i].pos) > 250 || now_ms() - looked < 150) return false;
    looked = now_ms();
    const double len = std::max(1.0, flat(w[i].pos, w[i + 1].pos)), f = std::min(1.0, 300 / len);
    const P3 &a = w[i].pos, &b = w[i + 1].pos;
    return clear_way(m, {a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f, a.z + (b.z - a.z) * f});
}

// Corners from one narrow strip onto another within 5 m along the route, each looked at once: put where the strips'
// middles cross. Autowalk fell off where Wipeout's sixth beam meets the seventh at a right angle: it turned 75 cm early,
// and the route's own corner led along the next beam's edge (2026-12-29).
void strip_corners(const Me& m) {
    using Corner = core::Waypoint::Corner;
    auto& w = g_r.wps;
    if (g_r.straight || m.falling || m.custom || m.riding) return;
    double left = g_r.next < w.size() ? flat(m.feet, w[g_r.next].pos) : 1e9;
    for (size_t i = std::max<size_t>(g_r.next, 1); left < 500 && i + 1 < w.size() && w[i].move == Move::Walk; ++i) {
        const double leg = flat(w[i].pos, w[i + 1].pos);
        if (w[i].corner == Corner::Unlooked) {
            engine::Tracer t = map_tracer(m);
            if (!t) return;
            const auto& l = g_grid.settings().limits;
            const auto at = core::strip_corner(w, i, [&](double x, double y, double z) -> std::optional<double> {
                const auto h = t.line({x, y, z + l.step_height + 10}, {x, y, z - l.step_height - 10});
                if (!h || !h->blocking || h->start_penetrating || h->normal.z < l.walkable_floor_z) return std::nullopt;
                return h->impact.z;
            });
            w[i].corner = at ? Corner::Strips : Corner::Wide;
            if (at) {
                log::write("nav", std::format("corner of narrow ground: {:.0f} {:.0f} {:.0f}, the route's {:.0f} {:.0f}", at->x, at->y, at->z, w[i].pos.x, w[i].pos.y));
                w[i].pos = *at;
            }
        }
        left += leg;
    }
}

bool beacon_allowed(const Me& m);

// Guide: the sound for a turn or a move behind the player. One for several at once or close together, and none where
// one has just sounded: a new route can lead round the same corner again. Autowalk needs none, but the jump assist does
// its move within guide.
void waypoint_passed(const Me& m, const core::Waypoint& p) {
    static P3 last;
    static uint64_t at = 0;
    if (g_r.walking && !g_r.assist) return;
    const uint64_t now = now_ms();
    if (at && (now - at < 800 || (now - at < 10000 && flat(last, p.pos) < 300 && std::fabs(last.z - p.pos.z) < 200))) return;
    if (!beacon_allowed(m)) return;
    at = now;
    last = p.pos;
    log::write("nav", std::format("waypoint reached: {} {:.0f} {:.0f} {:.0f}", core::move_id(p.move), p.pos.x, p.pos.y, p.pos.z));
    cue(audio::Cue::Waypoint);
}

void advance(const Me& m) {
    auto& w = g_r.wps;
    strip_corners(m);
    std::optional<core::Waypoint> passed;
    const auto pass = [&] {
        if (core::milestone(w, g_r.next)) passed = w[g_r.next];
        ++g_r.next;
    };
    if (past_corner(m)) pass();
    const bool pinned = g_r.pinned.update(now_ms(), p3(m.feet));
    while (g_r.next < w.size()) {
        const auto& t = w[g_r.next];
        const double fd = flat(m.feet, t.pos), dz = std::fabs(m.feet.z - t.pos.z);
        bool reached;
        if (t.move == Move::Walk || t.move == Move::Drop) {
            // By ear nobody walks to the centimetre, so guide is easier to please than auto-walk.
            reached = core::walk_reached(p3(m.feet), w, g_r.next, !g_r.walking ? 40 : pinned ? core::Pinned::kPinnedTight : 12);
            if (reached && !pinned && t.move == Move::Walk && g_r.next > 0 && g_r.next + 1 < w.size() && w[g_r.next + 1].move == Move::Walk && narrow_lately())
                reached = core::narrow_corner_reached(p3(m.feet), w[g_r.next - 1].pos, t.pos);
            if (t.move == Move::Drop) reached = reached && !m.falling;
        } else {
            reached = fd < 120 && dz < 120 && !m.falling && !m.custom;
            if (!reached && g_r.next > 0 && (t.move == Move::Jump || t.move == Move::SprintJump)) {
                reached = landed_past(m, w[g_r.next - 1].pos, t.pos);
                // On the floor aimed at, though it has carried the player off since.
                if (!reached && !m.falling && !m.custom) {
                    const Wheel* wheel = wheel_under(m);
                    const Raft* raft = raft_under(m);
                    reached = (wheel && on_wheel(*wheel, t.pos)) || (raft && raft_end(*raft, t.pos) >= 0);
                }
            }
            // Not from the ground under the ledge.
            if (reached && g_r.next > 0 && (t.move == Move::Mantle || t.move == Move::Jump || t.move == Move::SprintJump)) {
                reached = core::climbed(p3(m.feet), w[g_r.next - 1].pos, t.pos, g_grid.settings().limits.step_height);
            }
        }
        if (!reached) break;
        if (g_r.act_index == g_r.next) reset_act();
        // Landed from a running jump: let go of the stick and slow down before the next leg, which may
        // turn on a small top (the planner leaves room for this slide).
        // In a race it runs on instead, where the way goes straight on.
        const bool runs_on = race::running() && g_r.next > 0 && g_r.next + 1 < w.size() && w[g_r.next + 1].move == Move::Walk &&
                             straight_on(w[g_r.next - 1].pos, t.pos, w[g_r.next + 1].pos);
        if (g_r.walking && (t.move == Move::Jump || t.move == Move::SprintJump) && !t.standing && !wheel_under(m) && !runs_on) g_r.brake_until = now_ms() + 700;
        pass();
        g_r.failures = 0;
    }
    if (passed) waypoint_passed(m, *passed);
}

// Whether the game takes a jump press now, by what its own script asks (InpActEvt_JumpAction: CanJump and
// IsCapabilityAllowed(2)), by ALS's state (3: still climbing a ledge) and by time on the ground. Presses 0.5 s
// into a climb did nothing (the Sanctuary's caged chest, 2026-12-24); waiting for this, the same climb went
// through at the first try.
uint64_t g_ground_since = 0;  // since when the player has stood on the ground, or 0
uint64_t g_tick = 33;         // ms between navigation's looks: a frame at 30 a second

// How far ahead the floor's end means "jump now". The game sees the press a frame later, and by the next
// look the edge may be behind: at 30 frames a second a sprint covers 21 cm a frame, and with 30 cm the press
// came as the feet left the edge (two sprint jumps in the Sanctuary, 2026-12-24: 640 and 674 cm/s, falling
// 33 ms after it). Two frames' run weren't enough either: off Wipeout's third beam the jump came with a press 35 cm
// before the ground ended and not with one 21 cm before it, a frame of 24 cm (2026-12-25).
double takeoff_lead(double speed) {
    return std::max(g_grid.settings().takeoff_early, speed * 2.5 * static_cast<double>(g_tick) / 1000.0);
}

// How far back from `at`, against the way (ux, uy), there's ground to stand on, up to `most`, 10 cm at a time.
double ground_behind(const Me& m, const P3& at, double ux, double uy, double most) {
    engine::Tracer t = tracer(m);
    if (!t) return most;
    const auto& l = g_grid.settings().limits;
    double z = at.z;
    for (double d = 10; d < most + 10; d += 10) {
        const double x = at.x - ux * d, y = at.y - uy * d;
        const auto h = t.line({x, y, z + l.step_height + 10}, {x, y, z - l.step_height});
        if (!h || !h->blocking || h->start_penetrating || h->normal.z < l.walkable_floor_z) return d - 10;
        z = h->impact.z;
    }
    return most;
}

struct JumpState {
    bool can = true, allowed = true;
    int state = -1, action = -1;
    uint64_t grounded = 0;  // ms
    bool ok(uint64_t rest) const { return can && allowed && (state == -1 || state == 1) && action <= 0 && grounded >= rest; }
};

JumpState jump_state(const Me& m) {
    JumpState s;
    s.can = call_bool(m.pawn, "CanJump").value_or(true);
    engine::Call c(m.pawn, "IsCapabilityAllowed");
    if (c && c.number_arg("Capability", 2).invoke()) s.allowed = c.boolean("isAllowed").value_or(true);
    if (const auto v = engine::byte_prop(m.pawn, "MovementState")) s.state = *v;
    if (const auto v = engine::byte_prop(m.pawn, "MovementAction")) s.action = *v;
    s.grounded = g_ground_since ? now_ms() - g_ground_since : 0;
    return s;
}

std::string jump_state_words(const JumpState& s) {
    return std::format("CanJump {}, allowed {}, state {}, action {}, {} ms on the ground", s.can, s.allowed, s.state, s.action, s.grounded);
}

// Before a jump or climb within 6 m along the route (a sprint jump's run-up may start on the walk before
// it): whether to go on. Stands still until the game would take the press, 3 s at most.
bool ready_for_jump(const Me& m, uint64_t now) {
    if (g_r.act != Act::None || m.falling || m.custom) return true;
    size_t k = g_r.next;
    while (k < g_r.wps.size() && g_r.wps[k].move == Move::Walk) ++k;
    if (k >= g_r.wps.size() || k == g_r.ready_index) return true;
    const Move mv = g_r.wps[k].move;
    if (mv != Move::Jump && mv != Move::SprintJump && mv != Move::Mantle) return true;
    if (k > g_r.next && along_route(m, k - 1) > 600) return true;
    const JumpState s = jump_state(m);
    if (g_r.waiting_index != k) {
        g_r.waiting_index = k;
        g_r.waiting_since = now;
    }
    const uint64_t waited = now - g_r.waiting_since;
    if (!s.ok(200) && waited < 3000) return false;
    if (waited > 50) log::write("nav", std::format("waited {} ms before the {}: {}", waited, core::move_id(mv), jump_state_words(s)));
    g_r.ready_index = k;
    return true;
}

void assist_failed(const Me& m, std::string_view why);

void fail_move(const Me& m, std::string_view why) {
    if (g_r.assist) {
        assist_failed(m, why);
        return;
    }
    const size_t i = g_r.act_index;
    log::write("nav", std::format("move {} failed: {}", i < g_r.wps.size() ? core::move_id(g_r.wps[i].move) : "?", why));
    reset_act();
    if (i > 0 && i < g_r.wps.size()) {
        g_grid.penalize(g_r.wps[i - 1].pos, 150);
        // Every way on from here starts inside that: the ledge itself too, or the next route takes the same one.
        if (g_r.wps[i].move == Move::Mantle) g_grid.penalize(g_r.wps[i].pos, 60);
    }
    if (++g_r.failures >= 3) {
        stop(strings::walk_stuck, speech::Kind::Event);
        return;
    }
    speech::speak(strings::move_failed, speech::Kind::Event);
    if (auto t = target_pos(m)) {
        start_plan(m, *t);
        // Hold still until the new route is in: carrying on along the old one pressed the same
        // jump again 4.9 m past its take-off (Lumière, 2026-12-09).
        g_r.wps.clear();
        g_r.next = 0;
    }
}

// Is there floor to stand on within a step, `ahead` cm ahead along (dx, dy)? The round end of a beam, too steep to
// stand on, is none: taken for floor, it held the jump back until the feet had slid off it (2026-12-25).
bool floor_ahead(const Me& m, double dx, double dy, double ahead) {
    engine::Tracer t = tracer(m);
    if (!t) return true;
    const double step = g_grid.settings().limits.step_height;
    const Vec3 a{m.feet.x + dx * ahead, m.feet.y + dy * ahead, m.feet.z + step};
    const Vec3 b{a.x, a.y, m.feet.z - step};
    const auto hit = t.line(a, b);
    return hit && hit->blocking && (hit->start_penetrating || hit->normal.z >= g_grid.settings().limits.walkable_floor_z);
}

// The step up in the way towards `to`: how much higher the first standable floor over 15 cm up is,
// within 1 m ahead and no higher than a jump. Nothing if there's none.
std::optional<double> step_ahead(const Me& m, const P3& to) {
    const double d = flat(m.feet, to);
    if (d < 1 || !g_grid.settings().limits.can_jump) return std::nullopt;
    engine::Tracer t = tracer(m);
    if (!t) return std::nullopt;
    const auto& l = g_grid.settings().limits;
    const double ux = (to.x - m.feet.x) / d, uy = (to.y - m.feet.y) / d, top = core::jump_apex(l);
    for (double a = l.capsule_radius; a <= 100; a += 10) {
        const double x = m.feet.x + ux * a, y = m.feet.y + uy * a;
        const auto hit = t.line({x, y, m.feet.z + top}, {x, y, m.feet.z + 15});
        if (!hit || !hit->blocking) continue;
        if (hit->start_penetrating || hit->normal.z < l.walkable_floor_z) return std::nullopt;  // a wall
        return hit->impact.z - m.feet.z;
    }
    return std::nullopt;
}

const LinkInfo* link_info(int id) {
    for (const auto& l : g_links) {
        if (l.link.id == id) return &l;
    }
    return nullptr;
}

// Sprinting for auto-walk. Hold to sprint: R2 held while wanted. Press to sprint: one press starts
// it; once it's no longer wanted, a second press ends it, but only if the character still moves at
// sprint speed on the ground (the game may end a toggled sprint by itself, and a press then would
// start one). Not yet tested in the game in either mode.
void set_sprint(const Me& m, bool want, uint64_t now) {
    if (g_sprint_hold) {
        drive::hold(Deed::Sprint, want);
        return;
    }
    if (want && !g_r.sprint_on) {
        press(Deed::Sprint, 100);
        g_r.sprint_on = true;
        g_r.sprint_pressed = now;
        log::write("nav", "sprint: pressed to start (press-to-sprint option)");
    } else if (!want && g_r.sprint_on && !m.falling && now - g_r.sprint_pressed > 400) {
        const auto& l = g_grid.settings().limits;
        const bool sprinting = speed(m) > (l.run_speed + l.sprint_speed) / 2;
        if (sprinting) press(Deed::Sprint, 100);
        g_r.sprint_on = false;
        log::write("nav", sprinting ? "sprint: pressed to end" : "sprint: had already ended");
    }
}

// Turns the camera to a yaw (degrees), pitch kept. False if the game refused.
bool face_yaw(const Me& m, double yaw, std::optional<double> tilt = std::nullopt) {
    if (camera_fixed()) return false;  // the game would turn it straight back
    const double pitch = tilt ? *tilt : engine::number_field(engine::struct_prop(m.controller, "ControlRotation"), "Pitch").value_or(0);
    engine::Call c(m.controller, "SetControlRotation");
    if (!c || !c.rot_arg("NewRotation", pitch, yaw, 0).invoke()) {
        log::error("nav: SetControlRotation failed");
        return false;
    }
    camera_turned_by_mod();
    return true;
}

double camera_yaw(const Me& m) {
    return engine::number_field(engine::struct_prop(m.controller, "ControlRotation"), "Yaw").value_or(m.yaw);
}

// How far the camera points off an actor, 0 to 180 degrees. The game drops a press at a grapple point that wasn't drawn in
// the last 0.2 s (BP_GrapplePoint OnInteractionRequested: Grapple.WasRecentlyRendered). Asked by the mod, that said
// yes with the camera 161 degrees off, so this goes by the angle: over all logs up to 2026-12-28, no press with the camera
// 100 degrees or more off ever worked (some 45), and many up to 89 did, whichever way the character faced.
double camera_off(const Me& m, Obj a) {
    const auto at = actor_location(a);
    if (!at) return 0;
    return std::fabs(core::relative_bearing(at->x - m.feet.x, at->y - m.feet.y, camera_yaw(m)));
}
constexpr double kGrappleTurn = 30;    // autowalk turns the camera from here on
constexpr double kGrappleUnseen = 95;  // and here the game ignores the press

// The yaw a hold faces: into the wall (the climber faces the hold's rotation, and is turned to it
// on getting off: BP_Holds GetClimbingElementRotation, CheckCanExitToTop).
std::optional<double> hold_yaw(Obj hold) {
    engine::Call c(hold, "K2_GetActorRotation");
    if (!c || !c.invoke()) return std::nullopt;
    return engine::number_field(c.struct_out("ReturnValue"), "Yaw");
}

// Auto-walk on a climbing wall. On a hold (state 2), the stick points at the next hold along the
// wall, on screen: the game moves to the linked hold that best matches it (BP_Holds
// CheckMoveToNextClimbingElement, stick past 0.8). At the last hold, up or down gets off. While
// the game moves the climber (getting on, between holds, getting off) the stick stays as it is.
void climb_walk_frame(const Me& m, const LinkInfo& li) {
    const uint64_t now = now_ms();
    if (m.climb_state != 2) return;
    Obj cur = engine::interface_prop(m.climb, "CurrentClimbingElement");
    int k = -1;
    for (size_t i = 0; i < li.holds.size(); ++i) {
        if (engine::resolve(li.holds[i].first) == cur) k = static_cast<int>(i);
    }
    if (k < 0) {
        log::write("nav", std::format("climb: on a hold that isn't this wall's ({})", cur ? engine::name(cur) : "none"));
        input::set_walk_stick(true, 0, 0);
        stop(strings::climb_yours, speech::Kind::Event);
        return;
    }
    if (k != g_r.climb_hold) {
        g_r.climb_hold = k;
        g_r.climb_since = now;
        log::write("nav", std::format("climb: hold {} of {}", k + 1, li.holds.size()));
    } else if (now - g_r.climb_since > 4000) {
        // Holding still on a hold: the stick isn't moving the climber on. Left to the player, with
        // the ways on said (climb_guide_frame says them once autowalk stops).
        log::write("nav", std::format("climb: stalled on hold {} of {}", k + 1, li.holds.size()));
        input::set_walk_stick(true, 0, 0);
        stop(strings::climb_yours, speech::Kind::Event);
        return;
    }
    if (k + 1 == static_cast<int>(li.holds.size())) {
        input::set_walk_stick(true, 0, li.exit_up ? 1.0f : -1.0f);
        return;
    }
    const auto [x, y] = core::climb_stick(li.holds[k].second, li.holds[k + 1].second, camera_yaw(m));
    input::set_walk_stick(true, static_cast<float>(x), static_cast<float>(y));
}

void map_changed(const Me& m);

// The ground a thing that moved was met on, and the ground where it is now.
void forget_round(Obj a) {
    if (const auto it = g_thing_at.find(a.p); it != g_thing_at.end()) {
        const auto& t = g_things[it->second];
        std::vector<uint64_t> c(t.columns.begin(), t.columns.end());
        for (uint32_t i : t.made) c.insert(c.end(), g_ready.map->things[i].columns.begin(), g_ready.map->things[i].columns.end());
        g_grid.forget_columns(c);
        forget_big({c.begin(), c.end()});
    }
    engine::Call b(a, "GetActorBounds");
    if (b) b.bool_arg("bOnlyCollidingComponents", true);
    if (b && b.invoke()) {
        const auto at = b.vec("Origin"), e = b.vec("BoxExtent");
        if (at && e) {
            const double round = std::min(std::hypot(e->x, e->y) + 100, 1500.0);
            g_grid.forget_near(p3(*at), round);
            g_scout.map().forget_near(p3(*at), round);
        }
    }
    g_map_cleared = true;
}

// Auto-walk at a door that opens from here: up to it, interact, wait for it to swing, then plan again
// through the open doorway.
void door_walk_frame(const Me& m, const LinkInfo& li, Obj door) {
    const uint64_t now = now_ms();
    const bool open = doors::state(door) == doors::State::Open;
    if (g_r.act != Act::InMove && open) {
        g_r.act = Act::InMove;
        g_r.act_at = now;
        log::write("nav", "door: opening");
    }
    if (g_r.act == Act::InMove) {
        input::set_walk_stick(true, 0, 0);
        if (now - g_r.act_at < 2000) return;
        reset_act();
        forget_round(door);
        g_links_at = 0;
        g_r.wps.clear();
        if (const auto t = target_pos(m)) start_plan(m, *t);
        return;
    }
    // Its other side is 2.6 m on: the door is halfway.
    const P3 middle{(li.link.from.x + li.link.to.x) / 2, (li.link.from.y + li.link.to.y) / 2, li.link.from.z};
    Obj sys = engine::obj_prop(m.controller, "BP_InteractionSystem");
    const bool offered = sys && engine::interface_prop(sys, "ActiveInteraction") == door && call_bool(sys, "CanPlayerProcessInteraction").value_or(false);
    if (offered && (g_r.act == Act::None || now - g_r.act_at > 2500)) {
        if (g_r.presses >= 3) {
            fail_move(m, "the door didn't open");
            return;
        }
        ++g_r.presses;
        input::set_walk_stick(true, 0, 0);
        press(Deed::Interact, 150);
        g_r.act = Act::Pressed;
        g_r.act_at = now;
        log::write("nav", std::format("door: interact pressed at {:.0f} cm", flat(m.feet, middle)));
        return;
    }
    if (g_r.act == Act::Pressed) {
        input::set_walk_stick(true, 0, 0);
        if (now - g_r.act_at > 6000) fail_move(m, "the door didn't open");
        return;
    }
    stick_towards(bearing_to(m, middle));
    if (now - g_r.act_at > 8000) fail_move(m, "the door's prompt didn't come up");
}

// Auto-walk at a ride: onto it until the game offers it, interact, then stand still. Its end is ride_frame's.
void ride_walk_frame(const Me& m, const LinkInfo& li, Obj platform) {
    const uint64_t now = now_ms();
    if (m.ride && g_r.act != Act::InMove) {
        g_r.act = Act::InMove;
        g_r.act_at = now;
        log::write("nav", "ride: aboard");
    }
    if (g_r.act == Act::InMove) {
        input::set_walk_stick(true, 0, 0);
        return;
    }
    Obj sys = engine::obj_prop(m.controller, "BP_InteractionSystem");
    const bool offered = sys && engine::interface_prop(sys, "ActiveInteraction") == platform && call_bool(sys, "CanPlayerProcessInteraction").value_or(false);
    if (offered && (g_r.act == Act::None || now - g_r.act_at > 3000)) {
        if (g_r.presses >= 3) {
            fail_move(m, "the ride didn't start");
            return;
        }
        ++g_r.presses;
        input::set_walk_stick(true, 0, 0);
        press(Deed::Interact, 150);
        g_r.act = Act::Pressed;
        g_r.act_at = now;
        log::write("nav", std::format("ride: interact pressed at {:.0f} cm from its middle", flat(m.feet, li.link.from)));
        return;
    }
    if (g_r.act == Act::Pressed) {
        input::set_walk_stick(true, 0, 0);
        if (now - g_r.act_at > 6000) fail_move(m, "the ride didn't start");
        return;
    }
    stick_towards(bearing_to(m, li.link.from), flat(m.feet, li.link.from) < 200 ? 0.5 : 1.0);
    if (now - g_r.act_at > 8000) fail_move(m, "the ride's prompt didn't come up");
}

// A ride's end, whoever pressed the button: the ground at both ends is mapped again (the platform left one
// and stands at the other), and a route goes on from here. An elevator's invisible walls stay up until its
// barriers are down, so that's waited for.
void ride_frame(const Me& m) {
    static engine::Ref platform;
    static P3 from;
    static uint64_t ended = 0;
    if (m.ride) {
        if (!(engine::ref(m.ride) == platform)) {
            platform = engine::ref(m.ride);
            from = p3(m.feet);
            log::write("nav", std::format("ride: {} [{}] sets off from {:.0f} {:.0f} {:.0f}", engine::name(m.ride), engine::class_name(m.ride), from.x,
                                          from.y, from.z));
        }
        ended = 0;
        return;
    }
    if (platform == engine::Ref{}) return;
    const uint64_t now = now_ms();
    if (!ended) ended = now;
    Obj a = engine::resolve(platform);
    if (a && now - ended < 10000 && engine::bool_prop(a, "InvisibleWallsActivated").value_or(false)) return;
    log::write("nav", std::format("ride: over at {:.0f} {:.0f} {:.0f}, free to go after {} ms", m.feet.x, m.feet.y, m.feet.z, now - ended));
    platform = {};
    ended = 0;
    g_grid.forget_near(from, 1500);
    g_scout.map().forget_near(from, 1500);
    if (a) forget_round(a);
    if (g_r.active) {
        reset_act();
        g_r.wps.clear();
        g_r.next = 0;
    }
    map_changed(m);
}

// ---- Leaving a floor that moves ----

// The step of the route that leaves the wheel or platform the player stands on: its index, and the place on that
// floor it starts from, as the map has it.
struct Leaving {
    size_t index;
    P3 from;
};

std::optional<Leaving> leaving(const std::vector<core::Waypoint>& w, size_t next, const Wheel& wheel) {
    for (size_t i = std::max<size_t>(next, 1); i < w.size(); ++i) {
        if (on_wheel(wheel, w[i].pos)) continue;
        if (!on_wheel(wheel, w[i - 1].pos)) return std::nullopt;
        return Leaving{i, w[i - 1].pos};
    }
    return std::nullopt;
}

std::optional<Leaving> leaving(const std::vector<core::Waypoint>& w, size_t next, const Raft& raft) {
    for (size_t i = std::max<size_t>(next, 1); i < w.size(); ++i) {
        if (raft_end(raft, w[i].pos) >= 0) continue;
        if (raft_end(raft, w[i - 1].pos) < 0) return std::nullopt;
        return Leaving{i, w[i - 1].pos};
    }
    return std::nullopt;
}

// Whether the route goes on from the moving floor under the player: then it holds, wherever they're carried.
bool carried_along(const Me& m) {
    const Wheel* wheel = wheel_under(m);
    const Raft* raft = raft_under(m);
    return (wheel && leaving(g_r.wps, g_r.next, *wheel)) || (raft && leaving(g_r.wps, g_r.next, *raft));
}

// Where to stand on a platform for the jump off it, now, and whether to go. The run-up and the jump take about a
// second, and in the last second before it turns a platform goes 2.6 m (its way eases in and out).
struct OffRaft {
    P3 stand, edge;
    bool go;
};
OffRaft off_raft(const Raft& r, const Leaving& l) {
    const int e = raft_end(r, l.from);
    const P3 by{r.off.x - (e ? r.way.x : 0), r.off.y - (e ? r.way.y : 0), r.off.z - (e ? r.way.z : 0)};
    const auto& to = g_r.wps[l.index];
    const double dx = to.pos.x - l.from.x, dy = to.pos.y - l.from.y, len = std::max(1.0, std::hypot(dx, dy)), back = std::max(80.0, to.runup);
    OffRaft o;
    o.edge = {l.from.x + by.x, l.from.y + by.y, l.from.z + by.z};
    o.stand = {o.edge.x - dx / len * back, o.edge.y - dy / len * back, o.edge.z};
    if (!core::floor_at(r.now(), o.stand.x, o.stand.y, 40)) o.stand = o.edge;
    o.go = (r.heading == e && r.to_end[e] <= 260) || r.to_end[e] <= 50;
    return o;
}

// The platform a step of the route lands on, if the player isn't on it, and the end it has to be at.
struct Boarding {
    const Raft* raft;
    int end;
    bool go;  // it gets there about when the player lands: a second or so from now
};
std::optional<Boarding> boarding(const Me& m, size_t i) {
    if (i >= g_r.wps.size() || !core::is_jump(g_r.wps[i].move)) return std::nullopt;
    for (const auto& r : g_rafts) {
        const int e = raft_end(r, g_r.wps[i].pos);
        if (e < 0 || &r == raft_under(m)) continue;
        return Boarding{&r, e, (r.heading == e && r.to_end[e] <= 360) || r.to_end[e] <= 30};
    }
    return std::nullopt;
}

// The wheel a step of the route jumps onto, if the player isn't on it.
const Wheel* wheel_to_meet(const Me& m, size_t index) {
    if (index >= g_r.wps.size() || !core::is_jump(g_r.wps[index].move)) return nullptr;
    for (const auto& w : g_wheels) {
        if (on_wheel(w, g_r.wps[index].pos) && &w != wheel_under(m)) return &w;
    }
    return nullptr;
}
// The same, if it has posts.
const Wheel* posts_to_meet(const Me& m, size_t index) {
    const Wheel* w = wheel_to_meet(m, index);
    return w && w->disc.posts.count > 0 ? w : nullptr;
}

// Where to leave a wheel for the route's next step: for another wheel, where the two are nearest. The route's own way
// was a jump of 4 m, and from a run fell short (2026-12-29).
P3 way_off(const Me& m, const Wheel& wheel, const Leaving& l) {
    const Wheel* next = wheel_to_meet(m, l.index);
    if (!next) return l.from;
    const auto &a = wheel.disc.centre, &b = next->disc.centre;
    const double dx = b.x - a.x, dy = b.y - a.y, d = std::max(1.0, std::hypot(dx, dy)), out = wheel.disc.outer - 25;
    return {a.x + dx / d * out, a.y + dy / d * out, a.z};
}

core::AirRules air_rules(Move move) {
    const auto& l = g_grid.settings().limits;
    return {l.gravity, l.air_accel, move == Move::SprintJump ? l.sprint_speed : l.run_speed, l.capsule_radius};
}

constexpr double kPressWait = 0.033;  // from the press to off the ground: 13 cm up 66 ms after it, in every log
constexpr double kGate = 120;         // this far before the edge a run is judged; a sprint stops in about 55

// How sure a jump onto that wheel is at its best within the next `within` seconds of this run (0: pressed now).
double sure_within(const Me& m, const Wheel& wheel, Move move, double within) {
    const auto& l = g_grid.settings().limits;
    P3 carry{};
    if (const Wheel* under = wheel_under(m)) {
        const P3 on = core::carried(under->disc, p3(m.feet), kPressWait);
        carry = {(on.x - m.feet.x) / kPressWait, (on.y - m.feet.y) / kPressWait, 0};
    }
    const core::Flight f{p3(m.feet), m.velocity.x, m.velocity.y, l.jump_z_velocity, l.gravity_while_jumping ? 0 : l.jump_hold_time};
    return core::coming_sure(disc_now(wheel), f, carry.x, carry.y, kPressWait, within, air_rules(move));
}

// Before the edge: whether to jump onto that wheel already, since a gap comes just right.
bool good_moment(const Me& m, const Wheel& wheel, Move move, double ux, double uy) {
    return speed(m) >= g_grid.settings().limits.run_speed * 0.9 && !floor_ahead(m, ux, uy, 100) && sure_within(m, wheel, move, 0) >= core::kSurePress;
}

// Judged once, a little before the edge: whether to break the run off, as no gap comes. After eight it goes anyway.
bool break_off(const Me& m, const Wheel& wheel, Move move, double ux, double uy) {
    if (g_r.gated || floor_ahead(m, ux, uy, kGate)) return false;
    g_r.gated = true;
    const double sure = sure_within(m, wheel, move, kGate / std::max(speed(m), 150.0));
    const bool off = sure < core::kSurePress && g_r.turned_down < 8;
    log::write("nav", std::format("a wheel with posts ahead: sure {:.2f} at best, speed {:.0f}, {}", sure, speed(m), off ? "stopping for another run" : "going"));
    g_r.turned_down = off ? g_r.turned_down + 1 : 0;
    return off;
}

// In the air onto a wheel with posts: steered every look for a gap between them.
bool steer_between_posts(const Me& m) {
    if (!m.falling || g_r.act != Act::Pressed) return false;
    const Wheel* wheel = posts_to_meet(m, g_r.next);
    if (!wheel || m.feet.z < wheel->disc.centre.z - 40) return false;
    const uint64_t now = now_ms();
    const auto& l = g_grid.settings().limits;
    const double held = static_cast<double>(now - g_r.act_at) / 1000.0 - kPressWait;  // up at full speed without gravity
    const core::Flight f{p3(m.feet), m.velocity.x, m.velocity.y, m.velocity.z,
                         m.velocity.z > l.jump_z_velocity * 0.98 && !l.gravity_while_jumping ? std::max(0.0, l.jump_hold_time - held) : 0};
    const core::AirRules r = air_rules(g_r.wps[g_r.next].move);
    const core::Disc d = disc_now(*wheel);
    const auto p = core::post_push(d, f, r);
    if (p.x == 0 && p.y == 0) input::set_walk_stick(true, 0, 0);
    else stick_towards(bearing_to(m, {m.feet.x + p.x * 300, m.feet.y + p.y * 300, m.feet.z}));
    g_r.saw_air = true;
    static uint64_t logged = 0;
    if (now - logged >= 100) {
        logged = now;
        const double out = flat(m.feet, d.centre), at = std::atan2(m.feet.y - d.centre.y, m.feet.x - d.centre.x) * 180.0 / std::numbers::pi;
        log::write("nav", std::format("in the air to a wheel with posts: {:.0f} {:.0f} {:.0f}, moving {:.0f} {:.0f} {:.0f}, {:.0f} cm out, nearest post {:+.0f} degrees on, push {:.1f} {:.1f}, sure {:.2f}",
                                      m.feet.x, m.feet.y, m.feet.z, m.velocity.x, m.velocity.y, m.velocity.z, out,
                                      std::remainder(d.posts.at - at, 360.0 / d.posts.count), p.x, p.y, p.sure));
    }
    return true;
}

// Off the moving floor's edge towards the step's landing: run, and jump where the floor ends.
void leave_floor(const Me& m, size_t index) {
    const uint64_t now = now_ms();
    const auto& to = g_r.wps[index];
    const Wheel* posts = posts_to_meet(m, index);
    const Wheel* onto = wheel_to_meet(m, index);
    const Wheel* under = wheel_under(m);
    const P3 aim = onto                                      ? core::onto_aim(onto->disc, p3(m.feet))
                   : under && !core::is_jump(to.move) ? core::step_off_aim(under->disc, p3(m.feet), to.pos, g_grid.settings().limits.run_speed)
                                                             : to.pos;
    g_r.next = index;
    if (g_r.act_index != index) {
        reset_act();
        g_r.act_index = index;
        g_r.act_at = now;
        g_r.gated = false;
    }
    if (posts) {
        const double far = std::max(1.0, flat(m.feet, aim));
        if (break_off(m, *posts, to.move, (aim.x - m.feet.x) / far, (aim.y - m.feet.y) / far)) {
            g_r.inward_until = now + 800;
            input::set_walk_stick(true, 0, 0);
            set_sprint(m, false, now);
            return;
        }
    }
    stick_towards(bearing_to(m, aim));
    set_sprint(m, to.move == Move::SprintJump, now);
    if (!core::is_jump(to.move)) return;  // a step or a drop: walk off
    const double d = std::max(1.0, flat(m.feet, aim));
    const double ux = (aim.x - m.feet.x) / d, uy = (aim.y - m.feet.y) / d;
    if (floor_ahead(m, ux, uy, takeoff_lead(std::max(speed(m), 150.0))) && !(posts && good_moment(m, *posts, to.move, ux, uy))) return;
    const JumpState s = jump_state(m);
    if (!s.ok(0)) {
        input::set_walk_stick(true, 0, 0);  // carried on until it would take the jump
        return;
    }
    press(Deed::Jump, jump_press_ms());
    g_r.act = Act::Pressed;
    g_r.act_at = now;
    log::write("nav", std::format("{} off a moving floor: pressed at {:.0f} {:.0f} {:.0f}, speed {:.0f}, {:.0f} cm from the landing; {}", core::move_id(to.move),
                                  m.feet.x, m.feet.y, m.feet.z, speed(m), flat(m.feet, to.pos), jump_state_words(s)));
}

// Auto-walk on a wheel or a platform. False if the route doesn't go on from it.
P3 on_narrow(const Me& m, const P3& aim);

bool moving_walk_frame(const Me& m) {
    const uint64_t now = now_ms();
    if (const Wheel* wheel = wheel_under(m)) {
        const auto l = leaving(g_r.wps, g_r.next, *wheel);
        if (!l) return false;
        g_r.last_progress = now;
        const P3 off = way_off(m, *wheel, *l);
        const core::Disc disc = disc_now(*wheel);
        if (now < g_r.inward_until) {  // a run broken off: back from the edge
            set_sprint(m, false, now);
            g_r.gated = false;
            const double out = std::max(1.0, flat(m.feet, disc.centre)), in = 250 / out;
            if (out < 270) g_r.inward_until = 0;
            stick_towards(bearing_to(m, {disc.centre.x + (m.feet.x - disc.centre.x) * in, disc.centre.y + (m.feet.y - disc.centre.y) * in, m.feet.z}));
            return true;
        }
        if (const Wheel* onto = wheel_to_meet(m, l->index); onto && core::among_posts(disc, p3(m.feet))) {
            if (g_r.act_index != l->index) {
                reset_act();
                g_r.act_index = l->index;
                g_r.act_at = now;
            }
            const auto j = core::gap_jump(disc, p3(m.feet), m.velocity.x, m.velocity.y, onto->disc.centre, g_r.gap_run);
            set_sprint(m, g_r.gap_run && g_r.wps[l->index].move == Move::SprintJump, now);
            if (j.still) input::set_walk_stick(true, 0, 0);
            else stick_towards(bearing_to(m, j.aim));
            const JumpState s = j.press ? jump_state(m) : JumpState{};
            if (!j.press || !s.ok(0)) return true;
            g_r.next = l->index;
            press(Deed::Jump, jump_press_ms());
            g_r.act = Act::Pressed;
            g_r.act_at = now;
            g_r.gap_run = false;
            log::write("nav", std::format("{} out between a wheel's posts: pressed at {:.0f} {:.0f} {:.0f}, {:.0f} cm out, moving {:.0f} {:.0f}; {}", core::move_id(g_r.wps[l->index].move),
                                          m.feet.x, m.feet.y, m.feet.z, flat(m.feet, disc.centre), m.velocity.x, m.velocity.y, jump_state_words(s)));
            return true;
        }
        g_r.gap_run = false;
        // Past its own posts first: turning off for the next step among them ran into one.
        const bool clear = disc.posts.count == 0 || flat(m.feet, disc.centre) > disc.posts.out;
        if (flat(m.feet, off) < 120 && clear) {
            leave_floor(m, l->index);
            return true;
        }
        set_sprint(m, false, now);
        stick_towards(bearing_to(m, core::disc_walk(disc, p3(m.feet), off, g_grid.settings().limits.run_speed, &g_r.gap).aim));
        return true;
    }
    g_r.gap = -1;
    const Raft* raft = raft_under(m);
    const auto l = raft ? leaving(g_r.wps, g_r.next, *raft) : std::nullopt;
    if (!l) return false;
    g_r.last_progress = now;
    const OffRaft o = off_raft(*raft, *l);
    const double d = flat(m.feet, o.stand);
    const int e = raft_end(*raft, l->from);
    if (g_r.raft_go == l->index && raft->to_end[e] > 400) g_r.raft_go = SIZE_MAX;  // too late: with it once more
    if (g_r.raft_go != l->index && o.go && d < 100) {
        g_r.raft_go = l->index;
        g_r.raft_go_at = now;
        log::write("nav", std::format("platform: {:.0f} cm from its end, going", raft->to_end[e]));
    }
    if (g_r.raft_go == l->index) {
        leave_floor(m, l->index);
        return true;
    }
    set_sprint(m, false, now);
    if (d < 30) input::set_walk_stick(true, 0, 0);
    else stick_towards(bearing_to(m, o.stand), d < 150 ? 0.5 : 1.0);
    return true;
}

// Auto-walk at the edge before a jump onto a platform: stands until it comes. True while waiting.
bool wait_for_raft(const Me& m) {
    const uint64_t now = now_ms();
    if (g_r.raft_go == g_r.next && now - g_r.raft_go_at < 3000) return false;
    const auto b = boarding(m, g_r.next);
    if (!b || g_r.act != Act::None || m.falling) return false;
    if (b->go) {
        g_r.raft_go = g_r.next;
        g_r.raft_go_at = now;
        log::write("nav", std::format("platform: {:.0f} cm from this end, going", b->raft->to_end[b->end]));
        return false;
    }
    input::set_walk_stick(true, 0, 0);
    set_sprint(m, false, now);
    g_r.act_at = g_r.last_progress = now;
    return true;
}

// Pushing the stick and not moving for 0.3 s: up against something. Asked every frame that it pushes.
bool held_still(const Me& m, uint64_t now) {
    if (m.falling || speed(m) >= 20 || now - g_r.still_asked > 100) g_r.still_since = now;
    g_r.still_asked = now;
    return now - g_r.still_since > 300;
}

// Wedged between rocks the player got out with a small tilt of the stick (Flying Waters, 2026-12-29): to one side of the
// way, to the other, then back, wherever there's ground.
bool start_nudges(const Me& m, const P3& to, uint64_t now) {
    g_r.nudges.clear();
    const double way = std::atan2(to.y - m.feet.y, to.x - m.feet.x);
    for (const double turn : {180.0, -70.0, 70.0}) {
        const double a = way + turn * std::numbers::pi / 180.0, x = std::cos(a), y = std::sin(a);
        if (floor_ahead(m, x, y, 40) && floor_ahead(m, x, y, 80)) g_r.nudges.push_back({m.feet.x + x * 300, m.feet.y + y * 300, m.feet.z});
    }
    g_r.nudge_until = now + 500;
    log::write("nav", std::format("wedged: {} ways to push", g_r.nudges.size()));
    return !g_r.nudges.empty();
}

// One frame of it. False once it's done: 40 cm from where it was held up, or nothing left to try.
bool nudge_frame(const Me& m, uint64_t now) {
    if (g_r.nudges.empty()) return false;
    const double moved = flat(m.feet, g_r.stuck_at);
    if (m.falling || m.custom || moved > 40) {
        log::write("nav", std::format("wedged: moved {:.0f} cm, going on", moved));
        g_r.nudges.clear();
    } else if (now >= g_r.nudge_until) {
        g_r.nudges.pop_back();
        g_r.nudge_until = now + 500;
        if (g_r.nudges.empty()) log::write("nav", "wedged: nothing helped");
    }
    g_r.last_progress = now;
    if (g_r.nudges.empty()) return false;
    set_sprint(m, false, now);
    stick_towards(bearing_to(m, g_r.nudges.back()));
    return true;
}

// Auto-walk: one frame of the leg towards waypoint `next`.
// The way on from a landing keeps to the jump's line for 3 m at least.
bool straight_on(const P3& from, const P3& to, const P3& next) {
    const double jx = to.x - from.x, jy = to.y - from.y, nx = next.x - to.x, ny = next.y - to.y;
    const double jl = std::hypot(jx, jy), nl = std::hypot(nx, ny);
    return jl > 1 && nl >= 300 && jx * nx + jy * ny > 0.9 * jl * nl;
}

// The game drops to its walking pace, 175, and stays there when sprint is let go of while the character is slow and
// wasn't fully sprinting: BP_jRPG_Character_World's SetGaitToRunningIfPossible then sets the pace wanted to the pace of
// that moment. Autowalk does that landing on a wheel, and went on at half speed for the rest of the course (2026-12-29).
void keep_running(const Me& m) {
    if (m.falling || m.custom || m.riding) return;
    const auto pace = engine::byte_prop(m.pawn, "DesiredGait");  // EALSGait: walking, running, sprinting
    if (!pace || *pace != 0) return;
    static uint64_t set = 0;
    const uint64_t now = now_ms();
    if (now - set < 1000) return;
    set = now;
    engine::Call c(m.pawn, "SetDesiredGait");
    const bool done = c && c.number_arg("NewGait", 1).invoke();
    log::write("nav", std::format("the game was at its walking pace, speed {:.0f}: {}", speed(m), done ? "set back to running" : "couldn't set it back"));
}

void walk_frame(const Me& m) {
    keep_running(m);
    auto& w = g_r.wps;
    // Onto a wheel with posts it takes a sprint: at a run there's no moment that's sure (worked out 2026-12-29).
    for (size_t i = g_r.next; i < std::min(w.size(), g_r.next + 2); ++i) {
        if (w[i].move == Move::Jump && !w[i].standing && !w[i].climb && posts_to_meet(m, i)) w[i].move = Move::SprintJump;
    }
    // A running jump the way comes in to at an angle: back for a run-up in line with it. Only the place and the speed
    // counted: onto Wipeout's finish it jumped the way it was running, 55 degrees off (2026-12-29). In the air some 130 cm
    // can be steered, 16 degrees of a sprint jump and 35 of a run's. Decided 1.5 m before, with room to stop.
    if (const size_t j = g_r.next + 1; j < w.size() && w[g_r.next].move == Move::Walk && (w[j].move == Move::Jump || w[j].move == Move::SprintJump) &&
                                       !w[j].standing && w[j].runup <= 0 && !race::running() && !wheel_under(m) && !raft_under(m)) {
        const double d = flat(m.feet, w[g_r.next].pos);
        if (d > 150 && d < 600) {
            const bool sprints = w[j].move == Move::SprintJump;
            if (const double off = core::approach_off(p3(m.feet), w, g_r.next, j); off > (sprints ? 20 : 35)) {
                const auto& l = g_grid.settings().limits;
                const double need = sprints ? core::runup_for(l, l.sprint_speed) : 55;
                const P3 &at = w[g_r.next].pos, &land = w[j].pos;
                const double len = std::max(1.0, flat(at, land)), have = ground_behind(m, at, (land.x - at.x) / len, (land.y - at.y) / len, need);
                // Off a beam that bends there's none that way: a slow jump would be worse than an askew one.
                const bool room = have >= need - 20;
                if (room) w[j].runup = need;
                // Far off its line and nowhere to line up: it can't land. Another way, once; if this is the only one, as it is.
                if (!room && sprints && off > 45 && have < need / 2 && flat(g_r.askew, at) > 50 && flat(at, land) > core::jump_reach(l, l.run_speed, land.z - at.z).value_or(0)) {
                    g_r.askew = at;
                    log::write("nav", std::format("sprint_jump: {:.0f} degrees off its line, ground for {:.0f} cm of run-up: another way", off, have));
                    g_r.act_index = j;
                    input::set_walk_stick(true, 0, 0);
                    set_sprint(m, false, now_ms());
                    fail_move(m, "no room to line up");
                    return;
                }
                static P3 told{1e18, 0, 0};
                if (room || flat(told, at) > 50) {
                    told = at;
                    log::write("nav", std::format("{}: the way there is {:.0f} degrees off its line; ground for {:.0f} cm of run-up, {}", core::move_id(w[j].move), off, have,
                                                  room ? "lining up" : "too little: going as it is"));
                }
            }
        }
    }
    const auto& to = w[g_r.next];
    const auto& from = w[g_r.next - 1];
    const bool auto_moves = g_cfg.nav.auto_moves || g_r.assist;
    const uint64_t now = now_ms();

    if (auto_moves && steer_between_posts(m)) return;
    if (auto_moves && g_r.act == Act::None && !m.falling && !m.custom && moving_walk_frame(m)) return;
    if (auto_moves && !ready_for_jump(m, now)) {
        input::set_walk_stick(true, 0, 0);
        set_sprint(m, false, now);
        g_r.act_at = g_r.last_progress = now;
        return;
    }
    // Standing at the take-off of a running jump, with room for the whole run-up behind (runup 0: the
    // planner counted on running in): go back for it. The curve's run for a sprint; a few steps for a run.
    if (auto_moves && (to.move == Move::SprintJump || to.move == Move::Jump) && !to.standing && to.runup <= 0 && g_r.act == Act::None &&
        !m.falling && speed(m) < 100 && flat(m.feet, from.pos) < 150) {
        const auto& l = g_grid.settings().limits;
        w[g_r.next].runup = to.move == Move::SprintJump ? core::runup_for(l, l.sprint_speed) : 55;
        log::write("nav", std::format("{}: from standing, a run-up of {:.0f} cm", core::move_id(to.move), to.runup));
    }
    // Never back over an edge: the ground behind the take-off, 10 cm at a time. From a pillar 1 m across the usual
    // 55 cm would have been a step off its far side (Stone Wave Cliffs, worked out offline, 2026-12-28).
    if (auto_moves && to.runup > 0 && g_r.act == Act::None && (flat(g_r.backed_at, from.pos) > 1 || to.runup > g_r.backed_run)) {
        g_r.backed_at = from.pos;
        const double dx = to.pos.x - from.pos.x, dy = to.pos.y - from.pos.y, len = std::max(1.0, std::hypot(dx, dy));
        const double have = ground_behind(m, from.pos, dx / len, dy / len, to.runup);
        if (have < to.runup) {
            log::write("nav", std::format("{}: ground for {:.0f} cm of run-up, not {:.0f}", core::move_id(to.move), have, to.runup));
            w[g_r.next].runup = std::max(have, 1.0);
        }
        g_r.backed_run = w[g_r.next].runup;
    }
    if (now < g_r.brake_until && !m.falling) {
        if (speed(m) > 150) {
            input::set_walk_stick(true, 0, 0);
            set_sprint(m, false, now);
            return;
        }
        g_r.brake_until = 0;
    }
    // A running jump with little room: back to the run-up's start first (a column's far edge), then run.
    if (auto_moves && (to.move == Move::SprintJump || to.move == Move::Jump) && to.runup > 0) {
        if (g_r.act_index != g_r.next) {
            reset_act();
            g_r.act_index = g_r.next;
            g_r.act_at = now;
        }
    }
    if (auto_moves && (to.move == Move::SprintJump || to.move == Move::Jump) && to.runup > 0 && g_r.act == Act::None && !g_r.lined) {
        const double dx = to.pos.x - from.pos.x, dy = to.pos.y - from.pos.y, l = std::max(1.0, std::hypot(dx, dy));
        const P3 start{from.pos.x - dx / l * to.runup, from.pos.y - dy / l * to.runup, from.pos.z};
        const double behind = -((m.feet.x - from.pos.x) * dx + (m.feet.y - from.pos.y) * dy) / l;
        const double aside = std::fabs((m.feet.x - from.pos.x) * dy - (m.feet.y - from.pos.y) * dx) / l;
        // Far enough back and on the jump's line: off it, the run came in 40 degrees askew and the jump
        // missed the next column (Flying Waters, 2026-12-20).
        // Gently over the last of it: there may be an edge behind. No further back than something there lets it.
        const double off = flat(m.feet, start);
        if (!core::run_up_reached(behind, aside, off, to.runup) && !held_still(m, now)) {
            set_sprint(m, false, now);
            stick_towards(bearing_to(m, on_narrow(m, start)), off < 80 ? 0.5 : 1.0);
            if (now - g_r.act_at > 6000) fail_move(m, "never reached the run-up's start");
            return;
        }
        g_r.lined = true;
        g_r.still_asked = 0;
        log::write("nav", std::format("{}: run-up from {:.0f} cm back of {:.0f}", core::move_id(to.move), behind, to.runup));
    }
    if (auto_moves && wait_for_raft(m)) return;
    // Sprint for a sprint jump's run-up, and through it.
    bool sprint = to.move == Move::SprintJump;
    if (to.move == Move::Walk && g_r.next + 1 < w.size() && w[g_r.next + 1].move == Move::SprintJump && flat(m.feet, to.pos) < 600) {
        sprint = w[g_r.next + 1].runup <= 0;  // it goes back for a run-up first otherwise
    }
    // Racing: wherever there's room to. At a run the course takes some 13 s longer, too long for any medal (worked out
    // on the offline copy, docs/minigames.md).
    g_r.race_sprint = race::running() && to.move == Move::Walk && core::sprint_ahead(p3(m.feet), w, g_r.next, g_r.race_sprint);
    set_sprint(m, (sprint || g_r.race_sprint) && auto_moves, now);

    if (to.move == Move::Walk || to.move == Move::Drop) {
        // Slowly round a corner of narrow ground: at a run it's carried past it.
        const bool corner = (to.corner == core::Waypoint::Corner::Strips && flat(m.feet, to.pos) < 150) ||
                            (from.corner == core::Waypoint::Corner::Strips && flat(m.feet, from.pos) < 60);
        if (corner) set_sprint(m, false, now);
        stick_towards(bearing_to(m, to.move == Move::Walk ? on_narrow(m, core::walk_aim(p3(m.feet), w, g_r.next)) : to.pos), corner ? 0.6 : 1.0);
        return;
    }
    if (!auto_moves) {
        // Stop at the take-off and say what to do; the player takes it from there.
        if (flat(m.feet, from.pos) < 100) {
            log::write("nav", std::format("auto-walk stopped for the player's own {}", core::move_id(to.move)));
            const std::string words = move_words(g_r.next);
            stop();
            speech::speak(strings::now(words), speech::Kind::Event);
            return;
        }
        stick_towards(bearing_to(m, from.pos));
        return;
    }
    if (g_r.act_index != g_r.next) {
        reset_act();
        g_r.act_index = g_r.next;
        g_r.act_at = now;
    }
    const double dirx = to.pos.x - from.pos.x, diry = to.pos.y - from.pos.y;
    const double len = std::max(1.0, std::hypot(dirx, diry));
    const double ux = dirx / len, uy = diry / len;
    const double past = (m.feet.x - from.pos.x) * ux + (m.feet.y - from.pos.y) * uy;  // along the move, from take-off

    switch (to.move) {
        case Move::Jump:
        case Move::SprintJump: {
            // Steer at a point a little past the landing: air control is full strength in this game,
            // so aiming at the landing itself would brake as soon as it's passed, before the edge
            // is cleared; past it, the steering still brakes an overshoot.
            const P3 aim{to.pos.x + ux * 60, to.pos.y + uy * 60, to.pos.z};
            // A small landing, a pillar's top: pushed forward or back all the way, to come down on its middle.
            if (to.middle > 0 && g_r.act != Act::None && m.falling) {
                const auto& l = g_grid.settings().limits;
                const double hold = l.jump_hold_time - static_cast<double>(now - g_r.act_at) / 1000.0;
                const double t = core::fall_time(l, m.velocity.z, m.velocity.z > l.jump_z_velocity * 0.95 ? hold : 0, to.pos.z - m.feet.z);
                const auto p = core::air_push(from.pos.x + ux * to.middle - m.feet.x, from.pos.y + uy * to.middle - m.feet.y, m.velocity.x, m.velocity.y, t);
                const double len2 = std::hypot(p.x, p.y);
                if (len2 > 0) stick_towards(bearing_to(m, {m.feet.x + p.x * 300, m.feet.y + p.y * 300, m.feet.z}), len2);
                else input::set_walk_stick(true, 0, 0);
                g_r.saw_air = true;
                static uint64_t logged = 0;
                if (now - logged >= 100) {
                    logged = now;
                    log::write("nav", std::format("in the air: {:.0f} {:.0f} {:.0f}, moving {:.0f} {:.0f} {:.0f}, {:.0f} cm along, small landing's middle at {:.0f}, down in {:.2f} s, push {:.2f} {:.2f}",
                                                  m.feet.x, m.feet.y, m.feet.z, m.velocity.x, m.velocity.y, m.velocity.z, past, to.middle, t, p.x, p.y));
                }
                return;
            }
            // Straight along the jump's line: a run 5 degrees askew passed 70 cm beside Wipeout's fourth beam.
            auto run_at = [&](const P3& at) {
                const double way = core::push_to(p3(m.feet), m.velocity.x, m.velocity.y, at);
                stick_towards(bearing_to(m, {m.feet.x + std::cos(way) * 300, m.feet.y + std::sin(way) * 300, m.feet.z}));
            };
            if (g_r.act == Act::None) {
                // Jump at the edge: when the floor ends just ahead, or a little past the take-off cell's centre.
                // From a pillar's top the run-up is short: while still slow, the press waits till nearer the edge, or
                // the jump goes from all but standing still and falls short.
                const double lead = to.standing                                          ? g_grid.settings().takeoff_early
                                    : speed(m) < g_grid.settings().limits.run_speed * 0.85 ? speed(m) * 2.5 * static_cast<double>(g_tick) / 1000.0
                                                                                         : takeoff_lead(speed(m));
                const Wheel* posts = to.standing ? nullptr : posts_to_meet(m, g_r.next);
                if (posts && !m.falling && past > -300 && break_off(m, *posts, to.move, ux, uy)) {
                    const auto& l = g_grid.settings().limits;
                    w[g_r.next].runup = core::runup_for(l, l.sprint_speed);  // back for another run
                    g_r.backed_at = {1e18, 0, 0};
                    g_r.lined = g_r.gated = false;
                    g_r.act_at = now;
                    g_r.brake_until = now + 700;
                    input::set_walk_stick(true, 0, 0);
                    set_sprint(m, false, now);
                    return;
                }
                // Still going back from the run-up: it jumped the way it was moving, and off the pillar (2026-12-29).
                if (!m.falling && core::moving_away(m.velocity.x, m.velocity.y, ux, uy)) {
                    stick_towards(bearing_to(m, aim));
                    if (now - g_r.act_at > 6000) fail_move(m, "never reached the take-off");
                    return;
                }
                // Up against the ledge itself, with floor right to its foot: no edge ever comes. It stood there until it
                // gave up, three times over (Flying Waters, 2026-12-29).
                const bool against = (to.standing || (to.climb && to.move == Move::Jump)) && past > -60 && held_still(m, now);
                if (against) log::write("nav", std::format("{}: up against something {:.0f} cm past take-off", core::move_id(to.move), past));
                const bool at_edge = against || m.falling || (past > -lead && (past > 35 || !floor_ahead(m, ux, uy, lead))) || (posts && past > -120 && good_moment(m, *posts, to.move, ux, uy));
                // A run jump at a run. After sprint jumps the character still sped up past it, to 520 instead of 350 in half
                // a metre, and flew by the landing (2026-12-28; why isn't known).
                const bool too_fast = to.move == Move::Jump && !to.standing && speed(m) > g_grid.settings().limits.run_speed * 1.05;
                if (!at_edge) {
                    if (too_fast) input::set_walk_stick(true, 0, 0);
                    else run_at(aim);
                    if (now - g_r.act_at > 6000) fail_move(m, "never reached the take-off");
                    return;
                }
                // A standing jump: stop at the edge first (braking from a run takes a few cm).
                if (to.standing && !m.falling && speed(m) > 30) {
                    input::set_walk_stick(true, 0, 0);
                    if (now - g_r.act_at > 8000) fail_move(m, "couldn't stop at the edge");
                    return;
                }
                if (too_fast) input::set_walk_stick(true, 0, 0);
                else stick_towards(bearing_to(m, aim));
                {
                    press(Deed::Jump, jump_press_ms());
                    g_r.act = Act::Pressed;
                    g_r.act_at = now;
                    const double heading = std::atan2(m.velocity.y, m.velocity.x) * 180.0 / std::numbers::pi;
                    const double want = std::atan2(uy, ux) * 180.0 / std::numbers::pi;
                    log::write("nav", std::format("{}{}: jump pressed {:.0f} cm past take-off at {:.0f} {:.0f}, speed {:.0f}, heading {:.0f} (the jump's {:.0f}); {}",
                                                  core::move_id(to.move), to.standing ? " (standing)" : "", past, m.feet.x, m.feet.y, speed(m),
                                                  heading, want, jump_state_words(jump_state(m))));
                }
                return;
            }
            // Where the way goes straight on past the landing, an overshoot isn't pulled back: that turned the character
            // round in the air, and after a fall of over 1.4 m the game rolls them the way they face
            // (ALS_CharacterBP OnBreakfall, RollAnimationThreshold): sideways off Wipeout's third beam, every time
            // (2026-12-24). They keep facing along it, and the stick is let go once past the landing.
            const bool goes_on = !to.climb && !to.standing && g_r.next + 1 < w.size() && w[g_r.next + 1].move == Move::Walk && straight_on(from.pos, to.pos, w[g_r.next + 1].pos);
            if (!goes_on) run_at(aim);
            else if (past > len + 60) input::set_walk_stick(true, 0, 0);
            else run_at({to.pos.x + ux * 250, to.pos.y + uy * 250, to.pos.z});
            if (m.falling && (goes_on || to.climb)) {
                static uint64_t logged = 0;
                if (now - logged >= 100) {
                    logged = now;
                    log::write("nav", std::format("in the air: {:.0f} {:.0f} {:.0f}, moving {:.0f} {:.0f} {:.0f}, {:.0f} cm along of {:.0f}{}", m.feet.x, m.feet.y, m.feet.z,
                                                  m.velocity.x, m.velocity.y, m.velocity.z, past, len, goes_on ? ", goes straight on" : ""));
                }
            }
            if (m.falling) g_r.saw_air = true;
            if (!g_r.saw_air && now - g_r.act_at > 800) fail_move(m, "no jump happened");
            else if (to.climb && g_r.saw_air && m.feet.z < to.pos.z - 30 && now - g_r.act_at < 2500) {
                // Climbing the ledge after the jump: the game moves the body up onto it.
            } else if (g_r.saw_air && !m.falling && now - g_r.act_at > 200) {
                // Landed. advance() moves on if it was on the landing; otherwise it missed.
                if ((!(flat(m.feet, to.pos) < 150 && std::fabs(m.feet.z - to.pos.z) < 150) && !landed_past(m, from.pos, to.pos)) ||
                    !core::climbed(p3(m.feet), from.pos, to.pos, g_grid.settings().limits.step_height)) {
                    fail_move(m, std::format("landed short ({:.0f} cm from the landing, {:+.0f} cm height)", flat(m.feet, to.pos), m.feet.z - to.pos.z));
                }
            }
            return;
        }
        case Move::Mantle: {
            // Beside the take-off on something lower, the ledge can be out of reach: over to it first. A hop came down on a
            // ledge 40 cm under the one planned, and six jumps from there at 264 cm did nothing (2026-12-28).
            if (!m.falling && !m.custom && to.pos.z - m.feet.z > g_grid.settings().limits.mantle_max - 5 && from.pos.z > m.feet.z + 5 &&
                flat(m.feet, from.pos) > 15 && g_r.presses == 0 && now - g_r.act_at < 4000) {
                stick_towards(bearing_to(m, from.pos), 0.5);
                return;
            }
            stick_towards(bearing_to(m, to.pos));
            if (past > -80 && now - g_r.act_at > 700 && g_r.presses < 3 && !m.falling) {
                press(Deed::Jump, jump_press_ms());
                ++g_r.presses;
                g_r.act_at = now;
                log::write("nav", std::format("mantle: jump pressed ({}), {:.0f} cm up to go", g_r.presses, to.pos.z - m.feet.z));
            } else if (g_r.presses >= 3 && now - g_r.act_at > 1500) {
                fail_move(m, "the ledge wasn't climbed");
            }
            return;
        }
        default: break;
    }

    // The game's own traversal points: get to the start, then interact. A short-jump spot needs no
    // button: walking into its box starts the jump (BP_ShortJumper's begin-overlap event), so walk
    // through its middle towards the landing until the game takes over.
    const LinkInfo* li = link_info(to.link);
    Obj actor = li ? engine::resolve(li->actor) : Obj{};
    if (!li || !actor) {
        // Got to sooner than the game loaded it, or than it was read again: it's read once a second for a while.
        static int waiting = -1;
        static uint64_t since = 0;
        if (li && !li->far.empty()) {
            if (waiting != li->link.id || now - since > 20000) waiting = li->link.id, since = now;
            if (now - since < 6000) {
                if (now - g_links_at > 1000) g_links_at = 0;
                input::set_walk_stick(false);
                return;
            }
        }
        fail_move(m, "the traversal point is gone");
        return;
    }
    if (to.move == Move::Door) {
        door_walk_frame(m, *li, actor);
        return;
    }
    if (to.move == Move::Ride) {
        ride_walk_frame(m, *li, actor);
        return;
    }
    if (to.move == Move::Platform) {  // aboard, moving_walk_frame has it
        fail_move(m, "not on the platform");
        return;
    }
    const double reach = to.move == Move::Grapple ? li->link.radius : 90;
    if (g_r.act == Act::None) {
        // A climbing wall's entry hold knows when the player is in its trigger (InteractorActor,
        // set on overlap: BP_Holds OnTriggerBeginOverlap), and the game then offers it. Nothing less:
        // pressed within 90 cm of the start point but outside the trigger, every climb at Flying Waters'
        // first wall failed (13 presses, 62-87 cm out; the one pressed in the trigger worked, 2026-12-20).
        bool offered = false;
        if (to.move == Move::Climb) {
            Obj sys = engine::obj_prop(m.controller, "BP_InteractionSystem");
            offered = engine::obj_prop(actor, "InteractorActor") == m.pawn ||
                      (sys && engine::interface_prop(sys, "ActiveInteraction") == actor && call_bool(sys, "CanPlayerProcessInteraction").value_or(false));
        }
        const bool in_range = to.move == Move::Grapple ? engine::bool_prop(actor, "IsInRange").value_or(false)
                              : to.move == Move::Climb  ? offered
                                                        : flat(m.feet, li->link.from) < reach;
        if (!in_range) {
            // To the start point, then on towards the hold itself on the wall, whose trigger is round it.
            P3 aim = li->link.from;
            if (to.move == Move::Climb && flat(m.feet, li->link.from) < 60) {
                if (const auto h = actor_location(actor)) aim = {h->x, h->y, li->link.from.z};
            }
            stick_towards(bearing_to(m, aim), to.move == Move::Climb && flat(m.feet, li->link.from) < 150 ? 0.4 : 1.0);
            if (now - g_r.act_at > 8000) fail_move(m, "couldn't get to the traversal point");
            return;
        }
        if (to.move == Move::ShortJump) {
            stick_towards(bearing_to(m, li->link.to));
            g_r.act = Act::Pressed;
            g_r.act_at = now;
            log::write("nav", std::format("short jump: walking in at {:.0f} cm from its box's middle", flat(m.feet, li->link.from)));
            return;
        }
        if (to.move == Move::Climb) {
            // Face the wall, so up and across on the stick are up and across on it. Then interact.
            if (const auto yaw = hold_yaw(actor); yaw && face_yaw(m, *yaw)) log::write("nav", std::format("climb: faced the wall, yaw {:.0f}", *yaw));
            g_r.climb_hold = -1;
            input::set_walk_stick(true, 0, 0);
            press(Deed::Interact, 150);
            g_r.act = Act::Pressed;
            g_r.act_at = now;
            log::write("nav", std::format("climb: interact pressed at {:.0f} cm from its start", flat(m.feet, li->link.from)));
            return;
        }
        // A grapple point has to be on screen: the camera turns to it, and the press waits for it to be drawn.
        if (to.move == Move::Grapple) {
            const double off = camera_off(m, actor);
            const uint64_t since = now - g_r.look_at;
            if (off > kGrappleTurn && since > 2500) {
                input::set_walk_stick(true, 0, 0);
                g_r.look_at = now;
                if (const auto at = actor_location(actor)) {
                    const double dx = at->x - m.feet.x, dy = at->y - m.feet.y, up = at->z - (m.feet.z + 150);
                    const double yaw = std::atan2(dy, dx) * 180.0 / std::numbers::pi, tilt = std::clamp(std::atan2(up, std::hypot(dx, dy)) * 180.0 / std::numbers::pi, -40.0, 40.0);
                    const bool turned = face_yaw(m, yaw, tilt);
                    log::write("nav", std::format("grapple: camera {:.0f} degrees off it, {} {:.0f}, tilt {:.0f}", off, turned ? "turned to" : "couldn't turn to", yaw, tilt));
                }
                return;
            }
            if (since < 500 || (off > kGrappleTurn && since < 1500)) {
                input::set_walk_stick(true, 0, 0);
                return;
            }
            log::write("nav", std::format("grapple: pressing with the camera {:.0f} degrees off it", off));
        }
        // Face the way the move goes, then interact.
        stick_towards(bearing_to(m, li->link.to), 0.3);
        press(Deed::Interact, 150);
        g_r.act = Act::Pressed;
        g_r.act_at = now;
        log::write("nav", std::format("{}: interact pressed at {:.0f} cm from its start", core::move_id(to.move), flat(m.feet, li->link.from)));
        return;
    }
    if (m.custom) {
        g_r.saw_custom = true;
        g_r.act = Act::InMove;
        g_r.custom_ended = 0;
        // On a ladder or rope, the stick climbs: up or down.
        if (to.move == Move::Climb) climb_walk_frame(m, *li);
        else if (to.move == Move::Ladder || to.move == Move::Rope) input::set_walk_stick(true, 0, to.pos.z > from.pos.z ? 1.0f : -1.0f);
        else input::set_walk_stick(true, 0, 0);
        return;
    }
    if (!g_r.saw_custom) {
        // A short jump: keep walking through the box until it starts.
        if (to.move == Move::ShortJump) stick_towards(bearing_to(m, li->link.to));
        else input::set_walk_stick(true, 0, 0);
        if (now - g_r.act_at > 2500 && !m.falling) fail_move(m, "the traversal point didn't start");
        return;
    }
    input::set_walk_stick(true, 0, 0);
    if (!g_r.custom_ended) g_r.custom_ended = now;
    if (now - g_r.custom_ended > 1500 && !m.falling) fail_move(m, "ended away from the landing");
}

// Why the player isn't free to move, or empty while they are. The exploration commands and all
// navigation sounds go by it. The states with a name come first (IsInBattle and IsPlayingCinematic,
// which the game's grapple script checks before rumbling; the dialogue system's ActiveDialogue, set
// when a conversation starts and cleared after OnDialogueFinished), then the game's own input lock,
// which its scripts take for everything else: the flag, the game menu, shops, the Curator, journals,
// full-screen notices, map changes, checkpoint resets. BP_InteractionSystem asks it before letting the player
// interact. The engine's IsMoveInputIgnored was never true in any log: explore sounded all through a
// visit to a flag (2026-12-19).
std::string held_why(const Me& m) {
    engine::Call paused = engine::Call::on_class("GameplayStatics", "IsGamePaused");
    paused.obj_arg("WorldContextObject", m.pawn);
    if (paused.invoke() && paused.boolean().value_or(false)) return "game paused";
    if (battle::active() || call_bool(m.controller, "IsInBattle").value_or(false) ||
        call_bool(m.controller, "IsInBattleBeginTransition").value_or(false)) {
        return "battle";
    }
    if (Obj d = engine::obj_prop(m.controller, "BP_DialogueSystemComponent"); d && engine::obj_prop(d, "ActiveDialogue")) {
        return "a conversation";
    }
    if (Obj c = engine::obj_prop(m.controller, "BP_CinematicSystem"); c && engine::bool_prop(c, "IsPlayingCinematic").value_or(false)) {
        return "a cutscene";
    }
    // Ropes and grapples take the lock too, but there the player is still under way: guide's keys work.
    if (!m.custom && call_bool(engine::obj_prop(m.controller, "BP_InputLockComponent"), "IsMovementInputLocked").value_or(false)) {
        if (engine::bool_prop(m.controller, "IsSavePointMenuVisible").value_or(false)) return "the flag's menu";
        if (engine::bool_prop(m.controller, "IsGameMenuVisible").value_or(false)) return "the game menu";
        return "the game holds the controls";
    }
    return {};
}

// Why navigation sounds (guide, ledge guard, explore) must be quiet now, or empty while they may play.
std::string quiet_why(const Me& m) {
    static core::QuietGate gate(300);
    std::string why = input::game_in_front() ? held_why(m) : "game window not in front";
    if (gate.update(now_ms(), !why.empty()) && why.empty()) why = "only just free";
    return why;
}

// The same, logged when it changes.
std::string sounds_quiet(const Me& m) {
    static std::string last;
    const std::string why = quiet_why(m);
    if (why != last) {
        log::write("nav", why.empty() ? std::string("sounds: playing") : "sounds: quiet, " + why);
        last = why;
    }
    return why;
}

bool beacon_allowed(const Me& m) { return sounds_quiet(m).empty(); }

// Guide on a wheel or a platform: the beacon goes the way to push, which allows for being carried, and the step off
// is said when it's time. No directions in words: they'd change all the time. False if the route doesn't go on
// from here.
bool moving_guide_frame(const Me& m) {
    const uint64_t now = now_ms();
    const Wheel* wheel = wheel_under(m);
    const Raft* raft = wheel ? nullptr : raft_under(m);
    const auto l = wheel ? leaving(g_r.wps, g_r.next, *wheel) : raft ? leaving(g_r.wps, g_r.next, *raft) : std::nullopt;
    if (!l) return false;
    P3 aim;
    bool go;
    const Wheel* onto = wheel ? wheel_to_meet(m, l->index) : nullptr;
    if (wheel) {
        // One place that stands still: where to go next. The way to push, allowing for the turn, is autowalk's: standing
        // on the wheel it was on the right for half a turn and more, then jumped from the left back to it (played 2026-12-29).
        aim = onto ? onto->disc.centre : g_r.wps[l->index].pos;
        go = flat(m.feet, way_off(m, *wheel, *l)) < 150;
    } else {
        const OffRaft o = off_raft(*raft, *l);
        aim = o.edge;
        go = o.go;
        if (g_r.said_aboard != l->index) {
            g_r.said_aboard = l->index;
            if (const std::string words = move_words(l->index, true); !words.empty()) speech::speak(strings::ride_then(words), speech::Kind::Event);
        }
    }
    const P3 to = onto && onto->disc.posts.count > 0 ? core::onto_aim(onto->disc, p3(m.feet)) : onto ? onto->disc.centre : g_r.wps[l->index].pos;
    if (go) aim = to;
    if (go && now - g_r.said_leave > 3000) {
        g_r.said_leave = now;
        cue(cue_for(g_r.wps[l->index].move), pan_for(bearing_to(m, to)));
        if (const std::string words = move_words(l->index, true); !words.empty()) speech::speak(strings::now(words), speech::Kind::Event);
        g_r.now_at = g_r.ahead_at = l->from;
    }
    if (g_cfg.nav.guide_ticks() && now - g_r.last_beacon > 600) {
        g_r.last_beacon = now;
        cue(audio::Cue::Beacon, pan_for(bearing_to(m, aim)), core::ping_pitch(bearing_to(m, aim), aim.z - m.feet.z));
    }
    g_r.landed_at = now;  // the words begin afresh once off it
    return true;
}

// The player means to move. Without a controller in use it can't be told, and counts as yes.
bool pushing() {
    const auto s = input::player_stick();
    return s.age_ms >= 250 || std::hypot(s.x, s.y) > 0.35f;
}

void guide_frame(const Me& m, const Vec3& target) {
    if (!beacon_allowed(m)) return;  // no words or cues in a conversation, a battle, a cutscene
    if (!m.falling && !m.custom && moving_guide_frame(m)) return;
    const uint64_t now = now_ms();
    // At a sprint the usual 6 m are 0.8 s and the last 1.2 m are gone before the words are.
    const bool racing = race::running();
    const double early = racing ? std::max(600.0, speed(m) * 1.5) : 600, at_it = racing ? std::max(120.0, speed(m) * 0.35) : 120;
    auto words = [&](size_t k) { return boarding(m, k) ? strings::when_platform(move_words(k)) : move_words(k); };
    // The next move ahead, named in good time and again at the take-off.
    for (size_t k = g_r.next; k < g_r.wps.size(); ++k) {
        if (g_r.wps[k].move == Move::Walk) continue;
        const double d = k == g_r.next ? flat(m.feet, g_r.wps[k - 1].pos) : along_route(m, k - 1);
        const P3& takeoff = g_r.wps[k - 1].pos;
        const double b = bearing_to(m, takeoff);
        auto same = [&](const P3& at) { return flat(at, takeoff) < 150 && std::fabs(at.z - takeoff.z) < 100; };
        if (d <= early && d > at_it + 30 && !same(g_r.ahead_at)) {
            g_r.ahead_at = takeoff;
            speech::speak(strings::ahead_in(std::max(1, static_cast<int>(std::lround(d / 100))), words(k)), speech::Kind::Event);
            cue(cue_for(g_r.wps[k].move), pan_for(b));
        }
        // Again while they're still there: every 5 s with the stick pushed, 10 s standing.
        const bool again = same(g_r.now_at) && d <= 250 && !racing && !m.falling && !m.custom && now - g_r.now_said > (pushing() ? 5000u : 10000u);
        if ((d <= at_it && !same(g_r.now_at)) || again) {
            g_r.now_at = g_r.ahead_at = takeoff;
            g_r.now_said = now;
            speech::speak(d <= at_it ? strings::now(words(k)) : strings::ahead_in(std::max(1, static_cast<int>(std::lround(d / 100))), words(k)),
                          speech::Kind::Event);
            cue(cue_for(g_r.wps[k].move), pan_for(b));
        }
        break;
    }
    // At the end of a route that stops short: at what stands in the way, not at the target. That's round a corner
    // or overhead, and pointing at it led back the way the player had come (Gestral Village, 2026-12-25).
    const bool at_end = g_r.next >= g_r.wps.size();
    if (at_end && g_r.partial && !g_r.blocker.p && g_planning) return;  // a further one is being looked for
    const P3 end = g_r.blocker.p ? g_r.blocker_at : p3(target);
    const P3 aim = at_end ? end : clear_aim(m);
    const double bearing = bearing_to(m, aim);  // for the sound
    const double word = word_bearing(m, aim);
    if (g_r.gate_compass != compass()) {  // switched in the settings mid-route: say the new word
        g_r.gate.reset();
        g_r.gate_compass = compass();
    }
    double remaining = along_route(m, g_r.wps.size() - 1) + (g_lead && g_r.partial ? g_scout.left() : 0);
    if (at_end) remaining = flat(m.feet, end);
    // The direction when it changes (with the distance the first time), and the distance counted
    // every 10 m, up as well as down.
    // Quiet in the air and in a traversal move (a grapple flight said six directions and three
    // distances in a couple of seconds), and for a moment after landing; also while the aim is
    // under 2 m away, where its bearing swings round (three words in 0.3 s at 1.4-1.7 m). The first words after landing are the
    // new direction and the nearest distance number.
    if (m.falling || m.custom) g_r.landed_at = now;
    if (now - g_r.landed_at < 400) return;
    // The beacon goes on under 2 m too: only the words wait (it was skipped with them).
    if (g_cfg.nav.guide_ticks() && now - g_r.last_beacon > (racing ? 700u : 1200u) && beacon_allowed(m)) {
        g_r.last_beacon = now;
        cue(audio::Cue::Beacon, pan_for(bearing), core::ping_pitch(bearing, aim.z - m.feet.z));  // lower behind, like explore's
    }
    // The way in words and the distance each have a setting; turned back on, they begin afresh.
    const bool ways = g_cfg.nav.guide_speaks(), metres_too = g_cfg.say_distance;
    if (!ways) g_r.gate.reset();
    if (!metres_too) g_r.said_distance = false;
    if (!ways && !metres_too) return;
    // At a tight corner the last 2 m are the ones that matter, so there the words go on to 60 cm.
    const bool tight = g_r.next < g_r.wps.size() && core::tight_corner(g_r.wps, g_r.next);
    if (flat(m.feet, aim) < (tight ? 60 : !at_end && g_r.aim_short ? 80 : 200)) return;
    const int sector = ways ? g_r.gate.update(now, word) : -1;
    int count = g_r.countdown.update(remaining / 100);
    const bool first = metres_too && !g_r.said_distance && (sector >= 0 || !ways);
    if (first) count = -1;  // this sentence says the distance itself
    if (sector >= 0 || first) {
        core::MessageBuilder mb;
        if (sector >= 0) mb.add(compass() ? strings::compass_points[static_cast<size_t>(sector)] : strings::directions[static_cast<size_t>(sector)]);
        if (first) {
            const int metres = static_cast<int>(std::lround(remaining / 100));
            mb.add(strings::metres(metres));
            g_r.countdown.said(metres);
            g_r.said_distance = true;
        }
        if (sector >= 0) log::write("nav", std::format("direction {}{}: bearing {:.0f}, movement yaw {:.0f}, north {:.0f}, aim {:.0f} {:.0f} {:.0f} ({:.1f} m){}", sector, compass() ? " (compass)" : "", word, m.yaw, north_yaw(),
                                      aim.x, aim.y, aim.z, flat(m.feet, aim) / 100,
                                      at_end ? "" : g_r.aim_short ? ", closer: no clear way to the usual point" : g_r.aim_shut ? ", no clear way to it" : ""));
        speech::speak(mb.build(), speech::Kind::Event);
    }
    // Not in a race: a number every second and a half would talk over the moves.
    if (count > 0 && g_r.said_distance && !racing) speech::speak(strings::metres(count), speech::Kind::Event);
}

// Auto-walk's last step: turn the camera to the target, so pushing forward goes to it (a route that
// bends round things ends with the camera wherever it pointed at the start). Pitch is kept.
void face(const Me& m, const P3& target) {
    if (flat(m.feet, target) < 20) return;  // standing on it: no direction to face
    const double yaw = std::atan2(target.y - m.feet.y, target.x - m.feet.x) * 180.0 / std::numbers::pi;
    if (face_yaw(m, yaw)) log::write("nav", std::format("faced the target: yaw {:.0f}", yaw));
}

// Driving a Pétank to its base. True while there's nowhere to walk to yet (it's running), or the route
// just ended. The target moves as the chase goes on, so each stage gets a route of its own.
bool chase_frame(const Me& m) {
    Obj t = g_r.point ? Obj{} : engine::resolve(g_r.target);
    if (!t || !petank::is(t)) return false;
    if (engine::bool_prop(t, "bHidden").value_or(false)) {  // beaten
        stop();
        return true;
    }
    if (!g_r.walking && !beacon_allowed(m)) return true;  // the fight, a menu: nothing said or planned
    const auto c = petank::chase(t, m.feet);
    if (!c) {  // its way isn't known: guided to like any enemy
        g_r.chase = petank::Stage::None;
        return false;
    }
    using petank::Stage;
    if (c->stage != g_r.chase || c->hop != g_r.chase_hop) {
        log::write("nav", std::format("Pétank chase: stage {} -> {}, hop {}", static_cast<int>(g_r.chase), static_cast<int>(c->stage), c->hop));
        const bool stopped = g_r.chase == Stage::Running || (g_r.chase != Stage::None && c->hop != g_r.chase_hop);
        g_r.chase = c->stage;
        g_r.chase_hop = c->hop;
        core::MessageBuilder mb;
        if (stopped && c->stage != Stage::Running) {
            if (const auto at = nav::target_point(t, m.pos)) mb.add(nav::offset_to(*at));
        }
        mb.add(c->stage == Stage::Behind    ? strings::chase_behind
               : c->stage == Stage::Push    ? strings::chase_push
               : c->stage == Stage::Running ? strings::chase_running
                                            : strings::chase_on_base);
        if (g_r.doubt.empty()) speech::speak(mb.build(), speech::Kind::Event);
        // The old route led somewhere else.
        reset_act();
        g_planning = g_looking_on = false;
        g_r.wps.clear();
        g_r.next = 1;
        g_r.straight = g_r.partial = g_r.said_none = g_r.said_partial = g_r.said_no_further = g_r.said_distance = false;
        g_r.dead_end = {1e18, 0, 0};
        g_r.gate.reset();
        g_r.countdown.reset();
        g_r.stuck = 0;
        g_r.progress_at = p3(m.feet);
        g_r.last_progress = now_ms();
        if (c->stage != Stage::Running) start_plan(m, c->stage == Stage::OnBase ? at_person_height(t, c->goal) : c->goal);
    }
    if (c->stage != Stage::Running) return false;
    if (g_r.walking) {
        if (input::take_stick_override()) {
            log::write("nav", "auto-walk cancelled: the player moved the stick");
            stop(strings::stopped, speech::Kind::Answer);
            return true;
        }
        input::set_walk_stick(true, 0, 0);
    }
    g_r.progress_at = p3(m.feet);
    g_r.last_progress = now_ms();
    return true;
}

// ---- The jump assist ([assists] jump_help) ----

// Guide, with the player standing still near the take-off of a jump or a climb onto a ledge: holding X does
// that one move as autowalk does, and gives control back once the player stands on the other side. A tap
// is the player's own jump. On the move X isn't held back at all, so running jumps are never late.

void end_assist(const Me& m) {
    release_controls();
    reset_act();
    g_r.assist = 0;
    g_r.assist_landed = 0;
    g_r.walking = false;
    g_r.brake_until = 0;
    g_r.gate.reset();  // which way from here
    g_r.last_progress = now_ms();
    if (g_planning) {  // the search it held up began elsewhere
        if (const auto t = target_pos(m)) start_plan(m, *t);
    }
}

void assist_failed(const Me& m, std::string_view why) {
    log::write("nav", std::format("jump assist failed: {}", why));
    end_assist(m);
    speech::speak(strings::jump_help_failed, speech::Kind::Event);
    g_r.now_at = g_r.ahead_at = {1e18, 0, 0};  // the same move is named again on coming back to it
    if (const auto t = target_pos(m)) {
        start_plan(m, *t);
        g_r.wps.clear();
        g_r.next = 0;
    }
}

// The move is over: let go of the stick until the player stands still, so a push still held from before
// doesn't run them off a small ledge. True while it has the frame.
bool assist_landed_frame(const Me& m) {
    if (g_r.next <= g_r.assist) return false;
    const uint64_t now = now_ms();
    if (!g_r.assist_landed) {
        g_r.assist_landed = now;
        reset_act();
    }
    input::set_walk_stick(true, 0, 0);
    set_sprint(m, false, now);
    const uint64_t since = now - g_r.assist_landed;
    if (since < 2000 && (since < 200 || m.falling || speed(m) > 30 || !jump_state(m).ok(200))) return true;
    log::write("nav", std::format("jump assist done, {:.0f} cm from the landing", flat(m.feet, g_r.wps[g_r.assist].pos)));
    end_assist(m);
    return true;
}

// The jump or climb the player stands at, by index into the route, or 0.
size_t assist_move(const Me& m) {
    if (!g_cfg.assists.jump_help || !g_r.active || g_r.walking || m.falling || m.custom) return 0;
    size_t k = std::max<size_t>(g_r.next, 1);
    while (k < g_r.wps.size() && g_r.wps[k].move == Move::Walk) ++k;
    if (k >= g_r.wps.size()) return 0;
    const Move mv = g_r.wps[k].move;
    if (mv != Move::Jump && mv != Move::SprintJump && mv != Move::Mantle) return 0;
    const P3& from = g_r.wps[k - 1].pos;
    // Within 3 m by the route: at 1.5 m, holds after "In 2 metres, sprint jump..." only hopped on the spot.
    const double d = k == std::max<size_t>(g_r.next, 1) ? flat(m.feet, from) : along_route(m, k - 1);
    return d < 300 && std::fabs(m.feet.z - from.z) < 100 ? k : 0;
}

// Arms X while it applies, and starts the move on a hold.
bool assist_start(const Me& m) {
    const size_t k = assist_move(m);
    const bool here = k && beacon_allowed(m);
    input::arm_jump_hold(here && speed(m) < 100);
    if (!input::take_jump_hold()) return false;
    if (!here) {  // the route changed under the hold: the press was the player's, so the game gets it
        log::write("nav", "jump assist: nothing to do here now; an ordinary jump");
        press(Deed::Jump, jump_press_ms());
        return false;
    }
    read_sprint_mode();
    log::write("nav", std::format("jump assist: {} from {:.0f} cm off its take-off", core::move_id(g_r.wps[k].move), flat(m.feet, g_r.wps[k - 1].pos)));
    reset_act();
    g_r.assist = k;
    g_r.assist_landed = 0;
    g_r.walking = true;
    g_r.ready_index = g_r.waiting_index = SIZE_MAX;
    g_r.brake_until = 0;
    g_r.progress_at = p3(m.feet);
    g_r.last_progress = now_ms();
    input::take_stick_override();
    input::set_walk_stick_from_push();
    return true;
}

// What's in the way to the target in the air, up to 300 m ahead or 6 s of flight: clear, clear from higher up, or
// clear to one side. The body is swept as it is, so what it finds is what Esquie would run into.
core::AirWay air_ahead(const Me& m, const P3& aim) {
    using Kind = core::AirWay::Kind;
    engine::Tracer t = tracer(m);
    const double far = flat(m.feet, aim);
    // Short of the target by 10 m: what it stands against isn't in the way.
    const double reach = std::min(far - 1000, std::max(30000.0, speed(m) * 6));
    if (!t || reach < 500) return {};
    const double r = m.radius * 0.9, half = m.half_height * 0.9;
    std::string met;
    auto open = [&](const Vec3& a, const Vec3& b) {
        const auto hit = t.capsule(a, b, r, half);
        if (!hit || !hit->blocking || hit->start_penetrating || is_pawn(hit->actor)) return true;
        if (met.empty()) met = std::format("{} at {:.0f} m", engine::name(hit->actor), std::hypot(hit->impact.x - a.x, hit->impact.y - a.y) / 100);
        return false;
    };
    const double dx = (aim.x - m.feet.x) / far * reach, dy = (aim.y - m.feet.y) / far * reach;
    const Vec3& at = m.pos;
    if (open(at, {at.x + dx, at.y + dy, at.z})) return {};
    core::AirWay way{Kind::Blocked};
    for (const int up : {20, 40, 60, 80, 120, 160, 240, 320, 480, 640}) {
        const Vec3 higher{at.x, at.y, at.z + up * 100};
        if (!open(at, higher)) break;  // a roof
        if (!open(higher, {higher.x + dx, higher.y + dy, higher.z})) continue;
        way = {Kind::Up, up};
        break;
    }
    // Too high, or something overhead: the side that opens at the smaller turn.
    for (int turn = 30; way.kind == Kind::Blocked && turn <= 90; turn += 30) {
        for (const int side : {-1, 1}) {
            const double a = side * turn * std::numbers::pi / 180.0;
            if (!open(at, {at.x + dx * std::cos(a) - dy * std::sin(a), at.y + dx * std::sin(a) + dy * std::cos(a), at.z})) continue;
            way = {side < 0 ? Kind::Left : Kind::Right};
            break;
        }
    }
    if (way.kind != g_r.air_way.kind) log::write("nav", std::format("in the air: {} is in the way; {}", met, way.kind == Kind::Up ? std::format("clear {} m up", way.up_m) : way.kind == Kind::Left ? "clear to the left" : way.kind == Kind::Right ? "clear to the right" : "no way seen"));
    return way;
}

// Guide in the air: straight at the target, with how far above or below it is. Landing begins a route.
void fly_frame(const Me& m, const Vec3& target) {
    g_r.progress_at = p3(m.feet);
    g_r.last_progress = now_ms();
    if (!beacon_allowed(m)) return;
    const uint64_t now = now_ms();
    const P3 aim = p3(target);
    const double far = flat(m.feet, aim) / 100;
    const int rise = static_cast<int>(std::lround((target.z - m.feet.z) / 100));
    if (!g_r.air_since) g_r.air_since = now;
    // Not in the first 2 s: taking off carries him up by itself.
    std::string height_word;
    if (now - g_r.air_since > 2000 && now - g_r.air_at >= 300) {
        using Kind = core::AirWay::Kind;
        g_r.air_at = now;
        g_r.air_way = air_ahead(m, aim);
        if (const auto told = g_r.air.update(now, g_r.air_way)) {
            height_word = told->kind == Kind::Up      ? strings::go_up(told->up_m)
                          : told->kind == Kind::Left  ? std::string(strings::round_left)
                          : told->kind == Kind::Right ? std::string(strings::round_right)
                          : told->kind == Kind::Clear ? std::string(strings::high_enough)
                                                      : std::string(strings::blocked_ahead);
            log::write("nav", "in the air: " + height_word);
        }
    }
    if (g_cfg.nav.guide_ticks() && now - g_r.last_beacon > 1200) {
        g_r.last_beacon = now;
        // High while there's something to climb over, else by the target's own height.
        const double lift = g_r.air_way.kind == core::AirWay::Kind::Up ? 0.4 : std::clamp(rise / 100.0, -0.4, 0.4);
        cue(audio::Cue::Beacon, pan_for(bearing_to(m, aim)), 1.0f + static_cast<float>(lift));
    }
    if (g_r.gate_compass != compass()) {
        g_r.gate.reset();
        g_r.gate_compass = compass();
    }
    core::MessageBuilder mb;
    mb.add(height_word);
    const auto say = g_r.flight.update(far);
    if (say == core::FlightTalk::Say::Over) mb.add(strings::flying_over(g_r.name));
    // Over it the bearing swings round: no directions there.
    // What's in the way and being over it are always said; the way in words and how far have a setting each.
    const bool ways = g_cfg.nav.guide_speaks(), metres_too = g_cfg.say_distance;
    if (!ways) g_r.gate.reset();
    if (!metres_too) g_r.said_distance = false;
    const int sector = ways && far > core::FlightTalk::kLeft ? g_r.gate.update(now, word_bearing(m, aim)) : -1;
    if (sector >= 0) mb.add(compass() ? strings::compass_points[static_cast<size_t>(sector)] : strings::directions[static_cast<size_t>(sector)]);
    const bool distance = metres_too && (say == core::FlightTalk::Say::Distance || (!g_r.said_distance && (sector >= 0 || !ways)));
    if (distance) {
        mb.add(strings::metres(static_cast<int>(std::lround(far))));
        g_r.said_distance = true;
        g_r.flight.said(far);
    }
    if ((distance || say == core::FlightTalk::Say::Over) && std::abs(rise) >= 2) mb.add(strings::height_off(std::abs(rise), rise > 0));
    if (const std::string text = mb.build(); !text.empty()) {
        log::write("nav", std::format("flying: {:.0f} m to go, {:+} m in height, bearing {:.0f}", far, rise, bearing_to(m, aim)));
        speech::speak(text, speech::Kind::Event);
    }
}

void route_anew();

// Battles are fought in an arena far from the rest of the level. Guide went on looking for its target from there, up to
// 116 s at a time and never with a way, and pointed 550 m off to the arena when the player was back (2026-12-28). So the
// route is dropped when a battle starts, and looked for again after it. battle::active() ends with the last blow: the
// player still stands in the arena for some 5 s, held by the game.
void fight_frame(const Me& m) {
    static uint64_t free_since = 0, back_at = 0;
    const uint64_t now = now_ms();
    const std::string why = held_why(m);
    if (why == "battle") {
        free_since = back_at = 0;
        if (g_fighting) return;
        g_fighting = true;
        if (!g_r.active) return;
        log::write("nav", std::format("a battle: the route to {} waits", g_r.name));
        if (g_r.assist) end_assist(m);
        release_controls();
        route_anew();
        return;
    }
    if (g_fighting) {
        if (!why.empty()) free_since = 0;
        else if (!free_since) free_since = now;
        if (!free_since || now - free_since < 300) return;
        g_fighting = false;
        back_at = now;
        if (g_r.active) {
            log::write("nav", std::format("the battle is over: looking for the way to {} from {:.0f} {:.0f} {:.0f}", g_r.name, m.feet.x, m.feet.y, m.feet.z));
            route_anew();
            g_r.progress_at = p3(m.feet);
            g_r.last_progress = now;
            if (const auto t = target_pos(m)) start_plan(m, *t);
        }
    }
    // The enemies just beaten: the game hides them, and guide led on to where they stood.
    if (back_at && now - back_at > 3000) back_at = 0;
    if (Obj t = back_at && g_r.active && !g_r.point ? engine::resolve(g_r.target) : Obj{};
        t && engine::is_a(t, "BP_jRPG_Enemy_World_Base_Seamless_C") && engine::bool_prop(t, "bHidden").value_or(false)) {
        log::write("nav", std::format("{} was beaten: the route ends", g_r.name));
        stop(strings::target_gone, speech::Kind::Event);
    }
}

void route_frame(const Me& m) {
    if (chase_frame(m)) return;
    const auto target = target_pos(m);
    if (!target) {
        stop(strings::target_gone, speech::Kind::Event);
        return;
    }
    // An unexplored spot counts as explored once the player is in its ground, which can be metres short of it: guide led
    // on to one already done (Sanctuary, 2026-12-30). Walking to within 2.5 m takes it off too: that's arriving.
    if (g_r.unexplored && !m.falling && !m.custom && unexplored::explored(*target)) {
        const double off = flat(m.feet, p3(*target));
        const bool there = off < 300 && std::fabs(target->z - m.feet.z) < 200;
        log::write("nav", std::format("{} is explored, {:.0f} cm off: the route ends", g_r.name, off));
        stop(there ? std::string(strings::arrived(g_r.name)) : std::string(strings::unexplored_done), speech::Kind::Event);
        cue(audio::Cue::Arrived);
        return;
    }
    const uint64_t now = now_ms();
    // Arrived: within 2 m across, and at the target's level. Measured from the feet: from the body's
    // middle with 3 m of slack, standing under a chest on a ledge 3.4 m up counted as arriving
    // (Lumière, 2026-12-09). An object's location is its base, a character's is its middle.
    const double rise = target->z - m.feet.z;
    // A zone or a range is reached once the body is in it (see start_plan).
    bool in_shape = false, has_shape = false;
    if (const auto s = target_shape_now()) {
        has_shape = true;
        const double top = m.feet.z + 2 * m.half_height;
        in_shape = flat(m.feet, p3(s->centre)) <= std::max(75.0, s->radius) + (m.riding ? m.radius : 0) && top >= s->centre.z - s->half_height &&
                   m.feet.z <= s->centre.z + s->half_height;
    }
    bool near = has_shape ? in_shape : flat(m.feet, p3(*target)) < std::max(200 + (m.riding ? m.radius : 0), g_r.point ? 0 : core::reach_radius(body_radius(engine::resolve(g_r.target)), m.radius) + 50) && rise > -core::kReachBelow && rise < core::kReachAbove;
    // Driving a Pétank: only once it's on its base.
    if (g_r.chase != petank::Stage::None && g_r.chase != petank::Stage::OnBase) near = false;
    // The race's finish: run through it, up to 75 cm short isn't there yet. The game ends the race, and that the route.
    if (race::running() && race::is_finish(g_r.point ? Obj{} : engine::resolve(g_r.target))) near = false;
    // Or when the game offers to interact with it: that's what coming here was for.
    if (!near && !g_r.point) {
        Obj sys = engine::obj_prop(m.controller, "BP_InteractionSystem");
        Obj t = engine::resolve(g_r.target);
        if (sys && t && engine::interface_prop(sys, "ActiveInteraction") == t && call_bool(sys, "CanPlayerProcessInteraction").value_or(false)) {
            log::write("nav", std::format("the game offers it from here: {:.0f} cm off, {:+.0f} cm in height", flat(m.feet, p3(*target)), rise));
            near = true;
        }
    }
    // Not through a wall: within 2 m of it, but with a way round still to walk.
    if (near && !has_shape && !g_planning && (!g_r.partial || g_lead) && !g_r.straight && g_r.next < g_r.wps.size() &&
        along_route(m, g_r.wps.size() - 1) + (g_lead && g_r.partial ? g_scout.left() : 0) > 500 &&
        flat(p3(*target), g_r.route_target) < 100) {
        near = false;
    }
    // ...and on the ground: a jump passing over the target counted as arriving in mid-air.
    if (near && !m.falling && !m.custom) {
        const std::string name = g_r.name;
        log::write("nav", std::format("arrived at {}", name));
        if (g_r.walking && g_r.face_yaw) {
            if (face_yaw(m, *g_r.face_yaw)) log::write("nav", std::format("faced the mark: yaw {:.0f}", *g_r.face_yaw));
        } else if (g_r.walking) {
            face(m, p3(*target));
        }
        stop(strings::arrived(name), speech::Kind::Event);
        cue(audio::Cue::Arrived);
        return;
    }
    if (g_aloft) return fly_frame(m, *target);
    // Before anything else: while autowalk waited for a route, holding the stick below cleared the
    // player's push, so it wasn't cancelled and set off once the search was done.
    if (g_r.walking && input::take_stick_override()) {
        if (g_r.assist) {
            log::write("nav", "jump assist cancelled: the player moved the stick");
            end_assist(m);
            speech::speak(strings::stopped, speech::Kind::Answer);
            return;
        }
        log::write("nav", "auto-walk cancelled: the player moved the stick");
        stop(strings::stopped, speech::Kind::Answer);
        return;
    }
    // A race's countdown: the game holds the player. The route is looked for meanwhile, and autowalk waits for "Go!".
    if (race::counting()) {
        plan_frame(m, *target);
        if (!g_r.active) return;
        if (g_r.walking) input::set_walk_stick(true, 0, 0);
        g_r.progress_at = p3(m.feet);
        g_r.last_progress = now;
        return;
    }
    if (g_r.assist && assist_landed_frame(m)) return;
    // A search under way waits for the assist's move to end, and for autowalk's jump: a new route in the middle of one
    // turned it round in the air (between Wipeout's bridges, 2026-12-29).
    const bool mid_jump = g_r.walking && !g_r.wps.empty() && (m.falling || g_r.act == Act::Pressed);
    if (g_planning && !g_r.assist && !mid_jump) {
        plan_frame(m, *target);
        if (!g_r.active) return;  // it ended the route
        if (g_r.wps.empty()) {
            if (g_r.walking) input::set_walk_stick(true, 0, 0);  // wait for the route
            g_r.progress_at = p3(m.feet);  // waiting isn't being stuck
            g_r.last_progress = now;
            return;
        }
    }
    advance(m);
    if (g_r.assist && assist_landed_frame(m)) return;
    const bool in_move = g_r.act != Act::None || m.custom || m.falling || g_r.assist;

    look_on_frame(m, *target, in_move);
    if (g_planning && g_r.wps.empty()) {
        if (g_r.walking) input::set_walk_stick(true, 0, 0);
        return;
    }

    // Replan: now and then, when off the route, and at the end of a route that stopped short.
    const bool carried = !in_move && carried_along(m);
    // At the end of what's been seen of the quick way: the next stretch takes a moment.
    if (g_lead && !g_planning && !in_move && g_r.partial && g_r.next >= g_r.wps.size() && !g_r.wps.empty()) {
        if (g_r.walking) input::set_walk_stick(true, 0, 0);
        g_r.progress_at = p3(m.feet);
        g_r.last_progress = now;
        return;
    }
    if (!g_planning && !in_move && !carried) {
        // A partial route isn't replanned on the timer: the search behind it went through everything
        // in range (1-2 s each time in Lumière) and finds the same thing until the player reaches
        // its end or leaves it.
        // What stood in the way is smashed, or something else went: there may be a way now.
        if (g_r.blocker.p && g_r.blocked_map != g_remapped) {
            g_r.announce_found = true;
            g_r.blocker = {};
            g_r.wps.clear();
            start_plan(m, *target);
            if (g_r.walking) input::set_walk_stick(true, 0, 0);
            return;
        }
        const bool timer = !g_r.partial && !g_lead && now - g_r.last_plan > (g_r.aim_shut && !g_r.walking ? 1500u : 4000u);
        bool replan = timer, needed = false;
        if (g_r.next >= g_r.wps.size()) {
            const bool still = flat(m.feet, g_r.dead_end) < 200 && std::fabs(m.feet.z - g_r.dead_end.z) < 150 &&
                               flat(g_r.dead_end_target, p3(*target)) < 200;
            if (g_r.blocker.p && !g_r.wps.empty() && flat(m.feet, g_r.wps.back().pos) < 200) {
                if (!still) at_blocker(m, *target);
                if (!g_r.active) return;
            } else replan = replan || ((g_r.partial || g_r.straight) && !still);
            // At the end of a partial route: wait there for the next one. Pushing on towards the target
            // meanwhile counted as stuck after 4 s, and each time the search began again.
            if (replan && g_r.partial) {
                if (!resume_search()) {
                    g_r.wps.clear();
                    start_plan(m, *target);
                }
                if (g_r.walking) input::set_walk_stick(true, 0, 0);
                return;
            }
        } else if (g_r.next > 0) {
            // Distance from the current leg.
            const auto& a = g_r.wps[g_r.next - 1].pos;
            const auto& b = g_r.wps[g_r.next].pos;
            const double lx = b.x - a.x, ly = b.y - a.y, l2 = std::max(1.0, lx * lx + ly * ly);
            const double t = std::clamp(((m.feet.x - a.x) * lx + (m.feet.y - a.y) * ly) / l2, 0.0, 1.0);
            const double off = std::hypot(m.feet.x - (a.x + lx * t), m.feet.y - (a.y + ly * t));
            const double above = a.z + (b.z - a.z) * t - m.feet.z;
            // Backing up for a run-up isn't leaving the route: from 2.7 m back it looked for a new one, which began the
            // run-up again, seven times over (2026-12-29).
            const double back = core::is_jump(g_r.wps[g_r.next].move) ? g_r.wps[g_r.next].runup : 0;
            if (off > (m.riding ? 600 : 250 + back) || std::fabs(above) > 300) replan = needed = true;
            // Fallen off it: guide pointed at the route 16 m overhead while it looked for a new one (Esquie's Nest,
            // 2026-12-27). With no route it says it's looking, and the search gets the bigger share of each frame.
            if (above > 300 && !m.riding) g_r.wps.clear();
        }
        if (replan && needed && g_lead && !g_r.wps.empty()) {  // back onto the quick way from here
            if (!g_lead_back) {
                g_lead_back = true;
                g_scout.zoom(g_grid, p3(m.feet));
                log::write("nav", "off the quick way: back onto it from here");
            }
            replan = false;
        }
        if (replan) {
            // The whole of it only where that's quick, or where the way to what's ahead isn't there any more.
            const bool whole = (timer && !needed && g_plan_took <= 1000) || g_local_failed >= 2;
            if (whole) g_local_failed = 0;
            if (!(needed && resume_search()) && (whole || !start_local(m, *target))) start_plan(m, *target);
            g_plan_timer = timer && !needed && g_r.next < g_r.wps.size();
            if (g_r.wps.empty()) {
                if (g_r.walking) input::set_walk_stick(true, 0, 0);
                return;
            }
        }
    }

    // Held up: hasn't got 2 m from where it was in 4 s. (Not "closer to the target": routes change
    // with every replan, and a detour goes away from the target for a while.) Being in the air
    // doesn't count as getting on: auto-walk slid off the same rock every 4 s for half a minute,
    // each slip restarted the clock, and it never knew it was stuck (Spring Meadows, 2026-12-19).
    if (carried || flat(m.feet, g_r.progress_at) > 200 || g_r.act != Act::None || m.custom || (g_planning && g_r.wps.empty())) {
        g_r.progress_at = p3(m.feet);
        g_r.last_progress = now;
    }
    // The clock may have been set later in this frame than `now`, when a search just ended: taken as ages ago, autowalk gave
    // up the moment it had its new route (Ancient Sanctuary, 2026-12-30).
    const bool held_up = now > g_r.last_progress && now - g_r.last_progress > 4000 && !m.falling;

    if (g_r.walking) {
        const double remaining = g_r.next < g_r.wps.size() ? along_route(m, g_r.wps.size() - 1) : flat(m.feet, p3(*target));
        // Reaching waypoints doesn't reset the count: a detour's first ones can be within reach of
        // the stall spot, and the count stayed at 1 for 40 s (Lumière, 2026-12-14).
        if (g_r.stuck > 0 && flat(m.feet, g_r.stuck_at) > 200) {
            g_r.stuck = 0;
            g_r.step_jumped = false;
        }
        if (held_up && g_r.assist) {
            assist_failed(m, "no progress");
            return;
        }
        // While a new route is being looked for: the search was begun again every 4 s, and never ended. A regular check
        // doesn't count: with one always under way, autowalk stood still for 40 s and never knew (2026-12-28).
        if (held_up && g_planning && !g_plan_timer) {
            g_r.last_progress = now;
        } else if (held_up) {
            g_r.stuck_at = p3(m.feet);
            log::write("nav", std::format("auto-walk made no progress; {:.0f} cm left (stuck {}), at {:.0f} {:.0f} {:.0f}", remaining, g_r.stuck + 1, m.feet.x, m.feet.y, m.feet.z));
            if (++g_r.stuck >= 3) {
                stop(strings::walk_stuck, speech::Kind::Event);
                return;
            }
            // Look again around here, and keep away from where it stuck: 1.5 m round the point 75 cm
            // ahead, the whole gap and the player's own spot. With 75 cm the next route went one
            // cell past the mark's edge, through the same gap (a crate at the Lumière festival,
            // 2026-12-14: three stalls before a route went the other way round).
            const auto keep_away = [&](double cost) {
                g_grid.forget_near(p3(m.feet), 300);
                if (g_r.next >= g_r.wps.size()) return;
                const auto& t = g_r.wps[g_r.next].pos;
                const double d = std::max(1.0, flat(m.feet, t));
                g_grid.penalize({m.feet.x + (t.x - m.feet.x) / d * 75, m.feet.y + (t.y - m.feet.y) / d * 75, m.feet.z}, 150, cost);
            };
            // If a step up is in the way, jump, once: how the player got up that rock. Not only the first time it's stuck:
            // pushing sideways may be what brings it in front of the step (Ancient Sanctuary, 2026-12-30).
            if (g_cfg.nav.auto_moves && g_r.next < g_r.wps.size()) {
                const P3& to = g_r.wps[g_r.next].pos;
                if (const auto up = g_r.step_jumped ? std::nullopt : step_ahead(m, to)) {
                    g_r.step_jumped = true;
                    log::write("nav", std::format("held up at a step of {:.0f} cm: jump pressed", *up));
                    stick_towards(bearing_to(m, to));
                    press(Deed::Jump, jump_press_ms());
                    g_r.last_progress = g_r.step_jump_at = now;
                    return;
                }
                if (g_r.stuck == 1 && g_r.wps[g_r.next].move == Move::Walk && start_nudges(m, to, now)) {
                    // Lightly, the first time: it may only have caught on something, with the way round a long one. Without a
                    // mark it walked straight back into a gap too narrow for it (Lumière, 2026-12-30).
                    keep_away(core::NavGrid::kSlightPenalty);
                    g_r.anew = true;
                    nudge_frame(m, now);
                    return;
                }
            }
            keep_away(core::NavGrid::kPenalty);
            g_r.anew = false;
            g_r.last_progress = now;
            g_r.stuck_plan = g_scout_off = true;
            if (g_r.partial && resume_search()) {
                input::set_walk_stick(true, 0, 0);
                return;
            }
            start_plan(m, *target);
        }
        // The jump did nothing: in a crack the game counts the player as falling, and takes no jump (2026-12-29).
        if (g_r.step_jump_at && now - g_r.step_jump_at > 900) {
            g_r.step_jump_at = 0;
            if (flat(m.feet, g_r.stuck_at) < 30 && g_r.next < g_r.wps.size()) start_nudges(m, g_r.wps[g_r.next].pos, now);
        }
        if (nudge_frame(m, now)) return;
        if (g_r.anew && !m.falling && !m.custom) {
            g_r.anew = false;
            g_r.last_progress = now;
            g_r.stuck_plan = g_scout_off = true;
            if (g_r.partial && resume_search()) {
                input::set_walk_stick(true, 0, 0);
                return;
            }
            start_plan(m, *target);
        }
        if (g_r.next < g_r.wps.size()) walk_frame(m);
        else if (g_r.partial) input::set_walk_stick(true, 0, 0);  // the end of it: the target isn't this way
        else stick_towards(bearing_to(m, p3(*target)));
        return;
    }
    // Guide: held up with a step ahead that's too high to walk up. Held up is no metre gained along the route in 3 s
    // of pushing the stick: by the distance from one place, going round and round in front of it never counted. Said
    // again every 6 s until they're over it.
    const double left = g_r.next < g_r.wps.size() ? along_route(m, g_r.wps.size() - 1) : 0;
    if (left < g_r.least_left - 100 || left > g_r.least_left + 500 || !pushing() || m.falling || m.custom) {
        if (left < g_r.least_left - 100 || left > g_r.least_left + 500) g_r.least_left = left;
        g_r.least_at = now;
    }
    if (now - g_r.least_at > 3000 && g_r.next < g_r.wps.size() && g_r.wps[g_r.next].move == Move::Walk) {
        if (now - g_r.step_said > 6000 && beacon_allowed(m)) {
            auto up = step_ahead(m, g_r.wps[g_r.next].pos);
            if (!up || *up <= g_grid.settings().limits.step_height) up = step_ahead(m, guide_aim(m));
            if (up && *up > g_grid.settings().limits.step_height) {
                g_r.step_said = now;
                log::write("nav", std::format("guide held up at a step of {:.0f} cm", *up));
                speech::speak(strings::now(strings::jump_step(button(Deed::Jump))), speech::Kind::Event);
            }
        }
    }
    if (assist_start(m)) return;
    guide_frame(m, *target);
}

// ---- Ledge guard ----

core::LedgeGuard g_guard;
bool g_guard_on = false;
bool g_guard_blocking = false;
uint64_t g_guard_last = 0;
uint64_t g_guard_cooldown_until = 0;

void unblock() {
    if (g_guard_blocking) input::set_stick_block(false);
    g_guard_blocking = false;
}

// ---- Narrow ground ----
// A beam to balance on: with a drop on both sides, a tone on the side the player has drifted to, rising towards
// where the ground stops holding them. Heard with guide or without it; autowalk needs none.

struct Narrow {
    double across = 0;  // the way across, radians in the world
    double off = 0;     // -1..1 along it (core::off_middle)
    double width = 0;
    uint64_t at = 0;    // when it was last seen under the player
};
Narrow g_narrow;
constexpr size_t kBalanceSlot = 4;  // after the wall hum's
constexpr double kNarrow = 130;     // wider than this isn't: a walk down its middle needs no help
bool g_balance_heard = false;

// From the feet to the middle of the narrow ground they're on; nothing on wide ground.
std::optional<std::pair<double, double>> to_middle() {
    if (now_ms() - g_narrow.at > 150) return std::nullopt;
    const double d = -g_narrow.off * g_narrow.width / 2;
    return std::pair(std::cos(g_narrow.across) * d, std::sin(g_narrow.across) * d);
}

P3 on_narrow(const Me& m, const P3& aim) {
    const auto mid = to_middle();
    return mid ? core::along_middle(p3(m.feet), mid->first, mid->second, aim) : aim;
}

std::optional<Narrow> narrow_ground(const Me& m) {
    engine::Tracer t = tracer(m);
    if (!t) return std::nullopt;
    const auto& l = g_grid.settings().limits;
    const double min_drop = g_grid.settings().ledge_min_drop, knee = l.step_height + 10;
    std::array<bool, core::kRing> missing{};
    for (size_t i = 0; i < core::kRing; ++i) {
        const double a = 2 * std::numbers::pi * static_cast<double>(i) / core::kRing, x = m.feet.x + std::cos(a) * 80, y = m.feet.y + std::sin(a) * 80;
        const auto h = t.line({x, y, m.feet.z + knee}, {x, y, m.feet.z - min_drop});
        missing[i] = !(h && h->blocking);
    }
    auto across = core::across_narrow(missing);
    // Near its side the ring finds ground on the other, over the beam's top: it's still the one they were on.
    if (!across && now_ms() - g_narrow.at < 300) across = g_narrow.across;
    if (!across) return std::nullopt;
    double cx = std::cos(*across), cy = std::sin(*across);
    // A railing or a wall on either side keeps the player on.
    for (double side : {-80.0, 80.0}) {
        const auto h = t.line({m.feet.x, m.feet.y, m.feet.z + knee}, {m.feet.x + cx * side, m.feet.y + cy * side, m.feet.z + knee});
        if (h && h->blocking) return std::nullopt;
    }
    // The strip that holds, nearest the feet, 10 cm at a time, then its edges to about 1 cm; `on` cm along from the feet.
    auto strip = [&](double on) -> std::optional<std::pair<double, double>> {
        const double ox = m.feet.x - cy * on, oy = m.feet.y + cx * on;
        auto holds = [&](double d) {
            const double x = ox + cx * d, y = oy + cy * d;
            const auto h = t.line({x, y, m.feet.z + knee}, {x, y, m.feet.z - knee});
            return h && h->blocking && !h->start_penetrating && h->normal.z >= l.walkable_floor_z;
        };
        double in = 1e9;
        for (int k = 0; k <= 8 && in > 1e8; ++k) {
            if (holds(k * 10)) in = k * 10;
            else if (holds(-k * 10)) in = -k * 10;
        }
        if (in > 1e8) return std::nullopt;
        auto edge = [&](double step) {
            double d = in;
            while (std::fabs(d - in) <= kNarrow && holds(d + step)) d += step;
            for (double s = step / 2; std::fabs(s) >= 1; s /= 2) {
                if (holds(d + s)) d += s;
            }
            return d;
        };
        const std::pair ends(edge(-10), edge(10));
        if (ends.second - ends.first > kNarrow) return std::nullopt;
        return ends;
    };
    auto here = strip(0);
    if (!here) return std::nullopt;
    // Which way it really runs: by its middle 80 cm on and back, where it's as wide there.
    const double wide = here->second - here->first;
    auto middle = [&](double on) -> std::optional<double> {
        const auto s = strip(on);
        if (!s || std::fabs(s->second - s->first - wide) > 15) return std::nullopt;
        return (s->first + s->second) / 2;
    };
    const auto fore = middle(80), back = middle(-80);
    if (fore || back) {
        const double mid = (here->first + here->second) / 2;
        *across = core::true_across(*across, fore.value_or(mid) - back.value_or(mid), (fore ? 80 : 0) + (back ? 80 : 0));
        // Steadied by the looks before: one alone was 6 degrees off at a beam's side (2026-12-29).
        if (now_ms() - g_narrow.at < 300) {
            const double turn = std::remainder(*across - g_narrow.across, std::numbers::pi);
            if (std::fabs(turn) < std::numbers::pi / 12) *across = g_narrow.across + turn * 0.3;
        }
        cx = std::cos(*across);
        cy = std::sin(*across);
        if (const auto again = strip(0)) here = again;
    }
    return Narrow{*across, core::off_middle(here->first, here->second), here->second - here->first, now_ms()};
}

bool narrow_lately() { return now_ms() - g_narrow.at < 1000; }

void balance_frame(const Me& m) {
    static uint64_t last = 0;
    static bool was = false;
    const uint64_t now = now_ms();
    if (now - last < 50) return;
    last = now;
    const bool on_foot = !m.falling && !m.custom && !battle::active() && speed(m) < 5000;
    if (was && m.falling) {
        log::write("nav", std::format("left narrow ground at {:.0f} {:.0f} {:.0f}: {:.0f} cm wide, {:+.0f}% off its middle, speed {:.0f}", m.feet.x, m.feet.y, m.feet.z,
                                      g_narrow.width, g_narrow.off * 100, speed(m)));
    }
    std::optional<Narrow> n;
    if (on_foot && held_why(m).empty()) n = narrow_ground(m);
    if (n) {
        if (!was) log::write("nav", std::format("on narrow ground, {:.0f} cm wide, at {:.0f} {:.0f} {:.0f}", n->width, m.feet.x, m.feet.y, m.feet.z));
        g_narrow = *n;
    }
    was = n.has_value();
    core::Balance b;
    if (n && !g_r.walking && beacon_allowed(m)) b = core::balance_tone(n->off);
    if (b.gain <= 0 && !g_balance_heard) return;
    g_balance_heard = b.gain > 0;
    const double side = (g_narrow.across + (g_narrow.off < 0 ? std::numbers::pi : 0)) * 180.0 / std::numbers::pi;
    audio::set_loop(kBalanceSlot, audio::Cue::Balance, b.gain, pan_for(side - m.yaw), b.pitch);
}

// Says when the game goes over to walking or back, by the pace it wants: the pace it has also passes through walking each
// time the character sets off. Autowalk and the jump assist put it back to running themselves (keep_running).
void pace_frame(const Me& m) {
    static core::PaceWatch watch;
    static engine::Ref who;
    if (m.riding) return;
    if (const engine::Ref me = engine::ref(m.pawn); !(who == me)) {
        who = me;
        watch.reset();
    }
    const auto pace = engine::byte_prop(m.pawn, "DesiredGait");  // EALSGait: walking, running, sprinting
    if (!pace) return;
    const auto say = watch.frame(*pace, g_r.walking || m.custom || m.falling || !beacon_allowed(m), now_ms());
    if (!say) return;
    log::write("nav", std::format("the game's pace: {}, speed {:.0f}", *say ? "walking" : "running", speed(m)));
    if (g_cfg.say_pace) speech::speak(strings::pace(*say), speech::Kind::Event);
}

void guard_frame(const Me& m) {
    const uint64_t now = now_ms();
    if (now - g_guard_last < 30) return;
    g_guard_last = now;
    // It has been late at times, why isn't known (the user, 2026-12-29): what it knew when they went over.
    static uint64_t warned = 0;
    static bool was_falling = false;
    if (m.falling && !was_falling && g_guard_on && !g_r.walking && m.velocity.z <= 0) {
        log::write("nav", std::format("over an edge with the ledge guard on, at {:.0f} {:.0f} {:.0f}: speed {:.0f}, {}, {}{}", m.feet.x, m.feet.y, m.feet.z, speed(m),
                                      g_guard_blocking ? "holding back" : g_guard.released() ? "let through after the wait" : "not holding back",
                                      warned ? std::format("last warning {} ms ago", now - warned) : "no warning yet",
                                      g_narrow.at && now - g_narrow.at < 5000
                                          ? std::format("; narrow ground {} ms ago, {:+.0f}% off its middle, running {:.0f} degrees, the walk {:.0f}", now - g_narrow.at, g_narrow.off * 100,
                                                        g_narrow.across * 180.0 / std::numbers::pi + 90, std::atan2(m.velocity.y, m.velocity.x) * 180.0 / std::numbers::pi)
                                          : std::string()));
    }
    was_falling = m.falling;
    if (!g_guard_on || g_r.walking || m.custom || m.falling || now < g_guard_cooldown_until || !beacon_allowed(m)) {
        g_guard.reset();
        unblock();
        return;
    }
    // Which way is the player going: the stick or the movement keys, else the character's velocity.
    static uint64_t dead_read = 0;
    if (!dead_read || now - dead_read > 10000) {  // the player can change it
        dead_read = now;
        read_sprint_mode();
    }
    auto st = input::player_stick();
    // The way the game goes by it: within some 11 degrees of an axis that's straight along the axis.
    if (const auto as = core::after_dead_zone(st.x, st.y, g_stick_dead); std::hypot(st.x, st.y) > 0.35f && std::hypot(as.x, as.y) > 0.05) {
        const double len = std::hypot(as.x, as.y);
        st.x = static_cast<float>(as.x / len);
        st.y = static_cast<float>(as.y / len);
    }
    // The keys held, and not what the game was left of them.
    const bool by_keys = !(st.age_ms < 250 && std::hypot(st.x, st.y) > 0.35f);
    if (by_keys) st = input::player_keys();
    double dir_deg;
    bool moving;
    double stick_bearing = 0;
    const bool stick_live = st.age_ms < 250 && std::hypot(st.x, st.y) > 0.35f;
    if (stick_live) {
        stick_bearing = std::atan2(st.x, st.y) * 180.0 / std::numbers::pi;
        dir_deg = m.yaw + stick_bearing;
        moving = true;
    } else {
        moving = speed(m) > 150;
        dir_deg = std::atan2(m.velocity.y, m.velocity.x) * 180.0 / std::numbers::pi;
        stick_bearing = dir_deg - m.yaw;
    }
    // Along a beam, look along it: its edge is within reach of the slightest slant, and the balance tone tells of
    // it. Pushing across it is still held back, and so is a slant's push to a side that's near: looking only along, the
    // guard let them drift off, warning 33 and 66 ms before the fall (2026-12-29, 20 degrees off a 70 cm beam).
    std::optional<double> side;  // the way to it, from the camera's
    if (now - g_narrow.at < 150) {
        const double along = g_narrow.across * 180.0 / std::numbers::pi + 90;
        double off = std::remainder(dir_deg - along, 180.0);
        if (std::fabs(off) < 25) {
            const double walk = dir_deg * std::numbers::pi / 180.0, to = std::cos(walk - g_narrow.across);  // the part of the walk across it
            const double near = g_narrow.off < 0 ? -1 : 1;  // the nearer side
            // Close to it, the stick is left with a little less than straight along. A key can only be let go of, so not for those.
            const double lean = by_keys ? 0 : core::lean_in(g_narrow.off, g_narrow.width);
            const double slant = std::asin(std::clamp(to, -1.0, 1.0)) + near * lean;
            if (stick_live && (speed(m) > 50 || g_guard_blocking) && core::side_near(g_narrow.off, g_narrow.width, slant, std::max(speed(m), 100.0))) {
                const double s = slant < 0 ? -1 : 1, on = std::sin(walk - g_narrow.across) < 0 ? -1 : 1;  // along: a quarter turn on from across, or back
                const double c = g_narrow.across, x = s * std::cos(c) * std::cos(lean) - on * std::sin(c) * std::sin(lean),
                             y = s * std::sin(c) * std::cos(lean) + on * std::cos(c) * std::sin(lean);
                side = std::atan2(y, x) * 180.0 / std::numbers::pi - m.yaw;
            }
            dir_deg -= off;
        }
    }
    bool over_edge = false;
    core::Drop cls = core::Drop::None;
    // Start a warning only while the character really moves (a stick pushed in a menu moves nothing).
    if (moving && (speed(m) > 50 || g_guard_blocking)) {
        engine::Tracer t = tracer(m);
        if (t) {
            const auto& l = g_grid.settings().limits;
            const double rad = dir_deg * std::numbers::pi / 180.0;
            const double dx = std::cos(rad), dy = std::sin(rad);
            const double ahead = m.radius + 40 + speed(m) * 0.15;
            const double knee = l.step_height + 10;
            const Vec3 at{m.feet.x + dx * ahead, m.feet.y + dy * ahead, m.feet.z};
            // A wall ahead isn't an edge.
            const auto wall = t.line({m.feet.x, m.feet.y, m.feet.z + knee}, {at.x, at.y, at.z + knee});
            if (!(wall && wall->blocking && !is_pawn(wall->actor))) {
                const double min_drop = g_grid.settings().ledge_min_drop;
                const auto near = t.line({at.x, at.y, at.z + knee}, {at.x, at.y, at.z - min_drop});
                if (!(near && near->blocking)) {
                    // Where long falls don't send the player back, what's below may be far down (a tower of 270 m).
                    const double depth = !l.falls_reset ? 40000 : l.kill_fall > 0 ? l.kill_fall + 300 : 3000;
                    const auto deep = t.line({at.x, at.y, at.z + knee}, {at.x, at.y, at.z - depth});
                    const double drop = deep && deep->blocking && !in_fall(at.x, at.y, deep->impact.z) ? m.feet.z - deep->impact.z : -1;
                    // No floor at all within reach counts as a reset too.
                    cls = core::classify_drop(l, drop, min_drop);
                    over_edge = cls != core::Drop::None;
                    if (over_edge && !g_guard_blocking) {
                        log::write("nav", std::format("ledge guard: drop {:.0f} cm ({}) ahead", drop,
                                                      cls == core::Drop::Reset ? "checkpoint reset" : "ledge"));
                    }
                }
            }
        }
    }
    // At the take-off of a jump guide is giving, heading for its landing: the edge is the point. Holding
    // the stick there stopped the run, and the player jumped from standing still into a 7 m fall twice
    // (Flying Waters' columns, 2026-12-20).
    if (over_edge && g_r.active && g_r.next < g_r.wps.size() && g_r.next > 0) {
        const auto& to = g_r.wps[g_r.next];
        const auto& from = g_r.wps[g_r.next - 1];
        // A sprint jump from a run falls short anyway: there it holds, and walking off twice was no jump (2026-12-29).
        const bool fast = to.move == Move::Jump || speed(m) > g_grid.settings().limits.run_speed + 30;
        if ((to.move == Move::Jump || to.move == Move::SprintJump) && fast && flat(m.feet, from.pos) < 400) {
            const double want = std::atan2(to.pos.y - from.pos.y, to.pos.x - from.pos.x) * 180.0 / std::numbers::pi;
            double off = std::fmod(std::fabs(dir_deg - want), 360.0);
            if (off > 180) off = 360 - off;
            if (off < 50) over_edge = false;
        }
    }
    // The stick loses only its push to the side and goes on along the beam, for as long as it leans: that isn't asking
    // to go over. A key can't be split, so it's let go of as at any edge, and lets them over after the wait.
    if (side && !over_edge) {
        static uint64_t sided = 0;
        if (now - sided > 1000)
            log::write("nav", std::format("ledge guard: the side of narrow ground, {:.0f} cm wide, {:+.0f}% off its middle, speed {:.0f}", g_narrow.width, g_narrow.off * 100, speed(m)));
        if (!by_keys) {
            if (now - sided > 1000) cue(audio::Cue::Edge);
            sided = warned = now;
            const double rad = *side * std::numbers::pi / 180.0;
            input::set_stick_block(true, static_cast<float>(std::sin(rad)), static_cast<float>(std::cos(rad)));
            g_guard_blocking = true;
            return;
        }
        sided = now;
        over_edge = true;
        stick_bearing = *side;
    }
    const auto out = g_guard.update(now, over_edge, kLedgeGuardDelayMs);
    if (out.warn) warned = now;
    if (out.warn) cue(audio::Cue::Edge, 0, cls == core::Drop::Reset ? kResetPitch : 1.0f);
    if (out.block) {
        const double rad = stick_bearing * std::numbers::pi / 180.0;
        input::set_stick_block(true, static_cast<float>(std::sin(rad)), static_cast<float>(std::cos(rad)));
        g_guard_blocking = true;
    } else {
        unblock();
    }
}

// ---- Sound glossary (the settings menu's last category) ----

void play_glossary_cue_inner(size_t index) {
    switch (index) {
        case 0: audio::play(audio::Cue::Edge); break;
        case 1: audio::play(audio::Cue::Edge, 0, kResetPitch); break;
        case 2: audio::play(audio::Cue::Jump); break;
        case 3: audio::play(audio::Cue::Action); break;
        case 4: audio::play(audio::Cue::Beacon); break;
        case 5: audio::play(audio::Cue::Arrived); break;
        case 6: audio::play(audio::Cue::ClimbHold); break;
        case 7: audio::play(audio::Cue::Gradient); break;
        case 8: audio::play(audio::Cue::JumpCounter); break;
        case 9: audio::play(audio::Cue::QteWindow); break;
        case 10: audio::play(audio::Cue::QtePerfect); break;
        case 11: audio::play(audio::Cue::AimTone); break;
        case 12: audio::play(audio::Cue::AimOn); break;
        // Explore: the wall hum in each direction (a short burst of the loop), then the pings.
        case 13: case 14: case 15: case 16: {
            const core::HumDir dirs[] = {core::HumDir::Ahead, core::HumDir::Right, core::HumDir::Left, core::HumDir::Behind};
            explore::play_wall_sample(dirs[index - 13]);
            break;
        }
        case 17: audio::play(audio::Cue::Loot); break;
        case 18: audio::play(audio::Cue::Thing); break;
        case 19: audio::play(audio::Cue::Person); break;
        case 20: audio::play(audio::Cue::Exit); break;
        case 21: audio::play(audio::Cue::Breakable); break;
        case 22: audio::play(audio::Cue::Petank); break;
        case 23: audio::play(audio::Cue::PetankBase); break;
        case 24: audio::play(audio::Cue::Strike); break;
        case 25: audio::play(audio::Cue::Defend); break;
        case 26: audio::play(audio::Cue::DefendJump); break;
        case 27: audio::play(audio::Cue::Way); break;
        case 28: audio::play(audio::Cue::Balance, -0.8f, 1.2f, 0.5f); break;
        case 29: audio::play(audio::Cue::PlatformNear); break;
        case 30: audio::play(audio::Cue::PlatformAway); break;
        case 31: boulders::play_sample(); break;
        case 32: audio::play(audio::Cue::BoulderPast); break;
        case 33: audio::play(audio::Cue::Ball); break;
        case 34: audio::play(audio::Cue::FireBall); break;
        case 35: audio::play(audio::Cue::BallBeat); break;
        case 36: audio::play(audio::Cue::BallHere); break;
        case 37: explore::play_wall_sample(core::HumDir::Ahead, core::Past::Rough); break;
        case 38: explore::play_wall_sample(core::HumDir::Ahead, core::Past::Water); break;
        case 39: audio::play(audio::Cue::ControlLost); break;
        case 40: audio::play(audio::Cue::ControlBack); break;
        default: audio::play(audio::Cue::Waypoint); break;
    }
}

// ---- Probes: measurements for docs/navigation.md ([navprobe] lines) ----

engine::Ref g_probe_world;
struct Flight {
    bool in_air = false;
    Vec3 start;
    core::FallTrack fall;
    double apex = 0;
    uint64_t t0 = 0;
    bool sprint = false;
    double speed = 0;
} g_flight;

void probe_level(const Me& m) {
    const auto l = read_limits(m);
    log::write("navprobe", std::format("level {}: {}", engine::name(engine::world()), describe(l)));
    engine::Tracer t = tracer(m);
    log::write("navprobe", std::format("traces {} with profile {}", t ? "available" : "UNAVAILABLE", t.profile()));
    {
        Obj d = engine::obj_prop(m.pawn, "BP_FallDetectorComponent");
        const auto fmt = [](std::optional<double> v) { return v ? std::format("{:.1f}", *v) : std::string("?"); };
        const auto on = engine::bool_prop(d, "EnableKillDetection");
        log::write("navprobe", std::format("fall detector {}: KillDistance {}, KillTime {}, EnableKillDetection {}", d ? "found" : "NOT FOUND",
                                           fmt(engine::number_prop(d, "KillDistance")), fmt(engine::number_prop(d, "KillTime")),
                                           on ? (*on ? "yes" : "no") : "?"));
    }
    if (t) {
        const auto t0 = Clock::now();
        int hits = 0;
        for (int i = 0; i < 50; ++i) {
            const auto h = t.line({m.feet.x + i * 10, m.feet.y, m.feet.z + 200}, {m.feet.x + i * 10, m.feet.y, m.feet.z - 500});
            hits += h && h->blocking;
        }
        const auto t1 = Clock::now();
        const Vec3 c{m.pos.x, m.pos.y, m.pos.z + 5};
        int fits = 0;
        for (int i = 0; i < 20; ++i) {
            const auto h = t.capsule(c, c, m.radius * 0.9, m.half_height);
            fits += h && !h->blocking;
        }
        const auto t2 = Clock::now();
        const auto us = [](auto d) { return std::chrono::duration_cast<std::chrono::microseconds>(d).count(); };
        log::write("navprobe", std::format("50 line traces {} us ({} hit), 20 capsule fits {} us ({} fit where the player stands)",
                                           us(t1 - t0), hits, us(t2 - t1), fits));
        // The Climbable channel (its number is derived, not confirmed): straight down on a 1 m grid
        // 20 m across. Floors and walls shouldn't hit; props placed as climbable should.
        int lines = 0, climb_hits = 0;
        std::vector<std::string> seen;
        for (int ix = -10; ix <= 10; ++ix) {
            for (int iy = -10; iy <= 10; ++iy) {
                ++lines;
                const double x = m.feet.x + ix * 100, y = m.feet.y + iy * 100;
                const auto h = t.climbable({x, y, m.feet.z + 500}, {x, y, m.feet.z - 300});
                if (!h || !h->blocking) continue;
                ++climb_hits;
                std::string n = core::readable_name(engine::name(h->actor));
                if (seen.size() < 8 && std::find(seen.begin(), seen.end(), n) == seen.end()) seen.push_back(std::move(n));
            }
        }
        std::string names;
        for (const auto& n : seen) names += (names.empty() ? "" : ", ") + n;
        log::write("navprobe", std::format("climbable channel: {} of {} downward lines hit within 10 m{}{}", climb_hits, lines,
                                           names.empty() ? "" : ": ", names));
    }
    // What it would cost to list what stands on a patch of ground, for comparing a remembered map with the level: 16 m
    // patches round the player, 60 m of height.
    {
        size_t parts = 0, most = 0;
        std::string named;
        const auto t0 = Clock::now();
        for (int ix = -1; ix <= 1; ++ix) {
            for (int iy = -1; iy <= 1; ++iy) {
                const auto in = engine::parts_in_box(m.pawn, {m.feet.x + ix * 1600, m.feet.y + iy * 1600, m.feet.z}, {800, 800, 3000});
                parts += in.size();
                most = std::max(most, in.size());
                if (ix || iy) continue;
                for (size_t i = 0; i < in.size() && i < 4; ++i) named += std::format(" {}.{}", engine::name(engine::outer(in[i])), engine::name(in[i]));
            }
        }
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - t0).count();
        log::write("navprobe", std::format("listing 9 patches of 16 m took {} us: {} parts, {} in the fullest;{}", us, parts, most, named));
    }
    for (const char* cls : {"BP_ShortJumper_C", "BP_GrapplePoint_C", "BP_GPE_Rope_C", "NavLinkProxy", "ALT_NavLink", "ALT_AutoLinker"}) {
        const auto found = engine::actors_of_class(m.pawn, cls);
        if (!found.empty()) log::write("navprobe", std::format("  {} x{}", cls, found.size()));
    }
    for (const char* iface : {"BPI_CustomMoveZone_Ladder_C", "BPI_CustomMoveZone_Climbing_C", "BPI_ClimbingElement_C"}) {
        std::string classes;
        const auto found = engine::actors_with_interface(m.pawn, iface);
        for (size_t i = 0; i < found.size() && i < 5; ++i) classes += " " + engine::class_name(found[i]);
        if (!found.empty()) log::write("navprobe", std::format("  {} x{}:{}", iface, found.size(), classes));
    }
}

void log_layers(const Me& m);  // below

// Landed a long way down: how far. Not while a level loads, and not in a zone that sends the player back, which
// says so itself.
void say_fall(const Me& m) {
    if (m.falling || m.custom || battle::active() || on_world_map(m.controller) || engine::ref(engine::world()) != g_probe_world || in_fall(m.feet.x, m.feet.y, m.feet.z)) return;
    core::Landing l{g_flight.fall.from, g_flight.fall.last, p3(m.feet), std::nullopt};
    for (size_t i = g_r.next ? g_r.next - 1 : 0; g_r.active && i <= g_r.next && i < g_r.wps.size(); ++i) {
        if (g_r.wps[i].move == Move::Drop) l.planned = g_r.wps[i].pos;
    }
    if (const double lost = core::height_lost(l); lost > 0) speech::speak(strings::fell(static_cast<int>(std::lround(lost / 100))), speech::Kind::Event);
}

void probe_frame(const Me& m) {
    // Once per level, after the player has stood on the ground for 2 s: right at a level change the
    // ground hasn't streamed in yet (the player falls for seconds while it loads).
    static uint64_t grounded_since = 0;
    const uint64_t now = now_ms();
    if (m.falling || m.custom) grounded_since = 0;
    else if (!grounded_since) grounded_since = now;
    if (engine::ref(engine::world()) != g_probe_world && grounded_since && now - grounded_since > 2000) {
        g_probe_world = engine::ref(engine::world());
        probe_level(m);
        log_layers(m);
    }
    // Every jump and fall: from where, how far, how high, at what speed. Calibrates the jump maths.
    if (m.falling && !m.custom) {
        if (!g_flight.in_air) {
            g_flight = {true, m.feet, {p3(m.feet), p3(m.feet)}, m.feet.z, now_ms(), engine::bool_prop(m.pawn, "bSprintHeld").value_or(false), speed(m)};
        }
        g_flight.apex = std::max(g_flight.apex, m.feet.z);
        g_flight.fall.go(p3(m.feet));
    } else if (g_flight.in_air) {
        g_flight.in_air = false;
        const double d = std::hypot(m.feet.x - g_flight.start.x, m.feet.y - g_flight.start.y);
        log::write("navprobe", std::format("air: {:.0f} cm flat, {:+.0f} cm height, rose {:.0f}, {} ms, take-off speed {:.0f}{}", d,
                                           m.feet.z - g_flight.start.z, g_flight.apex - g_flight.start.z, now_ms() - g_flight.t0,
                                           g_flight.speed, g_flight.sprint ? ", sprint held" : ""));
        say_fall(m);
    }
}

// Says the new facing when the game turns the camera by itself (see core::CameraTurnWatch). Not in
// battle, and not across a level change (a new level starts from wherever its spawn faces). In a
// conversation too, which turns it to whoever speaks: [speech] say_facing decides, and "repeat last line" reads
// the box whatever was said since (the user's call, 2026-12-31, after a day with conversations left out).
core::CameraTurnWatch g_cam_watch;

// Diagnostic (the player, 2026-12-14: after autowalk arrived, Square did nothing until they turned
// to face the NPC). The game's scripts pick the nearest available object and check no facing
// (BP_InteractionSystem.ComputeBestInteraction, CanPlayerProcessInteraction). Each Square press
// outside battle logs what the game would interact with, whether it accepts interaction now, and
// which way the character and the camera face, relative to that object.
// ---- On a climbing wall ----

// Each time the climber settles on a new hold, its ways on: the linked holds the stick can move to
// (BP_Holds LinkedHolds; the game moves only to those), named by where they are on screen, and
// getting off if this hold allows it. A sighted player sees the holds; this names the same ones.
// Not while autowalk climbs the wall itself. Words, sounds or both: [navigation] climb_guide.
struct ClimbGuideState {
    engine::Ref hold;
    struct Sound {
        uint64_t at;
        audio::Cue cue;
        float pan, pitch;
    };
    std::vector<Sound> sounds;
} g_cg;

void climb_guide_frame(const Me& m) {
    const uint64_t now = now_ms();
    // The sounds go one after another, a quarter second apart.
    if (!g_cg.sounds.empty() && !beacon_allowed(m)) g_cg.sounds.clear();
    std::erase_if(g_cg.sounds, [&](const ClimbGuideState::Sound& sd) {
        if (sd.at > now) return false;
        cue(sd.cue, sd.pan, sd.pitch);
        return true;
    });
    if (m.climb_state == 0) {
        g_cg.hold = {};
        return;
    }
    if (m.climb_state != 2) return;
    // Autowalk climbing the wall itself: nothing said; if it stops, the hold it stopped on is.
    if (g_r.active && g_r.walking && g_cfg.nav.auto_moves) {
        g_cg.hold = {};
        return;
    }
    Obj cur = engine::interface_prop(m.climb, "CurrentClimbingElement");
    if (!cur || engine::ref(cur) == g_cg.hold) return;
    g_cg.hold = engine::ref(cur);
    g_cg.sounds.clear();
    const auto at = actor_location(cur);
    if (!at) return;
    const double yaw = camera_yaw(m);
    const bool top = engine::bool_prop(cur, "IsTopHold").value_or(false);
    const bool bottom = engine::bool_prop(cur, "IsBottomHold").value_or(false);
    std::vector<core::WallDir> dirs;
    std::vector<std::pair<float, float>> tones;  // pan, pitch
    for (Obj l : engine::obj_array_prop(cur, "LinkedHolds")) {
        const auto to = actor_location(l);
        if (!to) continue;
        const auto d = core::wall_dir(p3(*at), p3(*to), yaw);
        if (std::find(dirs.begin(), dirs.end(), d) != dirs.end()) continue;
        dirs.push_back(d);
    }
    std::sort(dirs.begin(), dirs.end());  // clockwise from up
    std::string words;
    for (auto d : dirs) {
        if (!words.empty()) words += ", ";
        words += strings::wall_dirs[static_cast<size_t>(d)];
        // Across and up, as a unit step in that direction.
        const double rad = static_cast<int>(d) * 45.0 * std::numbers::pi / 180.0;
        tones.push_back({static_cast<float>(std::sin(rad)), 1.0f + 0.4f * static_cast<float>(std::cos(rad))});
    }
    const std::string said = strings::climb_ways(words, top, bottom);
    log::write("nav", std::format("climbing: on {}{}{}, ways on: {}", engine::name(cur), top ? " (top)" : "", bottom ? " (bottom)" : "", said));
    const auto mode = g_cfg.nav.climb_guide;
    if (mode == core::ClimbGuide::Both || mode == core::ClimbGuide::Speech) speech::speak(said, speech::Kind::Event);
    if (mode == core::ClimbGuide::Both || mode == core::ClimbGuide::Sounds) {
        uint64_t t = now;
        for (const auto& [pan, pitch] : tones) {
            g_cg.sounds.push_back({t, audio::Cue::ClimbHold, pan, pitch});
            t += 250;
        }
        // Getting off: the traversal sound, higher at the top, lower at the bottom.
        if (top) g_cg.sounds.push_back({t, audio::Cue::Action, 0, 1.4f});
        else if (bottom) g_cg.sounds.push_back({t, audio::Cue::Action, 0, 0.7f});
    }
}

void interact_watch_frame(const Me& m) {
    static uint32_t seen = input::interact_presses();
    const uint32_t presses = input::interact_presses();
    if (presses == seen) return;
    seen = presses;
    if (battle::active()) return;
    Obj sys = engine::obj_prop(m.controller, "BP_InteractionSystem");
    if (!sys) {
        log::write("interact", "interact pressed: no interaction system on the controller");
        return;
    }
    Obj active = engine::interface_prop(sys, "ActiveInteraction");
    const auto can = call_bool(sys, "CanPlayerProcessInteraction");
    const auto busy = engine::bool_prop(sys, "IsInteracting");
    double body = 0;
    {
        engine::Call c(m.pawn, "K2_GetActorRotation");
        if (c && c.invoke()) body = engine::number_field(c.struct_out("ReturnValue"), "Yaw").value_or(0);
    }
    const double camera = engine::number_field(engine::struct_prop(m.controller, "ControlRotation"), "Yaw").value_or(0);
    std::string where = "none";
    if (active) {
        engine::Call loc(active, "K2_GetActorLocation");
        if (loc.invoke()) {
            if (const auto at = loc.vec()) {
                const double dx = at->x - m.feet.x, dy = at->y - m.feet.y;
                where = std::format("{} at {:.0f} cm, {:.0f} deg off the character's facing, {:.0f} off the camera's",
                                    engine::name(active), std::hypot(dx, dy), core::relative_bearing(dx, dy, body),
                                    core::relative_bearing(dx, dy, camera));
            }
        }
    }
    log::write("interact", std::format("Square pressed: active {}; can interact {}, interacting {}; character yaw {:.0f}, camera yaw {:.0f}",
                                       where, can ? (*can ? "yes" : "no") : "?", busy ? (*busy ? "yes" : "no") : "?", body, camera));
    if (can.value_or(false) && !busy.value_or(false)) {
        doors::on_interact(active, m.pawn);
        if (engine::is_a(active, "BP_GrapplePoint_C") && camera_off(m, active) > kGrappleUnseen) {
            log::write("interact", "the camera is turned away from the grapple point: the game ignores the press");
            if (!g_r.walking) speech::speak(strings::grapple_unseen, speech::Kind::Event);
        }
    }
}

void camera_watch_frame(const Me& m) {
    // By address and name: a new level can be loaded at a freed one's address.
    static Obj world;
    static std::string world_name;
    Obj w = engine::world();
    std::string name = w ? engine::name(w) : std::string();
    if (battle::active() || w.p != world.p || name != world_name) {
        world = w;
        world_name = std::move(name);
        g_cam_watch.reset();
        return;
    }
    const auto yaw = engine::number_field(engine::struct_prop(m.controller, "ControlRotation"), "Yaw");
    if (!yaw) return;
    if (g_cam_watch.update(now_ms(), *yaw, input::look_input_age_ms())) {
        const int k = core::compass_sector(*yaw - north_yaw());
        log::write("nav", std::format("camera turned by the game: yaw {:.0f}, {}", *yaw, strings::compass_points[static_cast<size_t>(k)]));
        if (g_cfg.say_facing) speech::speak(strings::facing(strings::compass_points[static_cast<size_t>(k)], camera_fixed()), speech::Kind::Event);  // the game turned it
    }
}

}  // namespace

// ---- Public ----

double movement_yaw(Obj pawn, Obj controller) {
    if (pawn && engine::bool_prop(pawn, "UseCachedAimingRotationForInputs").value_or(false)) {
        if (auto y = engine::number_field(engine::struct_prop(pawn, "CachedAimingRotation"), "Yaw")) return *y;
    }
    if (pawn) {
        engine::Call c(pawn, "GetAimingRotation");
        if (c && !c.takes_inputs() && c.invoke()) {
            if (auto y = engine::number_field(c.struct_out("ReturnValue"), "Yaw")) return *y;
        }
    }
    return engine::number_field(engine::struct_prop(controller, "ControlRotation"), "Yaw").value_or(0);
}

bool compass_mode() { return compass(); }

// The game views the level from a camera of its own (BP_jRPG_Controller_World's CameraOverrideParametersStack) and sets the
// control rotation to that view every tick, so turning it does nothing (Lost Woods, 2026-12-28).
bool camera_fixed() {
    static uint64_t checked = 0;
    static bool fixed = false;
    const uint64_t now = now_ms();
    if (checked && now - checked < 100) return fixed;
    checked = now;
    bool is = false;
    Obj pc = engine::player_controller();
    if (pc && engine::is_a(pc, "BP_jRPG_Controller_World_C")) {
        engine::Call c(pc, "HasCameraOverride");
        is = c && c.invoke() && c.boolean("HasOverride").value_or(false);
    }
    if (is != fixed) log::write("nav", is ? "camera: held by the game, directions follow the stick" : "camera: free again");
    fixed = is;
    return fixed;
}

double north_yaw() {
    static std::string level;
    static double north = 0;
    Obj w = engine::world();
    const std::string name = w ? engine::name(w) : std::string();
    if (name != level) {
        level = name;
        const auto n = core::level_north_yaw(name);
        north = n.value_or(0);
        if (!n) log::write("nav", std::format("level {} isn't in the game's level table: compass north is the map's +X", name));
        else log::write("nav", std::format("level {}: compass north at yaw {:.0f}", name, north));
    }
    return north;
}

// At start, and again whenever the settings menu changes something: the grid is built once only
// (it holds what's been learnt of the level), and the ledge guard follows the setting only when
// the setting itself changed, so a guard switched with its chord stays as the player left it.
void set_config(const core::Config& config) {
    static bool first = true;
    if (first || config.nav.ledge_guard != g_cfg.nav.ledge_guard) g_guard_on = config.nav.ledge_guard;
    if (first) g_grid = core::NavGrid(core::NavSettings{});
    first = false;
    g_cfg = config;
}

bool active() { return g_r.active; }

bool rename_target(engine::Ref target, std::string_view name) {
    if (!g_r.active || g_r.point || !(g_r.target == target)) return false;
    g_r.name = name;
    return true;
}
bool walking() { return g_r.active && g_r.walking; }

namespace {
// The same target from the start: nothing of the old route holds.
void route_anew() {
    reset_act();
    g_planning = g_looking_on = g_lead = g_scout_off = false;
    g_r.wps.clear();
    g_r.next = 1;
    g_r.straight = g_r.partial = g_r.said_none = g_r.said_partial = g_r.said_no_further = g_r.said_distance = false;
    g_r.dead_end = g_r.ahead_at = g_r.now_at = {1e18, 0, 0};
    g_r.doubt.clear();
    g_r.gate.reset();
    g_r.countdown.reset();
    g_r.flight = {};
    g_r.air = {};
    g_r.air_way = {};
    g_r.air_at = g_r.air_since = 0;
    g_r.stuck = g_r.failures = 0;
    g_r.nudges.clear();
    g_r.anew = false;
}
}  // namespace

void race_began() {
    const auto m = me();
    if (!m || !g_r.active) return;
    const auto t = target_pos(*m);
    if (!t) return;
    log::write("nav", std::format("a race begins: the route to {} is planned again from {:.0f} {:.0f} {:.0f}", g_r.name, m->feet.x, m->feet.y, m->feet.z));
    if (g_r.assist) end_assist(*m);
    route_anew();
    start_plan(*m, *t);
}

namespace {
// An actor target, or a fixed point (a mark) with the facing to turn to on arrival.
void start_route(engine::Ref target, std::optional<Vec3> point, std::optional<double> face, std::string name, bool walk, bool spot = false) {
    const auto m = me();
    if (!m) {
        speech::speak(strings::not_in_world, speech::Kind::Answer);
        return;
    }
    if (walk && m->riding) {  // built for a person's pace and turns
        speech::speak(strings::no_autowalk_riding, speech::Kind::Answer);
        return;
    }
    if (walk && !drive::ready()) {
        log::warn("nav: no controller, and the game's input system wasn't found");
        speech::speak(strings::autowalk_needs_pad, speech::Kind::Answer);
        return;
    }
    std::string doubt;
    // Known to be out of reach: say what's in the way instead of setting off. Asked again, it goes as
    // far as it can, since the map can be wrong.
    {
        Obj t = point ? Obj{} : engine::resolve(target);
        const auto at = point ? point : t ? nav::target_point(t, m->pos) : std::nullopt;
        const bool again = now_ms() - refused_when < 15000 && refused == target &&
                           refused_at.has_value() == point.has_value() && (!point || flat(p3(*point), p3(*refused_at)) < 10);
        refused_when = 0;
        refused = {};
        // Not in a race: the survey may still be the one from where the race was asked for, before the game moved the player.
        if (at && !again && !race::counting() && !race::running()) {
            const auto r = reach_of(t, *at);
            Obj door = r.reach == Reach::Shut ? engine::resolve(r.door) : Obj{};
            if (r.reach == Reach::No || r.reach == Reach::Shut) {
                const double rise = at->z - m->feet.z;
                const std::string where = std::fabs(rise) >= 200 ? strings::target_height(static_cast<int>(std::lround(std::fabs(rise) / 100)), rise > 0) : std::string();
                log::write("nav", std::format("{} can't be reached: {}; looking again here and there", name, door ? engine::name(door) : std::string("no way")));
                doubt = strings::cant_reach(name, door ? doors::behind(door) : r.past != core::Past::None ? past_words(r.past) : strings::no_way, where);
                g_grid.forget_near(p3(m->feet), 300);
                g_grid.forget_near(p3(*at), 500);
            }
        }
    }
    // Asked for again while it's being looked for: the search goes on, not from the start.
    const bool same = g_r.active && !walk && !g_r.walking && !point && !g_r.point && g_r.target == target && doubt.empty() && !g_map_cleared &&
                      ((g_planning && !g_plan_timer && !g_past.on) || g_looking_on);
    if (g_r.active) release_controls();
    read_sprint_mode();
    g_lead = g_scout_off = false;
    g_r = Route{};
    g_r.active = true;
    input::take_stick_override();  // from before this
    g_r.walking = walk;
    g_r.target = target;
    g_r.point = point;
    g_r.unexplored = spot;
    g_r.face_yaw = face;
    g_r.name = std::move(name);
    g_r.doubt = std::move(doubt);
    g_r.last_progress = now_ms();
    petank::forget();
    log::write("nav", std::format("{} to {}", walk ? "auto-walk" : "guide", g_r.name));
    if (g_r.doubt.empty()) speech::speak(walk ? strings::walking_to(g_r.name) : strings::guiding_to(g_r.name), speech::Kind::Answer);
    if (walk)
        for (const Deed d : {Deed::Jump, Deed::Sprint, Deed::Interact})
            if (!drive::can(d)) speech::speak(strings::cant_press(bindings::deed_name(d), input::pad_live() ? bindings::for_pad(d) : bindings::for_deed(d)), speech::Kind::Event);
    // A Pétank's route begins with the chase's first stage (chase_frame).
    if (Obj t = point ? Obj{} : engine::resolve(target); t && petank::is(t)) return;
    if (auto t = target_pos(*m)) {
        if (same && flat(p3(*t), g_plan_target) < 200 && (g_planning || resume_search())) {
            g_wait_here = true;
            log::write("nav", "asked again: the search goes on");
            return;
        }
        start_plan(*m, *t);
    }
}
}  // namespace

void start(engine::Ref target, std::string name, bool walk) { start_route(target, std::nullopt, std::nullopt, std::move(name), walk); }

void start_point(engine::Vec3 at, std::string name, bool walk, std::optional<double> face_yaw, bool spot) {
    start_route({}, at, face_yaw, std::move(name), walk, spot);
}

void stop() {
    if (g_planning && now_ms() - g_plan_started > 1000) {
        log::write("nav", std::format("search stopped after {} ms, {} expansions, {} columns mapped, {} things looked through riding; its time: {}",
                                      now_ms() - g_plan_started, g_plan.expansions(), g_grid.column_count(), g_ride_through.size(), check_costs(g_check_cost)));
    }
    if (g_r.active) release_controls();
    input::arm_jump_hold(false);
    g_r = Route{};
    g_planning = false;
    g_looking_on = g_lead = false;
}

void stop(std::string_view say, speech::Kind kind) {
    stop();
    speech::speak(say, kind);
}

namespace {
void map_changed(const Me& m) {
    forget_quick();
    g_scout.stop();
    g_scout_off = false;
    g_map_cleared = true;
    g_shut_off = {1e18, 0, 0};
    g_links_at = 0;  // a door that opened is no link now
    if (!g_r.active) return;
    g_r.dead_end = {1e18, 0, 0};
    if (g_r.act != Act::None || m.custom || m.falling) return;  // the next regular check looks again
    if (const auto t = target_pos(m)) start_plan(m, *t);
}

// Getting on or off Esquie: another body, so another map. What one could walk the other may not.
void body_frame(const Me& m) {
    const bool swapped = m.riding != g_ride.on;
    if (!swapped && m.flying == g_aloft) return;
    // Landing, his mode is walking from the button on, while he's still coming down. The zones and the map are
    // for where he comes down.
    if (!m.flying && m.riding && m.falling) return;
    forget_crossing();
    log::write("nav", m.flying ? "flying: no map, straight lines" : !swapped ? "landed: mapped from here"
                      : m.riding ? "got on Esquie: mapped for him from here" : "got off Esquie: mapped for walking from here");
    g_aloft = m.flying;
    if (g_aloft) g_ride.on = true;
    else read_riding(m);
    if (g_aloft) g_surveying = g_has_known = g_known_holds = false;
    forget_quick();
    // His map holds as long as the same ground is open to him: the zones he stood in when it began don't stop him.
    static core::RideSkills could{};
    static bool by_zones = false;
    if (g_other.riding == m.riding) swap_maps();
    if (m.riding && !g_aloft) {
        static bool was_closed = false;
        const bool closed = in_closed_zone();
        if (could.water != g_ride.skills.water || could.deep_water != g_ride.skills.deep_water || by_zones != g_ride.zones || closed || was_closed) {
            g_grid.clear();
            forget_things();
        }
        was_closed = closed;
        could = g_ride.skills;
        by_zones = g_ride.zones;
    }
    g_grid.forget_empty();
    log::write("nav", std::format("map kept from before: {} columns, {} things", g_grid.column_count(), g_things.size()));
    g_map_cleared = true;
    g_links_at = 0;
    g_guard.reset();
    unblock();
    if (!g_r.active) return;
    if (g_r.walking && m.riding) {
        log::write("nav", "auto-walk stopped: riding");
        stop(strings::no_autowalk_riding, speech::Kind::Event);
        return;
    }
    const auto t = target_pos(m);
    if (!t) return;
    route_anew();
    speech::speak(g_aloft ? strings::new_route_flying : !swapped ? strings::new_route_landed : m.riding ? strings::new_route_riding : strings::new_route_walking,
                  speech::Kind::Event);
    start_plan(m, *t);
}

void map_afresh(const Me& m) {
    g_grid.clear();
    forget_things();
    forget_other_map();
    g_ready.on = false;  // compared afresh, from the next look on
    forget_beyond();
    map_changed(m);
}

// Whether a platform has just come within a jump, or is leaving: a sound each, from its direction. For one stood
// beside, by the gap to it as it is now; aboard, by how near it is to an end of its way.
void raft_sounds(const Me& m, const Raft& r) {
    static engine::Ref of;
    static bool near = false, aboard = false;
    const bool on = raft_under(m) == &r;
    if (!(of == r.actor) || on != aboard) {  // stepped on or off: from now on
        const bool first = !(of == r.actor);
        of = r.actor;
        aboard = on;
        if (on || first) near = on && std::min(r.to_end[0], r.to_end[1]) <= 200;
    }
    if (m.falling || m.custom) return;
    const P3 p = core::nearest(r.now(), p3(m.feet));
    bool is = near;
    if (on) {
        is = std::min(r.to_end[0], r.to_end[1]) <= 200;
    } else {
        const auto& l = g_grid.settings().limits;
        const double up = p.z - m.feet.z, gap = flat(m.feet, p);
        const double reach = up > core::jump_apex(l) || up < -g_grid.settings().max_jump_drop ? 0 : core::jump_reach(l, l.sprint_speed, up).value_or(0);
        is = gap < reach * (near ? 0.95 : 0.85);
    }
    if (is == near) return;
    near = is;
    log::write("nav", std::format("platform {}{}: {:.0f} cm off, {:+.0f} cm in height, {:.0f} and {:.0f} cm from its ends", is ? "near" : "going", on ? " (aboard)" : "",
                                  flat(m.feet, p), p.z - m.feet.z, r.to_end[0], r.to_end[1]));
    if (!beacon_allowed(m)) return;
    cue(is ? audio::Cue::PlatformNear : audio::Cue::PlatformAway, on ? 0 : pan_for(bearing_to(m, p)));
}

// Fell into one of the zones that send the player back (g_falls): the route begins again from there.
void sent_back(const Me& m, const P3& from) {
    log::write("nav", std::format("fell at {:.0f} {:.0f} {:.0f} and was sent back to {:.0f} {:.0f} {:.0f}", from.x, from.y, from.z, m.feet.x, m.feet.y, m.feet.z));
    // In a race that was the end of it: ui/race.cpp says so.
    if (race::running() || race::just_ended()) {
        stop();
        return;
    }
    if (g_r.walking && ++g_r.falls >= 3) {
        stop(strings::walk_stuck, speech::Kind::Event);
        return;
    }
    speech::speak(strings::sent_back, speech::Kind::Event);
    if (!g_r.active) return;
    reset_act();
    g_r.assist = 0;
    g_r.wps.clear();
    g_r.next = 0;
    g_r.raft_go = g_r.said_aboard = SIZE_MAX;
    g_r.ahead_at = g_r.now_at = {1e18, 0, 0};
    g_r.gate.reset();
    if (const auto t = target_pos(m)) start_plan(m, *t);
}

// Where the wheels and platforms are now, and what the player hears of them.
void moving_frame(const Me& m) {
    const uint64_t now = now_ms();
    // Falls.
    static P3 last, fell_from;
    static uint64_t fell_at = 0;
    static engine::Ref world;
    static bool falling = false;
    if (m.falling) {
        if (!falling) fell_from = p3(m.feet);
        fell_at = now;
    }
    falling = m.falling;
    // Within a few seconds of falling: the game may fade out first, with the player down already.
    // Out of the sea and onto somewhere close by, near a course's start, counts too: nothing else gets out of it.
    const bool out = in_fall(last.x, last.y, last.z) && !in_fall(m.feet.x, m.feet.y, m.feet.z);
    if (world == engine::ref(engine::world()) && fell_at && now - fell_at < 5000 && (out || core::moved_by_game(last, p3(m.feet))) && !m.custom && !g_falls.empty()) {
        fell_at = 0;
        sent_back(m, fell_from);
    }
    last = p3(m.feet);
    world = engine::ref(engine::world());

    for (auto& w : g_wheels) {
        Obj c = engine::resolve(w.comp);
        const auto f = c ? comp_vec(c, "GetForwardVector") : std::nullopt;
        if (!f || now - w.yaw_at < 200) continue;
        const double yaw = std::atan2(f->y, f->x) * 180.0 / std::numbers::pi;
        if (w.yaw_at && now - w.yaw_at < 1000) w.disc.rate = std::remainder(yaw - w.yaw, 360.0) * 1000.0 / static_cast<double>(now - w.yaw_at);
        w.yaw = yaw;
        w.yaw_at = now;
    }
    for (auto& r : g_rafts) {
        Obj a = engine::resolve(r.actor), c = engine::resolve(r.comp);
        const auto at = c ? component_location(c) : std::nullopt, start = a ? component_location(engine::obj_prop(a, "Start")) : std::nullopt;
        if (!at || !start) continue;
        r.off = {at->x - start->x, at->y - start->y, at->z - start->z};
        const double was = r.to_end[1];
        r.to_end[0] = std::hypot(r.off.x, r.off.y, r.off.z);
        r.to_end[1] = std::hypot(r.off.x - r.way.x, r.off.y - r.way.y, r.off.z - r.way.z);
        if (std::fabs(r.to_end[1] - was) > 0.2) r.heading = r.to_end[1] < was ? 1 : 0;
    }
    if (g_wheels.empty() && g_rafts.empty()) return;
    if (const Raft* near = [&]() -> const Raft* {
            const Raft* best = nullptr;
            for (const auto& r : g_rafts) {
                if (!best || flat(m.feet, r.now().centre) < flat(m.feet, best->now().centre)) best = &r;
            }
            return best;
        }()) {
        raft_sounds(m, *near);
    }
    // Stepped on a wheel: which way it turns, once.
    static engine::Ref said;
    static uint64_t on_at = 0, logged = 0;
    const Wheel* wheel = wheel_under(m);
    if (wheel) {
        if ((!(said == wheel->actor) || now - on_at > 5000) && std::fabs(wheel->disc.rate) > 2 && beacon_allowed(m)) {
            said = wheel->actor;
            speech::speak(strings::spinning(wheel->disc.rate > 0), speech::Kind::Event);
        }
        on_at = now;
    }
    // How the player is carried, for the log.
    if ((wheel || raft_under(m)) && now - logged > 500) {
        logged = now;
        engine::Call rot(m.pawn, "K2_GetActorRotation");
        const double facing = rot && rot.invoke() ? engine::number_field(rot.struct_out("ReturnValue"), "Yaw").value_or(0) : 0;
        log::write("nav", std::format("carried by a {}: at {:.0f} {:.0f} {:.0f}, own velocity {:.0f} {:.0f}, facing {:.0f}, camera {:.0f}{}", wheel ? "wheel" : "platform",
                                      m.feet.x, m.feet.y, m.feet.z, m.velocity.x, m.velocity.y, facing, camera_yaw(m),
                                      wheel ? std::format(", turning {:.0f} a second", wheel->disc.rate) : ""));
    }
}

// The world map's bridges: switching one on makes its floor solid and its invisible walls passable,
// and the remembered map holds the gap. One found switched on is new ground too: its cell may have
// streamed in after the map was sampled there. Looked at once a second, on the world map only.
void bridges_frame(const Me& m) {
    static uint64_t last = 0;
    static engine::Ref world;
    static std::set<std::string> on;
    if (now_ms() - last < 1000) return;
    last = now_ms();
    if (!on_world_map(m.controller)) return;
    if (const auto w = engine::ref(engine::world()); !(w == world)) {
        world = w;
        on.clear();
    }
    bool changed = false;
    for (Obj b : engine::actors_of_class(m.pawn, "BP_GPE_InteractibleBridge_C")) {
        if (!engine::bool_prop(b, "IsBridgeEnabled").value_or(false) || !on.insert(engine::name(b)).second) continue;
        changed = true;
        log::write("nav", std::format("bridge {} is on: the ground is mapped afresh", engine::name(b)));
    }
    if (changed) map_afresh(m);
}
}  // namespace

namespace {
// Which of the level's data layers (parts the story turns on and off) the game has active and loaded from the start,
// by their instance names (DataLayer_<guid>, as the level's streaming cells name them), for building
// the offline copies with only what's there. A copy with every layer had a destroyed-boat layer's rocks
// by the Intact Mine's columns, which aren't in the game (2026-12-20).
void log_layers(const Me& m) {
    for (Obj w : engine::actors_of_class(m.pawn, "WorldDataLayers")) {
        auto join = [](const std::vector<std::string>& v) {
            std::string s;
            for (const auto& n : v) s += (s.empty() ? "" : " ") + n;
            return s.empty() ? std::string("none") : s;
        };
        log::write("navprobe", std::format("data layers active: {}", join(engine::name_array_prop(w, "RepEffectiveActiveDataLayerNames"))));
        log::write("navprobe", std::format("data layers loaded: {}", join(engine::name_array_prop(w, "RepEffectiveLoadedDataLayerNames"))));
    }
}
}  // namespace

void log_where(std::string_view what) {
    if (const auto m = me()) {
        log::write("nav", std::format("{} at {:.0f} {:.0f} {:.0f}{}", what, m->feet.x, m->feet.y, m->feet.z, m->falling ? ", in the air" : ""));
    }
}

void ground_changed(Obj a) {
    forget_round(a);
    if (const auto m = me()) map_changed(*m);
}

std::string_view ride_name(Obj a) {
    if (a && engine::is_a(a, "BP_GPE_Lift_Elevator_C")) return strings::ride_elevator;
    if (a && engine::is_a(a, "BP_GPE_Lift_Reacher_C")) return strings::ride_balloon;
    if (a && engine::is_a(a, "BP_GPE_MovingLocomotive_C")) return strings::ride_locomotive;
    if (a && engine::is_a(a, "BP_GPE_Jellyfish_C")) return strings::ride_jellyfish;
    return strings::moving_platform;
}

void on_platform(Obj a) {
    if (!engine::is_a(a, "BP_GPE_Jellyfish_C")) return;
    log::write("nav", std::format("platform {} set off or stopped", engine::name(a)));
    ground_changed(a);
}

void level_part_changed() {
    g_part_changed = now_ms();
    g_known_holds = false;
}

void shut_at(const engine::Vec3& at) { g_grid.forget_trail_near(p3(at), 250); }

void frame() {
    static uint64_t last = 0;
    const uint64_t now = now_ms();
    // The planner gets its time every frame; the rest runs at about 50 Hz.
    const bool slow_tick = now - last >= 20;
    if (!slow_tick && !(g_r.active && g_planning) && !survey_running()) return;
    if (slow_tick) {
        g_tick = std::clamp<uint64_t>(now - last, 10, 50);
        last = now;
    }
    const auto m = me();
    if (!m) {
        if (g_r.active) stop();
        input::arm_jump_hold(false);
        unblock();
        return;
    }
    engine::set_stage("nav: battle");
    if (slow_tick) fight_frame(*m);
    engine::set_stage("nav: riding");
    // Free aim in a battle gives the player another body for a moment: "On foot, new route" in the middle of one (2026-12-28).
    if (!g_fighting && !battle::active()) body_frame(*m);
    if (g_aloft) {  // the rest is about the ground
        engine::set_stage("nav: flying");
        input::arm_jump_hold(false);
        unblock();
        g_ground_since = 0;
        if (g_r.active && slow_tick && !g_fighting) route_frame(*m);
        if (slow_tick) camera_watch_frame(*m);
        if (slow_tick) interact_watch_frame(*m);
        engine::set_stage("nav frame");
        return;
    }
    engine::set_stage("nav: level probe");
    if (slow_tick) probe_frame(*m);
    engine::set_stage("nav: spots");
    engine::set_stage("nav: bridges");
    if (slow_tick) bridges_frame(*m);
    engine::set_stage("nav: rides");
    if (slow_tick) ride_frame(*m);
    engine::set_stage("nav: moving floors");
    if (slow_tick) moving_frame(*m);
    if (slow_tick) {
        if (m->falling || m->custom) g_ground_since = 0;
        else if (!g_ground_since) g_ground_since = now;
        // Armed again each frame it applies (assist_start).
        input::arm_jump_hold(g_r.active && assist_move(*m) && speed(*m) < 100 && beacon_allowed(*m));
    }
    if (g_r.active && !g_fighting) {
        engine::set_stage("nav: route");
        if (slow_tick) route_frame(*m);
        else if (!g_planning) {}
        else if (auto t = target_pos(*m)) plan_frame(*m, *t);
    }
    // A part of the level came or went, and what's new in it nothing above can tell. Its things load or
    // go a moment after the game says so.
    if (slow_tick && g_part_changed && now - g_part_changed > 2000 && !battle::active()) {
        g_part_changed = 0;
        log::write("nav", "a part of the level changed: the ground is mapped afresh");
        log_layers(*m);
        g_grid.clear_trail();  // a new wall may stand where the player walked
        map_afresh(*m);
    }
    engine::set_stage("nav: things on the map");
    if (slow_tick) things_frame(*m);
    engine::set_stage("nav: ready-made map");
    if (slow_tick) ready_frame(*m);
    engine::set_stage("nav: walked ground");
    if (slow_tick) trail_frame(*m);
    engine::set_stage("nav: survey");
    survey_frame(*m);
    if (slow_tick) ground_frame(*m);
    engine::set_stage("nav: rooms");
    if (slow_tick && !m->falling) doors::rooms_frame(m->feet);
    engine::set_stage("nav: ledge guard");
    if (slow_tick) balance_frame(*m);
    if (slow_tick) guard_frame(*m);
    engine::set_stage("nav: pace");
    if (slow_tick) pace_frame(*m);
    engine::set_stage("nav: camera watch");
    if (slow_tick) camera_watch_frame(*m);
    engine::set_stage("nav: interact watch");
    if (slow_tick) interact_watch_frame(*m);
    engine::set_stage("nav: climb guide");
    if (slow_tick) climb_guide_frame(*m);
    engine::set_stage("nav frame");
}

bool on_world_map(Obj controller) { return controller && engine::is_a(controller, "BP_PlayerController_WorldMap_C"); }

void camera_turned_by_mod() { g_cam_watch.reset(); }

void on_screen_activated(Obj screen, bool stops_walking) {
    if (const auto m = g_r.assist ? me() : std::nullopt; stops_walking && m) {
        log::write("nav", std::format("jump assist stopped: {} opened", engine::class_name(screen)));
        end_assist(*m);
    } else if (stops_walking && g_r.walking) {
        log::write("nav", std::format("auto-walk stopped: {} opened", engine::class_name(screen)));
        stop();
    }
    // A menu or dialogue: the stick is the menu's now.
    g_guard.reset();
    unblock();
    g_guard_cooldown_until = now_ms() + 500;
}

void on_fall_kill() {
    const auto m = me();
    log::write("navprobe", m ? std::format("fall detector: killed by a fall at {:.0f} {:.0f} {:.0f}", m->feet.x, m->feet.y, m->feet.z)
                             : std::string("fall detector: killed by a fall"));
}

void toggle_ledge_guard() {
    g_guard_on = !g_guard_on;
    if (!g_guard_on) {
        g_guard.reset();
        unblock();
    }
    log::write("nav", std::format("ledge guard {}", g_guard_on ? "on" : "off"));
    speech::speak(g_guard_on ? strings::ledge_guard_on : strings::ledge_guard_off, speech::Kind::Answer);
}

// ---- For explore mode ----

std::string_view past_words(core::Past p) {
    return p == core::Past::Rough ? strings::past_rough : p == core::Past::Water ? strings::past_water : p == core::Past::DeepWater ? strings::past_deep_water : std::string_view();
}

bool surveyed() { return saw_all() || saw_open(); }

void want_ways() { g_ways_wanted = now_ms(); }
const WaysOn* ways_on() { return g_ways ? &*g_ways : nullptr; }
bool look_from_free() { return !g_spot_looking && !g_spot_ground && !g_grid.ready() && !g_r.active && !g_planning && (g_has_known || g_surveying); }
void look_from(const Vec3& at) {
    g_spot_survey = {};
    g_spot_survey.start(g_grid, short_look(p3(at)));
    g_spot_looking = true;
    g_spot_began = now_ms();
}
std::optional<core::Explored::Look> take_ground() { return std::exchange(g_ground, std::nullopt); }

ReachInfo reach_of(Obj target, const engine::Vec3& at) {
    core::PlanRequest r;
    const auto shape = target ? nav::target_shape(target) : std::nullopt;
    set_goal(r, at_person_height(target, at), shape);
    if (!shape) set_character_goal(r, target);
    // Distances from where the player is now: the walk from a survey begun within 6 m of here, else the
    // straight distance. From where an older one began, a chest 12 m off was 13th in the list, after a
    // door 48 m off; worked back from there, 105 m came out as 267 m to walk (2026-12-20).
    const auto m = me();
    auto ask = [&](core::Planner& p) {
        auto a = p.reached(r.goal, r.goal_radius, r.goal_height);
        if (a && m && (flat(m->feet, p.from()) > 600 || std::fabs(m->feet.z - p.from().z) > 200)) a->cost = flat(m->feet, p3(at));
        return a;
    };
    auto no = [&] { return ReachInfo{Reach::No, 0, {}, m ? past_to(*m, r) : core::Past::None}; };
    // The one under way goes nearest first, so a place it has reached is reached for good.
    if (g_surveying) {
        if (const auto s = ask(g_survey); s && s->shut < 0) return {Reach::Yes, s->cost, {}};
        if (saw_open() && g_survey.rules_out(r.goal) && !g_known_holds) return no();
    }
    const auto known = g_has_known ? ask(g_known) : std::nullopt;
    if (known && known->shut < 0) return {Reach::Yes, known->cost, {}};
    auto quick = [&]() -> ReachInfo {
        if (!m || m->riding || !(g_quick_on || g_quick_done)) return {};
        const auto q = g_quick.reached(r.goal, std::max(r.goal_radius, 150.0), r.goal_height);
        if (!q || q->shut >= 0) return {};
        const bool here = flat(m->feet, g_quick.from()) <= 600 && std::fabs(m->feet.z - g_quick.from().z) <= 200;
        return {Reach::Yes, here ? q->cost : flat(m->feet, p3(at)), {}};
    };
    if (!g_known_holds) return quick();
    if (known) {
        const size_t i = static_cast<size_t>(known->shut);
        return {Reach::Shut, 0, i < g_known_links.size() ? g_known_links[i] : engine::Ref{}};
    }
    if (sound(g_known) && g_known.rules_out(r.goal)) return no();
    return quick();
}

std::optional<Body> body() {
    const auto m = me();
    if (!m) return std::nullopt;
    Body b;
    b.pawn = m->pawn;
    b.controller = m->controller;
    b.feet = m->feet;
    b.yaw = m->yaw;
    b.radius = m->radius;
    b.half_height = m->half_height;
    b.riding = m->riding;
    b.flying = g_aloft;
    b.airborne = m->falling || m->custom || g_aloft;
    b.custom = m->custom;
    return b;
}

std::string height_words(const Body& b) {
    const auto m = me();
    if (!m || !b.flying) return {};
    engine::Tracer t = tracer(*m);
    if (!t) return {};
    Vec3 from = m->pos;
    const Vec3 to{from.x, from.y, from.z - 200000};
    // Past whatever is no ground: people, and things the trace starts in.
    for (int i = 0; i < 5; ++i) {
        const auto hit = t.line(from, to);
        if (!hit || !hit->blocking) return {};
        if (!hit->start_penetrating && !is_pawn(hit->actor)) {
            const auto u = core::below(m->feet.z, hit->impact.z);
            log::write("nav", std::format("height: ground at {:.0f} ({}), feet at {:.0f}", hit->impact.z, engine::name(hit->actor), m->feet.z));
            return strings::own_height(static_cast<int>(std::lround(std::max(0.0, u.height) / 100)), u.water);
        }
        from.z = std::min(from.z, hit->impact.z) - 60;
    }
    return {};
}

namespace {
// What the rules above read of the player.
Me player_of(const Body& b) {
    Me m;
    m.pawn = b.pawn;
    m.controller = b.controller;
    m.custom = b.custom;
    return m;
}
}  // namespace

std::string held_reason(const Body& b) { return held_why(player_of(b)); }

std::string quiet_reason(const Body& b) { return sounds_quiet(player_of(b)); }

std::optional<WallNear> wall_near(const Body& b, double world_yaw, double range) {
    Me m;
    m.pawn = b.pawn;
    m.riding = b.riding;
    const bool zones = on_world_map(b.controller);
    engine::Tracer t = tracer(m);
    if (!t) return std::nullopt;
    const auto& l = g_grid.settings().limits;
    const double rad = world_yaw * std::numbers::pi / 180.0;
    const double dx = std::cos(rad), dy = std::sin(rad);
    std::optional<WallNear> nearest;
    auto kind_of = [&](Obj a) {
        const auto k = zones ? zone_kind(a) : std::nullopt;
        return k ? core::crossed({*k}, b.riding, g_ride.skills) : core::Past::None;
    };
    // Knee height (a step's height and a little: anything lower is stepped onto) and chest height.
    for (const double h : {l.step_height + 10, b.half_height * 1.4}) {
        const Vec3 from{b.feet.x, b.feet.y, b.feet.z + h};
        const Vec3 to{from.x + dx * (b.radius + range), from.y + dy * (b.radius + range), from.z};
        const auto hit = t.line(from, to);
        if (!hit || !hit->blocking || is_pawn(hit->actor) || hit->start_penetrating) continue;
        if (hit->normal.z >= l.walkable_floor_z) continue;  // stairs or a ramp: walked up, not a wall
        // A low ceiling's edge in a crouch box is a way in, crouched: the game crouches the player
        // there. Only the chest line: the knee line still finds the passage's real walls.
        if (h > l.step_height + 10 && crouch_half_at(p3(hit->impact)) > 0) continue;
        const double d = std::max(0.0, std::hypot(hit->impact.x - from.x, hit->impact.y - from.y) - b.radius);
        if (!nearest || d < nearest->distance) nearest = {d, kind_of(hit->actor)};
    }
    // Riding, the zones aren't solid: his script stops him at them. Looked for every 50 cm.
    if (zones && b.riding && g_ride.zones) {
        engine::Overlap o(b.pawn, kZoneObjects);
        for (double d = 0; d <= range && (!nearest || d < nearest->distance); d += 50) {
            const double far = b.radius + d;
            for (Obj a : o.at({b.feet.x + dx * far, b.feet.y + dy * far, b.feet.z + b.half_height}, 30, b.half_height)) {
                const auto kind = kind_of(a);
                if (kind == core::Past::None || std::find(g_ride.inside.begin(), g_ride.inside.end(), engine::ref(a)) != g_ride.inside.end()) continue;
                return WallNear{d, kind};
            }
        }
    }
    return nearest;
}

bool in_sight(const Body& b, const engine::Vec3& to, Obj target, std::string* blocker, double near) {
    Me m;
    m.pawn = b.pawn;
    engine::Tracer t(b.pawn);
    if (!t) return false;
    const Vec3 eye{b.feet.x, b.feet.y, b.feet.z + b.half_height * 1.8};
    const Vec3 aim{to.x, to.y, to.z + 30};  // a little above an object's base, which sits in the floor
    // Invisible walls block the Visibility channel (a grapple 21 m off was hidden by one 4 m away,
    // Spring Meadows 2026-12-16) but not the eye: traced again past each. A line along a cliff edge
    // crosses many: the generated wall pieces and the corner posts they're strung between
    // (BP_WallCorner, LevelTools/InvisibleWalls; 425 in Lumiere), so up to 16.
    std::vector<Obj> ignored = people(m);
    std::optional<engine::Hit> hit;
    for (int i = 0; i < 16; ++i) {
        t.ignore(ignored);
        hit = t.visible(eye, aim);
        if (!hit || !hit->blocking || !hit->actor) break;
        if (!engine::is_a(hit->actor, "SF_GeneratedInvisibleWallBase") && !engine::is_a(hit->actor, "SF_InvisibleWall") &&
            !engine::is_a(hit->actor, "BP_WallCorner_C")) {
            break;
        }
        ignored.push_back(hit->actor);
    }
    if (!hit || !hit->blocking) return true;
    if (target && hit->actor == target) return true;
    if (std::hypot(hit->impact.x - aim.x, hit->impact.y - aim.y) < near && std::fabs(hit->impact.z - aim.z) < std::max(150.0, near)) return true;
    if (blocker) {
        const double along = std::hypot(hit->impact.x - eye.x, hit->impact.y - eye.y, hit->impact.z - eye.z);
        const double total = std::hypot(aim.x - eye.x, aim.y - eye.y, aim.z - eye.z);
        *blocker = std::format("{} at {:.0f} of {:.0f} cm, {:.0f} cm {} the aim, normal z {:.2f}",
                               hit->actor ? engine::name(hit->actor) : std::string("nothing named"), along, total,
                               std::fabs(hit->impact.z - aim.z), hit->impact.z < aim.z ? "below" : "above", hit->normal.z);
    }
    return false;
}

bool exit_in_sight(const Body& b, const engine::Vec3& foot, Obj exit, std::string* blocker) {
    const auto shape = nav::target_shape(exit);
    for (const double z : core::exit_sight_heights(foot.z, shape ? shape->centre.z : foot.z)) {
        if (in_sight(b, {foot.x, foot.y, z}, exit, blocker)) return true;
        blocker = nullptr;  // the log says what hid its foot
    }
    return false;
}

std::vector<TraversalPoint> traversal_points(const Body& b) {
    if (engine::ref(engine::world()) != g_map_world || now_ms() - g_links_at > 10000) {
        Me m;
        m.pawn = b.pawn;
        m.controller = b.controller;
        m.feet = b.feet;
        keep_map(m);
    }
    std::vector<TraversalPoint> out;
    auto add = [&](engine::Ref actor, const Vec3& at, Move move, bool up, double reach = 0, double reach_height = 0) {
        for (const auto& p : out) {
            if (std::hypot(p.at.x - at.x, p.at.y - at.y) < 100 && std::fabs(p.at.z - at.z) < 100) return;
        }
        out.push_back({actor, at, move == Move::ShortJump, move == Move::Grapple, reach, reach_height, move, up});
    };
    for (const auto& l : g_links) {
        if (l.link.move == Move::Door || l.link.move == Move::Ride || l.link.move == Move::Platform) continue;  // explore has these of its own
        if (!l.far.empty()) continue;
        Vec3 at{l.link.from.x, l.link.from.y, l.link.from.z};
        if (l.link.move == Move::Grapple) {
            // Only from its take-off side: nearer the throw area than the landing spot. Grapples
            // come in pairs (up and down a cliff), and the one used from the top has its model at
            // the bottom, 2.4 m under the player's feet there (Spring Meadows 2026-12-16).
            const double to_from = std::hypot(l.link.from.x - b.feet.x, l.link.from.y - b.feet.y, l.link.from.z - b.feet.z);
            const double to_land = std::hypot(l.link.to.x - b.feet.x, l.link.to.y - b.feet.y, l.link.to.z - b.feet.z);
            if (to_land < to_from) continue;
            // The grapple, not its throw area: checked in Lumiere's level data (2026-12-16), the
            // InteractionRange centre is 15-19 m from the grapple and about 4 m below it.
            Obj a = engine::resolve(l.actor);
            if (!a) continue;
            const auto hook = component_location(engine::obj_prop(a, "Grapple"));
            if (!hook) continue;
            at = *hook;
            // From the throw area's far edge (the link uses 0.8 of its radius): one in Spring
            // Meadows is 30 m from its throw area's centre, past a fixed 30 m range (2026-12-16).
            const double area = l.link.radius / 0.8;
            const double reach = std::hypot(at.x - l.link.from.x, at.y - l.link.from.y) + area;
            const double reach_height = std::fabs(at.z - l.link.from.z) + area;
            add(l.actor, at, l.link.move, l.link.to.z > l.link.from.z, reach, reach_height);
            continue;
        }
        add(l.actor, at, l.link.move, l.link.to.z > l.link.from.z);
    }
    // Walls that fork aren't links: their entry holds, where the climber stands to get on.
    engine::set_stage("traversal points: wall entry holds");
    Me m;
    m.pawn = b.pawn;
    for (const auto& h : read_holds(m)) {
        if (h.hold.top || h.hold.bottom) add(h.actor, {h.hold.exit.x, h.hold.exit.y, h.hold.exit.z}, Move::Climb, h.hold.bottom);
    }
    return out;
}

void maps_changed() { g_maps_changed = true; }
void play_glossary_cue(size_t index) {
    if (g_cfg.nav.cue_volume == 0) speech::speak(strings::cues_off, speech::Kind::Answer);
    play_glossary_cue_inner(index);
}

}  // namespace e33::ui::route
