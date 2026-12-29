// What autowalk does to the character: walk, run, jump, interact.
//
// With a controller the input layer puts it on the player's pad (its left stick and buttons), as ever.
// Without one the game never asks for a pad, so nothing put there arrives (2026-12-29, the first play
// on keyboard: autowalk said "Walking to" and stood still). Then:
// - the stick, jump and run go to the game's own actions, through the input system's continuous
//   injection: started, updated and stopped, it holds on every game frame in between. (Its one-frame kind would
//   flicker: the mod's tick comes about every 16 ms, the game's frames can be shorter.) The game goes on
//   showing keyboard prompts;
// - interact is a press of the player's own key: the prompt (WBP_ExplorationPrompt) is a CommonUI button,
//   which listens for the key and not for the action.
#include <windows.h>

#include <array>
#include <format>
#include <optional>
#include <string>

#include "input/input.h"
#include "log.h"
#include "ui/modules.h"
#include "ui/widgets.h"

namespace e33::ui::drive {

namespace {

using bindings::Deed;

// The actions the left stick moves, on foot and on the world map, and on a climbing wall. Only those in
// a context that's on now are fed.
struct Feed {
    const char* action;
    engine::Ref on;    // the action being fed now
    double value = 0;
};
std::array<Feed, 4> g_stick = {{{"RightMovementAction"}, {"ForwardMovementAction"}, {"IA_CustomMovement_RightMovementAction"}, {"IA_CustomMovement_ForwardMovementAction"}}};
std::array<Feed, 2> g_deeds = {{{"JumpAction"}, {"SprintAction"}}};  // in Deed's order
std::array<uint64_t, 2> g_until{};                                     // UINT64_MAX while held
std::optional<core::Button> g_held;                                    // run, on the controller

engine::Call input_call(std::string_view function) {
    return engine::Call::on_interface(bindings::input_subsystem(), "EnhancedInputSubsystemInterface", function);
}

void stop(Feed& f) {
    if (!f.on.p) return;
    Obj action = engine::resolve(f.on);
    f.on = {};
    f.value = 0;
    if (!action) return;
    engine::Call c = input_call("StopContinuousInputInjectionForAction");
    if (!c || !c.obj_arg("Action", action).invoke()) log::error("drive: could not stop {}", f.action);
}

void feed(Feed& f, double value) {
    Obj action = value == 0 ? Obj{} : bindings::live_action(f.action);
    if (!action) return stop(f);
    const bool fresh = !(engine::ref(action) == f.on);
    if (!fresh && f.value == value) return;
    if (fresh) stop(f);
    // The action's own kind of value (yes or no, or an axis), as its keys give it.
    engine::Call make = engine::Call::on_class("EnhancedInputLibrary", "MakeInputActionValueOfType");
    if (make) make.number_arg("X", value).number_arg("Y", 0).number_arg("Z", 0).number_arg("ValueType", engine::byte_prop(action, "ValueType").value_or(0));
    const bool made = make && make.invoke();
    engine::Call c = input_call(fresh ? "StartContinuousInputInjectionForAction" : "UpdateValueOfContinuousInputInjectionForAction");
    if (!made || !c || !c.obj_arg("Action", action).struct_arg("RawValue", make.struct_out("ReturnValue")).invoke()) {
        static bool logged = false;
        if (!logged) log::error("drive: could not feed {} ({})", f.action, made ? "the call failed" : "no value");
        logged = true;
        return;
    }
    if (fresh) log::write("drive", std::format("feeding {}", f.action));
    f.on = engine::ref(action);
    f.value = value;
}

}  // namespace

bool can_feed() {
    for (const char* fn : {"StartContinuousInputInjectionForAction", "UpdateValueOfContinuousInputInjectionForAction", "StopContinuousInputInjectionForAction"})
        if (!input_call(fn)) return false;
    return static_cast<bool>(engine::Call::on_class("EnhancedInputLibrary", "MakeInputActionValueOfType"));
}

bool ready() { return input::pad_live() || can_feed(); }

bool can(Deed d) {
    if (input::pad_live()) return bindings::pad_button(d).has_value();
    return d != Deed::Interact || bindings::interact_key() != 0;
}

void press(Deed d, unsigned ms) {
    if (input::pad_live()) {
        if (const auto b = bindings::pad_button(d)) return input::press_button(*b, ms);
    } else if (d != Deed::Interact) {
        g_until[static_cast<size_t>(d)] = GetTickCount64() + ms;
        return;
    } else if (const int vk = bindings::interact_key()) {
        return input::tap_key(vk, ms);
    }
    log::write("drive", std::format("nothing to press for {}", bindings::deed_name(d)));
}

void hold(Deed d, bool down) {
    // On the controller, let go of what was held, whatever it's on now.
    const auto b = down && input::pad_live() ? bindings::pad_button(d) : std::nullopt;
    if (g_held && g_held != b) input::hold_button(*g_held, false);
    if (b) input::hold_button(*b, true);
    g_held = b;
    if (d != Deed::Interact) g_until[static_cast<size_t>(d)] = down && !input::pad_live() ? UINT64_MAX : 0;
}

void release() {
    input::release_all_buttons();
    g_held.reset();
    g_until.fill(0);
}

void stop_all() {
    release();
    for (Feed& f : g_stick) stop(f);
    for (Feed& f : g_deeds) stop(f);
}

void frame() {
    const bool pad = input::pad_live();
    const auto stick = pad ? std::nullopt : input::walk_stick();
    for (size_t i = 0; i < g_stick.size(); ++i) feed(g_stick[i], !stick ? 0 : i % 2 ? stick->y : stick->x);
    const uint64_t now = GetTickCount64();
    for (size_t i = 0; i < g_deeds.size(); ++i) feed(g_deeds[i], !pad && g_until[i] > now ? 1 : 0);
}

}  // namespace e33::ui::drive
