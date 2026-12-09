// Every piece of English the mod itself says lives here. Game text never does: it is spoken verbatim.
// When adding localisation later, this file is the single table to translate.
#pragma once

#include <array>
#include <format>
#include <string>
#include <string_view>

namespace e33::strings {

inline constexpr std::string_view mod_loaded = "Painted Access loaded.";
inline constexpr std::string_view unsupported_build =
    "Painted Access does not recognise this game version, so it is turned off. Check for a mod update.";
inline constexpr std::string_view speech_reset = "Speech reset.";
inline constexpr std::string_view engine_failed =
    "Painted Access could not attach to the game's menus. Speech is on, but menus will not be read.";
inline constexpr std::string_view engine_fault =
    "Painted Access hit an error and stopped reading menus until the game restarts.";

// Roles, appended after a control's label.
inline constexpr std::string_view role_button = "button";
inline constexpr std::string_view role_tab = "tab";
inline constexpr std::string_view role_slider = "slider";
inline constexpr std::string_view role_checkbox = "checkbox";
inline constexpr std::string_view role_list = "list";
inline constexpr std::string_view role_dialog = "dialog";

// States.
inline constexpr std::string_view state_on = "on";
inline constexpr std::string_view state_off = "off";
inline constexpr std::string_view state_disabled = "unavailable";
inline constexpr std::string_view state_selected = "selected";

// "2 of 7". Index is 0-based on input, spoken 1-based.
inline std::string position(int index0, int count) {
    return std::format("{} of {}", index0 + 1, count);
}

inline std::string percent(int value) {
    return std::format("{} percent", value);
}

// ---- Battle ----
// HP and AP arrive as whole numbers already formatted by the caller; max_hp may be empty.
inline std::string hp(std::string_view current, std::string_view max_hp) {
    return max_hp.empty() ? std::format("{} HP", current) : std::format("{} of {} HP", current, max_hp);
}
// Enemies show HP only as a bar (no numbers), so the mod speaks how full it is.
inline std::string hp_bar(int percent) { return std::format("{}% health", percent); }
inline std::string break_bar(int percent) { return std::format("Break bar {}%", percent); }
inline constexpr std::string_view break_full = "break bar full";
inline std::string battle_start(std::string_view enemies) { return std::format("Battle. {}", enemies); }
inline std::string player_turn(std::string_view name, std::string_view hp_text, std::string_view ap) {
    return std::format("{}'s turn. {}, {} AP", name, hp_text, ap);
}
inline std::string enemy_turn(std::string_view name) { return std::format("{}'s turn", name); }
inline std::string defeated(std::string_view name) { return std::format("{} defeated", name); }
inline constexpr std::string_view battle_actions = "Actions";
inline constexpr std::string_view gradient_attack = "Gradient attack";
inline constexpr std::string_view wheel_skills = "Skills";
inline constexpr std::string_view wheel_items = "Items";
inline constexpr std::string_view wheel_gradient = "Gradient attacks";
inline std::string column(int index0, int count) { return std::format("column {} of {}", index0 + 1, count); }
inline std::string switch_columns(std::string_view left, std::string_view right) {
    return std::format("{} and {} switch columns", left, right);
}
inline std::string ap_cost(std::string_view ap) { return std::format("{} AP", ap); }
inline std::string stock(std::string_view n) { return std::format("{} left", n); }
inline constexpr std::string_view locked = "locked";
inline constexpr std::string_view empty_slot = "empty";
inline constexpr std::string_view enemy = "enemy";
inline std::string timeline(std::string_view now, std::string_view next) {
    return next.empty() ? std::format("Now {}.", now) : std::format("Now {}. Then {}.", now, next);
}
inline constexpr std::string_view not_in_battle = "Not in battle.";

// Battle review lists: one per fighter, a line per detail.
inline std::string shield(std::string_view n) { return std::format("Shield {}", n); }
inline std::string ap_line(std::string_view n) { return std::format("{} AP", n); }
inline std::string mechanic(std::string_view name, std::string_view value) { return std::format("{}, {}", name, value); }
inline std::string of(std::string_view a, std::string_view b) { return std::format("{} of {}", a, b); }
inline std::string statuses(std::string_view list) { return std::format("Status: {}", list); }
inline constexpr std::string_view no_statuses = "No status effects";
inline constexpr std::string_view no_fighters = "No one to review.";

// ---- Controller and mod commands ----
// Button names by preset, in core::Button order. Players can rename any button in paintedaccess.ini.
inline constexpr std::array<std::string_view, 20> playstation_buttons = {
    "Cross", "Circle", "Square", "Triangle", "L1", "R1", "L2", "R2", "L3", "R3",
    "Share", "Options", "D-pad up", "D-pad down", "D-pad left", "D-pad right",
    "right stick up", "right stick down", "right stick left", "right stick right"};
inline constexpr std::array<std::string_view, 20> xbox_buttons = {
    "A", "B", "X", "Y", "LB", "RB", "LT", "RT", "left stick", "right stick",
    "View", "Menu", "D-pad up", "D-pad down", "D-pad left", "D-pad right",
    "right stick up", "right stick down", "right stick left", "right stick right"};

// In core::Command order.
inline constexpr std::array<std::string_view, 16> command_names = {
    "next item", "previous item", "next category", "previous category", "where is it",
    "guide me", "walk there", "stop", "facing", "help", "reset speech", "timeline",
    "next fighter", "previous fighter", "next detail", "previous detail"};

inline constexpr std::string_view mod_layer = "mod";
inline std::string help_controller(std::string_view mod_button, std::string_view chords) {
    return std::format("Hold {}, then: {}.", mod_button, chords);
}
inline std::string help_keyboard(std::string_view keys) { return std::format("Keyboard: {}.", keys); }
inline std::string help_battle(std::string_view bindings) { return std::format("In battle: {}.", bindings); }
inline std::string binding(std::string_view input, std::string_view command) {
    return std::format("{}, {}", input, command);
}

// ---- Navigation ----
inline constexpr std::array<std::string_view, 8> directions = {
    "ahead", "ahead right", "right", "behind right", "behind", "behind left", "left", "ahead left"};
inline constexpr std::array<std::string_view, 8> compass_points = {
    "north", "north east", "east", "south east", "south", "south west", "west", "north west"};
inline constexpr std::string_view above = "above";
inline constexpr std::string_view below = "below";
inline constexpr std::string_view here = "here";
inline std::string metres(int m) { return m == 1 ? std::string("1 metre") : std::format("{} metres", m); }
inline std::string facing(std::string_view compass) { return std::format("Facing {}", compass); }

// Scanner categories, in the order next category cycles through them.
inline constexpr std::array<std::string_view, 5> categories = {"Everything", "People", "Objects", "Exits", "Enemies"};
inline std::string category(std::string_view name, size_t count) {
    return count ? std::format("{}, {}", name, count) : std::format("{}, none nearby", name);
}
inline constexpr std::string_view boss = "boss";
inline constexpr std::string_view unavailable = "unavailable";
inline std::string exit_to(std::string_view area) { return std::format("Exit to {}", area); }
inline constexpr std::string_view exit_unnamed = "Exit";
inline constexpr std::string_view nothing_selected = "Nothing selected. Pick an item first.";
inline constexpr std::string_view not_in_world = "Not available here.";
inline constexpr std::string_view target_gone = "The target is gone.";

inline std::string guiding_to(std::string_view name) { return std::format("Guiding to {}", name); }
inline constexpr std::string_view no_path = "No walkable path found; pointing straight at it.";
inline std::string arrived(std::string_view name) { return std::format("Arrived at {}", name); }
inline std::string walking_to(std::string_view name) { return std::format("Walking to {}", name); }
inline constexpr std::string_view walk_stuck = "Auto walk stopped; it can't get closer.";
inline constexpr std::string_view stopped = "Stopped.";
inline constexpr std::string_view top_end = "top";
inline constexpr std::string_view bottom_end = "bottom";
inline std::string press_to_interact(std::string_view button) { return std::format("{} to interact.", button); }

}  // namespace e33::strings
