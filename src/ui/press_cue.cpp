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

std::optional<double> time_of(const Playing& p) {
    if (p.clock_start) {
        const auto now = game_time();
        return now ? std::optional(*now - *p.clock_start) : std::nullopt;
    }
    Obj actor = engine::resolve(p.actor);
    return actor ? sequence_time(actor) : std::nullopt;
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
        p.cues.emplace(*a);
        p.met.assign(a->hits.size(), false);
    }
    log::write("presscue", std::format("{} starts, {}, at {:.2f} s", p.name, p.cues ? std::format("{} hits known", p.met.size()) : "not in the table", time));
    g_playing.push_back(std::move(p));
}

void cue_if_due(Playing& p, double time) {
    p.time = time;
    if (!p.cues) return;
    const auto i = p.cues->due(time, g_cfg.press_lead / 1000.0);
    if (!i) return;
    const auto& hit = p.cues->attack().hits[*i];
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
        auto it = std::find_if(g_playing.begin(), g_playing.end(), [&](const Playing& p) { return !p.clock_start && p.actor == r; });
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
    std::erase_if(g_playing, [&](const Playing& p) {
        if (p.clock_start) {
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
