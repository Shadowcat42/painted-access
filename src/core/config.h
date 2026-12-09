// The player's settings: paintedaccess.ini next to the mod. Which controller button opens the mod
// layer, which button or key runs each mod command, and what the buttons are called when the mod
// speaks them. Pure: no Windows, no engine. Key codes are Windows virtual-key numbers, which are
// fixed values, so this file needs no Windows header.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace e33::core {

// Controller buttons, PlayStation names. The XInput backend maps Xbox positions onto these.
enum class Button : uint8_t {
    Cross, Circle, Square, Triangle,
    L1, R1, L2, R2, L3, R3,
    Share, Options,
    DpadUp, DpadDown, DpadLeft, DpadRight,
    // Right stick pushed past a threshold, one direction at a time: usable only as mod chords.
    RStickUp, RStickDown, RStickLeft, RStickRight,
    Count
};
inline constexpr size_t kButtonCount = static_cast<size_t>(Button::Count);
constexpr uint32_t bit(Button b) { return 1u << static_cast<unsigned>(b); }

// Mod commands. Order matches strings::command_names.
enum class Command : uint8_t {
    NextItem, PreviousItem, NextCategory, PreviousCategory, WhereIsItem,
    Guide, AutoWalk, Stop, Facing, Help, ResetSpeech,
    Timeline, NextFighter, PreviousFighter, NextLine, PreviousLine,
    Count
};

// Where a command works. A world command and a battle command may share a button or key, since
// only one of them can apply at a time; global commands share with nothing.
enum class CommandContext : uint8_t { Global, World, Battle };
CommandContext context_of(Command c);
inline constexpr size_t kCommandCount = static_cast<size_t>(Command::Count);

enum class ButtonNames : uint8_t { PlayStation, Xbox };

struct Config {
    Button mod_button = Button::Share;
    int hold_ms = 150;
    bool announce_mod_layer = false;
    bool damage_per_hit = true;  // [combat] damage = each | total
    std::array<std::string, kButtonCount> button_names;      // what speech calls each button
    std::array<std::optional<Button>, kCommandCount> pad{};  // chord button, pressed while the mod button is held
    std::array<int, kCommandCount> keys{};                   // virtual-key code, 0 = none
    std::vector<std::string> problems;                       // lines that could not be used, for the log

    std::string_view button_name(Button b) const { return button_names[static_cast<size_t>(b)]; }
    // Every command on this input; at most one per context.
    std::vector<Command> commands_for_button(Button b) const;
    std::vector<Command> commands_for_key(int vk) const;
};

Config default_config();

// Reads an ini text on top of the defaults. Anything it can't use is skipped and described in
// `problems`; it never fails as a whole.
Config parse_config(std::string_view text);

// The file written when none exists: every setting at its default, with comments.
std::string default_config_text();

// Names as written in the ini.
std::string_view command_id(Command c);
std::string_view button_id(Button b);
std::optional<Button> parse_button(std::string_view name);  // PlayStation or Xbox names
std::optional<int> parse_key(std::string_view name);        // 0 for "none"
std::string key_ini_name(int vk);
// Unreal's key names: "Gamepad_FaceButton_Bottom" -> Cross. Triggers' axis names count too.
std::optional<Button> button_from_engine_key(std::string_view key);
std::string key_spoken_name(int vk);

}  // namespace e33::core
