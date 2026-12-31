// Downloads the ready-made maps (core/map_list.h) from a release of their own into paintedaccess\maps, away from the game's
// thread: only those missing or changed, each checked against the list. A map no longer listed is removed.
#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

namespace e33::update::maps {

using Say = std::function<void(const std::string&)>;

// Reads the player's answer. `changed` is called, from the download's thread, whenever a map has arrived.
void init(const std::filesystem::path& mod_dir, std::function<void()> changed);

// Whether the start has to hold the game's window for ask(). `may_ask`: false with the update check off, and then only what the
// player chose before counts.
bool has_window(bool may_ask);

// Asks whether to download them, if that's still to be asked and there's something to download. Before the game's window
// (update.cpp holds it), and there waits for them if the player likes. `claim`: takes the right to open a window, false if it's
// too late. True if there was one.
bool ask(bool may_ask, int timeout_ms, const std::function<bool()>& claim);

// At the start, once speech works: says how a download begun in that window stands, or fetches what's new if the player wants
// the maps. Says so only when there's something to fetch.
void start(bool update_check, Say say);

// "Download maps" in the settings menu: fetches now, and from then on they're wanted. What to say straight away.
std::string fetch_now(Say say);

// How far the download going on is, in percent; nothing when there's none.
std::optional<int> progress();

}  // namespace e33::update::maps
