// Internal interface between the readers in src/ui. ui.cpp owns the engine hooks and dispatches
// to each module; all of these run on the game thread.
#pragma once

#include <string>
#include <string_view>

#include "core/config.h"
#include "ui/widgets.h"

namespace e33::ui {

// A screen, dialog or announcement that changes what the player is looking at. Speaks with
// interrupt, makes the next focus move queue behind it instead of cutting it off, and forgets
// the last focus so returning to the same control speaks it again. (focus.cpp)
void speak_context(std::string_view text);

namespace focus {
void on_focus_received(Obj button);
void on_activated(Obj screen);
void tick();
}  // namespace focus

// Screens whose text appears on its own (dialogue, tutorials, notifications): read when it changes.
namespace screens {
void on_activated(Obj screen);
void on_deactivated(Obj screen);
void tick();
}  // namespace screens

// The explorable world: scanner, guided walking, auto-walk. (nav.cpp)
namespace nav {
void on_command(core::Command c);
void tick();
void on_screen_activated(Obj screen);  // a menu, dialogue or battle: auto-walk stops
}  // namespace nav

namespace battle {
void on_activated(Obj screen);
void tick();
bool active();           // a battle is on
void speak_timeline();   // who acts now and next
void on_review(core::Command c);  // next/previous fighter or line in the review lists
void set_config(const core::Config& config);
void on_manager_event(Obj self);  // a battle manager function ran: that manager is the live one
}  // namespace battle

// The game's input bindings, named for speech. (bindings.cpp)
namespace bindings {
void set_config(const core::Config& config);
std::string for_action(std::string_view action);  // "R1", or a keyboard key; empty if unknown
std::string resolve_icon(std::string_view tag);   // for core::set_icon_resolver
}  // namespace bindings

}  // namespace e33::ui
