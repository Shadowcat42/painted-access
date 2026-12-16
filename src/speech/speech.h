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

// Whether a line cuts off current speech.
enum class Mode {
    // Interrupts only if it's the first line within a moment of the player pressing something
    // (the answer to that press); otherwise queues. For lines that may or may not follow a press.
    Auto,
    // Always interrupts: the line answers the player's input however late it's found (a slider's
    // new value, read on the next frame), or must be heard now (a fault, the speech reset, a dialog).
    Interrupt,
    // Never interrupts: the line follows one that must not be cut off.
    Queue,
};

// UTF-8 text. Every call is logged as [speak] or [speak!] (interrupting), whether or not a
// backend is available. An interrupting line also takes the current press, so an Auto line
// right after it queues behind it.
void speak(std::string_view utf8, Mode mode = Mode::Auto);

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
