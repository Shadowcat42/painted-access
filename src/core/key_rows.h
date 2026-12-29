// The game's own rebinding, as its input settings keep it: a row per action name ("Jump"), with
// the key each binding came with and the key it has now. No engine types here.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace e33::core {

struct KeyRow {
    std::string default_key;
    std::string current_key;
};

inline bool no_key(std::string_view key) { return key.empty() || key == "None"; }
inline bool pad_key(std::string_view key) { return key.starts_with("Gamepad"); }

// What `key`, a binding's key as the game came, is now: empty if it was taken away. The engine
// matches by the default key too, which keeps apart two bindings that share a name (the skill
// columns' L2 and R2). A binding with no row can't be changed.
inline std::string bound_key(const std::vector<KeyRow>& rows, std::string_view key) {
    for (const KeyRow& r : rows)
        if (r.default_key == key) return no_key(r.current_key) ? std::string() : r.current_key;
    return std::string(key);
}

// The row's key on the controller, or on keyboard and mouse; empty if there's none.
inline std::string device_key(const std::vector<KeyRow>& rows, bool pad) {
    for (const KeyRow& r : rows)
        if (!no_key(r.current_key) && pad_key(r.current_key) == pad) return r.current_key;
    return {};
}

// The key Unreal's name stands for: a Windows virtual key, or for punctuation the character it types, whose key
// depends on the keyboard layout. None for the mouse and the controller.
struct NamedKey {
    int vk = 0;
    char types = 0;
};
inline std::optional<NamedKey> named_key(std::string_view name) {
    if (name.size() == 1 && ((name[0] >= 'A' && name[0] <= 'Z') || (name[0] >= '0' && name[0] <= '9'))) return NamedKey{name[0]};
    static constexpr std::string_view kDigits[] = {"Zero", "One", "Two", "Three", "Four", "Five", "Six", "Seven", "Eight", "Nine"};
    const bool numpad = name.starts_with("NumPad");
    for (int i = 0; i < 10; ++i)
        if ((numpad ? name.substr(6) : name) == kDigits[i]) return NamedKey{(numpad ? 0x60 : '0') + i};
    struct Row {
        std::string_view name;
        NamedKey key;
    };
    static constexpr Row kRows[] = {
        {"SpaceBar", {0x20}},     {"Enter", {0x0D}},        {"Tab", {0x09}},        {"BackSpace", {0x08}},   {"CapsLock", {0x14}},
        {"LeftShift", {0xA0}},    {"RightShift", {0xA1}},   {"LeftControl", {0xA2}}, {"RightControl", {0xA3}}, {"LeftAlt", {0xA4}},
        {"RightAlt", {0xA5}},     {"PageUp", {0x21}},       {"PageDown", {0x22}},   {"End", {0x23}},         {"Home", {0x24}},
        {"Left", {0x25}},         {"Up", {0x26}},           {"Right", {0x27}},      {"Down", {0x28}},        {"Insert", {0x2D}},
        {"Delete", {0x2E}},       {"Multiply", {0x6A}},     {"Add", {0x6B}},        {"Subtract", {0x6D}},    {"Decimal", {0x6E}},
        {"Divide", {0x6F}},       {"Semicolon", {0, ';'}},  {"Equals", {0, '='}},   {"Comma", {0, ','}},     {"Hyphen", {0, '-'}},
        {"Period", {0, '.'}},     {"Slash", {0, '/'}},      {"Tilde", {0, '`'}},    {"LeftBracket", {0, '['}}, {"Backslash", {0, '\\'}},
        {"RightBracket", {0, ']'}}, {"Apostrophe", {0, '\''}}};
    for (const Row& r : kRows)
        if (r.name == name) return r.key;
    if (name.size() >= 2 && name.size() <= 3 && name[0] == 'F') {
        int n = 0;
        for (const char c : name.substr(1)) n = c >= '0' && c <= '9' ? n * 10 + (c - '0') : 99;
        if (n >= 1 && n <= 12) return NamedKey{0x6F + n};
    }
    return std::nullopt;
}

// Names and keys, in the page's order; the names that had a key before and have none now.
using KeyList = std::vector<std::pair<std::string, std::string>>;
inline std::vector<size_t> lost_keys(const KeyList& before, const KeyList& after) {
    std::vector<size_t> out;
    if (before.size() != after.size()) return out;
    for (size_t i = 0; i < after.size(); ++i)
        if (before[i].first == after[i].first && !no_key(before[i].second) && no_key(after[i].second)) out.push_back(i);
    return out;
}

}  // namespace e33::core
