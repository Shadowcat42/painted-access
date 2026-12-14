// Screen reader output through Prism (https://github.com/ethindp/prism, MPL-2.0).
// prism.dll is loaded at runtime from the mod's folder; no import library is needed.
// Callable from any thread. speak() only queues: a worker thread talks to the screen reader.
#pragma once

#include <filesystem>
#include <cstdint>
#include <string>
#include <string_view>

namespace e33::speech {

// Loads prism.dll from `dll_dir` and picks the best backend (the running screen reader, else SAPI).
// Returns false if speech is unavailable; speak() then only logs.
bool init(const std::filesystem::path& dll_dir);

// UTF-8 text. Whether it cuts off current speech is decided here, not by the caller: the first line
// spoken within a moment of the player pressing something interrupts (it's the answer to that
// press); everything else queues. urgent=true always interrupts: only for a fault and the speech
// reset itself.
// Every call is logged as [speak] or [speak!] (interrupting), whether or not a backend is available.
void speak(std::string_view utf8, bool urgent = false);

// The player pressed a button, key or pushed a stick (called by the input layer).
void note_press();
// The last line given to speak (for "repeat last line"); empty if none yet.
std::string last_line();
// True if exactly this line was given to speak within the last `ms` milliseconds.
bool said_recently(std::string_view utf8, uint64_t ms);

void stop();

// Tears the backend down and picks again; the recovery key for a stuck or wrong voice.
bool reset();

void shutdown();

}  // namespace e33::speech
