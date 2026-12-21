// The updater, Windows side. At startup, before the game opens its window, it asks GitHub for
// the mod's releases. If a newer one is out, the game's first window is held while a dialog
// shows the changes; Update downloads the installer, checks it against the release's
// checksums, and closes the game, and a helper runs the installer and starts the game again.
// Decisions (versions, changelog, checksums, the helper's script) are in core/update.
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace e33::update {

// The repository releases come from.
inline constexpr std::string_view kRepository = "Shadowcat42/painted-access";

// Call first thing on the mod's thread, before speech. Reads the updater's state file; then,
// unless `check` is off or this is a dev build, starts the check and holds the game's first
// window (at most about 5 seconds, unless the dialog is open) until it's done.
void start(const std::filesystem::path& dll_dir, bool check);

// What to say once speech works: that last start's update didn't install, or empty.
std::string startup_message();

}  // namespace e33::update
