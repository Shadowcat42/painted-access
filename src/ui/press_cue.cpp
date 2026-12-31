// Assist: a sound just before an enemy's hit, in time to press dodge, parry or jump (docs/assists.md,
// "Dodge and parry cue"). The game has no such signal: pressing opens a short window (0.15 s for a
// parry, 0.22 s for a dodge, outside Story), and the hit checks whether it's open when it lands.
//
// Most attacks are a level sequence played by a BP_EpicBattleSequenceActor_C. Its hit times come from
// the game's data (core/attack_cue), and its current time from the sequence player, as the game's own
// GetCurrentBattleSequenceTime reads it. Attacks not in the table stay silent, and are logged.
//
// A few enemies (Volester, Gestral Dragoon) time the hit in their own script instead: an animation
// montage starts, then Delay nodes count down in game time. Those are in the table under the montage,
// and the time is the game's clock since the montage began.
//
// Two more (the Potier's pots, the Braseleur's trail along the ground) use a Blueprint timeline, a
// component of the enemy whose event keys call the hit. It's in the table under its own name, and the
// time is its playback position, so a shot that starts partway through (a pot shot off) is right too.
//
// The log is how the table gets checked: each hit that lands, is dodged or is parried is logged with
// the attack's time and the nearest hit expected. The popups for those appear in the same frame as
// the hit (log of 2026-12-19). A parry that can be countered has no popup, so parries are read from
// SuccessfulParryFeedback, where the game keeps who parried for 0.1 s (AC_jRPG_BattleManager).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <vector>

#include "audio/audio.h"
#include "core/attack_cue.h"
#include "log.h"
#include "ui/modules.h"

namespace e33::ui::press_cue {

namespace {

using Clock = std::chrono::steady_clock;

struct Playing {
    engine::Ref actor, source;
    std::string name;
    std::optional<double> clock_start;  // a script-timed attack: the game time it began
    bool timeline = false;              // `actor` is a Blueprint timeline component of the enemy
    Clock::time_point stopped{};        // when that timeline was first seen stopped
    std::vector<core::TimedHit> repeated;  // Simon with his following swords: the hits `cues` runs on
    std::optional<core::HitCues> cues;  // empty: not in the table
    std::vector<bool> met;              // per hit: something landed or was avoided near it
    double time = 0;
    Clock::time_point cued_at{};
};

core::AssistConfig g_cfg;
std::vector<Playing> g_playing;
std::vector<engine::Ref> g_parried;  // who the game's record of parries named last frame

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

std::optional<double> sequence_time(Obj actor) {
    Obj player = engine::call_obj(engine::obj_prop(actor, "LevelSequenceActor"), "GetSequencePlayer");
    if (!player) return std::nullopt;
    engine::Call c(player, "GetCurrentTime");
    if (!c || !c.invoke()) return std::nullopt;
    const auto out = c.struct_out("ReturnValue");
    const auto time = engine::struct_field(out, "Time");
    const auto rate = engine::struct_field(out, "Rate");
    const auto frame = engine::int_field(engine::struct_field(time, "FrameNumber"), "Value");
    const auto num = engine::int_field(rate, "Numerator"), den = engine::int_field(rate, "Denominator");
    if (!frame || !num || !den || *num <= 0 || *den <= 0) return std::nullopt;
    return (*frame + engine::number_field(time, "SubFrame").value_or(0)) * *den / *num;
}

// The game's clock, which Delay nodes run on: it follows pauses and slow motion.
std::optional<double> game_time() {
    auto c = engine::Call::on_class("GameplayStatics", "GetTimeSeconds");
    c.obj_arg("WorldContextObject", engine::world());
    return c.invoke() ? c.number() : std::nullopt;
}

std::optional<double> timeline_time(Obj timeline) {
    engine::Call c(timeline, "GetPlaybackPosition");
    return c && c.invoke() ? c.number() : std::nullopt;
}

bool timeline_playing(Obj timeline) {
    engine::Call c(timeline, "IsPlaying");
    return c && c.invoke() && c.boolean().value_or(false);
}

std::optional<double> time_of(const Playing& p) {
    if (p.clock_start) {
        const auto now = game_time();
        return now ? std::optional(*now - *p.clock_start) : std::nullopt;
    }
    Obj actor = engine::resolve(p.actor);
    if (!actor) return std::nullopt;
    return p.timeline ? timeline_time(actor) : sequence_time(actor);
}

constexpr const char* kKinds[] = {"dodge or parry", "jump", "gradient"};

void play_for(core::HitKind kind) {
    switch (kind) {
        case core::HitKind::Jump: audio::play(audio::Cue::DefendJump); break;
        case core::HitKind::Gradient: audio::play(audio::Cue::Gradient); break;
        default: audio::play(audio::Cue::Defend); break;
    }
}

void finished(const Playing& p) {
    if (!p.cues) return;
    const auto hits = p.cues->attack().hits;
    for (size_t i = 0; i < hits.size(); ++i) {
        if (!p.met[i]) {
            log::write("presscue", std::format("{}: expected hit at {:.2f} s, nothing seen (attack ended at {:.2f} s)", p.name, hits[i].time, p.time));
        }
    }
}

void start(Playing p, double time) {
    // Enemies sharing a sequence can hit at different times: an enemy's own entry comes first.
    const std::string own = std::format("{} {}", p.name, engine::class_name(engine::resolve(p.source)));
    const core::Attack* a = core::find_attack(own);
    if (!a) a = core::find_attack(p.name);
    if (a) {
        core::Attack attack = *a;
        if (a->name.starts_with("SEQ_Simon_")) {
            Obj simon = engine::resolve(p.source);
            const int phase = engine::int_prop(simon, "CurrentPhase").value_or(0);
            p.repeated = core::with_following_swords(*a, phase);
            if (!p.repeated.empty()) attack.hits = p.repeated;
            log::write("presscue", std::format("Simon in phase {}: {} hits from his following swords", phase, attack.hits.size() - a->hits.size()));
        }
        p.cues.emplace(attack);
        p.met.assign(attack.hits.size(), false);
    }
    log::write("presscue", std::format("{} starts, {}, at {:.2f} s", p.name, p.cues ? std::format("{} hits known", p.met.size()) : "not in the table", time));
    g_playing.push_back(std::move(p));
}

// The Divergent Star picks at random, as each attack brings his swords out, which of them strike
// (CreateRandomSwordsUsage); a sword left out still takes up its 0.4 s.
bool sword_strikes(Obj simon, uint8_t sword) {
    if (!engine::bool_prop(simon, "UseRandomSwords").value_or(false)) return true;
    const auto used = engine::bool_array_prop(simon, "RandomSwordsUsageArray");
    return sword > used.size() || used[sword - 1];
}

void cue_if_due(Playing& p, double time) {
    p.time = time;
    if (!p.cues) return;
    const auto i = p.cues->due(time, g_cfg.press_lead / 1000.0);
    if (!i) return;
    const auto& hit = p.cues->attack().hits[*i];
    if (!hit.needs.empty() && !engine::bool_prop(engine::resolve(p.source), hit.needs).value_or(true)) {
        p.met[*i] = true;  // nothing is coming: its pot was shot off
        log::write("presscue", std::format("no hit at {:.3f} s of {}: {} is off", hit.time, p.name, hit.needs));
        return;
    }
    if (hit.sword && !sword_strikes(engine::resolve(p.source), hit.sword)) {
        p.met[*i] = true;
        log::write("presscue", std::format("no hit at {:.3f} s of {}: sword {} isn't used", hit.time, p.name, hit.sword));
        return;
    }
    play_for(hit.kind);
    p.cued_at = Clock::now();
    log::write("presscue", std::format("cue ({}) at {:.3f} s for the hit at {:.3f} s of {}", kKinds[static_cast<size_t>(hit.kind)], time, hit.time, p.name));
}

// Script-timed attacks: an enemy's current montage, if the table has it. The montage may end before
// its hit, so once seen the attack runs on the game's clock until its last hit has passed.
void scripted_frame(const std::vector<Obj>& enemies) {
    const auto now = game_time();
    if (!now) return;
    for (Obj enemy : enemies) {
        Obj anim = engine::call_obj(engine::obj_prop(enemy, "Mesh"), "GetAnimInstance");
        Obj montage = anim ? engine::call_obj(anim, "GetCurrentActiveMontage") : Obj{};
        if (!montage) continue;
        std::string name = engine::name(montage);
        if (!core::find_attack(name)) continue;
        engine::Call at(anim, "Montage_GetPosition");
        at.obj_arg("Montage", montage);
        if (!at.invoke()) continue;
        const double began = *now - at.number().value_or(0);  // these play at normal speed
        const auto r = engine::ref(enemy);
        const bool known = std::any_of(g_playing.begin(), g_playing.end(), [&](const Playing& p) {
            return p.clock_start && p.source == r && p.name == name && std::abs(*p.clock_start - began) < 0.5;
        });
        if (known) continue;
        Playing p;
        p.actor = p.source = r;
        p.name = std::move(name);
        p.clock_start = began;
        start(std::move(p), *now - began);
    }
    for (Playing& p : g_playing) {
        if (p.clock_start) cue_if_due(p, *now - *p.clock_start);
    }
}

// Attacks timed by a Blueprint timeline of the enemy's. The same timeline can run again soon after.
void timeline_frame(const std::vector<Obj>& enemies) {
    for (Obj enemy : enemies) {
        for (std::string_view name : core::timeline_attacks()) {
            Obj timeline = engine::obj_prop(enemy, name);
            if (!timeline) continue;
            const auto r = engine::ref(timeline);
            const auto it = std::find_if(g_playing.begin(), g_playing.end(), [&](const Playing& p) { return p.timeline && p.actor == r; });
            if (!timeline_playing(timeline)) {
                if (it != g_playing.end() && it->stopped == Clock::time_point{}) it->stopped = Clock::now();
                continue;
            }
            const auto time = timeline_time(timeline);
            if (!time) continue;
            if (it != g_playing.end() && it->stopped == Clock::time_point{} && *time >= it->time) {
                cue_if_due(*it, *time);
                continue;
            }
            if (it != g_playing.end()) {
                finished(*it);
                g_playing.erase(it);
            }
            Playing p;
            p.actor = r;
            p.source = engine::ref(enemy);
            p.name = std::string(name);
            p.timeline = true;
            start(std::move(p), *time);
            cue_if_due(g_playing.back(), *time);
        }
    }
}

void parries(Obj manager) {
    std::vector<engine::Ref> now;
    for (Obj hero : engine::obj_array_prop(engine::obj_prop(manager, "SuccessfulParryFeedback"), "Heroes")) {
        const auto r = engine::ref(hero);
        if (std::find(g_parried.begin(), g_parried.end(), r) == g_parried.end()) on_outcome(hero, "parry");
        now.push_back(r);
    }
    g_parried = std::move(now);
}

}  // namespace

void set_config(const core::Config& config) {
    g_cfg = config.assists;
    if (!g_cfg.press_cue) g_playing.clear();
}

void reset() {
    g_playing.clear();
    g_parried.clear();
}

void frame() {
    if (!g_cfg.press_cue) return;
    Obj manager = battle::manager();
    if (!manager) {
        g_playing.clear();
        return;
    }
    parries(manager);
    const auto enemies = engine::obj_array_prop(manager, "Enemies");
    std::vector<engine::Ref> here;
    for (Obj actor : engine::actors_of_class(engine::world(), "BP_EpicBattleSequenceActor_C")) {
        if (engine::bool_prop(actor, "IsFinished").value_or(true)) continue;
        Obj source = engine::obj_prop(actor, "SourceCharacter");
        if (!source || std::find(enemies.begin(), enemies.end(), source) == enemies.end()) continue;
        const auto time = sequence_time(actor);
        if (!time) continue;
        const auto r = engine::ref(actor);
        here.push_back(r);
        auto it = std::find_if(g_playing.begin(), g_playing.end(), [&](const Playing& p) { return !p.clock_start && !p.timeline && p.actor == r; });
        if (it == g_playing.end()) {
            Playing p;
            p.actor = r;
            p.source = engine::ref(source);
            p.name = engine::name(engine::obj_prop(actor, "LevelSequence"));
            start(std::move(p), *time);
            it = g_playing.end() - 1;
        }
        cue_if_due(*it, *time);
    }
    scripted_frame(enemies);
    timeline_frame(enemies);
    std::erase_if(g_playing, [&](const Playing& p) {
        if (p.timeline) {
            // Its last hit can be seen just after it stops.
            if (engine::resolve(p.actor) && (p.stopped == Clock::time_point{} || ms_since(p.stopped) < 300)) return false;
        } else if (p.clock_start) {
            if (p.time < p.cues->attack().hits.back().time + 1.0) return false;
        } else if (std::find(here.begin(), here.end(), p.actor) != here.end()) {
            return false;
        }
        finished(p);
        return true;
    });
}

bool gradient_ahead(Obj enemy) {
    if (!g_cfg.press_cue || !enemy) return false;
    const auto r = engine::ref(enemy);
    return std::any_of(g_playing.begin(), g_playing.end(), [&](const Playing& p) { return p.source == r && p.cues && p.cues->gradient_ahead(); });
}

// The game announces an attack that must be jumped with a flare on the enemy (BP_FX_JumpFlare) and a
// sound of its own, hard to hear (user, 2026-12-28), usually 0.7 to 1.3 s before the hit. With the
// assist on, the jump sound marks the moment to press instead. Some sequences spawn two flares at once.
void on_jump_flare() {
    if (!battle::manager()) return;
    static Clock::time_point last{};
    const bool twin = last != Clock::time_point{} && ms_since(last) < 200;
    if (twin) return;
    last = Clock::now();
    if (!g_cfg.press_cue) audio::play(audio::Cue::DefendJump);
    log::write("battle", std::format("jump flare{}", g_cfg.press_cue ? " (the dodge and parry cue is on)" : ": cue"));
}

void on_outcome(Obj who, std::string_view what) {
    if (!g_cfg.press_cue || g_playing.empty()) return;
    const auto party = engine::obj_array_prop(battle::manager(), "PlayerCharacters");
    if (!who || std::find(party.begin(), party.end(), who) == party.end()) return;
    for (Playing& p : g_playing) {
        const double time = time_of(p).value_or(p.time);
        std::string line = std::format("{} at {:.3f} s of {}", what, time, p.name);
        if (p.cues) {
            const auto hits = p.cues->attack().hits;
            size_t best = 0;
            for (size_t i = 1; i < hits.size(); ++i) {
                if (std::abs(hits[i].time - time) < std::abs(hits[best].time - time)) best = i;
            }
            const double off = (time - hits[best].time) * 1000;
            if (std::abs(off) < 250) p.met[best] = true;
            line += std::format("; expected {:.3f} s ({:+.0f} ms)", hits[best].time, off);
            if (p.cued_at != Clock::time_point{}) line += std::format("; last cue {:.0f} ms before", ms_since(p.cued_at));
        }
        log::write("presscue", line);
    }
}

}  // namespace e33::ui::press_cue
