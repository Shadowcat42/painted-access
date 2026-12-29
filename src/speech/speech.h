// Screen reader output through Prism (https://github.com/ethindp/prism, MPL-2.0).
// prism.dll is loaded at runtime from the mod's folder; no import library is needed.
// Callable from any thread. speak() only queues: a worker thread talks to the screen reader.
#pragma once

#include <filesystem>
#include <cstdint>
#include <string>
#include <string_view>

namespace e33::speech {

// Loads prism.dll from `mod_dir` and picks the best backend (the running screen reader, else SAPI).
// Returns false if speech is unavailable; speak() then only logs.
bool init(const std::filesystem::path& mod_dir);

// What a line is, which decides whether it cuts off current speech. Every call names one: there is
// no default, so each new line is a deliberate choice (the user's design, 2026-12-16, after the
// reference mods, which also decide per call; it replaced a guess from press timing).
enum class Kind {
    // The answer to the player's input: a focus move, a value, a selection, a mod command's reply.
    // Interrupts if the player pressed or held anything within the last second (the game may show
    // the result a few frames after the press); otherwise it queues, as for focus the game moves
    // by itself.
    Answer,
    // Something that happens by itself (a turn, a hit, dialogue, a notification), or a line that
    // follows another in the same response (the target after the chosen skill): always queues.
    Event,
    // Must be heard at once: a confirmation dialog, a conversation line replacing the one on
    // screen, a fault, the speech reset. Always interrupts.
    Urgent,
};

// UTF-8 text, spoken and shown in braille where the screen reader has it. Every call is logged as [speak] or [speak!] (interrupting), whether or not a
// backend is available.
void speak(std::string_view utf8, Kind kind);

// The player is pressing or holding a button, key or stick (called by the input layer while any is
// down); `new_press` when one just went down.
void note_input(bool new_press);
// Counts new presses: compare two readings to tell whether the player pressed anything in between.
uint64_t press_count();
// The last line given to speak or remember (for "repeat last line"); empty if none yet.
std::string last_line();
// Keeps a line for "repeat last line" without speaking it: dialogue and subtitles the player
// turned off, so a missed line can still be heard on request. Logged as [remember].
void remember(std::string_view utf8);
// True if exactly this line was given to speak (not remember) within the last `ms` milliseconds.
bool said_recently(std::string_view utf8, uint64_t ms);

void stop();

// Tears the backend down and picks again; the recovery key for a stuck or wrong voice.
bool reset();

void shutdown();

}  // namespace e33::speech
