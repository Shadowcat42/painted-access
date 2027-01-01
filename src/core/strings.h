// Every piece of English the mod itself says lives here. Game text never does: it is spoken verbatim.
// When adding localisation later, this file is the single table to translate.
#pragma once

#include <array>
#include <format>
#include <string>
#include <string_view>
#include <vector>

namespace e33::strings {

inline constexpr std::string_view test_build = "test build";  // instead of a version number
// With core::update::spoken_version: "Painted Access 0.1 loaded."
inline std::string mod_loaded(std::string_view version) { return std::format("Painted Access {} loaded.", version); }
inline constexpr std::string_view unsupported_build =
    "Painted Access does not recognise this game version, so it is turned off. Check for a mod update.";
inline constexpr std::string_view speech_reset = "Speech reset.";
inline constexpr std::string_view engine_failed =
    "Painted Access could not attach to the game's menus. Speech is on, but menus will not be read.";
inline constexpr std::string_view engine_fault =
    "Painted Access hit an error and stopped reading menus until the game restarts.";
// One part of the mod hit an error and was turned off; the rest carries on. `part` is one of the
// feature names below.
inline std::string feature_fault(std::string_view part) {
    return std::format("Painted Access hit an error in {} and turned it off until the game restarts.", part);
}
inline constexpr std::string_view feature_commands = "mod commands";
inline constexpr std::string_view feature_settings = "the settings menu";
inline constexpr std::string_view feature_nav = "navigation";
inline constexpr std::string_view feature_explore = "explore sounds";
inline constexpr std::string_view feature_places = "place names";
inline constexpr std::string_view feature_unexplored = "unexplored spots";
inline constexpr std::string_view feature_combat_cues = "combat cues";
inline constexpr std::string_view feature_input_type = "input detection";
inline constexpr std::string_view feature_focus = "menu reading";
inline constexpr std::string_view feature_screens = "screen reading";
inline constexpr std::string_view feature_battle = "battle reading";
inline constexpr std::string_view feature_assists = "assists";
inline constexpr std::string_view feature_boulders = "boulder sounds";
inline constexpr std::string_view feature_cutscenes = "cutscene sounds";
inline constexpr std::string_view feature_switching = "saying who you switch to";
inline constexpr std::string_view feature_volley = "beach volleyball";
inline constexpr std::string_view feature_race = "the race";
inline constexpr std::string_view feature_press_cue = "the dodge and parry cue";

// Roles, appended after a control's label.
inline constexpr std::string_view role_button = "button";
inline constexpr std::string_view role_tab = "tab";
inline constexpr std::string_view role_slider = "slider";
inline constexpr std::string_view role_checkbox = "checkbox";
inline constexpr std::string_view role_list = "list";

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
// Health regained, as the game's heal popup shows it.
inline std::string healed(std::string_view amount) { return std::format("plus {}", amount); }
inline std::string break_bar(int percent) { return std::format("Break bar {}%", percent); }
inline constexpr std::string_view break_full = "break bar full";
inline std::string battle_start(std::string_view enemies) { return std::format("Battle. {}", enemies); }
inline std::string player_turn(std::string_view name, std::string_view hp_text, std::string_view ap) {
    return std::format("{}'s turn. {}, {} AP", name, hp_text, ap);
}
inline std::string enemy_turn(std::string_view name) { return std::format("{}'s turn", name); }
// EElementalAffinity by value (0 Invalid, 1 Neutral): the damage popup's words (ST_BattleTooltips),
// used only when its own text can't be read.
inline constexpr std::array<std::string_view, 6> affinities = {"", "", "Weakness!", "Resistant", "Nullified", "Absorbed"};
inline constexpr std::string_view defeated = "defeated";  // after the name and the killing blow's numbers
inline constexpr std::string_view battle_actions = "Actions";
inline constexpr std::string_view gradient_attack = "Gradient attack";
inline constexpr std::string_view wheel_skills = "Skills";
inline constexpr std::string_view wheel_items = "Items";
inline constexpr std::string_view wheel_gradient = "Gradient attacks";
inline std::string column(int index0, int count) { return std::format("column {} of {}", index0 + 1, count); }
inline std::string switch_column(std::string_view button) { return std::format("{} switches column", button); }
inline std::string ap_cost(std::string_view ap) { return std::format("{} AP", ap); }
// A gradient attack costs charges of the party's gradient gauge instead of AP.
inline std::string charge_cost(std::string_view n) { return std::format("{} gradient {}", n, n == "1" ? "charge" : "charges"); }
inline std::string stock(std::string_view n) { return std::format("{} left", n); }
inline constexpr std::string_view locked = "locked";
// Character customization: the wardrobe's own category names (WBP_Category_Customization
// CategoryText), for an item whose kind shows only as its icon.
inline constexpr std::string_view outfit = "Outfit";
inline constexpr std::string_view haircut = "Haircut";
inline constexpr std::string_view equipped = "equipped";
inline constexpr std::string_view unequipped = "unequipped";
// The Pictos and skills pages: the two panels, side by side on screen (the game heads only the list,
// "Pictos" / "Skills"), and the steps of equipping, shown by where the selection goes.
inline constexpr std::string_view equipped_pictos = "Equipped Pictos";
inline constexpr std::string_view all_pictos = "All Pictos";
inline constexpr std::string_view equipped_skills = "Equipped skills";
inline constexpr std::string_view all_skills = "All skills";
inline std::string choose_slot(std::string_view item) {
    return item.empty() ? std::string("Choose a slot") : std::format("Choose a slot for {}", item);
}
inline std::string choose_for_slot(bool pictos, int slot) {
    return std::format("Choose a {} for slot {}", pictos ? "Picto" : "skill", slot);
}
inline std::string equipped_in_slot(int slot) { return std::format("equipped in slot {}", slot); }
// The portrait on a picto in the list: who has it equipped.
inline std::string equipped_by(std::string_view who) { return std::format("equipped by {}", who); }
// The game menu's cards: the badge of those in the party, and what the add/remove button did. When
// it does nothing the game only shakes the prompt; the badges and health bars show why.
inline constexpr std::string_view in_party = "in party";
inline constexpr std::string_view not_in_party = "not in party";
inline std::string party_added(int n, int max) { return std::format("added to party, {} of {}", n, max); }
inline std::string party_removed(int n, int max) { return std::format("removed from party, {} of {}", n, max); }
inline constexpr std::string_view party_full = "Party full";
inline constexpr std::string_view party_last = "Can't remove the only one in the party";
inline constexpr std::string_view party_others_down = "Can't remove, the others are down";
// The portrait on a new weapon's pop-up.
inline std::string for_character(std::string_view who) { return std::format("for {}", who); }
// A Lumina's state, as its entry draws it: the selected button (on), the owning picto's icon
// (from equipped Pictos, can't be turned off), half opacity (can't be afforded), the star.
inline constexpr std::string_view lumina_on = "active";
inline constexpr std::string_view lumina_off = "inactive";
inline constexpr std::string_view lumina_from_pictos = "from equipped Pictos";
inline constexpr std::string_view favourite = "favourite";
// A picto's mastery, from the four pips on its icon: one per battle won with it equipped, all four
// once mastered (its Lumina learnt).
inline std::string picto_mastery(int pips) { return pips >= 4 ? std::string("mastered") : std::format("{} of 4 wins", pips); }
inline constexpr std::string_view empty_slot = "empty";
// The character page: labels for what the game shows as bars and icons beside its numbers.
inline constexpr std::string_view experience = "experience";
inline constexpr std::string_view health = "health";
inline constexpr std::string_view scaling = "scaling";  // a weapon's grade letter for an attribute
// Skill tree nodes: what the game shows by colour and by whether a cost shows.
inline constexpr std::string_view learned = "learned";
// A value and what it will become ("Vitality 0 to 2", "Health 150 to 165"): the game's arrow.
inline std::string value_to(std::string_view now, std::string_view next) { return std::format("{} to {}", now, next); }
inline std::string lumina_cost(std::string_view n) { return std::format("Lumina cost {}", n); }
// The star beside a menu entry: something in it not looked at yet (new attribute or skill points).
inline constexpr std::string_view notified = "new";
// The tints, shown by icon only: the game's item names.
inline constexpr std::string_view healing_tint = "Healing Tint";
inline constexpr std::string_view energy_tint = "Energy Tint";
inline constexpr std::string_view revive_tint = "Revive Tint";
inline constexpr std::string_view tint_small = "Small";
inline constexpr std::string_view tint_strong = "Strong";
inline constexpr std::string_view cant_afford = "can't afford";
inline std::string skill_points(std::string_view n) { return std::format("{} {}", n, n == "1" ? "point" : "points"); }
inline constexpr std::string_view enemy = "enemy";
inline constexpr std::string_view all_enemies = "All enemies";  // a skill's target, when it hits them all
inline constexpr std::string_view all_allies = "All allies";
inline constexpr std::string_view timeline = "Timeline";
inline constexpr std::string_view damage_log = "Damage log";  // the last review list: every hit, newest first
// A critical hit (its number is gold): after its number, "35 critical"; in a total, how many were.
inline constexpr std::string_view critical = "critical";
inline std::string critical_hit(std::string_view number) { return std::format("{} {}", number, critical); }
inline std::string criticals(size_t crits, size_t hits) { return hits == 1 ? std::string(critical) : std::format("{} {}", crits, critical); }
// Who hit whom, at the start of a damage log line: "Volester hit Gustave".
inline std::string hit_by(std::string_view source, std::string_view target) { return std::format("{} hit {}", source, target); }
// A damage log line's number with its element: "35 Fire".
inline std::string elemental(std::string_view number, std::string_view element) { return std::format("{} {}", number, element); }
inline constexpr std::string_view not_in_battle = "Not in battle.";
// A defense popup ("Dodge") over an enemy: your attack missed it.
// How a QTE press went, as the ring shows it: the Perfect notification, or its corners turning
// orange (success) or red (miss: too early, too late, or no press).
inline constexpr std::string_view qte_perfect = "Perfect";
inline constexpr std::string_view qte_success = "Success";
inline constexpr std::string_view qte_miss = "Miss";
inline std::string popup_on(std::string_view who, std::string_view text) { return std::format("{}, {}", who, text); }
// Free aim opened; shots cost AP, which the AP counter shows.
inline std::string free_aim(std::string_view ap) { return std::format("Free aim, {} AP", ap); }
// Free aim points on an enemy, by the game's part types (Body, Head, Legs, Custom) and separate
// targets; never a word about damage. Placement as the camera sees it, rows then columns.
inline constexpr std::array<std::string_view, 5> part_kinds = {"body", "head", "legs", "part", "part"};
inline constexpr std::array<std::string_view, 9> placements = {
    "upper left", "upper", "upper right", "left", "middle", "right", "lower left", "lower", "lower right"};
inline std::string aim_point(std::string_view kind, std::string_view place) {
    return place.empty() ? std::string(kind) : std::format("{}, {}", kind, place);
}
// Something stands between the camera and all of the target (a raised shield): in its line, and when that changes.
inline std::string aim_covered(std::string_view name) { return std::format("{}, covered", name); }
inline constexpr std::string_view aim_now_covered = "Covered";
inline constexpr std::string_view aim_now_open = "Not covered";
// Names for free-aim parts, from the words in the part's component name or the bone it rides on
// (or a separate target's class): the first key found, in this order, gives the word. Keys are
// lowercase substrings. Nothing here names a weak point: "WeakPoint" components fall back to their
// bone, or to "part".
struct PartWord {
    std::string_view key, word;
};
inline constexpr std::array<PartWord, 37> part_words = {{
    {"helmet", "helmet"}, {"glove", "glove"}, {"mask", "mask"}, {"lamp", "lamp"}, {"mirror", "mirror"},
    {"balloon", "balloon"}, {"bubble", "bubble"}, {"orb", "orb"}, {"candy", "candy"}, {"mine", "mine"},
    {"darkhole", "dark hole"}, {"blackhole", "dark hole"}, {"sword", "sword"}, {"stick", "stick"},
    {"rocher", "rock"}, {"tail", "tail"}, {"pupil", "eye"}, {"eye", "eye"}, {"shoulder", "shoulder"},
    {"chest", "chest"}, {"head", "head"}, {"upperarm", "upper arm"}, {"lowerarm", "forearm"},
    {"hand", "hand"}, {"arm", "arm"}, {"thigh", "thigh"}, {"calf", "lower leg"}, {"foot", "foot"},
    {"leg", "leg"}, {"wing", "wing"}, {"pelvis", "hips"}, {"spine", "body"}, {"body", "body"},
    {"ball", "ball"}, {"rod", "rod"}, {"horn", "horn"}, {"floaty", "floating piece"},
}};
inline constexpr std::string_view side_left = "left";
inline constexpr std::string_view side_right = "right";
inline std::string sided(std::string_view side, std::string_view word) { return std::format("{} {}", side, word); }

inline std::string numbered(std::string_view name, int n) { return std::format("{} {}", name, n); }
// The mod's number where the game numbers people of that name itself ("Gestral Kid 1").
inline std::string own_number(std::string_view name, int n) { return std::format("{}, number {}", name, n); }
// World free-aim targets by what they look like, from the class name (case-insensitive part),
// checked in order (tools/assetdump/worldaim_survey.py lists every target class). Jar, Portier and
// enemies use the game's own names instead.
inline constexpr std::array<PartWord, 15> world_target_words = {{
    {"barrel", "barrel"}, {"crate", "crate"}, {"pottery", "pot"}, {"books", "pile of books"},
    {"crystal", "crystal"}, {"mirror", "mirror"}, {"toy_block", "toy blocks"}, {"toybox", "toy box"},
    {"lamp", "lamp"}, {"whale", "whale"}, {"mantaray", "manta ray"}, {"jellyfish", "jellyfish"},
    {"crow", "crow"}, {"eye", "eye"}, {"freeaimtarget", "target"},
}};
inline constexpr std::string_view world_target_unknown = "target";
// Picking a world free-aim target: "Lamp, 12 metres"; none in reach of the shot.
inline constexpr std::string_view no_aim_targets = "Nothing to shoot from here";

// Battle review lists: one per fighter, a line per detail.
inline std::string shield(std::string_view n) { return std::format("Shield {}", n); }
inline std::string ap_line(std::string_view n) { return std::format("{} AP", n); }
// The party's gradient gauge: charges held, and how full the bar for the next one is. Full: no next.
inline std::string gradient_gauge(int charges, int max, int next_percent) {
    std::string s = std::format("Gradient charges {} of {}", charges, max);
    if (charges < max) s += ", next " + percent(next_percent);
    return s;
}
inline std::string gradient_gained(int charges, int max) { return std::format("Gradient charge gained, {} of {}", charges, max); }
inline std::string mechanic(std::string_view name, std::string_view value) { return std::format("{}, {}", name, value); }
// Each character's gauge on their battle portrait, named as the game's skill tree groups them.
// Values are the game's own words (enum display names: EAttackType, E_Perfection_Ranks,
// E_Transform_Masks_Mechanic, E_UniqueMechanic_Foretell_ChargeType).
inline constexpr std::string_view mech_overcharge = "Overcharge";
inline constexpr std::string_view mech_stains = "Stains";
// A skill's row of stain icons (its ProducedStains, shown on the tooltip and the battle button).
// A skill card's other icons: the stance Maelle's skill switches to, the steps Monoco's moves the
// mask wheel (its arrow points back when negative).
inline std::string switches_to(std::string_view stance) { return std::format("switches to {}", stance); }
inline std::string mask_steps(int n) { return n < 0 ? std::format("mask wheel back {}", -n) : std::format("mask wheel {}", n); }
inline std::string generates(std::string_view stains) { return std::format("Generates {}", stains); }
inline constexpr std::string_view mech_stance = "Stance";
// Sciel's gauge counts her Sun, Moon and Twilight charges; Foretell itself is a status on enemies.
inline constexpr std::string_view mech_charges = "Charges";
inline constexpr std::string_view mech_perfection = "Rank";
inline constexpr std::string_view mech_mask = "Mask";
inline constexpr std::string_view mech_none = "none";
// EAttackType by value: 0 Invalid, 1 Physical, 2 Fire, 3 Ice, 4 Lightning, 5 Earth, 6 Dark, 7 Light, 8 Void.
inline constexpr std::array<std::string_view, 9> elements = {"", "Physical", "Fire", "Ice", "Lightning", "Earth", "Dark", "Light", "Void"};
// E_Perfection_Ranks by value: 0 Invalid, then D, C, B, A, S.
inline constexpr std::array<std::string_view, 6> ranks = {"", "D", "C", "B", "A", "S"};
// E_Transform_Masks_Mechanic by value: 0 Invalid, then the masks.
inline constexpr std::array<std::string_view, 6> masks = {"", "Balanced", "Heavy", "Caster", "Agile", "Almighty"};
inline constexpr std::string_view charge_sun = "Sun";
inline constexpr std::string_view charge_moon = "Moon";
inline constexpr std::string_view charge_twilight = "Twilight";
inline std::string charge(std::string_view kind, std::string_view count) { return std::format("{} {}", kind, count); }
// Verso's rank and how far its gauge has filled towards the next: "B, 40%".
inline std::string rank_gauge(std::string_view rank, int percent) { return std::format("{}, {}%", rank, percent); }
inline constexpr std::string_view no_mechanic = "No gauge";
inline constexpr std::string_view nothing_to_spend = "Nothing to spend here";
inline constexpr std::string_view no_look = "No description of this yet";  // a weapon, outfit, haircut or skill new to the mod
inline std::string amount(std::string_view n, std::string_view what) { return std::format("{} {}", n, what); }
// The character and Pictos pages show "12 / 30" beside the Lumina icon.
inline std::string lumina_used(std::string_view used, std::string_view all) { return std::format("{} of {} Lumina Points used", used, all); }
inline std::string of(std::string_view a, std::string_view b) { return std::format("{} of {}", a, b); }
inline std::string statuses(std::string_view list) { return std::format("Status: {}", list); }
inline constexpr std::string_view no_statuses = "No status effects";
inline std::string status_ended(std::string_view status) { return std::format("{} ended", status); }
// A status with the number on its icon: "Burn 3".
inline std::string status_count(std::string_view status, std::string_view count) { return std::format("{} {}", status, count); }
inline constexpr std::string_view no_fighters = "No one to review.";

// ---- Controller and mod commands ----
// Button names by preset, in core::Button order. Players can rename any button in paintedaccess.ini.
inline constexpr std::array<std::string_view, 20> playstation_buttons = {
    "X", "Circle", "Square", "Triangle", "L1", "R1", "L2", "R2", "L3", "R3",
    "Select", "Start", "D-pad up", "D-pad down", "D-pad left", "D-pad right",
    "right stick up", "right stick down", "right stick left", "right stick right"};
inline constexpr std::array<std::string_view, 20> xbox_buttons = {
    "A", "B", "X", "Y", "LB", "RB", "LT", "RT", "left stick", "right stick",
    "View", "Menu", "D-pad up", "D-pad down", "D-pad left", "D-pad right",
    "right stick up", "right stick down", "right stick left", "right stick right"};

// In core::Command order.
inline constexpr std::array<std::string_view, 35> command_names = {
    "next item", "previous item", "next category", "previous category", "where is it",
    "guide me", "autowalk", "facing", "snap camera to compass", "snap camera left", "snap camera right", "ledge guard", "objective", "help", "settings", "repeat last line", "reset speech",
    "next fighter", "previous fighter", "next detail", "previous detail", "character gauge",
    "explore sounds", "drop mark", "delete mark", "rename mark", "hide or unhide selected item",
    "buttons on this screen", "what you have to spend", "HP", "AP", "where am I", "describe the weapon, outfit or skill", "travel to the selected entrance",
    "nearest unexplored spot"};

inline constexpr std::string_view mod_layer = "mod";

// A pick-up with no heading of its own on screen (plain items, currency): "A flower for Sophie
// obtained", "125 Chroma obtained".
inline std::string obtained(std::string_view what) { return std::format("{} obtained", what); }

// ---- Victory screen ----
inline constexpr std::string_view results_summary = "Summary";
inline constexpr std::string_view results_party = "Party";
inline constexpr std::string_view results_loot = "Loot";
inline constexpr std::string_view results_kills = "Kills";
inline constexpr std::string_view results_stats = "Battle stats";
inline std::string chroma(std::string_view amount) { return std::format("{} Chroma", amount); }

// ---- Merchant ----
inline constexpr std::string_view merchant = "Merchant";
inline std::string in_stock(std::string_view n) { return std::format("{} in stock", n); }
inline constexpr std::string_view unlimited_stock = "unlimited stock";  // the game shows an infinity sign
inline constexpr std::string_view sold_out = "sold out";                // the game shows "x0"

// ---- Curator ----
inline std::string needs(std::string_view needed, std::string_view what, std::string_view owned) {
    return std::format("needs {} {}, {} owned", needed, what, owned);
}
inline std::string left(std::string_view n, std::string_view what) { return std::format("{} {} left", n, what); }
inline std::string lumina_points(std::string_view n) { return std::format("{} Lumina Points", n); }  // the game shows an icon
inline constexpr std::string_view fully_upgraded = "fully upgraded";  // the game stops showing a cost
inline std::string unlocks(std::string_view what) { return std::format("unlocks {}", what); }
inline constexpr std::string_view after_upgrade = "After upgrade";
inline constexpr std::string_view before_upgrade = "Before upgrade";

// ---- Button prompts ----
inline constexpr std::string_view prompts_title = "Buttons";
inline constexpr std::string_view no_prompts = "No buttons shown.";
// What a prompt drawn as an icon alone does, from the widget that holds it and the icon's name
// there. Empty if unknown: then the holder's own text names it.
inline std::string_view icon_prompt(std::string_view holder, std::string_view icon) {
    const auto has = [&](std::string_view s) { return icon.find(s) != icon.npos; };
    const bool next = has("Next") || has("Right");
    if (holder == "WBP_Top_MenuHorizontal_C") return next ? "next tab" : "previous tab";
    if (holder == "WBP_TypeSelector_Generic_C") return next ? "next category" : "previous category";
    if (holder == "WBP_CharacterSelector_C") return next ? "next character" : "previous character";
    if (holder == "WBP_SortDropdown_C") return has("Direction") ? "reverse the order" : "sort";
    if (holder == "WBP_FilterDropdown_C") return "filter";
    if (holder == "WBP_FilterToggle_C") return "filter on or off";
    if (holder == "WBP_ScrollHint_C") return "scroll";
    return {};
}

// ---- Settings menu ----
inline constexpr std::string_view settings_title = "Settings";
inline constexpr std::string_view settings_closed = "Settings closed";
inline constexpr std::string_view settings_help = "Help";
inline constexpr std::string_view cat_speech = "Speech";
inline constexpr std::string_view cat_controller = "Controller";
inline constexpr std::string_view group_speech_battle = "Battle";
inline constexpr std::string_view cat_navigation = "Navigation";
inline constexpr std::string_view cat_assists = "Assists";
inline constexpr std::string_view cat_pad_commands = "Controller commands";
inline constexpr std::string_view cat_key_commands = "Keyboard commands";
inline constexpr std::string_view cat_glossary = "Sound glossary and volumes";
inline constexpr std::string_view cat_updates = "Updates";
// The sound glossary's groups.
inline constexpr std::string_view sounds_guide = "Guide and autowalk", sounds_ground = "Edges, climbing and platforms", sounds_explore = "Explore",
                                  sounds_battle = "Battle and aiming", sounds_volley = "Beach volleyball", sounds_cutscenes = "Cutscenes";
// The command categories' groups.
inline constexpr std::string_view group_navigation = "Navigation";
inline constexpr std::string_view group_explore = "Explore and marks";
inline constexpr std::string_view group_battle = "Battle and menu pages";
inline constexpr std::string_view group_general = "General";
inline constexpr std::string_view set_dialogue = "Read conversations";
inline constexpr std::string_view set_subtitles = "Read subtitles";
inline constexpr std::string_view set_repeat_skills = "Read skills and items every time you open them";
inline constexpr std::string_view set_prompt_targets = "Interaction prompts say what they're for";
inline constexpr std::string_view set_say_distance = "Distance left while guiding";
inline constexpr std::string_view set_say_search = "Route search updates";
inline constexpr std::string_view set_say_facing = "New direction when the game turns the camera";
inline constexpr std::string_view set_say_pace = "Walking and running";
inline constexpr std::string_view set_say_ride_camp = "Esquie and camp prompts";
inline constexpr std::string_view set_say_flags = "Names of flags you come near";
inline constexpr std::string_view set_character_switch = "Say who you switch to while exploring";
inline constexpr std::string_view nothing_to_repeat = "Nothing to repeat";
inline constexpr std::string_view set_announce_layer = "Say mod when the mod button is held";
inline constexpr std::string_view set_button_names = "Button names";
inline constexpr std::string_view set_mod_button = "Mod button";
inline constexpr std::string_view set_hold_ms = "Mod button hold time";
inline constexpr std::string_view set_damage = "Damage numbers";
inline constexpr std::string_view set_auto_moves = "Autowalk does jumps and climbs";
inline constexpr std::string_view set_ledge_guard = "Ledge guard";
inline constexpr std::string_view set_guide_directions = "Guide directions";
inline constexpr std::string_view set_directions = "Direction words";
inline constexpr std::string_view directions_camera = "camera";
inline constexpr std::string_view directions_compass = "compass";
inline constexpr std::string_view set_cue_volume = "All sounds, volume";
inline constexpr std::string_view set_scan_range = "Scanner range";
inline constexpr std::string_view set_climb_guide = "Climbing wall guidance";
inline constexpr std::string_view set_explore = "Explore sounds at start";
inline constexpr std::string_view set_explore_pings = "Explore: pings";
inline constexpr std::string_view set_explore_walls = "Explore: wall hum";
inline constexpr std::string_view set_explore_things = "Explore: loot and objects";
inline constexpr std::string_view set_explore_people = "Explore: people";
inline constexpr std::string_view set_explore_exits = "Explore: exits";
inline constexpr std::string_view set_explore_traversal = "Explore: ladders, ropes, grapples, jump spots and climbing walls";
inline constexpr std::string_view set_explore_enemies = "Explore: enemies";
inline constexpr std::string_view set_explore_breakables = "Explore: crates and barrels to smash";
inline constexpr std::string_view set_explore_ways = "Explore: ways on at forks";
inline constexpr std::string_view set_wider_windows = "Wider dodge and parry windows";
inline constexpr std::string_view set_press_cue = "Dodge and parry cue";
inline constexpr std::string_view set_press_lead = "Dodge and parry cue, time before the hit";
inline constexpr std::string_view set_strike_reach = "Longer strike reach";
inline constexpr std::string_view set_strike_ping = "Strike range ping";
inline constexpr std::string_view set_enemies_stay = "Enemies don't wander";
inline constexpr std::string_view set_awareness = "Enemy awareness";
inline std::string set_jump_help(std::string_view jump) { return std::format("Guide: hold {} to have a jump or climb done for you", jump); }
inline constexpr std::string_view set_map_travel = "World map: travel to entrances you've been to";
inline constexpr std::string_view set_auto_aim = "Autoaim for shots";
inline constexpr std::string_view set_update_check = "Check for updates when the game starts";
inline constexpr std::string_view set_check_now = "Check for updates now";
inline constexpr std::string_view set_download_maps = "Download ready-made maps";
// In Awareness's order.
inline constexpr std::array<std::string_view, 3> awareness_values = {"normal", "reduced", "none"};
// In ExplorePings' order.
inline constexpr std::array<std::string_view, 2> explore_pings_values = {"all together", "one at a time"};
// In GuideDirections' order.
inline constexpr std::array<std::string_view, 3> guide_directions_values = {"speech and sound", "speech", "sound"};
// In ClimbGuide's order.
inline constexpr std::array<std::string_view, 4> climb_guide_values = {"speech and sounds", "speech", "sounds", "off"};
inline constexpr std::string_view names_playstation = "PlayStation";
inline constexpr std::string_view names_xbox = "Xbox";
inline constexpr std::string_view damage_each = "each hit";
inline constexpr std::string_view damage_total = "total";
inline constexpr std::string_view damage_instant = "instant";
inline constexpr std::string_view unbound = "unbound";
inline std::string milliseconds(int ms) { return std::format("{} milliseconds", ms); }
inline std::string press_button_for(std::string_view what, std::string_view cancel) {
    return std::format("Press or hold a button for {}. {} cancels.", what, cancel);
}
inline std::string press_key_for(std::string_view what) {
    return std::format("Press a key for {}. Escape cancels, Backspace unbinds.", what);
}
inline std::string press_new_mod_button(std::string_view cancel) {
    return std::format("Press the new mod button. {} keeps it.", cancel);
}
inline constexpr std::string_view cancelled = "Cancelled";
inline constexpr std::string_view arrow_needs_modifier = "Arrows need Control, Alt or Shift. Press another, or Escape.";
inline constexpr std::string_view key_not_bindable = "That key can't be used. Press another, or Escape.";
inline constexpr std::string_view not_a_mod_button = "A stick direction can't be the mod button. Press a button.";
inline std::string swapped_with(std::string_view command, std::string_view input) {
    return std::format("{} now on {}", command, input);
}
inline std::string help_controller(std::string_view mod_button, std::string_view chords) {
    return std::format("Hold {}, then: {}.", mod_button, chords);
}
inline std::string help_keyboard(std::string_view keys) { return std::format("Keyboard: {}.", keys); }
inline std::string help_battle(std::string_view bindings) { return std::format("In battle: {}.", bindings); }
inline std::string help_battle_and_menus(std::string_view bindings) { return std::format("In battle and menus: {}.", bindings); }
inline std::string help_menus(std::string_view bindings) { return std::format("In menus: {}.", bindings); }
inline std::string binding(std::string_view input, std::string_view command) {
    return std::format("{}, {}", input, command);
}
// A settings row and its tooltip: "Text Language, English, 1 of 6. The language of ...".
inline std::string with_tooltip(std::string line, const std::vector<std::string>& tooltip) {
    bool first = !line.empty();
    for (const std::string& t : tooltip) {
        if (!line.empty()) line += first ? ". " : " ";
        line += t;
        first = false;
    }
    return line;
}

// The game's rebinding page.
inline constexpr std::string_view press_a_button = "Press a button";
inline constexpr std::string_view press_a_key = "Press a key";
inline constexpr std::string_view no_key = "None";
inline std::string now_no_key(std::string_view name) { return std::format("{} is now None", name); }
inline constexpr std::string_view deed_jump = "Jump", deed_sprint = "Run", deed_interact = "Interact";
// Autowalk, when one of those is on something it can't press (the left stick, which it walks with).
inline std::string cant_press(std::string_view deed, std::string_view key) {
    return key.empty() ? std::format("Autowalk can't use {}: it has no button", deed) : std::format("Autowalk can't use {} on {}", deed, key);
}
// A button that has to be held, as a dialog's prompt: "hold X".
inline std::string hold(std::string_view input) { return std::format("hold {}", input); }

// ---- Navigation ----
inline constexpr std::array<std::string_view, 8> directions = {
    "ahead", "ahead right", "right", "behind right", "behind", "behind left", "left", "ahead left"};
inline constexpr std::array<std::string_view, 8> compass_points = {
    "north", "northeast", "east", "southeast", "south", "southwest", "west", "northwest"};
inline constexpr std::string_view above = "above";
inline constexpr std::string_view below = "below";
inline constexpr std::string_view here = "here";
inline std::string metres(int m) { return m == 1 ? std::string("1 metre") : std::format("{} metres", m); }
// An encounter's enemies of one kind: "Portier", "2 Lancelier".
inline std::string enemy_count(std::string_view name, int n) { return n > 1 ? std::format("{} {}", n, name) : std::string(name); }
// The scanner's height: "18 metres up", "6 metres down".
inline std::string height(int m, bool up) { return std::format("{} {}", metres(m), up ? "up" : "down"); }
inline std::string facing(std::string_view compass) { return std::format("Facing {}", compass); }
// The game's pace changed (its Toggle Walk).
inline std::string_view pace(bool walking) { return walking ? "Walking" : "Running"; }
// The game holds the camera still (Lost Woods): it can't be turned.
inline constexpr std::string_view fixed_camera = "Fixed camera";
inline std::string facing(std::string_view compass, bool fixed) {
    return fixed ? std::format("{}, facing {}", fixed_camera, compass) : facing(compass);
}

// Scanner categories, in the order next category cycles through them.
inline constexpr std::array<std::string_view, 9> categories = {"Everything", "People", "Objects", "Exits", "Enemies", "Story triggers", "Flags", "Marks", "Hidden"};
inline std::string category(std::string_view name, size_t count) {
    return count ? std::format("{}, {}", name, count) : std::format("{}, none nearby", name);
}
inline constexpr std::string_view boss = "boss";
inline constexpr std::string_view unavailable = "unavailable";
inline std::string exit_to(std::string_view area) { return std::format("Exit to {}", area); }
inline constexpr std::string_view exit_unnamed = "Exit";
inline constexpr std::string_view exit_start = "Entrance";  // a way out too, where a level has one at each end
inline constexpr std::string_view exit_far = "Exit";
// The world map's level entrances. Named once the game would name them (nav.cpp, entrance_named).
inline std::string entrance_to(std::string_view level) { return std::format("{} entrance", level); }
inline std::string exit_of(std::string_view level) { return std::format("{} exit", level); }
inline constexpr std::string_view entrance_unknown = "Unknown entrance";
inline constexpr std::string_view entrance_objective = "objective";
// The entrance's smoke: the game colours it by the level's difficulty for the party.
inline constexpr std::string_view smoke_red = "red smoke";
inline constexpr std::string_view smoke_blue = "blue smoke";
inline constexpr std::string_view chest = "Chest";
// Spots that start a conversation with nobody set up there, by their conversation's class: what's seen there, and whether
// it's a thing or people (docs/navigation.md, "Names from the conversation"). The masks and canvases are deliberately not
// told apart by what they stand for, which would give it away; nor do the pots say who is in them.
struct TalkSpot {
    std::string_view conversation, name;
    bool thing;
};
inline constexpr TalkSpot talk_spots[] = {
    {"BP_Dialogue_Boulangerie_C", "Bakery stall", true},
    {"BP_Dialogue_MainPlaza_Furnitures_C", "Abandoned furniture", true},
    {"BP_Dialogue_FirstPlaza_Flowers_C", "Flower stall", true},
    {"BP_Dialogue_Harbour_FlowersRemaining_C", "Flower stall", true},
    {"BP_Dialogue_WayDown_FlowerMarket_C", "Flower market", true},
    {"BP_Dialogue_Gardens_GustaveFlower_C", "Flower", true},
    {"BP_Dialogue_Harbour_HotelLove_C", "Hotel", true},
    {"BP_Dialogue_MainPlaza_Trashcan_C", "Trashcan", true},
    {"BP_Dialogue_MainPlaza_Trashcan_useless_C", "Trashcan Useless", true},
    {"BP_Dialogue_Harbour_GommageStarts_C", "Way to the harbour", true},
    {"BP_Dialogue_LumiereAct3_Exp60Journal_C", "Something in the water", true},
    {"BP_Dialogue_Lumiere_Act3_EndingChoice_C", "Final choice", true},
    {"BP_Dialogue_WayDown_Family_C", "Family", false},
    {"BP_Dialogue_MainPlaza_Arrival_C", "Crowd", false},
    {"BP_Dialogue_Harbour_Main_C", "Harbour crowd", false},
    {"BP_Dialogue_Harbour_Crowd_Left_C", "Harbour crowd", false},
    {"BP_Dialogue_Harbour_CrowdRight_C", "Harbour crowd", false},
    {"BP_Dialogue_WayDown_ExpeditionRecruiters_C", "Expedition recruiters", false},
    {"BP_Dialogue_Lumiere_Act3_FacelessBoyEnd_C", "Faceless Boy", false},
    {"BP_Dialogue_AliciaCanvas_C", "Canvas on an easel", true},
    {"BP_Dialogue_AliciaFamilyPortrait_C", "Family portrait", true},
    {"BP_Dialogue_AliciaGallery_C", "Paintings", true},
    {"BP_Dialogue_AliciaInstruments_C", "Harp and piano", true},
    {"BP_Dialogue_AliciaManorDoor_C", "Front door", true},
    {"BP_Dialogue_AliciaPets_C", "Pets by the fire", true},
    {"BP_Dialogue_AliciaReno_C", "Fire-damaged wall", true},
    {"BP_Dialogue_ManorCanvasFamily_C", "Picture frame", true},
    {"BP_Dialogue_Manor_Wardrobe_C", "Wardrobe", true},
    {"BP_Dialogue_Manor_Obscur_C", "Dead creature", true},
    {"BP_Dialogue_Mask_Anger_C", "Mask", true},
    {"BP_Dialogue_Mask_Joy_C", "Mask", true},
    {"BP_Dialogue_Mask_Sadness_C", "Mask", true},
    {"BP_Dialog_Frame_CleasTower_C", "Trial frame", true},
    {"BP_Dialog_AlphaCanvas_CleasTower_Dualliste_C", "Canvas", true},
    {"BP_Dialog_AlphaCanvas_CleasTower_Clea_C", "Canvas", true},
    {"BP_Dialog_AlphaCanvas_CleasTower_Lampmaster_C", "Canvas", true},
    {"BP_Dialog_AlphaCanvas_CleasTower_Simon_C", "Canvas", true},
    {"BP_Dialogue_CLeaFlyingHouse_MainDoor_C", "Front door", true},
    {"BP_Dialogue_CleaWorkshop_MainQuest_C", "Statue of a beast", true},
    {"BP_Dialog_MonolithInterior_TeleportToMonolith_C", "Monolith entrance", true},
    {"BP_Dialogue_MonolithSmallLevel_CanvasFamily_C", "Family portrait", true},
    {"BP_Dialogue_MimeChromaZoneEntrance_C", "Chroma door", true},
    {"BP_Dialogue_RF_Reward_C", "Swirling paint", true},
    {"BP_Dialogue_ResurrectionGestral_C", "Sacred River", true},
    {"BP_Dialogue_DarkGestralArena_Pots_C", "Pots", true},
    {"BP_Dialogue_SireneDress_Gate_C", "Gate", true},
    {"BP_Dialogue_VD_BirthdayDoor_C", "Birthday cake", true},
    {"BP_Dialogue_OsquioRematch_C", "Chroma remains", true},
    {"BP_Dialogue_TheAbyss_SimonP2Rematch_C", "Chroma remains", true},
    {"BP_Dialogue_Reacher_OrphelinWorkshop_C", "Orphelin", false},
    {"BP_Dialog_OrangeForest_SapWoman_C", "Lady of Sap", false},
    {"BP_Dialog_VD_Gestral_Ride_Queue_C", "Queue of gestrals", false},
    {"BP_DS_VD_OsquioPoem_C", "Osquio", false},
};
inline constexpr std::string_view gramophone = "Gramophone";
inline constexpr std::string_view moving_platform = "Moving platform";
// Platforms the player rides, by what they look like.
inline constexpr std::string_view ride_elevator = "Elevator";
inline constexpr std::string_view ride_balloon = "Hot-air balloon";
inline constexpr std::string_view ride_locomotive = "Locomotive";
inline constexpr std::string_view ride_jellyfish = "Jellyfish";  // as in world_target_words
// The map screen.
inline std::string map_opened(size_t places) {
    return places == 0 ? std::string("Map, no places on it yet") : std::format("Map, {} {}", places, places == 1 ? "place" : "places");
}
inline constexpr std::string_view map_close_first = "Close the map first.";
// Camping, as the world map's prompt shows it. The button only the first time.
inline constexpr std::string_view can_camp = "Can camp";
inline constexpr std::string_view cannot_camp = "Can't camp";
// Esquie, as the prompt beside it shows him.
inline constexpr std::string_view can_ride = "Can summon Esquie";
inline constexpr std::string_view cannot_ride = "Can't summon Esquie";
inline constexpr std::string_view can_dismount = "Can dismount";
inline constexpr std::string_view cannot_dismount = "Can't dismount";
inline constexpr std::string_view can_take_off = "Can take off";
inline constexpr std::string_view cannot_take_off = "Can't take off";
inline constexpr std::string_view can_land = "Can land";
inline constexpr std::string_view cannot_land = "Can't land";
inline constexpr std::string_view fly_up = "up";
inline constexpr std::string_view fly_down = "down";
// The world map's bridges, switched on from one end.
inline constexpr std::string_view bridge = "Bridge";
inline constexpr std::string_view bridge_on = "activated";
inline constexpr std::string_view bridge_off = "not activated";
inline constexpr std::string_view nothing_selected = "Nothing selected. Pick an item first.";
// The objective command: the game's objective text, then where the nearest story point is. The
// story point is selected, so guide me and autowalk go to it.
inline constexpr std::string_view objective_target = "story point";
inline constexpr std::string_view objective_unknown = "No objective shown.";
inline constexpr std::string_view objective_no_place = "No story point nearby.";
inline std::string objective_place(std::string_view where) { return std::format("Story point {}", where); }
inline constexpr std::string_view not_in_world = "Not available here.";
inline constexpr std::string_view target_gone = "The target is gone.";

inline std::string guiding_to(std::string_view name) { return std::format("Guiding to {}", name); }
inline std::string arrived(std::string_view name) { return std::format("Arrived at {}", name); }
inline std::string walking_to(std::string_view name) { return std::format("Walking to {}", name); }
inline constexpr std::string_view walk_stuck = "Auto walk stopped; it can't get closer.";
inline constexpr std::string_view stopped = "Stopped.";
inline constexpr std::string_view top_end = "top";
inline constexpr std::string_view bottom_end = "bottom";
inline std::string press_to_interact(std::string_view button) { return std::format("{} to interact.", button); }

// ---- Routes on the mod's own map ----
inline constexpr std::string_view route_searching = "Still looking for a way.";
inline constexpr std::string_view route_none = "No way found yet; pointing straight at it.";
inline constexpr std::string_view route_partial = "No full route found; going as far as I can.";
// The search ran out of time: autowalk or guide goes on with what it has while it keeps looking.
inline constexpr std::string_view route_partial_looking = "No full route yet; going as far as I can.";
// On the world map, while it looks for a way that can be walked (or ridden): one there is, if not for what `past` names.
inline std::string route_past_looking(std::string_view past) { return std::format("There's a way, {}. Still looking for another.", past); }
inline std::string route_past(std::string_view past) { return std::format("The full way is {}.", past); }
inline constexpr std::string_view route_full_found = "Full route found.";
inline constexpr std::string_view route_shorter = "Shorter way found.";
inline constexpr std::string_view route_no_further = "Can't find a way any further.";
// Something to smash shuts the only way: said when the route is found ("crate"), and at its end with where it is.
inline std::string way_blocked(std::string_view what) { return std::format("The way there is blocked: {}. Going up to it.", what); }
inline std::string blocks_the_way(std::string_view what, std::string_view where) { return std::format("In the way: {}, {}", what, where); }
// What stops it there, on the world map.
inline constexpr std::string_view rough_ground = "rough ground in the way";
inline constexpr std::string_view water_ahead = "water in the way";
inline constexpr std::string_view deep_water_ahead = "deep water in the way";
// Getting on or off Esquie with guide on.
inline constexpr std::string_view new_route_riding = "Riding, new route";
inline constexpr std::string_view new_route_walking = "On foot, new route";
inline constexpr std::string_view new_route_flying = "Flying, straight to it";
inline constexpr std::string_view new_route_landed = "Landed, new route";
inline constexpr std::string_view autowalk_needs_pad = "Autowalk needs a controller connected";
inline constexpr std::string_view no_autowalk_riding = "No autowalk while riding";
// After route_no_further, when the target is overhead or underfoot: "it's 3 metres above".
inline std::string target_height(int m, bool up) { return std::format("it's {} {}", metres(m), up ? above : below); }
// Flying: the target's height from the player ("40 metres below"), being over it, and the player's own height.
inline std::string height_off(int m, bool up) { return std::format("{} {}", metres(m), up ? above : below); }
inline std::string flying_over(std::string_view name) { return std::format("Over {}", name); }
// Something solid between the player and the target, in the air.
inline std::string go_up(int m) { return std::format("Go up, about {}", metres(m)); }
inline constexpr std::string_view high_enough = "High enough";
inline constexpr std::string_view round_left = "Blocked ahead, go round to the left";
inline constexpr std::string_view round_right = "Blocked ahead, go round to the right";
inline constexpr std::string_view blocked_ahead = "Blocked ahead";
inline std::string own_height(int m, bool water) { return std::format("{} above the {}", metres(m), water ? "water" : "ground"); }
inline constexpr std::string_view move_failed = "That didn't work; trying another way.";
inline constexpr std::string_view jump_help_failed = "That didn't work.";
// Autowalk couldn't move on along a climbing wall: the player climbs on, with the ways said.
// A falling boulder hit the climber: they drop to the ground.
inline constexpr std::string_view knocked_off = "Knocked off.";
inline constexpr std::string_view climb_yours = "Autowalk stopped on the wall; climbing is yours.";
// Moves, as the guide names them. Buttons are the player's own button names.
inline std::string drop_down(int m) { return std::format("drop down, about {}", metres(m)); }
// Onto a ledge short enough to overshoot at the usual pace.
inline std::string drop_ledge(int m, int past) { return std::format("drop down, about {} to a ledge, {} if you miss it", metres(m), past); }
// Guide, when the player is held up at a step too high to walk up.
inline std::string jump_step(std::string_view jump) { return std::format("jump up the step, {}", jump); }
// Platforms that go to and fro, and wheels that turn (Gestral Beach). Guide, before a jump onto such a platform;
// aboard; and on stepping onto a wheel.
inline std::string when_platform(std::string_view move) { return std::format("when the platform is close, {}", move); }
inline constexpr std::string_view ride_across = "ride across";
inline std::string ride_then(std::string_view move) { return std::format("Ride across, then {}", move); }
inline std::string_view spinning(bool right) { return right ? "Spinning, turning right" : "Spinning, turning left"; }
// Fell where the game puts the player back at the start.
inline constexpr std::string_view sent_back = "Back at the start";
// A long fall onto something lower: how much height it lost.
inline std::string fell(int m) { return std::format("Fell {}", metres(m)); }
inline std::string climb_ledge(std::string_view jump) { return std::format("climb the ledge, {}", jump); }
// over: something standing in the way rather than a gap.
inline std::string jump_gap(std::string_view jump, bool over) { return std::format("{}, {}", over ? "jump over it" : "jump the gap", jump); }
// From standing still at the edge: stop, then jump with the stick held towards the landing.
inline std::string stand_jump(std::string_view jump, bool over) {
    return std::format("{}, then {}, stick towards it", over ? "stop at it" : "walk to the edge and stop", over ? std::format("jump over, {}", jump) : std::format("jump, {}", jump));
}
// A jump onto a ledge above the jump's height: the game climbs it in the air with the stick held on.
inline std::string jump_climb(std::string_view jump, bool standing) {
    return std::format("{}jump across and climb the ledge, {}, stick towards it", standing ? "walk to the edge and stop, then " : "", jump);
}
inline std::string sprint_jump_climb(std::string_view sprint, std::string_view jump, bool hold) {
    return std::format("sprint jump across and climb the ledge: {} {}, {} at the edge, stick towards it", hold ? "hold" : "press", sprint, jump);
}
// Before a running jump with little room to speed up (a column's top): how far back to start it.
inline std::string runup_back(int metres) { return std::format("back up {} {}, then ", metres, metres == 1 ? "metre" : "metres"); }
// hold: the game's sprint is held (its default); otherwise a press starts it.
inline std::string sprint_jump_gap(std::string_view sprint, std::string_view jump, bool hold, bool over) {
    return std::format("sprint jump {}: {} {}, {} at the {}", over ? "over it" : "the gap", hold ? "hold" : "press", sprint, jump,
                       over ? "take-off" : "edge");
}
// A door that opens from this side.
inline std::string open_door(std::string_view interact) { return std::format("open the door, {}", interact); }
// A short-jump spot starts by itself when walked into (BP_ShortJumper overlap): no button.
inline constexpr std::string_view jump_spot = "jump spot, walk into it";
inline constexpr std::string_view ladder = "ladder";
inline constexpr std::string_view rope = "rope";
inline constexpr std::string_view grapple_point = "grapple point";
// Square pressed at a grapple point that isn't on screen: the game ignores it.
inline constexpr std::string_view grapple_unseen = "Grapple point not in view. Turn the camera to it.";
inline constexpr std::string_view climbing_wall = "climbing wall";
inline constexpr std::string_view expedition_flag = "Expedition flag";
inline constexpr std::string_view flag_unused = "not used yet";
inline std::string named_flag(std::string_view area) { return std::format("{}, expedition flag", area); }
// Where am I: "Ancient Sanctuary. Sanctuary Maze, 60 metres, northwest. Ways on: ahead, wide; left, narrow."
inline std::string near_place(std::string_view name) { return std::format("Near {}", name); }
inline constexpr std::string_view place_unknown = "No named place nearby";
inline std::string sentences(const std::vector<std::string>& parts) {
    std::string s;
    for (const auto& p : parts) {
        if (!p.empty()) s += (s.empty() ? "" : ". ") + p;
    }
    return s;
}
inline std::string ways_on(const std::vector<std::string>& ways) {
    std::string s;
    for (const auto& w : ways) s += (s.empty() ? "Ways on: " : "; ") + w;
    return s;
}
inline constexpr std::string_view way_jump = "jump spot";
inline constexpr std::string_view way_low = "low";
inline constexpr std::string_view way_narrow = "narrow";
inline constexpr std::string_view way_wide = "wide";
inline constexpr std::string_view way_up = "going up";
inline constexpr std::string_view way_down = "going down";
inline constexpr std::string_view way_drop = "down a ledge";
inline constexpr std::string_view way_walked = "walked";
inline constexpr std::string_view way_back = "where you came from";
inline std::string leads(std::string_view thing, bool up) { return std::format("{} {}", thing, up ? "up" : "down"); }
// Plugs in a passage that only Paint Break (a free-aim upgrade) breaks; Verso's drawing uses a candy jar.
inline constexpr std::string_view painted_boulder = "painted boulder";
inline constexpr std::string_view candy_jar = "candy jar";
// A paint cage round a chest, and the locks that hold it: each one shot strips a layer off the cage.
// Verso's drawing has balloons for locks.
inline constexpr std::string_view paint_cage = "Paint cage";
inline constexpr std::string_view cage_lock = "Cage lock";
inline constexpr std::string_view cage_balloon = "Balloon";
inline std::string locks_left(int n) { return n == 1 ? std::string("1 lock left") : std::format("{} locks left", n); }
inline constexpr std::string_view cage_open = "Paint cage open";
inline constexpr std::string_view in_paint_cage = "in paint cage";
inline constexpr std::string_view in_sight = "in sight";
// Pétanks: Nevrons that run away, and the glowing base each has to be driven onto. By E_PetankType.
inline constexpr std::array<std::string_view, 7> petank_colours = {"", "blue", "green", "yellow", "orange", "red", "violet"};
inline constexpr std::string_view petank_base = "Pétank base";
inline constexpr std::string_view base_dark = "dark";
inline constexpr std::string_view petank_on_base = "on its base";
inline constexpr std::string_view petank_running = "running";
inline constexpr std::string_view petank_reached_base = "Pétank on its base";
// The chase, as guide and autowalk go: which side to be on, and what it does.
inline constexpr std::string_view chase_behind = "Going round it";
inline constexpr std::string_view chase_push = "Now straight at it";
inline constexpr std::string_view chase_running = "It's running";
inline constexpr std::string_view chase_on_base = "It's on its base. Walk into it";
// Doors, gates and the switches that work them.
inline constexpr std::string_view door = "Door";
inline constexpr std::string_view wardrobe = "Wardrobe";
inline constexpr std::string_view gate = "Gate";
inline constexpr std::string_view barrier = "Barrier";
inline constexpr std::string_view door_open = "open";
inline constexpr std::string_view door_closed = "closed";
inline constexpr std::string_view gate_partly_open = "partly open";
inline constexpr std::string_view door_locked = "locked from this side";
// Where a thing is that can't be walked to: in the scanner's list, and when guide or autowalk is asked.
inline constexpr std::string_view behind_door = "behind a closed door";
inline constexpr std::string_view behind_gate = "behind a closed gate";
inline constexpr std::string_view behind_barrier = "behind a barrier";
inline constexpr std::string_view no_way = "no way found";
// On the world map: there would be a way, but for this.
inline constexpr std::string_view past_rough = "past rough ground";
inline constexpr std::string_view past_water = "across water";
inline constexpr std::string_view past_deep_water = "across deep water";
inline std::string cant_reach(std::string_view name, std::string_view why, std::string_view where) {
    return where.empty() ? std::format("{}, {}. Again to try anyway.", name, why) : std::format("{}, {}, {}. Again to try anyway.", name, why, where);
}
// After an item's direction, when the way there is much longer than the straight line.
inline std::string to_walk(int m) { return std::format("about {} to walk", metres(m)); }
inline std::string within_reach(size_t n) { return std::format("{} within reach", n); }
// The manor's rooms: the spot the game's own arrival point stands on, and the door that leads there.
// Named by kind only: the game's own tags give the story away.
struct Room {
    double x, y, z;
    std::string_view name, door, door_name;
};
inline constexpr std::array<Room, 9> manor_rooms = {{
    {1783.6, 10071.9, 127.2, "Kitchen", "1887433314", "Kitchen door"},
    {3374.8, 9869.2, 176.7, "Library", "1817999229", "Library door"},
    {4459.5, 10522.9, 948.5, "Bathroom", "1284543040", "Bathroom door"},
    {4535, 5839.9, 1367.8, "Bedroom", "1828684318", "Bedroom door"},
    {5004.3, 8241.8, 1368.2, "Bedroom", "1700999317", "Bedroom door"},
    {4252.6, 3578.1, 1385.6, "Bedroom", "1858694319", "Bedroom door"},
    {1176.5, 10142.3, 1528.3, "Bedroom", "", ""},
    {2664.7, 8249, 2335, "Workshop", "", ""},
    {2503.8, 11656.7, 186.1, "Entrance hall", "", ""},
}};
inline constexpr std::string_view something_moved = "Something moved";
inline constexpr std::string_view switch_used = "used";
inline constexpr std::string_view rope_rolled_up = "not let down yet";
// Part of a switch's model name -> what it looks like. Every model the levels use (2026-12-20).
inline constexpr std::array<std::pair<std::string_view, std::string_view>, 6> switch_meshes = {{
    {"Lever_final", "Lever"}, {"Bougeoir", "Candlestick"}, {"Buste_", "Broken bust"}, {"SM_Pan_", "Pan"},
    {"SM_Ornament", "Ornament"}, {"SM_Books", "Book"},
}};
inline constexpr std::string_view switch_unknown = "Object";
// Ways on from a handhold, in WallDir's order (clockwise from up).
inline constexpr std::array<std::string_view, 8> wall_dirs = {"up", "up right", "right", "down right", "down", "down left", "left", "up left"};
// On a handhold: the ways to other holds ("up, left"), then getting off if this hold allows it.
inline std::string climb_ways(std::string_view ways, bool off_up, bool off_down) {
    std::string s(ways);
    auto add = [&](std::string_view part) { s += s.empty() ? std::string(part) : std::format(". {}", part); };
    if (off_up) add("push up to get off");
    if (off_down) add("push down to get off");
    return s.empty() ? std::string("no way on") : s;
}
inline constexpr std::string_view going_up = "up";
inline constexpr std::string_view going_down = "down";
inline std::string use_point(std::string_view what, std::string_view direction, std::string_view interact) {
    return direction.empty() ? std::format("{}, {}", what, interact) : std::format("{} {}, {}", what, direction, interact);
}
inline std::string ahead_in(int m, std::string_view what) { return std::format("In {}, {}", metres(m), what); }
inline std::string now(std::string_view what) { return std::format("Now: {}", what); }

// Ledge guard and sound cues.
inline constexpr std::string_view ledge_guard_on = "Ledge guard on.";
inline constexpr std::string_view ledge_guard_off = "Ledge guard off.";
inline constexpr std::string_view cues_off = "Navigation sounds are off in the settings.";
// Without the group they're listed in (SettingsMenu, sound_groups).
inline constexpr std::array<std::string_view, 42> cue_names = {
    "edge warning", "warning for a drop that sends you back to a checkpoint", "jump coming up", "ladder, rope, grapple or climbing wall coming up",
    "beacon, towards the next turn", "arrived",
    "a climbing wall: a way on from your handhold, one each, panned left or right and higher for up",
    "gradient attack, counter it",
    "jump counter, press now", "Q T E, window open", "Q T E, perfect zone, press now",
    "free aim: tone from the nearest target, higher when it's above, quicker when you're close", "free aim: on target",
    "wall ahead", "wall to the right", "wall to the left", "wall behind",
    "loot", "something to use", "a person", "an exit",
    "a crate, barrel or lamp to smash",
    "a Pétank, quicker while it runs", "a Pétank's glowing base",
    "an enemy, from its direction: slow in explore, quicker from the assist once it's within strike reach",
    "assist: dodge or parry now", "an attack to jump, now with the dodge and parry cue on, in about a second with it off",
    "a fork, one for each way on, from its direction",
    "narrow ground: the side you're drifting to, higher towards the edge", "a moving platform within a jump", "a moving platform leaving",
    "a boulder falling from above, from the side it's on; its pitch drops until it reaches you", "a boulder has gone past you",
    "a ball on its way, from the side it will land on", "a fireball, twice the damage",
    "four beats as the ball comes, the last as it comes into reach",
    "a beat with you in place to strike it straight ahead",
    "on the world map: rough ground, in place of a wall", "on the world map: water, in place of a wall",
    "a cutscene starts", "a cutscene is over and you have control again",
    "waypoint reached, a turn or a jump or climb done"};

// ---- Beach volleyball ----
inline std::string volley_start(int mine, int theirs) { return std::format("Your raft {}, enemy raft {}", mine, theirs); }
inline std::string volley_raft(bool mine, int left) {
    const std::string_view raft = mine ? "Your raft" : "Enemy raft";
    return left > 0 ? std::format("{} {}", raft, left) : std::format("{} destroyed", raft);
}

// ---- The race on Gestral Beach ----
inline constexpr std::string_view finish_line = "Finish line";
// As the clock passes each medal's time: 0 gold, 1 silver, 2 bronze.
inline std::string race_past(size_t medal) {
    constexpr std::array<std::string_view, 3> medals = {"gold", "silver", "bronze"};
    return std::format("Too late for {}", medals.at(medal));
}
inline constexpr std::string_view race_cancelled = "Race cancelled";
inline std::string race_time(int seconds) { return seconds == 1 ? std::string("1 second") : std::format("{} seconds", seconds); }

// ---- Explore mode ----
inline constexpr std::string_view explore_on = "Explore sounds on.";
inline constexpr std::string_view explore_off = "Explore sounds off.";
inline constexpr std::string_view mark = "Mark";
inline constexpr std::string_view mark_prompt = "Name the mark. Enter saves, Escape cancels.";
inline std::string rename_prompt(std::string_view name) { return std::format("Rename {}. Enter saves, Escape cancels.", name); }
inline std::string marked(std::string_view name) { return std::format("Marked {}", name); }
inline std::string renamed(std::string_view name) { return std::format("Renamed {}", name); }
inline std::string delete_again(std::string_view name) { return std::format("Press again to delete {}", name); }
inline std::string mark_deleted(std::string_view name) { return std::format("{} deleted", name); }
inline constexpr std::string_view no_mark_selected = "Select a mark first, in the Marks category.";
inline constexpr std::string_view marks_unsaved = "Couldn't save the marks file.";
// Taking one person or thing out of the lists and the explore sounds, and putting it back.
inline std::string now_hidden(std::string_view name) { return std::format("{} hidden", name); }
inline std::string now_unhidden(std::string_view name) { return std::format("{} unhidden", name); }
inline std::string cant_hide(std::string_view name) { return std::format("{} can't be hidden", name); }
inline constexpr std::string_view hidden_unsaved = "Couldn't save the hidden items file.";
// The nearest unexplored spot: "Unexplored spot, 40 metres, ahead left". Pressed again soon: the next nearest.
inline constexpr std::string_view unexplored_spot = "Unexplored spot";
// The one selected or guided to counts as explored now, though the player isn't right at it.
inline constexpr std::string_view unexplored_done = "Spot explored";
inline constexpr std::string_view unexplored_none = "Nothing unexplored that I know of";
inline constexpr std::string_view unexplored_looking = "still looking around";
inline constexpr std::string_view unexplored_not_here = "Unexplored spots aren't kept here";
inline std::string unexplored_shut(std::string_view what) { return std::format("Unexplored, {}", what); }
// Travel on the world map (an assist).
inline constexpr std::string_view travel_off = "Travel is off. It's under Assists in the settings.";
inline constexpr std::string_view travel_map_only = "Travel only works on the world map.";
inline constexpr std::string_view travel_pick = "Select an entrance first, in the Exits category.";
inline constexpr std::string_view travel_riding = "Get off Esquie first.";
inline constexpr std::string_view travel_not_now = "Can't travel right now.";
inline constexpr std::string_view travel_not_been = "You haven't been there yet.";
// Its level was visited, but the level has several entrances and the mod hasn't seen the player at this one.
inline constexpr std::string_view travel_not_seen = "Not known as visited. Walk up to it once first.";
inline constexpr std::string_view travel_failed = "Travel didn't work.";
inline std::string travel_again(std::string_view name) { return std::format("Press again to travel to {}", name); }
inline std::string travelling(std::string_view name) { return std::format("Travelling to {}", name); }
inline std::string travelled(std::string_view name) { return std::format("At {}", name); }
// The text prompt.
inline constexpr std::string_view char_space = "space";
inline constexpr std::string_view text_blank = "blank";
inline constexpr std::string_view text_full = "Name is full";

// ---- Updater (src/update/: a Windows dialog before the game window, read by the screen reader) ----
inline constexpr std::string_view update_title = "Painted Access update";
inline std::string update_available(std::string_view latest, std::string_view installed) {
    return std::format("Painted Access {} is available. You have {}.", latest, installed);
}
inline std::string update_version_heading(std::string_view version) { return std::format("Version {}", version); }
// Dialog controls; '&' marks the access key.
inline constexpr std::string_view update_changes_label = "&Changes";
inline constexpr std::string_view update_install = "&Update and restart";
inline constexpr std::string_view update_skip = "&Skip this version";
inline constexpr std::string_view update_later = "&Not now";
inline constexpr std::string_view update_downloading = "Downloading...";
inline std::string update_download_failed(std::string_view reason) {
    return std::format("The update could not be downloaded: {}. The game will start with this version.", reason);
}
inline constexpr std::string_view update_bad_checksum = "the file didn't match its checksum";
inline constexpr std::string_view update_no_helper = "the installer could not be started";
// The settings menu's "Check for updates now". The dialog itself waits for the next start.
inline constexpr std::string_view update_checking = "Checking for updates";
inline std::string update_found(std::string_view latest) {
    return std::format("Painted Access {} is available. Restart the game to see what's changed and install it.", latest);
}
inline std::string update_none(std::string_view installed) { return std::format("No newer version. You have {}.", installed); }
inline constexpr std::string_view update_check_failed = "Couldn't check for updates. The log says why.";
inline constexpr std::string_view update_dev_build = "This is a development build, which doesn't update.";
// The ready-made maps (src/update/maps.cpp): the question before the game window, the settings menu's "Download ready-made maps",
// and what's said as they come.
inline std::string megabytes(uint64_t bytes) {
    return bytes < 1'000'000 ? std::string("less than 1 megabyte") : std::format("{} MB", (bytes + 500'000) / 1'000'000);
}
inline std::string maps_question(uint64_t bytes) {
    return std::format(
        "Painted Access has ready-made maps of the game's levels ({}). With them, guide and autowalk find routes much faster.\n\n"
        "You can wait for the maps to finish downloading, or start the game now and download them while you play. If you play now, "
        "each map works as soon as it has arrived, also for the area you're in. Until then, finding routes there is slower.\n\n"
        "You can also download them later, in the Updates category of the mod's settings.",
        megabytes(bytes));
}
inline constexpr std::string_view maps_wait = "&Download, then start the game";
inline constexpr std::string_view maps_play = "Download while I &play";
inline constexpr std::string_view maps_not_now = "&Not now";
inline constexpr std::string_view maps_start_now = "&Start the game now and keep downloading";
inline constexpr std::string_view maps_title = "Painted Access maps";
inline constexpr std::string_view maps_checking = "Checking for maps";
inline std::string maps_downloading(size_t count, uint64_t bytes) {
    return std::format("Downloading {} map{}, {}", count, count == 1 ? "" : "s", megabytes(bytes));
}
inline std::string maps_percent(int value) { return std::format("downloading, {}", percent(value)); }  // the entry's state
// By size alone: the last dozen maps are tiny, and "97 percent, 57 of 68 done" sounded wrong (2026-12-30).
inline std::string maps_progress(int value, uint64_t came, uint64_t all) {
    return std::format("Downloading maps, {}, {} of {}", percent(value), ((came < all ? came : all) + 500'000) / 1'000'000, megabytes(all));
}
inline constexpr std::string_view maps_done = "Maps downloaded";
inline constexpr std::string_view maps_up_to_date = "You have all the maps";
inline std::string maps_failed(size_t count) {
    return std::format("{} map{} couldn't be downloaded. The mod tries again when the game next starts.", count, count == 1 ? "" : "s");
}
inline constexpr std::string_view maps_no_list = "Couldn't check for maps. The log says why.";
inline constexpr std::string_view maps_dev_build = "This is a development build, which doesn't download maps.";
// Spoken at the next start when an update was started but the version didn't change.
inline std::string update_install_failed(std::string_view wanted, std::string_view running) {
    return std::format(
        "The update to Painted Access {} didn't install, so you're still on {}. paintedaccess-install.log in the paintedaccess folder "
        "says why.",
        wanted, running);
}
// April 1st: the update window offers this version, which doesn't exist (update.cpp, april_fools).
inline constexpr std::string_view april_version = "4.1";
inline constexpr std::string_view april_notes =
    "- Esquie has been rebalanced. He now falls over less.\n"
    "- Fixed a bug where Gustave's arm was better at the game than you are.\n"
    "- Autowalk now asks \"are we there yet?\" every four metres. This can't be turned off.\n"
    "- Mimes are now fully voiced.\n"
    "- The ledge guard will no longer hold you back if it feels you deserve it.\n"
    "- Parry windows are 40% more judgemental. Miss one and the enemy sighs.\n"
    "- The baguette has been modified. It is still a weapon. It is now also lunch.\n"
    "- The scanner now lists your regrets, nearest first.\n"
    "- Monoco's haircuts have been moved to a separate 90 gigabyte download.\n"
    "- Removed the Paintress. Everyone lives. The game is now eleven minutes long.\n"
    "- Known issue: whee is occasionally followed by whoo.\n";
inline constexpr std::string_view april_reveal =
    "April Fools! There is no version 4.1, and nothing was changed. The baguette remains just a weapon.";

}  // namespace e33::strings
