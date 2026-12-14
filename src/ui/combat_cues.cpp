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
// There is still no cue for when to press parry or dodge: the game shows none.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <string>
#include <unordered_map>
#include <vector>

#include "audio/audio.h"
#include "core/aim.h"
#include "core/strings.h"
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
            audio::play(audio::Cue::Gradient);
            what = "gradient";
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

struct Aim {
    bool aiming = false;
    bool world = false;
    engine::Ref hovered;
    engine::Ref spoken_hover;
    Clock::time_point next_pulse{};
    // World: the shootable actors nearby, refreshed every 2 s while aiming.
    std::vector<engine::Ref> world_targets;
    Clock::time_point targets_at{};
} g_aim;

// Pulses: on target, a steady tick in the middle; otherwise a tone from the target's direction.
void pulse(const View& view, Obj hovered, const std::vector<Obj>& candidates, Obj preferred) {
    const auto now = Clock::now();
    if (now < g_aim.next_pulse) return;
    if (hovered) {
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
        speech::speak(strings::free_aim(format_number(ap)));
    }
    Obj hovered = engine::obj_prop(manager, "CurrentHoveredCharacterFreeAim");
    const engine::Ref hr = engine::ref(hovered);
    if (!(hr == g_aim.hovered)) {
        g_aim.hovered = hr;
        g_aim.next_pulse = {};  // react at once
        if (hovered && !(hr == g_aim.spoken_hover)) {
            g_aim.spoken_hover = hr;
            const std::string name = name_of(hovered);
            if (!name.empty()) speech::speak(name);
        }
    }
    const auto view = camera_view();
    if (!view) return;
    std::vector<Obj> enemies;
    for (Obj e : engine::obj_array_prop(manager, "Enemies")) {
        if (e && engine::number_prop(stats_of(e), "CurrentHP").value_or(0) > 0) enemies.push_back(e);
    }
    // The fighter picked in the review lists (Share + right stick left/right), if it's an enemy.
    Obj preferred = battle::reviewed_fighter();
    if (std::find(enemies.begin(), enemies.end(), preferred) == enemies.end()) preferred = {};
    pulse(*view, hovered, enemies, preferred);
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
            g_aim.world_targets.push_back(engine::ref(a));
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
    const auto view = camera_view();
    if (!view) return;
    std::vector<Obj> targets;
    for (const auto& r : g_aim.world_targets) {
        if (Obj a = engine::resolve(r)) targets.push_back(a);
    }
    pulse(*view, hit, targets, {});
}

Clock::time_point g_next_poll{};

}  // namespace

namespace cues {

void reset() {
    g_attack_bits.clear();
    g_jump_window.clear();
    stop_aim();
}

void on_construct(Obj widget) {
    const bool parried = engine::is_a(widget, "WBP_JRPG_Countered_C");
    if (!parried && !engine::is_a(widget, "WBP_JRPG_Missed_C")) return;
    std::string text = text_of(widget);
    if (text.empty()) text = parried ? "Parried" : "Dodge";  // the game's own words (ST_UI_BattleMenu), if the read fails
    // The popup sits over whoever avoided the hit. Over an enemy, it means your attack missed.
    Obj who = engine::obj_prop(widget, "Actor_Reference");
    Obj manager = battle::manager();
    const auto enemies = engine::obj_array_prop(manager, "Enemies");
    const bool on_enemy = who && std::find(enemies.begin(), enemies.end(), who) != enemies.end();
    log::write("battle", std::format("popup {} over {}{}", text, name_of(who), on_enemy ? " (enemy)" : ""));
    speech::speak(on_enemy ? strings::popup_on(name_of(who), text) : text);
}

void on_qte_window(Obj qte) {
    if (!engine::is_a(qte, "WBP_HUD_QTE_C")) return;
    // With the game's Automatic QTE option on, the game presses for the player: no cue.
    engine::Call autoqte = engine::Call::on_class("BP_FL_GameUserSettingsHelpers_C", "ShouldDoAutoQTE");
    if (autoqte) autoqte.obj_arg("__WorldContext", qte);
    const bool automatic = autoqte && autoqte.invoke() && autoqte.boolean().value_or(false);
    log::write("battle", std::format("QTE window open (validity {:.3f} s real){}",
                                     engine::number_prop(qte, "ValidityDurationRealTime").value_or(-1), automatic ? ", automatic" : ""));
    if (!automatic) audio::play(audio::Cue::QteWindow);
}

void frame() {
    const auto now = Clock::now();
    if (now < g_next_poll) return;
    g_next_poll = now + std::chrono::milliseconds(15);
    if (Obj manager = battle::manager()) {
        if (g_aim.world) stop_aim();
        check_attacks(manager);
        check_jump_counter(manager);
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
