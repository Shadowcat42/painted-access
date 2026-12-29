// Battle timing and feedback, and free aim. Everything here stands for something the game shows
// (docs/combat-reader.md, "Timing, defense and free aim"):
//   - Parry and dodge results: the "Parried" / "Dodge" / "Perfect" popups (WBP_JRPG_Countered_C,
//     WBP_JRPG_Missed_C), spoken from the popup's own text when it is constructed.
//   - The kind of attack coming: the game spawns an effect on the enemy when an attack can only be
//     parried (FX_Parry), only dodged (FX_Dodge), or needs a gradient counter (an explosion and a
//     screen effect). Read from the stats flags those functions set (IsCurrentAttack...), polled,
//     since the functions are Blueprint calls the hook can't see.
//   - The jump counter window: the HUD's jump counter hint appears when CanDoJumpCounterAttack is set.
//   - QTEs: the ring closing on its target (WBP_HUD_QTE_C.OnAppearAnimationFinished, an animation
//     delegate, so it passes through the hook). Results already have their own game sounds.
//   - Free aim: the crosshair tints while it is on a target (battle: the manager's
//     CurrentHoveredCharacterFreeAim; world: BP_FreeAim's FreeAimTargetData.HitActor). The aiming
//     tone towards a target stands in for seeing where the enemies are on screen; it points at the
//     enemy's centre, never at weak points, which the game doesn't show.
// When to press parry or dodge has no cue here: the game shows none. The opt-in assist does it
// (press_cue.cpp). No extracted enemy script or sequence starts the parry-only or dodge-only effect
// (2026-12-19), so those two cues may never play.
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <format>
#include <string>
#include <unordered_map>
#include <vector>

#include "audio/audio.h"
#include "core/aim.h"
#include "core/message.h"
#include "core/strings.h"
#include "input/input.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"

namespace e33::ui {

namespace {

using Clock = std::chrono::steady_clock;
using engine::Vec3;

Obj stats_of(Obj character) { return engine::obj_prop(character, "AC_jRPG_CharacterStats"); }
std::string name_of(Obj character) { return engine::text_prop(stats_of(character), "CharacterDisplayName").value_or(""); }

// ---- Attack kinds and the jump counter: rising edges of the flags ----

enum AttackBits : unsigned { kGradient = 1, kParryOnly = 2, kDodgeOnly = 4 };
std::unordered_map<void*, unsigned> g_attack_bits;  // keyed by stats component; reset each battle
std::unordered_map<void*, bool> g_jump_window;      // keyed by party character

void check_attacks(Obj manager) {
    for (Obj enemy : engine::obj_array_prop(manager, "Enemies")) {
        Obj stats = stats_of(enemy);
        if (!stats) continue;
        unsigned bits = 0;
        if (engine::bool_prop(stats, "IsCurrentAttackGradient").value_or(false)) bits |= kGradient;
        if (engine::bool_prop(stats, "IsCurrentAttackUndodgeable").value_or(false)) bits |= kParryOnly;
        if (engine::bool_prop(stats, "IsCurrentAttackUnblockable").value_or(false)) bits |= kDodgeOnly;
        unsigned& was = g_attack_bits[stats.p];
        const unsigned rose = bits & ~was;
        was = bits;
        if (!rose) continue;
        // A gradient attack also sets undodgeable: its own cue covers both.
        const char* what = nullptr;
        if (rose & kGradient) {
            const bool later = press_cue::gradient_ahead(enemy);
            if (!later) audio::play(audio::Cue::Gradient);
            what = later ? "gradient (held for the dodge and parry cue)" : "gradient";
        } else if ((rose & kParryOnly) && !(bits & kGradient)) {
            audio::play(audio::Cue::ParryOnly);
            what = "parry only";
        } else if (rose & kDodgeOnly) {
            audio::play(audio::Cue::DodgeOnly);
            what = "dodge only";
        }
        if (what) log::write("battle", std::format("attack cue: {} from {}", what, name_of(enemy)));
    }
}

void check_jump_counter(Obj manager) {
    for (Obj hero : engine::obj_array_prop(manager, "PlayerCharacters")) {
        if (!hero) continue;
        const bool open = engine::bool_prop(hero, "CanDoJumpCounterAttack").value_or(false);
        bool& was = g_jump_window[hero.p];
        if (open && !was) {
            audio::play(audio::Cue::JumpCounter);
            log::write("battle", std::format("jump counter window: {}", name_of(hero)));
        }
        was = open;
    }
}

// ---- Free aim ----

struct View {
    Vec3 loc;
    double yaw = 0, pitch = 0;
    double half_fov = 45, half_vfov = 26;
};

// The rendered view: the camera manager's cached POV (location, rotation, horizontal FOV).
std::optional<View> camera_view() {
    Obj cm = engine::obj_prop(engine::player_controller(), "PlayerCameraManager");
    const engine::StructRef pov = engine::struct_field(engine::struct_prop(cm, "CameraCachePrivate"), "POV");
    const auto loc = engine::vector_field(engine::struct_field(pov, "Location"));
    const engine::StructRef rot = engine::struct_field(pov, "Rotation");
    if (!loc || !rot) return std::nullopt;
    View v;
    v.loc = *loc;
    v.yaw = engine::number_field(rot, "Yaw").value_or(0);
    v.pitch = engine::number_field(rot, "Pitch").value_or(0);
    const double fov = engine::number_field(pov, "FOV").value_or(90);
    constexpr double kRad = 3.14159265358979 / 180;
    v.half_fov = fov / 2;
    v.half_vfov = std::atan(std::tan(v.half_fov * kRad) * 9.0 / 16.0) / kRad;  // assumes a 16:9 view
    return v;
}

core::AimOffset offset_to(const View& view, const Vec3& p) {
    return core::aim_offset(view.loc.x, view.loc.y, view.loc.z, view.yaw, view.pitch, p.x, p.y, p.z);
}

std::optional<Vec3> actor_location(Obj actor) {
    engine::Call c(actor, "K2_GetActorLocation");
    if (c && c.invoke()) return c.vec();
    return std::nullopt;
}

// Where an enemy's damage numbers appear (its DamagePosition component), else its origin: roughly
// the middle of the body, where a sighted player would aim without knowing its weak points.
std::optional<Vec3> aim_point(Obj character) {
    if (Obj comp = engine::obj_prop(character, "DamagePosition")) {
        engine::Call c(comp, "K2_GetComponentLocation");
        if (c && c.invoke()) {
            if (auto v = c.vec()) return v;
        }
    }
    return actor_location(character);
}

// ---- Aim points: an enemy's centre, each of its free-aim parts, each separate target ----
// Parts are BP_FreeAimTargetPart components (FreeAimTargetParts): BodyPartType 0 Body, 1 Head,
// 2 Legs, 3 Custom; their child shapes (ValidChildren) are what a shot overlaps. Separate targets
// (lamps, masks, bubbles) are actors in ExternalFreeAimTargetActors. Every one is listed, named by
// kind and place only: the player learns what pays off from the damage numbers and hit sounds.

struct AimPoint {
    int kind = -1;         // -1 centre, 0..3 BodyPartType, 4 separate target
    engine::Ref obj;       // the part component or target actor; empty for the centre
};

// A point's position and size (radius in cm) as it is now.
struct Spot {
    Vec3 at;
    double radius = 0;
};

std::optional<Vec3> component_location(Obj comp) {
    engine::Call c(comp, "K2_GetComponentLocation");
    if (c && c.invoke()) return c.vec();
    return std::nullopt;
}

double shape_radius(Obj shape) {
    // Each kind takes an uneven scale differently: the Ultimate Sakapatate's shoulder is a 50 cm ball
    // scaled 14 times on z, still 50 cm; taken as 7 m, the aim was always "on" it (2026-12-24).
    Vec3 s{1, 1, 1};
    engine::Call sc(shape, "K2_GetComponentScale");
    if (sc && sc.invoke()) s = sc.vec().value_or(s);
    if (auto ball = engine::number_prop(shape, "SphereRadius")) return core::ball_radius(*ball, s.x, s.y, s.z);
    if (auto capsule = engine::number_prop(shape, "CapsuleRadius")) return core::capsule_radius(*capsule, s.x, s.y);
    if (auto e = engine::vector_field(engine::struct_prop(shape, "BoxExtent"))) return core::box_radius(e->x, e->y, e->z, s.x, s.y, s.z);
    return 0;
}

bool collides(Obj shape) {
    // The K2_ name: plain "IsCollisionEnabled" isn't callable, so every spent target read as live
    // (the Catapult Sakapatate's, after its catapult broke; user's log, 2026-12-23).
    engine::Call c(shape, "K2_IsCollisionEnabled");
    return !(c && c.invoke()) || c.boolean().value_or(true);
}

// The actor a part belongs to when it isn't the enemy itself: a separate target's own part.
Obj separate_owner(Obj enemy, Obj part) {
    Obj owner = engine::outer(part);
    return owner == enemy ? Obj{} : owner;
}

std::optional<Spot> spot_of(Obj enemy, const AimPoint& p) {
    if (p.kind < 0) {
        if (auto v = aim_point(enemy)) return Spot{*v, 50};
        return std::nullopt;
    }
    Obj o = engine::resolve(p.obj);
    if (!o) return std::nullopt;
    if (p.kind == 4) {
        if (engine::bool_prop(o, "bHidden").value_or(false)) return std::nullopt;
        engine::Call b(o, "GetActorBounds");
        if (b && b.bool_arg("bOnlyCollidingComponents", true).invoke()) {
            const auto origin = b.vec("Origin"), extent = b.vec("BoxExtent");
            if (origin && extent) return Spot{*origin, (extent->x + extent->y + extent->z) / 3};
        }
        if (auto v = actor_location(o)) return Spot{*v, 30};
        return std::nullopt;
    }
    if (Obj owner = separate_owner(enemy, o)) {
        if (engine::bool_prop(owner, "bHidden").value_or(false)) return std::nullopt;
        // The Lampmaster's loose lamps go dark when shot, and a dark one takes no hit until it's lit again.
        if (engine::is_a(owner, "BP_FreeAimLampmaster_External_C") && !engine::bool_prop(owner, "IsOn").value_or(true)) return std::nullopt;
    }
    // A part: the middle of its live shapes, big enough to cover them.
    std::vector<std::pair<Vec3, double>> shapes;
    for (Obj sh : engine::obj_array_prop(o, "ValidChildren")) {
        if (!sh || !collides(sh)) continue;
        if (auto v = component_location(sh)) shapes.emplace_back(*v, shape_radius(sh));
    }
    if (shapes.empty()) return std::nullopt;  // no shape left to hit (broken off, switched off)
    Vec3 mid;
    for (const auto& [v, r] : shapes) {
        mid.x += v.x / shapes.size();
        mid.y += v.y / shapes.size();
        mid.z += v.z / shapes.size();
    }
    double radius = 0;
    for (const auto& [v, r] : shapes) radius = std::max(radius, std::hypot(v.x - mid.x, v.y - mid.y, v.z - mid.z) + r);
    return Spot{mid, radius};
}

// Centre first, then parts in the game's order, then separate targets: the review list's order.
std::vector<AimPoint> aim_points_of(Obj enemy) {
    std::vector<AimPoint> out{{}};
    std::vector<Obj> owners;
    for (Obj part : engine::obj_array_prop(enemy, "FreeAimTargetParts")) {
        if (!part) continue;
        out.push_back({std::clamp<int>(engine::byte_prop(part, "BodyPartType").value_or(0), 0, 3), engine::ref(part)});
        owners.push_back(engine::outer(part));
    }
    // RegisterExternalFreeAimTarget puts a separate target's own part among the enemy's parts too:
    // the Cruler's weak spots were each listed twice (log), as the Lampmaster's lamps would be.
    for (Obj a : engine::obj_array_prop(enemy, "ExternalFreeAimTargetActors")) {
        if (a && std::find(owners.begin(), owners.end(), a) == owners.end()) out.push_back({4, engine::ref(a)});
    }
    return out;
}

// What a battle shot fired now would hit, traced as the game traces it (Tracer::shot_ray): from a
// metre in front of the camera, 150 m ahead, through the party.
class ShotRays {
public:
    ShotRays(Obj manager, Obj hero) : tracer_(hero) {
        if (!tracer_) return;
        auto party = engine::obj_array_prop(manager, "PlayerCharacters");
        for (Obj c : engine::obj_array_prop(manager, "DeadPlayerCharacters")) party.push_back(c);
        tracer_.ignore(party);
    }
    // From the camera along d (a unit vector).
    std::optional<engine::Hit> along(const Vec3& from, const Vec3& d) {
        if (!tracer_) return std::nullopt;
        const auto ahead = [&](double cm) { return Vec3{from.x + d.x * cm, from.y + d.y * cm, from.z + d.z * cm}; };
        return tracer_.shot_ray(ahead(100), ahead(15000));
    }
    std::optional<engine::Hit> through_crosshair(const View& view) {
        constexpr double kRad = 3.14159265358979 / 180;
        const double flat = std::cos(view.pitch * kRad);
        return along(view.loc, {flat * std::cos(view.yaw * kRad), flat * std::sin(view.yaw * kRad), std::sin(view.pitch * kRad)});
    }

private:
    engine::Tracer tracer_;
};

// How much of a target shows from the camera. The Ultimate Sakapatate's raised shield covers its
// shoulder: the tone led to it all the same, and five shots in a row hit the shield (log, 2026-12-27).
struct Showing {
    bool tested = false;  // false when the game couldn't be asked: treat it as in the open
    int points = 0;       // of the points tested, how many a shot would hit
    Vec3 at;              // the point to aim at, when any shows
    engine::Ref shape;    // which of the target's shapes that is on, and which of core::disc_points
    int index = -1;
    bool covered() const { return tested && points == 0; }
};
Showing showing(ShotRays& rays, const View& view, const AimPoint& p, const Spot& spot, const Showing& before) {
    struct Disc {
        Obj shape;
        Vec3 at;
        double radius;
    };
    Obj target = engine::resolve(p.obj);
    std::vector<Disc> discs;
    if (p.kind == 4) {
        discs.push_back({{}, spot.at, spot.radius});
    } else {
        for (Obj sh : engine::obj_array_prop(target, "ValidChildren")) {
            if (!sh || !collides(sh)) continue;
            if (auto v = component_location(sh)) discs.push_back({sh, *v, shape_radius(sh)});
        }
    }
    Showing out;
    int most = 0;
    for (const Disc& disc : discs) {
        const Vec3 to{disc.at.x - view.loc.x, disc.at.y - view.loc.y, disc.at.z - view.loc.z};
        const double flat = std::hypot(to.x, to.y), dist = std::hypot(flat, to.z);
        if (flat < 1 || dist < 100) continue;
        const Vec3 right{-to.y / flat, to.x / flat, 0};
        const Vec3 up{-to.z * to.x / (flat * dist), -to.z * to.y / (flat * dist), flat / dist};
        const auto point = [&](size_t i) {
            const auto& q = core::disc_points()[i];
            const double x = q.x * disc.radius, y = q.y * disc.radius;
            return Vec3{disc.at.x + right.x * x + up.x * y, disc.at.y + right.y * x + up.y * y, disc.at.z + up.z * y};
        };
        std::array<bool, core::kDiscPoints> shows{};
        int count = 0;
        for (size_t i = 0; i < core::kDiscPoints; ++i) {
            const Vec3 q = point(i);
            const Vec3 d{q.x - view.loc.x, q.y - view.loc.y, q.z - view.loc.z};
            const double len = std::hypot(d.x, d.y, d.z);
            const auto hit = rays.along(view.loc, {d.x / len, d.y / len, d.z / len});
            if (!hit) continue;
            out.tested = true;
            shows[i] = hit->blocking && (disc.shape ? hit->component == disc.shape : hit->actor == target);
            count += shows[i];
        }
        out.points += count;
        if (count <= most) continue;
        most = count;
        out.shape = disc.shape ? engine::ref(disc.shape) : engine::Ref{};
        out.index = core::best_showing(shows, before.points && before.shape == out.shape ? before.index : -1);
        out.at = point(static_cast<size_t>(out.index));
    }
    return out;
}

struct Aim {
    bool aiming = false;
    bool world = false;
    engine::Ref hovered;
    engine::Ref spoken_hover;
    Clock::time_point next_pulse{};
    // World: the shootable actors in reach and the shapes the game's ray must hit on each,
    // refreshed every 2 s while aiming.
    struct WorldTarget {
        engine::Ref actor;
        std::vector<engine::Ref> shapes;  // its shape components that block the aim ray; empty: the actor's bounds
    };
    std::vector<WorldTarget> world_targets;
    std::vector<std::string> logged_classes;  // world target classes logged this aim
    engine::Ref picked;                       // world: the target chosen with mod + R1 / L1
    Clock::time_point targets_at{};
    std::vector<engine::Ref> logged;  // enemies whose aim points were logged this aim
    bool on_part = false;             // the crosshair was on the chosen part at the last pulse
    engine::Ref chosen;               // battle: the part or separate target picked; empty for the centre
    // Battle, for the log line written when a shot goes: what the aim was a tick earlier.
    int shots = -1;
    engine::Ref ray_component, ray_actor;
    std::string aimed;
    // Battle: how much of the chosen one shows, tested ten times a second.
    engine::Ref shown_of;
    Showing shown;
    Clock::time_point shown_at{};
    bool covered = false;                  // as last said
    Clock::time_point cover_changed{};     // when it began to differ from that; unset while it doesn't
    // Autoaim: what it holds on to when the player has picked nothing.
    engine::Ref locked;
    Clock::time_point lock_checked{}, lock_lost{};  // world: last seen whether the shot reaches it, and since when it doesn't
    // Autoaim in battle: which spot of the enemy it aims at (enemy_spot), and for whom that was worked out.
    engine::Ref spot_of;
    size_t spot = 0;
    Clock::time_point spot_at{};
    engine::Ref arrived;  // the target the log last said it reached
} g_aim;

// ---- Autoaim ([assists] auto_aim) ----
// Turns the aim camera to the target the way the stick does, so the shot, the crosshair and the game's
// own hover all follow. From the scripts (2026-12-29):
// - Battle: while IsAiming, the character's tick turns it to its starting direction plus LookX (yaw), and
//   sets the shoulder camera's arm to LookY (pitch) plus breathing and recoil. The stick only adds to
//   LookX and LookY, kept in range by ClampAngleForLookLeftRight and ...UpDown.
// - World: BP_FreeAim's tick turns SpringArm_FreeAim to the control rotation; its ray leaves from
//   ChildActorAimCamera along where that points.
// Both cameras sit off the point they turn about, and breathing never stops, so each frame takes out part
// of what's still missing, measured at the aim camera itself: the rendered view is still on its way there
// for the first half second. Moving the camera takes over; it picks up again from where the player left it.
bool g_auto_aim = false;
constexpr double kAimGain = 0.4;            // of the remaining angle, each frame: there in about a sixth of a second
constexpr uint64_t kPlayerAimsMs = 500;     // after the player last moved the camera
constexpr auto kLockLost = std::chrono::milliseconds(600);

bool auto_aiming() { return g_auto_aim && input::look_input_age_ms() >= kPlayerAimsMs; }

std::optional<View> component_view(Obj camera) {
    engine::Call at(camera, "K2_GetComponentLocation"), rot(camera, "K2_GetComponentRotation");
    if (!at || !at.invoke() || !rot || !rot.invoke()) return std::nullopt;
    const auto loc = at.vec();
    const engine::StructRef r = rot.struct_out("ReturnValue");
    if (!loc || !r) return std::nullopt;
    View v;
    v.loc = *loc;
    v.yaw = engine::number_field(r, "Yaw").value_or(0);
    v.pitch = engine::number_field(r, "Pitch").value_or(0);
    return v;
}

void log_arrival(Obj target, const core::AimOffset& o) {
    const engine::Ref r = engine::ref(target);
    if (g_aim.arrived == r || std::hypot(o.yaw, o.pitch) > 0.5) return;
    g_aim.arrived = r;
    log::write("aim", std::format("autoaim: on {}, {:.2f} right {:.2f} up left to go", engine::name(target), o.yaw, o.pitch));
}

void steer_battle(Obj hero, Obj target, const Vec3& at) {
    const auto view = component_view(engine::obj_prop(hero, "Camera_Shoulder"));
    const auto x = engine::number_prop(hero, "LookX"), y = engine::number_prop(hero, "LookY");
    if (!view || !x || !y) return;
    const auto o = offset_to(*view, at);
    const auto within = [&](const char* clamp, double v) {
        engine::Call c(hero, clamp);
        return c && c.number_arg("AngleDegrees", v).invoke() ? c.number().value_or(v) : v;
    };
    engine::set_number_prop(hero, "LookX", within("ClampAngleForLookLeftRight", *x + o.yaw * kAimGain));
    engine::set_number_prop(hero, "LookY", within("ClampAngleForLookUpDown", *y + o.pitch * kAimGain));
    log_arrival(target, o);
}

void steer_world(Obj pawn, Obj target, const Vec3& at) {
    Obj pc = engine::player_controller();
    const auto view = component_view(engine::obj_prop(pawn, "ChildActorAimCamera"));
    const engine::StructRef rot = engine::struct_prop(pc, "ControlRotation");
    if (!view || !rot) return;
    const auto o = offset_to(*view, at);
    double pitch = engine::number_field(rot, "Pitch").value_or(0);
    if (pitch > 180) pitch -= 360;  // a control rotation may count down from 360
    const double yaw = engine::number_field(rot, "Yaw").value_or(0);
    engine::Call c(pc, "SetControlRotation");
    if (!c || !c.rot_arg("NewRotation", std::clamp(pitch + o.pitch * kAimGain, -85.0, 85.0), yaw + o.yaw * kAimGain, 0).invoke()) return;
    route::camera_turned_by_mod();
    log_arrival(target, o);
}

// The ones a shot can still hit, as the review list shows them.
std::vector<AimPoint> live_aim_points(Obj enemy) {
    auto points = aim_points_of(enemy);
    std::erase_if(points, [&](const AimPoint& p) { return p.kind >= 0 && !spot_of(enemy, p); });
    return points;
}

// Every point's name after the centre's, in aim_points_of order, spent ones too, so a number stays
// with its point.
std::vector<std::string> point_names(Obj enemy, const std::vector<AimPoint>& points) {
    std::vector<std::string> names, seen;
    const auto view = camera_view();
    const auto centre = view && !points.empty() ? spot_of(enemy, points[0]) : std::nullopt;
    for (size_t k = 1; k < points.size(); ++k) {
        // What it is, from its component name and bone ("helmet", "left upper arm"), or a separate
        // target's class ("lamp"); failing that, its kind and where it sits ("part, upper left").
        Obj o = engine::resolve(points[k].obj);
        Obj separate = points[k].kind == 4 ? o : separate_owner(enemy, o);
        std::string name = separate ? core::part_name(engine::class_name(separate), "") : std::string();
        if (name.empty() && points[k].kind != 4) {
            name = core::part_name(engine::name(o), engine::name_prop(o, "AttachSocketName").value_or(""));
        }
        if (name.empty()) {
            std::string place;
            const auto sp = view ? spot_of(enemy, points[k]) : std::nullopt;
            if (sp && centre) {
                const auto pl = core::placement(offset_to(*view, sp->at), offset_to(*view, centre->at));
                place = strings::placements[static_cast<size_t>(pl.row * 3 + pl.column)];
            }
            name = strings::aim_point(strings::part_kinds[static_cast<size_t>(points[k].kind)], place);
        }
        // Two alike ("part, upper left") get a number to tell them apart.
        const auto alike = std::count(seen.begin(), seen.end(), name);
        seen.push_back(name);
        if (alike) name = strings::numbered(name, static_cast<int>(alike) + 1);
        names.push_back(std::move(name));
    }
    return names;
}

// Pulses: on target, a steady tick in the middle; otherwise a tone from the target's direction.
// A chosen part: a tone towards it, and a higher tick while the crosshair is on it. The game's
// crosshair only shows being on the enemy, so the enemy's own hover tick gives way to this.
void pulse_part(const View& view, const Spot& part, bool on) {
    const auto now = Clock::now();
    const auto o = offset_to(view, part.at);
    if (on != g_aim.on_part) {
        g_aim.on_part = on;
        g_aim.next_pulse = {};
    }
    if (now < g_aim.next_pulse) return;
    if (on) {
        audio::play(audio::Cue::AimOn, 0, 1.5f);
        g_aim.next_pulse = now + std::chrono::milliseconds(250);
    } else {
        audio::play(audio::Cue::AimTone, core::aim_pan(o, view.half_fov), core::aim_pitch(o, view.half_vfov));
        g_aim.next_pulse = now + std::chrono::milliseconds(core::aim_interval_ms(o));
    }
}

// Whether that shot lands on this point. A part: the ray meets one of its shapes; judged by a ball
// of their mean size, the Catapult's thin plates ticked "on" for shots that went past them. A
// separate target may be hit on something else it's made of, so its size still counts.
bool shot_on(const View& view, const std::optional<engine::Hit>& hit, const AimPoint& p, const Spot& spot) {
    Obj o = engine::resolve(p.obj);
    if (hit && p.kind != 4) {
        const auto shapes = engine::obj_array_prop(o, "ValidChildren");
        return hit->blocking && hit->component && std::find(shapes.begin(), shapes.end(), hit->component) != shapes.end();
    }
    if (hit && hit->blocking && hit->actor && hit->actor == o) return true;
    const double dist = std::hypot(spot.at.x - view.loc.x, spot.at.y - view.loc.y, spot.at.z - view.loc.z);
    return core::on_point(offset_to(view, spot.at), core::angular_radius(spot.radius, dist));
}

void pulse(const View& view, Obj hovered, const std::vector<Obj>& candidates, Obj preferred) {
    const auto now = Clock::now();
    if (now < g_aim.next_pulse) return;
    // On target; with an enemy picked in the review lists, only on that one: the crosshair still
    // on the last enemy ticked while the tone already came from the new one (user, 2026-12-17).
    if (hovered && (!preferred || hovered == preferred)) {
        audio::play(audio::Cue::AimOn);
        g_aim.next_pulse = now + std::chrono::milliseconds(250);
        return;
    }
    std::optional<core::AimOffset> best;
    for (Obj c : candidates) {
        const auto p = aim_point(c);
        if (!p) continue;
        const auto o = core::aim_offset(view.loc.x, view.loc.y, view.loc.z, view.yaw, view.pitch, p->x, p->y, p->z);
        if (c == preferred) {
            best = o;
            break;
        }
        if (!best || std::hypot(o.yaw, o.pitch) < std::hypot(best->yaw, best->pitch)) best = o;
    }
    if (!best) {
        g_aim.next_pulse = now + std::chrono::milliseconds(250);
        return;
    }
    audio::play(audio::Cue::AimTone, core::aim_pan(*best, view.half_fov), core::aim_pitch(*best, view.half_vfov));
    g_aim.next_pulse = now + std::chrono::milliseconds(core::aim_interval_ms(*best));
}

void stop_aim() {
    if (g_aim.aiming) log::write("aim", "free aim ended");
    g_aim = {};
}

// Keeps track of how much of the chosen point shows, and says when it gets covered or comes into the
// open. Its line in the list already said how it was when chosen. An enemy sways as it stands, so a
// change has to last a moment.
void follow_cover(ShotRays& rays, const View& view, const AimPoint& p, const Spot& spot) {
    constexpr auto kEvery = std::chrono::milliseconds(100), kSettled = std::chrono::milliseconds(600);
    const auto now = Clock::now();
    const bool fresh = !(g_aim.shown_of == p.obj);
    if (!fresh && now - g_aim.shown_at < kEvery) return;
    g_aim.shown = showing(rays, view, p, spot, fresh ? Showing{} : g_aim.shown);
    g_aim.shown_at = now;
    g_aim.shown_of = p.obj;
    const bool covered = g_aim.shown.covered();
    if (fresh) {
        g_aim.covered = covered;
        g_aim.cover_changed = {};
        log::write("aim", std::format("{} chosen: {} test points showing{}", engine::name(engine::resolve(p.obj)), g_aim.shown.points,
                                      g_aim.shown.tested ? "" : " (not tested)"));
        return;
    }
    if (covered == g_aim.covered) {
        g_aim.cover_changed = {};
        return;
    }
    if (g_aim.cover_changed == Clock::time_point{}) g_aim.cover_changed = now;
    if (now - g_aim.cover_changed < kSettled) return;
    g_aim.covered = covered;
    g_aim.cover_changed = {};
    log::write("aim", std::format("{} is {}", engine::name(engine::resolve(p.obj)), covered ? "covered" : "in the open"));
    speech::speak(covered ? strings::aim_now_covered : strings::aim_now_open, speech::Kind::Event);
}

// Where to aim to hit an enemy with nothing on it picked: where its damage numbers appear, unless a shot there
// would miss it (the numbers float beside some); then its middle, then whichever of its parts can be hit.
std::optional<Vec3> enemy_spot(ShotRays& rays, const View& view, Obj enemy) {
    std::vector<Vec3> spots;
    if (const auto v = aim_point(enemy)) spots.push_back(*v);
    if (const auto v = actor_location(enemy)) spots.push_back(*v);
    for (const AimPoint& p : aim_points_of(enemy)) {
        if (p.kind < 0 || p.kind == 4 || separate_owner(enemy, engine::resolve(p.obj))) continue;
        if (const auto sp = spot_of(enemy, p)) spots.push_back(sp->at);
    }
    if (spots.empty()) return std::nullopt;
    const auto now = Clock::now();
    const engine::Ref r = engine::ref(enemy);
    if (g_aim.spot_of == r && g_aim.spot < spots.size() && now - g_aim.spot_at < std::chrono::milliseconds(200)) return spots[g_aim.spot];
    const auto hits = [&](const Vec3& at) {
        const Vec3 d{at.x - view.loc.x, at.y - view.loc.y, at.z - view.loc.z};
        const double len = std::hypot(d.x, d.y, d.z);
        if (len < 1) return false;
        const auto h = rays.along(view.loc, {d.x / len, d.y / len, d.z / len});
        return h && h->blocking && h->actor == enemy;
    };
    const size_t before = g_aim.spot_of == r && g_aim.spot < spots.size() ? g_aim.spot : spots.size();
    size_t best = 0;
    if (before < spots.size() && hits(spots[before])) {
        best = before;  // stays put while it works, so the aim doesn't jump about
    } else {
        while (best < spots.size() && !hits(spots[best])) ++best;
        const bool none = best == spots.size();
        if (none) best = 0;
        if (best != before) log::write("aim", std::format("autoaim: {} at spot {} of {}{}", engine::name(enemy), best + 1, spots.size(), none ? ", none of which a shot would hit now" : ""));
    }
    g_aim.spot_of = r;
    g_aim.spot = best;
    g_aim.spot_at = now;
    return spots[best];
}

void battle_aim(Obj manager) {
    Obj hero = engine::obj_prop(manager, "CurrentCharacter");
    Obj shooter = engine::obj_prop(hero, "BP_FreeAimShooterBattleComponent");
    const bool aiming = engine::bool_prop(shooter, "IsAiming").value_or(false);
    if (!aiming) {
        if (g_aim.aiming && !g_aim.world) stop_aim();
        return;
    }
    if (!g_aim.aiming) {
        g_aim = {};
        g_aim.aiming = true;
        const double ap = engine::number_prop(stats_of(hero), "CurrentAP").value_or(0);
        log::write("aim", std::format("battle free aim, type {}, shots {}", engine::byte_prop(shooter, "CurrentFreeAimType").value_or(0),
                                      engine::int_prop(shooter, "ShotsLeft").value_or(-1)));
        speech::speak(strings::free_aim(format_number(ap)), speech::Kind::Answer);
    }
    Obj hovered = engine::obj_prop(manager, "CurrentHoveredCharacterFreeAim");
    const engine::Ref hr = engine::ref(hovered);
    if (!(hr == g_aim.hovered)) {
        g_aim.hovered = hr;
        g_aim.next_pulse = {};  // react at once
        if (hovered && !(hr == g_aim.spoken_hover)) {
            g_aim.spoken_hover = hr;
            const std::string name = name_of(hovered);
            if (!name.empty()) speech::speak(name, speech::Kind::Answer);
        }
    }
    const auto view = camera_view();
    if (!view) return;
    std::vector<Obj> enemies;
    for (Obj e : engine::obj_array_prop(manager, "Enemies")) {
        if (e && engine::number_prop(stats_of(e), "CurrentHP").value_or(0) > 0) enemies.push_back(e);
    }
    for (Obj e : enemies) {
        const engine::Ref r = engine::ref(e);
        if (std::find(g_aim.logged.begin(), g_aim.logged.end(), r) != g_aim.logged.end()) continue;
        g_aim.logged.push_back(r);
        for (const AimPoint& p : aim_points_of(e)) {
            if (p.kind < 0) continue;
            Obj o = engine::resolve(p.obj);
            const auto sp = spot_of(e, p);
            log::write("aim", std::format("{}: {} kind {} multiplier {} bone {} radius {:.0f}{}", name_of(e), engine::name(o), p.kind,
                                          format_number(engine::number_prop(o, "DamageMultiplier").value_or(-1)),
                                          engine::name_prop(o, "AttachSocketName").value_or("?"), sp ? sp->radius : 0,
                                          sp ? "" : " (nothing to hit now)"));
        }
    }
    // Each shot: what was chosen, and what the crosshair was on just before it went.
    if (const int shots = engine::int_prop(shooter, "ShotsLeft").value_or(-1); shots != g_aim.shots) {
        if (shots < g_aim.shots) {
            Obj comp = engine::resolve(g_aim.ray_component), actor = engine::resolve(g_aim.ray_actor);
            log::write("aim", std::format("shot, {} left: {}; the ray was on {}", shots, g_aim.aimed.empty() ? "nothing chosen" : g_aim.aimed,
                                          comp ? engine::name(comp) + " of " + (actor ? engine::name(actor) : "?") : "nothing"));
        }
        g_aim.shots = shots;
    }
    ShotRays rays(manager, hero);
    const auto hit = rays.through_crosshair(*view);
    g_aim.ray_component = hit && hit->blocking ? engine::ref(hit->component) : engine::Ref{};
    g_aim.ray_actor = hit && hit->blocking ? engine::ref(hit->actor) : engine::Ref{};
    g_aim.aimed.clear();
    // The fighter picked in the review lists (Select + right stick left/right), if it's an enemy,
    // and the aim point picked among its lines (up/down).
    Obj preferred = battle::reviewed_fighter();
    if (std::find(enemies.begin(), enemies.end(), preferred) == enemies.end()) preferred = {};
    if (preferred) {
        // The chosen one was hit and is spent: the aim goes back to the enemy itself and stays there,
        // which also tells the player the shot landed (user, 2026-12-25). A lamp hit in the Lamp Trial
        // can be hit again half a second later; the aim must not jump back to it then.
        if (Obj chosen = engine::resolve(g_aim.chosen)) {
            for (const AimPoint& p : aim_points_of(preferred)) {
                if (p.kind < 0 || engine::resolve(p.obj) != chosen || spot_of(preferred, p)) continue;
                log::write("aim", std::format("{} is spent: back to the centre", engine::name(chosen)));
                g_aim.chosen = {};
                break;
            }
        }
        const auto points = live_aim_points(preferred);
        const size_t line = cues::aim_line(preferred);
        if (line >= 1 && line < points.size()) {
            if (auto sp = spot_of(preferred, points[line])) {
                const bool on = shot_on(*view, hit, points[line], *sp);
                follow_cover(rays, *view, points[line], *sp);
                // Lead to what shows of it, not to a middle hidden behind something.
                if (g_aim.shown.points) sp->at = g_aim.shown.at;
                const auto o = offset_to(*view, sp->at);
                g_aim.aimed = std::format("{} chosen, {}, {:.1f} right {:.1f} up of the crosshair, {}", engine::name(engine::resolve(points[line].obj)),
                                          on ? "on it" : "off it", o.yaw, o.pitch,
                                          g_aim.shown.tested ? std::format("{} test points showing", g_aim.shown.points) : "cover not tested");
                if (auto_aiming()) steer_battle(hero, engine::resolve(points[line].obj), sp->at);
                pulse_part(*view, *sp, on);
                return;
            }
        }
    }
    g_aim.on_part = false;
    g_aim.shown_of = {};
    if (auto_aiming()) {
        // The picked enemy, else the nearest to the crosshair, kept until it dies or the player aims elsewhere.
        Obj target = preferred ? preferred : engine::resolve(g_aim.locked);
        const auto aim = component_view(engine::obj_prop(hero, "Camera_Shoulder"));
        if (aim && std::find(enemies.begin(), enemies.end(), target) == enemies.end()) {
            target = {};
            double nearest = 0;
            for (Obj e : enemies) {
                const auto p = aim_point(e);
                if (!p) continue;
                const auto o = offset_to(*aim, *p);
                const double off = std::hypot(o.yaw, o.pitch);
                if (!target || off < nearest) {
                    target = e;
                    nearest = off;
                }
            }
            if (target) log::write("aim", std::format("autoaim: {}, {:.0f} degrees off", name_of(target), nearest));
        }
        g_aim.locked = engine::ref(target);
        if (aim && target) {
            if (const auto at = enemy_spot(rays, *aim, target)) steer_battle(hero, target, *at);
            preferred = target;  // the tone follows the same one
        }
    } else {
        g_aim.locked = {};
    }
    pulse(*view, hovered, enemies, preferred);
}

// ---- World free aim ----
// The game's ray (BP_FreeAim.UpdateFreeAim) runs from the aim camera straight ahead for AimReach on
// the WorldInteractive channel; the crosshair tints when the first thing it hits implements
// BPI_FreeAimTarget_World. So a target is something to steer to only where that ray can reach it,
// and only at the shape that blocks the ray: the Jar who needs light is hit on a 55 cm sphere
// on its hammer, 2.4 m from the jar (BP_jRPG_NPC_JarNeedLight, freeAimTargetSphere), never on its body.
constexpr int kChannelWorldInteractive = 16;  // ECC_GameTraceChannel3 (DefaultEngine.ini)
constexpr int kResponseBlock = 2;

bool blocks_aim_ray(Obj shape) {
    // Splines (a cage lock's flight path, a whale's swimming path) report blocking like any
    // primitive but have nothing to hit, and their bounds are metres wide: the mod aimed at the
    // middle of the path, well off the lock (2026-12-19). Only meshes and collision shapes count.
    if (!engine::is_a(shape, "MeshComponent") && !engine::is_a(shape, "ShapeComponent")) return false;
    if (!collides(shape)) return false;
    engine::Call c(shape, "GetCollisionResponseToChannel");
    if (!c) return false;
    c.number_arg("Channel", kChannelWorldInteractive);
    return c.invoke() && c.number().value_or(0) == kResponseBlock;
}

// A component's middle and a radius that stays inside it: the smallest half-extent of its bounds
// (KismetSystemLibrary.GetComponentBounds). Meshes as well as shapes: barrels, crates, pots and the
// paint-cage buttons are hit on their mesh (worldaim survey).
std::optional<std::pair<Vec3, double>> component_bounds(Obj comp) {
    engine::Call c = engine::Call::on_class("KismetSystemLibrary", "GetComponentBounds");
    if (!c) return std::nullopt;
    c.obj_arg("Component", comp);
    if (!c.invoke()) return std::nullopt;
    const auto origin = c.vec("Origin"), extent = c.vec("BoxExtent");
    if (!origin || !extent) return std::nullopt;
    return std::pair{*origin, std::min({extent->x, extent->y, extent->z})};
}

// `all`, if given, gets the middle and radius of every shape of it, largest first.
std::optional<Spot> world_spot(const Aim::WorldTarget& t, std::vector<std::pair<Vec3, double>>* all = nullptr) {
    Obj a = engine::resolve(t.actor);
    if (!a) return std::nullopt;
    std::vector<std::pair<Vec3, double>> shapes;
    for (const auto& r : t.shapes) {
        Obj sh = engine::resolve(r);
        if (!sh || !collides(sh)) continue;
        if (auto b = component_bounds(sh)) shapes.push_back(*b);
    }
    if (shapes.empty()) {
        // No shape of its own: whatever of it collides (meshes).
        engine::Call b(a, "GetActorBounds");
        if (b && b.bool_arg("bOnlyCollidingComponents", true).invoke()) {
            const auto origin = b.vec("Origin"), extent = b.vec("BoxExtent");
            if (origin && extent) return Spot{*origin, std::min({extent->x, extent->y, extent->z})};
        }
        if (auto v = actor_location(a)) return Spot{*v, 30};
        return std::nullopt;
    }
    // The nearest-to-centre shape would do as well; the largest is the easiest to hit.
    std::stable_sort(shapes.begin(), shapes.end(), [](const auto& x, const auto& y) { return x.second > y.second; });
    if (all) *all = shapes;
    return Spot{shapes.front().first, shapes.front().second};
}

struct Candidate {
    Obj actor;
    core::AimOffset o;
    Vec3 at;
    double radius = 0;
    std::vector<std::pair<Vec3, double>> shapes;  // all it has, that one first (a whale: five)
};

// Whether the game's ray from the camera would hit this target first (nothing in front of it).
bool ray_reaches(engine::Tracer& tracer, const View& view, double reach, const Candidate& c) {
    if (!tracer) return false;
    const Vec3 d{c.at.x - view.loc.x, c.at.y - view.loc.y, c.at.z - view.loc.z};
    const double len = std::hypot(d.x, d.y, d.z);
    if (len < 1 || len > reach) return false;
    // Just past the shape's middle, so the line meets its near side.
    const Vec3 end{c.at.x + d.x / len * 20, c.at.y + d.y / len * 20, c.at.z + d.z / len * 20};
    const auto h = tracer.aim_ray(view.loc, end);
    return h && h->blocking && h->actor == c.actor;
}

// Whether the shot reaches any part of it, and then the candidate is at the part it reaches: the middle of its largest
// shape, else the spot that did last time, else the first of the other shapes' middles and of a disc of spots on each.
// A manta ray's shape is some 10 m in radius, and with only its middle behind something it was out of the list for most
// of a minute (2026-12-29).
bool reaches_some(engine::Tracer& tracer, const View& view, double reach, Candidate& c) {
    if (ray_reaches(tracer, view, reach, c)) return true;
    const Vec3 mid = c.at;
    if (c.shapes.empty()) c.shapes.push_back({mid, c.radius});
    static engine::Ref last_of;
    static std::pair<size_t, size_t> last;  // which shape, which spot of its disc
    const engine::Ref me = engine::ref(c.actor);
    const auto& points = core::disc_points();
    auto tried = [&](size_t shape, size_t i) {
        const auto& [at, radius] = c.shapes[shape];
        const double dx = at.x - view.loc.x, dy = at.y - view.loc.y, dz = at.z - view.loc.z;
        const double flat = std::hypot(dx, dy), len = std::hypot(flat, dz);
        c.at = at;
        if (i) {
            if (flat < 1 || core::angular_radius(radius, len) < 1) return false;  // small: its middle stands for it
            const double x = points[i].x * radius, y = points[i].y * radius;
            const double rx = -dy / flat, ry = dx / flat;  // right, as the camera sees it
            const double ux = -dz * ry / len, uy = dz * rx / len, uz = (dx * ry - dy * rx) / len;
            c.at = {at.x + rx * x + ux * y, at.y + ry * x + uy * y, at.z + uz * y};
        }
        if (!ray_reaches(tracer, view, reach, c)) return false;
        last_of = me;
        last = {shape, i};
        c.o = offset_to(view, c.at);
        return true;
    };
    if (last_of == me && last.first < c.shapes.size() && last != std::pair<size_t, size_t>{} && tried(last.first, last.second)) return true;
    for (size_t k = 0; k < points.size(); ++k)  // middles first, then outwards
        for (size_t shape = 0; shape < c.shapes.size(); ++shape)
            if ((k || shape) && tried(shape, k)) return true;
    c.at = mid;
    return false;
}

// The targets the shot can reach now, nearest to the crosshair first, or nearest to the camera
// (by_distance); at most `limit` of them looked at.
std::vector<Candidate> reachable(engine::Tracer& tracer, const View& view, double reach, bool by_distance, int limit) {
    std::vector<Candidate> cands;
    for (const auto& t : g_aim.world_targets) {
        std::vector<std::pair<Vec3, double>> shapes;
        const auto sp = world_spot(t, &shapes);
        Obj a = engine::resolve(t.actor);
        if (sp && a) cands.push_back({a, offset_to(view, sp->at), sp->at, sp->radius, std::move(shapes)});
    }
    const auto dist = [&](const Candidate& c) { return std::hypot(c.at.x - view.loc.x, c.at.y - view.loc.y, c.at.z - view.loc.z); };
    std::sort(cands.begin(), cands.end(), [&](const Candidate& x, const Candidate& y) {
        return by_distance ? dist(x) < dist(y) : std::hypot(x.o.yaw, x.o.pitch) < std::hypot(y.o.yaw, y.o.pitch);
    });
    std::vector<Candidate> out;
    int traced = 0;
    for (Candidate& c : cands) {
        if (++traced > limit) break;
        if (reaches_some(tracer, view, reach, c)) out.push_back(c);
    }
    return out;
}

// A target with the shapes of it that block the aim ray.
Aim::WorldTarget world_target(Obj a) {
    Aim::WorldTarget t{engine::ref(a)};
    for (Obj sh : engine::components_of(a, "PrimitiveComponent")) {
        if (sh && blocks_aim_ray(sh)) t.shapes.push_back(engine::ref(sh));
    }
    return t;
}

// "Lamp, 12 metres": how a world target is said.
std::string world_target_line(Obj pawn, const Candidate& c) {
    const auto me = actor_location(pawn);
    const int m = me ? static_cast<int>(std::lround(std::hypot(c.at.x - me->x, c.at.y - me->y, c.at.z - me->z) / 100)) : 0;
    std::string name = nav::aim_target_name(c.actor);
    if (!name.empty()) name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
    return core::MessageBuilder().add(name).add(strings::metres(m)).build();
}

// The picked target, else the nearest to the crosshair that the shot reaches, kept until it's gone, stays out of
// reach, or the player aims elsewhere. Says what it settles on by itself: a sighted player sees that. The one aimed at.
Obj world_auto_aim(Obj pawn, double reach, Obj picked) {
    if (!auto_aiming()) {
        g_aim.locked = {};
        return {};
    }
    const auto aim = component_view(engine::obj_prop(pawn, "ChildActorAimCamera"));
    if (!aim) return {};
    const auto now = Clock::now();
    const auto candidate = [&](const engine::Ref& r) -> std::optional<Candidate> {
        for (const auto& t : g_aim.world_targets) {
            Obj a = t.actor == r ? engine::resolve(r) : Obj{};
            if (!a) continue;
            std::vector<std::pair<Vec3, double>> shapes;
            if (const auto sp = world_spot(t, &shapes)) return Candidate{a, offset_to(*aim, sp->at), sp->at, sp->radius, std::move(shapes)};
        }
        return std::nullopt;
    };
    if (picked) {
        g_aim.locked = {};
        auto c = candidate(g_aim.picked);
        engine::Tracer tracer(pawn);
        if (c) reaches_some(tracer, *aim, reach, *c);  // the part that shows, if one does
        if (c) steer_world(pawn, c->actor, c->at);
        return picked;
    }
    auto c = candidate(g_aim.locked);
    engine::Tracer tracer(pawn);
    const bool open = c && reaches_some(tracer, *aim, reach, *c);
    if (now - g_aim.lock_checked >= std::chrono::milliseconds(200)) {
        g_aim.lock_checked = now;
        if (open) g_aim.lock_lost = {};
        else if (c && g_aim.lock_lost == Clock::time_point{}) g_aim.lock_lost = now;
        if (!c || (g_aim.lock_lost != Clock::time_point{} && now - g_aim.lock_lost >= kLockLost)) {
            const auto in_reach = reachable(tracer, *aim, reach, false, 8);
            c = in_reach.empty() ? std::nullopt : std::optional<Candidate>(in_reach.front());
            const engine::Ref r = engine::ref(c ? c->actor : Obj{});
            g_aim.lock_lost = {};
            if (c && !(r == g_aim.locked)) {
                const std::string line = world_target_line(pawn, *c);
                log::write("aim", std::format("autoaim: {} [{}], {:.0f} degrees off: {}", engine::name(c->actor), engine::class_name(c->actor),
                                              std::hypot(c->o.yaw, c->o.pitch), line));
                speech::speak(line, speech::Kind::Event);
            }
            g_aim.locked = r;
        }
    }
    if (!c) return {};
    steer_world(pawn, c->actor, c->at);
    return c->actor;
}

void world_aim() {
    Obj pawn = engine::player_pawn();
    Obj comp = engine::obj_prop(pawn, "BP_FreeAimControlComponent");
    const bool aiming = engine::bool_prop(comp, "IsInFreeAimMode").value_or(false);
    if (!aiming) {
        if (g_aim.aiming && g_aim.world) stop_aim();
        return;
    }
    const auto now = Clock::now();
    if (!g_aim.aiming) {
        g_aim = {};
        g_aim.aiming = true;
        g_aim.world = true;
        log::write("aim", "world free aim");
    }
    const double reach = engine::number_prop(comp, "AimReach").value_or(5000);
    if (now >= g_aim.targets_at) {
        g_aim.targets_at = now + std::chrono::seconds(2);
        g_aim.world_targets.clear();
        const auto me = actor_location(pawn);
        for (Obj a : engine::actors_with_interface(engine::world(), "BPI_FreeAimTarget_World_C")) {
            engine::Call disabled(a, "IsFreeAimTargetDisabled");
            if (disabled && disabled.invoke() && disabled.boolean("IsDisabled").value_or(false)) continue;
            const auto p = actor_location(a);
            if (!p || !me || std::hypot(p->x - me->x, p->y - me->y, p->z - me->z) > reach) continue;
            Aim::WorldTarget t = world_target(a);
            const std::string cls = engine::class_name(a);
            if (std::find(g_aim.logged_classes.begin(), g_aim.logged_classes.end(), cls) == g_aim.logged_classes.end()) {
                g_aim.logged_classes.push_back(cls);
                const auto sp = world_spot(t);
                log::write("aim", std::format("world target {}: {} aim shapes, radius {:.0f}", cls, t.shapes.size(), sp ? sp->radius : 0));
            }
            g_aim.world_targets.push_back(std::move(t));
        }
        log::write("aim", std::format("world targets in reach ({:.0f}): {}", reach, g_aim.world_targets.size()));
    }
    // The crosshair tints whenever the game's aim ray has a hit actor (BP_FreeAim.UpdateFreeAimCrosshair).
    Obj hit = engine::obj_field(engine::struct_prop(comp, "FreeAimTargetData"), "HitActor");
    const engine::Ref hr = engine::ref(hit);
    if (!(hr == g_aim.hovered)) {
        g_aim.hovered = hr;
        g_aim.next_pulse = {};
        if (hit) log::write("aim", std::format("crosshair on {} [{}]", engine::name(hit), engine::class_name(hit)));
    }
    Obj picked = engine::resolve(g_aim.picked);
    if (picked && std::none_of(g_aim.world_targets.begin(), g_aim.world_targets.end(), [&](const auto& t) { return t.actor == g_aim.picked; })) {
        picked = {};  // broken, switched off or out of reach: back to the nearest
        g_aim.picked = {};
    }
    // What autoaim holds counts as picked for the tone.
    engine::Ref wanted = g_aim.picked;
    if (Obj held = world_auto_aim(pawn, reach, picked)) {
        picked = held;
        wanted = engine::ref(held);
    }
    if (now < g_aim.next_pulse) return;
    // On target; with one picked, only on that one (as in battle).
    if (hit && (!picked || hit == picked)) {
        audio::play(audio::Cue::AimOn);
        g_aim.next_pulse = now + std::chrono::milliseconds(250);
        return;
    }
    const auto view = camera_view();
    if (!view) return;
    std::optional<Candidate> chosen;
    if (picked) {
        // The picked one gets the tone even when something is in the way now: the player chose it.
        for (const auto& t : g_aim.world_targets) {
            if (!(t.actor == wanted)) continue;
            std::vector<std::pair<Vec3, double>> shapes;
            if (const auto sp = world_spot(t, &shapes)) {
                chosen = Candidate{picked, offset_to(*view, sp->at), sp->at, sp->radius, std::move(shapes)};
                engine::Tracer tracer(pawn);
                reaches_some(tracer, *view, reach, *chosen);
            }
        }
    } else {
        // Nearest to the crosshair first; the first one the game's ray would reach gets the tone.
        engine::Tracer tracer(pawn);
        for (const Candidate& c : reachable(tracer, *view, reach, false, 8)) {
            chosen = c;
            break;
        }
    }
    const engine::Ref cr = engine::ref(chosen ? chosen->actor : Obj{});
    if (!(cr == g_aim.spoken_hover)) {
        g_aim.spoken_hover = cr;
        if (chosen) log::write("aim", std::format("tone towards {} [{}]", engine::name(chosen->actor), engine::class_name(chosen->actor)));
    }
    if (!chosen) {
        g_aim.next_pulse = now + std::chrono::milliseconds(250);
        return;
    }
    audio::play(audio::Cue::AimTone, core::aim_pan(chosen->o, view->half_fov), core::aim_pitch(chosen->o, view->half_vfov));
    g_aim.next_pulse = now + std::chrono::milliseconds(core::aim_interval_ms(chosen->o));
}

Clock::time_point g_next_poll{};

// ---- QTE rings (WBP_HUD_QTE_C, one per sequence track) ----
// The window opens when the ring's appear animation ends (PreDuration after StartQTE; the
// timeline's window start is the same moment, BP_BattleSequenceTimeline.OnSkillComboWindowPreReached).
// A press in its last quarter is perfect (IsInPerfectWindow). When the game grades the press, or
// the window runs out, the ring's base class clears IsActive and PlayFinalAnimation tints the
// corners: red for a miss, orange for a success, white with Automatic QTE; a perfect press also
// plays the Perfect notification (Anim_Perfect). Grading runs Blueprint to Blueprint, so it is
// polled here.
struct Qte {
    engine::Ref widget;
    bool active = false;
    bool automatic = false;
    Clock::time_point perfect_at{};  // the perfect zone's start, once the window is open
};
std::vector<Qte> g_qtes;

Qte& track_qte(Obj w) {
    const engine::Ref r = engine::ref(w);
    for (Qte& q : g_qtes) {
        if (q.widget == r) return q;
    }
    g_qtes.push_back({r});
    return g_qtes.back();
}

bool anim_playing(Obj widget, std::string_view anim) {
    engine::Call c(widget, "IsAnimationPlaying");
    if (!c) return false;
    c.obj_arg("InAnimation", engine::obj_prop(widget, anim));
    return c.invoke() && c.boolean().value_or(false);
}

void qte_result(Obj w) {
    const auto corner = engine::number_field(engine::struct_prop(engine::obj_prop(w, "Image_Angle_ArtDeco_Right"), "ColorAndOpacity"), "G");
    const bool perfect = anim_playing(w, "Anim_Perfect");
    const double g = corner.value_or(-1);
    std::string_view word;
    // Seen in game (2026-12-15): perfect 0.60 (orange) with the Perfect animation, success 1.00
    // (white), miss 0.05 (red). Automatic QTE never gets here.
    if (perfect) word = strings::qte_perfect;
    else if (g >= 0.8) word = strings::qte_success;
    else if (g >= 0 && g < 0.2) word = strings::qte_miss;
    log::write("battle", std::format("QTE result: corner green {:.2f}, perfect anim {} -> {}", g, perfect, word.empty() ? "(none)" : word));
    // A failed press grades every ring of the skill at once (BP_QTEManager.OnSkillComboAction): one word.
    static Clock::time_point last_at{};
    static std::string_view last_word;
    const auto now = Clock::now();
    if (word.empty() || (word == last_word && now - last_at < std::chrono::milliseconds(100))) return;
    last_word = word;
    last_at = now;
    speech::speak(word, speech::Kind::Answer);
}

void check_qtes() {
    const auto now = Clock::now();
    for (auto it = g_qtes.begin(); it != g_qtes.end();) {
        Obj w = engine::resolve(it->widget);
        if (!w) {
            it = g_qtes.erase(it);
            continue;
        }
        const bool active = engine::bool_prop(w, "IsActive").value_or(false);
        if (active && it->perfect_at != Clock::time_point{} && now >= it->perfect_at) {
            it->perfect_at = {};
            audio::play(audio::Cue::QtePerfect);
        }
        if (it->active && !active) {
            it->perfect_at = {};
            if (!it->automatic) qte_result(w);
        }
        it->active = active;
        ++it;
    }
}

}  // namespace

namespace cues {

void set_config(const core::Config& config) { g_auto_aim = config.assists.auto_aim; }

bool battle_aiming() { return g_aim.aiming && !g_aim.world; }
bool world_aiming() { return g_aim.aiming && g_aim.world; }

// From the character's head rather than the camera: the aim camera sits at the shoulder, while the
// walking camera can be metres off to any side.
bool shot_clear(Obj target) {
    Obj pawn = engine::player_pawn();
    auto from = actor_location(pawn);
    std::vector<std::pair<Vec3, double>> shapes;
    const auto sp = world_spot(world_target(target), &shapes);
    if (!from || !sp) return false;
    from->z += 60;
    const double reach = engine::number_prop(engine::obj_prop(pawn, "BP_FreeAimControlComponent"), "AimReach").value_or(5000);
    engine::Tracer tracer(pawn);
    Candidate c{target, {}, sp->at, sp->radius, std::move(shapes)};
    return reaches_some(tracer, View{.loc = *from}, reach, c);
}

// Mod + R1 / L1 while aiming in the world: the next or previous target the shot can reach from
// here, nearest first, said with its distance. The list is made afresh on each press.
void select_world_target(int step) {
    Obj pawn = engine::player_pawn();
    const double reach = engine::number_prop(engine::obj_prop(pawn, "BP_FreeAimControlComponent"), "AimReach").value_or(5000);
    const auto view = camera_view();
    if (!view) return;
    engine::Tracer tracer(pawn);
    const auto list = reachable(tracer, *view, reach, true, 64);
    if (list.empty()) {
        g_aim.picked = {};
        speech::speak(strings::no_aim_targets, speech::Kind::Answer);
        return;
    }
    int i = -1;
    for (size_t k = 0; k < list.size(); ++k) {
        if (engine::ref(list[k].actor) == g_aim.picked) i = static_cast<int>(k);
    }
    const int n = static_cast<int>(list.size());
    i = i < 0 ? (step > 0 ? 0 : n - 1) : (i + step + n) % n;
    const Candidate& c = list[static_cast<size_t>(i)];
    g_aim.picked = engine::ref(c.actor);
    g_aim.next_pulse = {};
    const std::string line = core::MessageBuilder().add(world_target_line(pawn, c)).add(strings::of(std::to_string(i + 1), std::to_string(n))).build();
    log::write("aim", std::format("picked {} [{}]: {}", engine::name(c.actor), engine::class_name(c.actor), line));
    speech::speak(line, speech::Kind::Answer);
}

std::vector<std::string> aim_point_names(Obj enemy) {
    std::vector<std::string> names;
    if (!g_aim.aiming || g_aim.world) return names;
    const auto enemies = engine::obj_array_prop(battle::manager(), "Enemies");
    if (std::find(enemies.begin(), enemies.end(), enemy) == enemies.end()) return names;
    const auto points = aim_points_of(enemy);
    const auto all = point_names(enemy, points);
    const auto view = camera_view();
    ShotRays rays(battle::manager(), engine::obj_prop(battle::manager(), "CurrentCharacter"));
    // A spent one is left out, after the numbering, so "head 2" stays "head 2" without "head".
    for (size_t k = 1; k < points.size(); ++k) {
        const auto sp = spot_of(enemy, points[k]);
        if (!sp) continue;
        const bool covered = view && showing(rays, *view, points[k], *sp, {}).covered();
        names.push_back(covered ? strings::aim_covered(all[k - 1]) : all[k - 1]);
    }
    return names;
}

// The Lamp Trial shows its order by flashing its lamps one after another, about 0.75 s apart. Each
// is spoken as it flashes, by the name the free aim list gives it, and never repeated: the order is
// the player's to remember, as for a sighted one.
void on_lamp_lit(Obj lampmaster) {
    Obj lamp;
    int index = -1;
    if (const auto k = engine::event_int("ActionEffectIndex")) {
        index = *k;
        const auto order = engine::obj_array_prop(lampmaster, "CurrentFreeAimLampArray");
        if (index >= 0 && static_cast<size_t>(index) < order.size()) lamp = order[static_cast<size_t>(index)];
    } else if (const auto a = engine::event_int("EffectIndex")) {
        index = *a;
        lamp = engine::int_object_map_find(lampmaster, "Lamps Map", index);  // the Alpha's: 5 flashes, which may repeat a lamp
    }
    std::string name;
    if (lamp) {
        const auto points = aim_points_of(lampmaster);
        const auto names = point_names(lampmaster, points);
        for (size_t i = 1; i < points.size(); ++i) {
            if (engine::resolve(points[i].obj) == lamp) name = names[i - 1];
        }
    }
    log::write("aim", std::format("Lamp Trial: flash {} is {} ({})", index + 1, lamp ? engine::name(lamp) : "unknown", name));
    if (!name.empty()) speech::speak(name, speech::Kind::Event);
}

size_t aim_line(Obj enemy) {
    Obj chosen = engine::resolve(g_aim.chosen);
    if (!chosen) return 0;
    const auto points = live_aim_points(enemy);
    for (size_t k = 1; k < points.size(); ++k) {
        if (engine::resolve(points[k].obj) == chosen) return k;
    }
    return 0;
}

void choose_aim_line(Obj enemy, size_t line) {
    const auto points = live_aim_points(enemy);
    g_aim.chosen = line >= 1 && line < points.size() ? points[line].obj : engine::Ref{};
}

void reset() {
    g_qtes.clear();
    g_attack_bits.clear();
    g_jump_window.clear();
    stop_aim();
}

void on_construct(Obj widget) {
    if (engine::is_a(widget, "WBP_HUD_QTE_C")) {
        track_qte(widget);
        return;
    }
    if (engine::is_a(widget, "WBP_JRPG_Jumped_C")) {
        press_cue::on_outcome(engine::obj_prop(widget, "Actor_Reference"), "jump");
        return;
    }
    const bool parried = engine::is_a(widget, "WBP_JRPG_Countered_C");
    if (!parried && !engine::is_a(widget, "WBP_JRPG_Missed_C")) return;
    std::string text = text_of(widget);
    if (text.empty()) text = parried ? "Parried" : "Dodge";  // the game's own words (ST_UI_BattleMenu), if the read fails
    // The popup sits over whoever avoided the hit. Over an enemy, it means your attack missed.
    Obj who = engine::obj_prop(widget, "Actor_Reference");
    if (!parried) press_cue::on_outcome(who, "dodge");  // parries: press_cue reads them itself
    Obj manager = battle::manager();
    const auto enemies = engine::obj_array_prop(manager, "Enemies");
    const bool on_enemy = who && std::find(enemies.begin(), enemies.end(), who) != enemies.end();
    log::write("battle", std::format("popup {} over {}{}", text, name_of(who), on_enemy ? " (enemy)" : ""));
    // Over a party member it answers the player's parry or dodge press; over an enemy it's the
    // game's (your attack missed).
    speech::speak(on_enemy ? strings::popup_on(name_of(who), text) : text, on_enemy ? speech::Kind::Event : speech::Kind::Answer);
}

void on_qte_window(Obj qte) {
    if (!engine::is_a(qte, "WBP_HUD_QTE_C")) return;
    // With the game's Automatic QTE option on, the game presses for the player: no cue.
    engine::Call autoqte = engine::Call::on_class("BP_FL_GameUserSettingsHelpers_C", "ShouldDoAutoQTE");
    if (autoqte) autoqte.obj_arg("__WorldContext", qte);
    const bool automatic = autoqte && autoqte.invoke() && autoqte.boolean().value_or(false);
    log::write("battle", std::format("QTE window open (validity {:.3f} s real){}",
                                     engine::number_prop(qte, "ValidityDurationRealTime").value_or(-1), automatic ? ", automatic" : ""));
    Qte& q = track_qte(qte);
    q.active = true;
    q.automatic = automatic;
    if (automatic) return;
    audio::play(audio::Cue::QteWindow);
    const double validity = engine::number_prop(qte, "ValidityDurationRealTime").value_or(0);
    if (validity > 0) q.perfect_at = Clock::now() + std::chrono::microseconds(static_cast<int64_t>(validity * 0.75 * 1e6));
}

void frame() {
    const auto now = Clock::now();
    if (now < g_next_poll) return;
    g_next_poll = now + std::chrono::milliseconds(15);
    if (Obj manager = battle::manager()) {
        if (g_aim.world) stop_aim();
        check_attacks(manager);
        check_jump_counter(manager);
        check_qtes();
        battle_aim(manager);
    } else {
        if (!g_attack_bits.empty() || !g_jump_window.empty()) {
            g_attack_bits.clear();
            g_jump_window.clear();
        }
        if (g_aim.aiming && !g_aim.world) stop_aim();
        world_aim();
    }
}

}  // namespace cues

}  // namespace e33::ui
