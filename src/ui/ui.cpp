#include <chrono>
#include "ui/ui.h"

#include <format>
#include <map>
#include <set>
#include <string>

#include "core/strings.h"
#include "input/input.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"

namespace e33::ui {

namespace {

enum Event : int {
    kFocusReceived = 1,  // CommonButtonBase::BP_OnFocusReceived
    kActivated = 2,      // CommonActivatableWidget::BP_OnActivated: a screen or dialog opened
    kDeactivated = 3,    // CommonActivatableWidget::BP_OnDeactivated
    kBattleManager = 4,  // AC_jRPG_BattleManager_C, as a battle loads and at each turn
};

// Diagnostic: log every Enhanced Input mapping context (each binding: key -> action), so we
// know which keys and controller buttons the game leaves free for the mod. Each context is
// logged once; it runs when the title screen or pause menu opens, when the game has loaded them.
std::set<std::string> g_dumped_contexts;

void dump_input_mappings() {
    for (Obj imc : engine::find_objects_of_class("InputMappingContext")) {
        const std::string ctx = engine::name(imc);
        if (!g_dumped_contexts.insert(ctx).second) continue;
        std::map<std::string, std::string> by_key;  // key -> actions, sorted for reading
        for (const auto& m : engine::struct_array_prop(imc, "Mappings")) {
            const std::string key = engine::name_field(engine::struct_field(m, "Key"), "KeyName").value_or("?");
            std::string& actions = by_key[key];
            if (!actions.empty()) actions += ", ";
            actions += engine::name(engine::obj_field(m, "Action"));
        }
        log::write("input", std::format("context {} ({} keys)", ctx, by_key.size()));
        for (const auto& [key, actions] : by_key) log::write("input", std::format("  {} -> {}", key, actions));
    }
}

void on_event(Obj self, int event_id) {
    switch (event_id) {
        case kFocusReceived:
            focus::on_focus_received(self);
            break;
        case kActivated:
            log::write("screen", std::format("activated {} [{}]", engine::name(self), engine::class_name(self)));
            if (engine::is_a(self, "WBP_MM_TitleScreen_C")) {
                dump_input_mappings();
            }  // diagnostics; walks every object, so once at the title only
            nav::on_screen_activated(self);
            focus::on_activated(self);
            screens::on_activated(self);
            battle::on_activated(self);
            break;
        case kDeactivated:
            screens::on_deactivated(self);
            break;
        case kBattleManager:
            battle::on_manager_event(self);
            break;
        default:
            break;
    }
}

core::Config g_config;

// Every binding, spoken: "Hold Share, then: R1, next item; ...". Keyboard keys follow, then the
// battle commands, which share buttons with the world ones.
void speak_help() {
    std::string chords, keys, battle;
    auto append = [](std::string& list, const std::string& item) {
        if (!list.empty()) list += "; ";
        list += item;
    };
    for (size_t i = 0; i < core::kCommandCount; ++i) {
        const auto name = strings::command_names[i];
        if (core::context_of(static_cast<core::Command>(i)) == core::CommandContext::Battle) {
            std::string inputs;
            if (g_config.pad[i]) inputs = std::string(g_config.button_name(*g_config.pad[i]));
            if (g_config.keys[i]) inputs += (inputs.empty() ? "" : " or ") + core::key_spoken_name(g_config.keys[i]);
            if (!inputs.empty()) append(battle, strings::binding(inputs, name));
            continue;
        }
        if (g_config.pad[i]) append(chords, strings::binding(g_config.button_name(*g_config.pad[i]), name));
        if (g_config.keys[i]) append(keys, strings::binding(core::key_spoken_name(g_config.keys[i]), name));
    }
    std::string text = strings::help_controller(g_config.button_name(g_config.mod_button), chords);
    if (!keys.empty()) text += " " + strings::help_keyboard(keys);
    if (!battle.empty()) text += " " + strings::help_battle(battle);
    speech::speak(text, true);
}

// A shared input queues one command per context; keep the one that applies now.
bool applies_now(core::Command c) {
    switch (core::context_of(c)) {
        case core::CommandContext::World: return !battle::active();
        case core::CommandContext::Battle: return battle::active();
        default: return true;
    }
}

void run_commands() {
    for (core::Command c : input::take_commands()) {
        if (!applies_now(c)) continue;
        log::write("input", std::format("command {}", core::command_id(c)));
        switch (c) {
            case core::Command::Help:
                speak_help();
                break;
            case core::Command::ResetSpeech:
                speech::reset();
                speech::speak(strings::speech_reset, true);
                break;
            case core::Command::Timeline:
                battle::speak_timeline();
                break;
            case core::Command::NextFighter:
            case core::Command::PreviousFighter:
            case core::Command::NextLine:
            case core::Command::PreviousLine:
                battle::on_review(c);
                break;
            default:
                nav::on_command(c);
                break;
        }
    }
}

// Each module timed: one over 4 ms is logged by name, to find what stalls the frame.
template <class Fn>
void timed(const char* what, Fn&& fn) {
    const auto t0 = std::chrono::steady_clock::now();
    fn();
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    if (us >= 4000) log::write("perf", std::format("{}: {:.1f} ms", what, us / 1000.0));
}

// Which device the game is showing prompts for: its input manager (BP_InputManager_C on the
// player controller) keeps CurrentInputType. The enum's values are unnamed in the game
// (NewEnumerator0..2), so for now this only logs changes, to learn which number is which.
void log_input_type() {
    static int last = -1;
    Obj gi = engine::obj_prop(engine::world(), "OwningGameInstance");
    const auto locals = engine::obj_array_prop(gi, "LocalPlayers");
    if (locals.empty()) return;
    Obj manager = engine::obj_prop(engine::obj_prop(locals[0], "PlayerController"), "BP_InputManager");
    const auto type = engine::byte_prop(manager, "CurrentInputType");
    if (!type || *type == last) return;
    last = *type;
    log::write("input", std::format("game input type -> {} (auto switch {})", *type,
                                    engine::bool_prop(manager, "AutoSwitchInputType").value_or(false)));
}

// Commands run about every frame (5 ms), so a mod button press is acted on at once; the readers poll every
// 100 ms, which is plenty for them and keeps the per-frame cost down.
void on_tick() {
    timed("commands", [] { run_commands(); });
    static auto last = std::chrono::steady_clock::time_point{};
    const auto now = std::chrono::steady_clock::now();
    if (now - last < std::chrono::milliseconds(100)) return;
    last = now;
    timed("input type", [] { log_input_type(); });
    timed("nav", [] { nav::tick(); });
    timed("focus", [] { focus::tick(); });
    timed("screens", [] { screens::tick(); });
    timed("battle", [] { battle::tick(); });
}

void on_fault() {
    input::set_walk_stick(false);  // never leave the stick held if the mod stops
    speech::speak(strings::engine_fault, true);
}

}  // namespace

void register_with_engine(const core::Config& config) {
    g_config = config;
    bindings::set_config(config);
    battle::set_config(config);
    engine::watch_function("BP_OnFocusReceived", kFocusReceived);
    engine::watch_function("BP_OnActivated", kActivated);
    engine::watch_function("BP_OnDeactivated", kDeactivated);
    // The battle manager announces itself: these run on it as each battle loads and at every turn,
    // so it never has to be searched for (a search walks every object in the game).
    for (const char* f : {"OnBattleDependenciesFullyLoaded", "ProcessNextCharacterBattleStartEvent", "ProcessNextTurnStartListener"}) {
        engine::watch_function(f, kBattleManager);
    }
    // Not BP_OnHovered: it fires for whatever the mouse pointer rests on, which doubled every line.
    engine::set_event_handler(on_event);
    engine::set_tick_handler(on_tick, 5);  // ~every frame (the hook fires many times per frame); see on_tick
    engine::set_fault_handler(on_fault);
}

}  // namespace e33::ui
