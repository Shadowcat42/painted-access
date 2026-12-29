// Text cleanup for anything read out of the game before it is spoken.
#pragma once

#include <optional>
#include <string>
#include <vector>
#include <string_view>

namespace e33::core {

// Removes Unreal rich-text markup: `<Style>text</>`, `<img id="x"/>`, `<Tag attr="v">`.
// A '<' that does not start a tag (e.g. "a < b") is kept.
std::string strip_rich_text(std::string_view in);

// Turns runs of whitespace (including newlines and tabs) into one space and trims both ends.
std::string collapse_whitespace(std::string_view in);

// Rich text shows controller and keyboard buttons as inline icon tags (`<img id="..."/>` and the
// like). A resolver turns such a self-closing tag (given whole, without the angle brackets) into
// words, e.g. "R1"; empty means unknown, and the icon is dropped. Set once by the ui layer, which
// knows the game's bindings. Called on the thread that cleans the text.
using IconResolver = std::string (*)(std::string_view tag);
void set_icon_resolver(IconResolver r);

// strip_rich_text followed by collapse_whitespace: the normal path for game text.
std::string clean_game_text(std::string_view in);

// Splits text into sentences for line-by-line review: after ". ", "! " or "? ", and at line
// breaks. Trims each; drops empties.
std::vector<std::string> sentences(std::string_view in);

// A game description as review lines: its line breaks kept (they separate sentences the game
// writes without a full stop), each line cleaned of markup, then split into sentences.
std::vector<std::string> description_lines(std::string_view raw);

// Stain icons, from the textures drawn, as words: {FIRE, WATER, WATER} -> "Fire Stain, 2 Ice
// Stains". Empty if none is known.
std::string stains_from_textures(const std::vector<std::string>& textures);

// The single icon a skill card adds for its character's mechanic, from its texture: "T_UI_Offensive"
// (Maelle) -> "switches to Offensive Stance", "T_UI_VersoRank_B" -> "Rank B". Empty if unknown.
std::string skill_icon(std::string_view texture);

// A weapon's element icon, from its texture: "T_HUD_Icon_Element_LIGHTNING" -> "Lightning".
std::string element_from_texture(std::string_view texture);

// A tint's icon, from its texture: "T_UI_HealingTintB" -> "Small Healing Tint" (A: no size, S:
// Strong), the names DT_Items_Consumables gives the items drawn with them.
std::string tint_from_texture(std::string_view texture);

// The whole number in a piece of the game's text: "15,885" -> 15885, "x5" -> 5; whatever separates
// the thousands is skipped. Nothing if it has no digits ("?", an infinity sign).
std::optional<long long> shown_number(std::string_view in);

// What differs between a card's lines before and after an upgrade: "Power 83" and "Power 110" ->
// "Power 83 to 110"; "locked, Level 4, ..." and "Level 4, ..." -> "unlocks Level 4, ...". Lines that
// stay the same are left out. If the cards don't line up, the new lines as they are.
std::vector<std::string> changed_lines(const std::vector<std::string>& before, const std::vector<std::string>& after);

// ASCII case-insensitive equality; enough for de-duplicating label parts.
bool iequals(std::string_view a, std::string_view b);
// Whether `part` is somewhere in `whole`, ASCII case ignored; an empty part always is.
bool contains_ignoring_case(std::string_view whole, std::string_view part);

// A gauge as the HUD lays it out in separate text pieces, "3, /10", read as "3 of 10".
// Anything else comes back unchanged.
std::string gauge_words(std::string_view in);

// How full a bar is, as a whole percentage. Never 0 while anything is left, never 100 unless full.
int bar_percent(double current, double max);

}  // namespace e33::core
