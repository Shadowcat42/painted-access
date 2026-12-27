// Gestral Beach volleyball: the balls by ear, the rafts' health and the countdown. Read from the game's scripts
// (docs/minigames.md, Volleyball); not tried in play yet, so what a play test needs is logged as [volley].
//
// The game starts with BP_GPE_VolleyBallManager_C putting its countdown widget on screen and ends when it takes it
// away (ResetGameState). In between, BP_GPE_BeachVolley_Sakapatate_C.ShootProjectile runs on a timer, once a ball.
// Outside a game nothing here runs but two class checks on those events.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include "audio/audio.h"
#include "core/nav_math.h"
#include "core/strings.h"
#include "core/volley.h"
#include "log.h"
#include "ui/modules.h"

namespace e33::ui::volley {

namespace {

using engine::Vec3;

constexpr std::string_view kManager = "BP_GPE_VolleyBallManager_C";
constexpr std::string_view kShooter = "BP_GPE_BeachVolley_Sakapatate_C";
constexpr std::string_view kBall = "BP_GPE_BeachVolley_CanonBall_C";
constexpr std::string_view kTimer = "WBP_GestralRace_Timer_C";  // the race's too
constexpr uint64_t kReadMs = 50;       // the rafts and the countdown
constexpr uint64_t kLookMs = 200;      // for balls, should a shot not reach us as an event
constexpr double kAimAssist = 45;      // degrees, as the strike ping's

core::Config g_cfg;

uint64_t now_ms() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

struct Ball {
    engine::Ref ref, timeline;
    std::array<Vec3, 2> at{};  // where it'll be at core::kContactAt
    std::string lane;          // for the log
    bool fire = false, back = false, pinged = false;
    double t = 0;
    core::Beside last;  // at kContactAt[1], from the player
    core::BallSounds sounds;
};

struct Raft {
    engine::Ref ref;
    std::optional<int> health;
};

struct Game {
    engine::Ref manager, timer, shooter;
    Raft mine, theirs;
    std::vector<Ball> balls;
    int countdown = -1;
    uint64_t shot = 0;  // when the last one was: its ball is looked for at once
    bool striking = false;
    engine::Ref turn_to;  // strike ping on: the ball the strike is turned to
    uint64_t read = 0, looked = 0;
};
std::optional<Game> g;

std::optional<Vec3> location(Obj a) {
    engine::Call c(a, "K2_GetActorLocation");
    if (c && c.invoke()) return c.vec();
    return std::nullopt;
}

// The camera is fixed and looks at the enemy's raft, but the controller may face elsewhere: the rendered view's yaw.
std::optional<double> camera_yaw() {
    Obj cm = engine::obj_prop(engine::player_controller(), "PlayerCameraManager");
    const auto pov = engine::struct_field(engine::struct_prop(cm, "CameraCachePrivate"), "POV");
    return engine::number_field(engine::struct_field(pov, "Rotation"), "Yaw");
}

core::StrikeReach reach_of(Obj pawn) {
    const auto half = engine::struct_prop(pawn, "DashAttackHitBoxHalf Size");
    return core::strike_reach(engine::number_prop(pawn, "DashAtkHitBoxSize").value_or(250), engine::number_field(half, "X").value_or(60),
                              engine::number_field(half, "Y").value_or(60));
}

std::array<core::Beside, 2> from_player(const Ball& b, const Vec3& me, double yaw) {
    std::array<core::Beside, 2> r;
    for (size_t i = 0; i < r.size(); ++i) r[i] = core::beside(b.at[i].x - me.x, b.at[i].y - me.y, yaw);
    return r;
}

void log_ball(const Ball& b, std::string_view what) {
    log::write("volley", std::format("{} ball {} at {:.2f}: {:+.0f} cm to the side, {:.0f} ahead", b.lane, what, b.t, b.last.side, b.last.ahead));
}

// The game this shooter belongs to, or the one the manager is set to.
void start(Obj manager, Obj shooter) {
    if (!manager) return;
    if (!shooter) {
        constexpr std::string_view kModes[] = {"Struct_EasyMode", "Struct_MediumMode", "Struct_HardMode"};
        const int mode = std::clamp(engine::int_prop(manager, "GameDifficulty").value_or(0), 0, 2);
        shooter = engine::obj_field(engine::struct_prop(manager, kModes[mode]), "Shooter");
    }
    g.emplace();
    g->manager = engine::ref(manager);
    g->timer = engine::ref(engine::obj_prop(manager, "TimerWidget"));
    g->shooter = engine::ref(shooter);
    g->mine.ref = engine::ref(engine::obj_prop(shooter, "PlayerRaftReference_Hard"));
    g->theirs.ref = engine::ref(engine::obj_prop(shooter, "EnemyRaftReference_Hard"));
    for (Raft* r : {&g->mine, &g->theirs}) r->health = engine::int_prop(engine::resolve(r->ref), "CurrentHealthPoints");
    log::write("volley", std::format("game on, difficulty {}: raft {}, enemy {}, balls every {:.1f} to {:.1f} s", engine::int_prop(manager, "GameDifficulty").value_or(-1),
                                     g->mine.health.value_or(-1), g->theirs.health.value_or(-1),
                                     engine::number_prop(shooter, "ShootingSpeed_Min").value_or(-1), engine::number_prop(shooter, "ShootingSpeed_Max").value_or(-1)));
    if (g->mine.health && g->theirs.health) speech::speak(strings::volley_start(*g->mine.health, *g->theirs.health), speech::Kind::Event);
}

Obj manager_now() {
    const auto all = engine::actors_of_class(engine::player_pawn(), kManager);
    return all.empty() ? Obj{} : all.front();
}

// Lamps on each raft show its health.
void read_raft(Raft& r, bool mine) {
    const auto h = engine::int_prop(engine::resolve(r.ref), "CurrentHealthPoints");
    if (!h || h == r.health) return;
    const bool said = r.health && *r.health > 0;
    r.health = h;
    log::write("volley", std::format("{} raft at {}", mine ? "player's" : "enemy's", *h));
    if (said) speech::speak(strings::volley_raft(mine, *h), speech::Kind::Event);
}

// "3", "2", "1", "Go!", as shown.
void read_countdown() {
    Obj w = engine::resolve(g->timer);
    const int n = engine::int_prop(w, "CurrentCountdownValue").value_or(-1);
    if (!w || n == g->countdown) return;
    const bool first = g->countdown < 0;
    g->countdown = n;
    if (first && n == 0) return;  // made, not started
    const std::string text = text_of_prop(w, "CountdownText");
    if (!text.empty()) speech::speak(text, speech::Kind::Event);
}

void add_ball(Obj actor) {
    Ball b;
    b.ref = engine::ref(actor);
    b.timeline = engine::ref(engine::obj_prop(actor, "Timeline_Movement"));
    b.fire = engine::bool_prop(actor, "IsFireBall").value_or(false);
    Obj path = engine::obj_prop(actor, "SplineRef");
    Obj spline = engine::obj_prop(path, "Spline");
    constexpr std::string_view kLanes[] = {"unknown", "middle", "left", "right"};
    b.lane = kLanes[std::min<size_t>(engine::byte_prop(path, "RaffHitLocation").value_or(0), 3)];
    engine::Call length(spline, "GetSplineLength");
    bool ok = length && length.invoke();
    for (size_t i = 0; ok && i < b.at.size(); ++i) {
        engine::Call at(spline, "GetLocationAtDistanceAlongSpline");
        ok = static_cast<bool>(at);
        if (!ok) break;
        at.number_arg("Distance", length.number().value_or(0) * core::ball_progress(core::kContactAt[i])).number_arg("CoordinateSpace", 1);  // World
        const auto v = at.invoke() ? at.vec() : std::nullopt;
        ok = v.has_value();
        if (v) b.at[i] = *v;
    }
    if (!ok || !engine::resolve(b.timeline)) {
        log::write("volley", std::format("{} ball: its path or its clock can't be read", b.lane));
        b.back = true;  // no sounds
    } else {
        log::write("volley", std::format("{}{} ball launched, to {:.0f} {:.0f} {:.0f}", b.lane, b.fire ? " fire" : "", b.at[1].x, b.at[1].y, b.at[1].z));
    }
    g->balls.push_back(std::move(b));
}

void look_for_balls() {
    const auto actors = engine::actors_of_class(engine::player_pawn(), kBall);
    std::erase_if(g->balls, [&](const Ball& b) {
        if (std::any_of(actors.begin(), actors.end(), [&](Obj a) { return engine::ref(a) == b.ref; })) return false;
        if (!b.back) log_ball(b, "landed or was cleared");
        return true;
    });
    for (Obj a : actors) {
        const auto r = engine::ref(a);
        if (std::any_of(g->balls.begin(), g->balls.end(), [&](const Ball& b) { return b.ref == r; })) continue;
        add_ball(a);
        g->shot = 0;
    }
}

// Which way the player strikes: the stick, or the camera with the stick at rest, as the game noted them.
std::optional<double> aimed_yaw(Obj pawn) {
    for (const char* prop : {"DashAtkInputVector", "DashAtkCamForwardVector"}) {
        const auto v = engine::vector_field(engine::struct_prop(pawn, prop));
        if (v && std::hypot(v->x, v->y) > 1e-3) return std::atan2(v->y, v->x) * 180.0 / std::numbers::pi;
    }
    return std::nullopt;
}

// The strike is logged with the balls in flight, and with the strike ping on turned to the first it can meet.
void strike(Obj pawn, const Vec3& me, double yaw) {
    const bool on = engine::bool_prop(pawn, "IsInExplorationAttack").value_or(false);
    if (on && !g->striking) {
        g->turn_to = {};
        std::string line;
        const auto aimed = aimed_yaw(pawn);
        for (const Ball& b : g->balls) {
            if (b.back) continue;
            line += std::format("{}{} at {:.2f}, {:+.0f} cm to the side, {:.0f} ahead", line.empty() ? "" : "; ", b.lane, b.t, b.last.side, b.last.ahead);
            if (!g_cfg.assists.strike_ping || engine::resolve(g->turn_to) || !aimed) continue;
            if (b.t < core::kBallInReach - core::kStrikeTo || !core::can_reach(from_player(b, me, yaw), reach_of(pawn))) continue;
            if (std::abs(core::relative_bearing(b.at[1].x - me.x, b.at[1].y - me.y, *aimed)) <= kAimAssist) g->turn_to = b.ref;
        }
        log::write("volley", std::format("strike, aimed {:.0f} degrees off the camera: {}", aimed ? std::remainder(*aimed - yaw, 360.0) : 0.0, line.empty() ? "no ball" : line));
    }
    g->striking = on;
    if (!on || !g_cfg.assists.strike_ping) return;
    const auto b = std::find_if(g->balls.begin(), g->balls.end(), [&](const Ball& x) { return x.ref == g->turn_to && !x.back; });
    if (b == g->balls.end()) return;
    engine::Call turn(pawn, "K2_SetActorRotation");
    turn.rot_arg("NewRotation", 0, std::atan2(b->at[1].y - me.y, b->at[1].x - me.x) * 180.0 / std::numbers::pi, 0);
    turn.invoke();
}

bool may_sound() {
    const auto body = route::body();
    return body && route::quiet_reason(*body).empty();
}

void ball_frame(Ball& b, Obj pawn, const Vec3& me, double yaw) {
    if (b.back) return;
    Obj actor = engine::resolve(b.ref);
    engine::Call clock(engine::resolve(b.timeline), "GetPlaybackPosition");
    if (!actor || !clock || !clock.invoke()) return;
    b.t = clock.number().value_or(b.t);
    const auto at = from_player(b, me, yaw);
    b.last = at[1];
    if (engine::bool_prop(actor, "IsBeingSentBack").value_or(false)) {
        b.back = true;
        log_ball(b, "sent back");
        return;
    }
    if (const auto s = b.sounds.update(b.t); s && may_sound()) {
        const float pan = core::lane_pan(at[1].side);
        if (s->beat < 0) {
            audio::play(engine::bool_prop(actor, "IsFireBall").value_or(b.fire) ? audio::Cue::FireBall : audio::Cue::Ball, pan);
        } else {
            audio::play(core::in_its_way(at, reach_of(pawn)) ? audio::Cue::BallHere : audio::Cue::BallBeat, pan, s->pitch, s->gain);
        }
    }
    if (g_cfg.assists.strike_ping && !b.pinged && core::press_time(b.t)) {
        b.pinged = true;
        if (core::can_reach(at, reach_of(pawn)) && may_sound()) audio::play(audio::Cue::Strike, core::lane_pan(at[1].side));
    }
}

}  // namespace

void set_config(const core::Config& c) { g_cfg = c; }

void on_construct(Obj widget) {
    if (!engine::is_a(widget, kTimer)) return;
    Obj m = manager_now();
    if (m && engine::obj_prop(m, "TimerWidget") == widget) start(m, {});
}

void on_shot(Obj shooter) {
    if (!engine::is_a(shooter, kShooter)) return;
    if (!g) start(manager_now(), shooter);
    if (g) g->shot = now_ms();
}

void frame() {
    if (!g) return;
    const uint64_t now = now_ms();
    if (now - g->read >= kReadMs) {
        g->read = now;
        // Taken away at the end; gone with the level.
        Obj m = engine::resolve(g->manager);
        if (!m || !engine::obj_prop(m, "TimerWidget")) {
            log::write("volley", std::format("game off, result {}", engine::byte_prop(m, "GameResult").value_or(0)));
            g.reset();
            return;
        }
        read_countdown();
        read_raft(g->theirs, false);
        read_raft(g->mine, true);
    }
    if (now - g->looked >= kLookMs || (g->shot && now - g->shot < 500)) {
        g->looked = now;
        look_for_balls();
    }
    Obj pawn = engine::player_pawn();
    if (!pawn) return;
    const auto me = location(pawn);
    const auto yaw = camera_yaw();
    if (!me || !yaw) return;
    for (Ball& b : g->balls) ball_frame(b, pawn, *me, *yaw);
    strike(pawn, *me, *yaw);
}

}  // namespace e33::ui::volley
