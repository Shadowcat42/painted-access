// Text cleanup for anything read out of the game before it is spoken.
#pragma once

#include <string>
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

// ASCII case-insensitive equality; enough for de-duplicating label parts.
bool iequals(std::string_view a, std::string_view b);

// A gauge as the HUD lays it out in separate text pieces, "3, /10", read as "3 of 10".
// Anything else comes back unchanged.
std::string gauge_words(std::string_view in);

// How full a bar is, as a whole percentage. Never 0 while anything is left, never 100 unless full.
int bar_percent(double current, double max);

}  // namespace e33::core
