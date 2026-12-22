// The updater, Windows side. At startup, before the game opens its window, it asks GitHub for
// the mod's releases. If a newer one is out, the game's first window is held while a dialog
// shows the changes; Update downloads the installer, checks it against the release's
// checksums, and closes the game, and a helper runs the installer and starts the game again.
// Decisions (versions, changelog, checksums, the helper's script) are in core/update.
#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace e33::update {

// The repository releases come from.
inline constexpr std::string_view kRepository = "Shadowcat42/painted-access";

// Call first thing on the mod's thread, before speech. Reads the updater's state file; then,
// unless this is a dev build, or `check` is off and the player didn't ask for a check last time, starts the check and holds the game's first
// window (at most about 5 seconds, unless the dialog is open) until it's done.
void start(const std::filesystem::path& mod_dir, bool check);

// Returns once no update dialog is open or can still open. Call before looking for the game's
// window: the dialog belongs to this process too, and would be taken for it.
void wait_until_done();

// "Check for updates now", during play: looks on a thread of its own and hands `say` the answer
// (called from that thread). A newer version is offered by the usual dialog at the next start,
// skipped or not: over the running game the dialog would fight it for focus, and updating closes
// the game. False if a check is already running.
bool check_now(std::function<void(const std::string&)> say);

// What to say once speech works: that last start's update didn't install, or empty.
std::string startup_message();

}  // namespace e33::update
