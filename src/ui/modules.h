// Internal interface between the readers in src/ui. ui.cpp owns the engine hooks and dispatches
// to each module; all of these run on the game thread.
#pragma once

#include <optional>
#include <string>
#include <vector>
#include <string_view>

#include "core/config.h"
#include "ui/widgets.h"

namespace e33::ui {

// A screen, dialog or announcement that changes what the player is looking at. Speaks with
// interrupt, makes the next focus move queue behind it instead of cutting it off, and forgets
// the last focus so returning to the same control speaks it again. (focus.cpp)
void speak_context(std::string_view text, bool urgent = false);

namespace focus {
void on_focus_received(Obj button);
void on_activated(Obj screen);
void on_modal_input_changed(Obj modal);  // WBP_ModalPopup_C.OnInputMethodChanged ran
void tick();
}  // namespace focus

// Screens whose text appears on its own (dialogue, tutorials, notifications): read when it changes.
namespace screens {
void on_activated(Obj screen);
void on_deactivated(Obj screen);
void tick();
// A widget's PreConstruct ran: the ones that are never activated as screens (a chapter title card,
// placed by the level sequence) start being watched here.
void on_preconstruct(Obj widget);
void set_config(const core::Config& c);  // read_dialogue, read_subtitles
// Starts reading a widget with a spec that's never activated, unless it's already read.
void watch(Obj widget);
// The subtitle widget made a line (SF_SubtitlesWidget.OnSubtitleWidgetCreated_BP): its lines are read.
void on_subtitle(Obj widget);
}  // namespace screens

// The explorable world: scanner, guided walking, auto-walk. (nav.cpp)
namespace nav {
void on_command(core::Command c);
void frame();                          // every engine tick (~5 ms): routes, auto-moves, ledge guard
void on_screen_activated(Obj screen);  // a menu, dialogue or battle: auto-walk stops
// Where to go to use an actor: its interaction point (the nearer end of a rope), else its origin.
std::optional<engine::Vec3> target_point(Obj actor, const engine::Vec3& from);
// The space a target is reached in, when it isn't a point on the ground: a story trigger zone's
// box or sphere (the game triggers it when the player's body touches it), or the range a grapple
// point can be used from. An upright cylinder: within `radius` across of `centre`, and within
// `half_height` of it in height.
struct TargetShape {
    engine::Vec3 centre;
    double radius = 0;
    double half_height = 0;
};
std::optional<TargetShape> target_shape(Obj actor);
}  // namespace nav

// Routes on the mod's own map, auto-moves, sound cues, ledge guard, and the
// [navprobe] measurements. (nav_route.cpp)
namespace route {
void set_config(const core::Config& config);
bool active();
bool walking();
void start(engine::Ref target, std::string name, bool walk);
void stop(std::string_view say);
void frame();
void on_screen_activated(Obj screen, bool stops_walking);
void on_fall_kill();
void toggle_ledge_guard();
void play_glossary_cue(size_t index);  // a sound from the glossary (strings::cue_names order)
// The yaw the game's movement follows, degrees. BP_jRPG_Character_World's Forward/RightMovementAction
// move along GetAimingRotation's yaw, except while UseCachedAimingRotationForInputs is set: a camera
// cut with the stick held (OnTargetViewAboutToChanged) saves CachedAimingRotation, which stays in use
// until the stick is let go. Falls back to the controller's ControlRotation.
double movement_yaw(Obj pawn, Obj controller);
// [navigation] directions = compass: directions are spoken as the level's compass points.
bool compass_mode();
// The current level's north as a world yaw (degrees), as the game's compass shows it.
double north_yaw();
// The mod turned the camera itself (snap command) and said so: no "facing" announcement for it.
void camera_turned_by_mod();
}  // namespace route

namespace battle {
void on_activated(Obj screen);
void tick();
bool active();           // a battle is on
void on_review(core::Command c);  // next/previous fighter or line in the review lists
void set_config(const core::Config& config);
void on_manager_event(Obj self);  // a battle manager function ran: that manager is the live one
void on_action_banner_hidden(Obj banner);  // WBP_HUD_BattleActionTooltip_C.Disappear ran
Obj manager();           // the live battle manager while a battle is on, else null
Obj reviewed_fighter();  // the character picked in the review lists, if any
size_t reviewed_line();  // the line picked in that fighter's list (0 = its headline)
}  // namespace battle

// The victory screen: a headline, then sections on the battle review commands. (results.cpp)
// The game menu's character page: headline, and stats reviewed by section. (sheet.cpp)
namespace sheet {
std::string summary(Obj overview);  // the headline; remembers the page for review
bool open();                        // the character page is up
void on_review(core::Command c);    // fighter: section (the headline first); line: a line in it
}  // namespace sheet

namespace results {
std::string summary(Obj panel);   // the headline; remembers the panel for review
bool open();                      // the victory screen is up
void on_review(core::Command c);  // fighter: section (the headline first); line: a line in it
}  // namespace results

// Timing and feedback cues in battle, and free aim in battle and the world. (combat_cues.cpp)
namespace cues {
void on_construct(Obj widget);  // a widget's Construct ran: the parry and dodge popups
void on_qte_window(Obj qte);    // WBP_HUD_QTE_C.OnAppearAnimationFinished: the ring reached its target
void frame();                   // every engine tick: attack kinds, jump counter window, free aim
void reset();                   // a battle starts or ends
bool battle_aiming();            // free aim is open in battle
// While aiming in battle: a line per aim point after the enemy's centre ("head, upper"), in the
// order the review lines use; empty when not aiming.
std::vector<std::string> aim_point_names(Obj enemy);
}  // namespace cues

// The game's input bindings, named for speech. (bindings.cpp)
namespace bindings {
void set_config(const core::Config& config);
std::string for_action(std::string_view action);  // "R1", or a keyboard key; empty if unknown
std::string for_key(std::string_view engine_key);  // "Gamepad_FaceButton_Bottom" -> "Cross"; empty if not a pad key
// A UI prompt's key for the device the game is showing prompts for: the pad key's name, or the
// keyboard key ("Escape", "Space Bar") while the game is in keyboard and mouse mode.
std::string for_prompt(std::string_view pad_key, std::string_view keyboard_key);
bool keyboard();               // the game shows keyboard and mouse prompts (CommonUI input type)
void find_input_subsystem();   // walks the object array once: call at the title screen only
std::string resolve_icon(std::string_view tag);   // for core::set_icon_resolver
}  // namespace bindings

}  // namespace e33::ui
