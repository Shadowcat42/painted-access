// Screen reader output through Prism (https://github.com/ethindp/prism, MPL-2.0).
// prism.dll is loaded at runtime from the mod's folder; no import library is needed.
// Callable from any thread. speak() only queues: a worker thread talks to the screen reader.
#pragma once

#include <filesystem>
#include <string_view>

namespace e33::speech {

// Loads prism.dll from `dll_dir` and picks the best backend (the running screen reader, else SAPI).
// Returns false if speech is unavailable; speak() then only logs.
bool init(const std::filesystem::path& dll_dir);

// UTF-8 text. interrupt=true cuts off whatever is being said (use for focus moves only).
// Every call is logged as [speak] or [speak!], whether or not a backend is available.
void speak(std::string_view utf8, bool interrupt = false);

void stop();

// Tears the backend down and picks again; the recovery key for a stuck or wrong voice.
bool reset();

void shutdown();

}  // namespace e33::speech
