// The update dialog: a standard Windows dialog, so the screen reader reads it without the mod's
// speech (which isn't up yet; it runs before the game window opens). The changelog sits in a
// read-only text box that takes focus first, to be read line by line.
#pragma once

#include <functional>
#include <string>

namespace e33::update::dialog {

enum class Choice { Install, Skip, Later };

// Shows the dialog and waits for the player. When they pick Update, `install` runs on a worker
// thread while the button says "Downloading..."; it returns an error to show, or empty when
// the update is ready (the caller then closes the game). A failure shows a message box and
// returns Later. Without `install`, Update just closes the dialog (April 1st).
Choice show(const std::string& info, const std::string& changelog, std::function<std::string()> install);

// A message box with an OK button. Returns when it's closed.
void tell(const std::string& text);

}  // namespace e33::update::dialog
