#include "core/config.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <map>

#include "core/strings.h"

namespace e33::core {

namespace {

static_assert(strings::command_names.size() == kCommandCount);
static_assert(strings::playstation_buttons.size() == kButtonCount);
static_assert(strings::xbox_buttons.size() == kButtonCount);

struct CommandDefault {
    std::string_view id;
    Button pad;
    std::string_view key;
    CommandContext context;
};

// Defaults. The D-pad stays free (the player decided this): only face buttons, shoulders,
// triggers, stick clicks and Options, which are all masked from the game while the mod button is held.
constexpr std::array<CommandDefault, kCommandCount> kCommands{{
    {"next_item", Button::R1, "]", CommandContext::World},
    {"previous_item", Button::L1, "[", CommandContext::World},
    {"next_category", Button::R2, "page_down", CommandContext::World},
    {"previous_category", Button::L2, "page_up", CommandContext::World},
    {"where_is_it", Button::Cross, "\\", CommandContext::World},
    {"guide", Button::Square, "home", CommandContext::World},
    {"auto_walk", Button::Triangle, "end", CommandContext::World},
    {"stop", Button::Circle, "delete", CommandContext::World},
    {"facing", Button::R3, "insert", CommandContext::World},
    {"help", Button::Options, "f1", CommandContext::Global},
    {"reset_speech", Button::L3, "f9", CommandContext::Global},
    {"timeline", Button::Cross, "\\", CommandContext::Battle},
    // Battle review lists: right stick left/right between fighters, up/down through a fighter's lines.
    {"next_fighter", Button::RStickRight, "]", CommandContext::Battle},
    {"previous_fighter", Button::RStickLeft, "[", CommandContext::Battle},
    {"next_line", Button::RStickDown, "page_down", CommandContext::Battle},
    {"previous_line", Button::RStickUp, "page_up", CommandContext::Battle},
}};

bool contexts_clash(CommandContext a, CommandContext b) {
    return a == b || a == CommandContext::Global || b == CommandContext::Global;
}

// Ini ids. Xbox names are accepted as aliases for the same positions.
constexpr std::array<std::string_view, kButtonCount> kButtonIds = {
    "cross", "circle", "square", "triangle", "l1", "r1", "l2", "r2", "l3", "r3",
    "share", "options", "dpad_up", "dpad_down", "dpad_left", "dpad_right",
    "right_stick_up", "right_stick_down", "right_stick_left", "right_stick_right"};
constexpr std::array<std::string_view, kButtonCount> kXboxIds = {
    "a", "b", "x", "y", "lb", "rb", "lt", "rt", "ls", "rs", "back", "start", "", "", "", "", "", "", "", ""};

struct KeyName {
    int vk;
    std::string_view ini;     // as written in the file
    std::string_view spoken;  // as help speaks it
};

// Keys the mod may use. Letters, digits and F-keys are added in code below.
constexpr KeyName kKeys[] = {
    {0x21, "page_up", "Page Up"},     {0x22, "page_down", "Page Down"},  {0x23, "end", "End"},
    {0x24, "home", "Home"},           {0x2D, "insert", "Insert"},        {0x2E, "delete", "Delete"},
    {0xBA, ";", "semicolon"},         {0xBB, "=", "equals"},             {0xBC, ",", "comma"},
    {0xBD, "-", "minus"},             {0xBE, ".", "period"},             {0xBF, "/", "slash"},
    {0xC0, "`", "grave"},             {0xDB, "[", "left bracket"},       {0xDC, "\\", "backslash"},
    {0xDD, "]", "right bracket"},     {0xDE, "'", "apostrophe"},
};

// Lowercase, without spaces, underscores or hyphens (unless the name is just a hyphen).
std::string normalise(std::string_view s) {
    std::string out;
    for (char c : s) {
        if ((c == ' ' || c == '_' || (c == '-' && s.size() > 1))) continue;
        out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

std::optional<Command> parse_command(std::string_view name) {
    const std::string n = normalise(name);
    for (size_t i = 0; i < kCommandCount; ++i) {
        if (normalise(kCommands[i].id) == n) return static_cast<Command>(i);
    }
    return std::nullopt;
}

std::optional<bool> parse_bool(std::string_view v) {
    const std::string n = normalise(v);
    if (n == "true" || n == "yes" || n == "on" || n == "1") return true;
    if (n == "false" || n == "no" || n == "off" || n == "0") return false;
    return std::nullopt;
}

void apply_preset(Config& c, ButtonNames preset) {
    const auto& names = preset == ButtonNames::Xbox ? strings::xbox_buttons : strings::playstation_buttons;
    for (size_t i = 0; i < kButtonCount; ++i) c.button_names[i] = std::string(names[i]);
}

struct Line {
    int number;
    std::string section;  // normalised
    std::string key;      // as written, trimmed
    std::string value;    // trimmed
};

}  // namespace

std::string_view command_id(Command c) { return kCommands[static_cast<size_t>(c)].id; }
std::string_view button_id(Button b) { return kButtonIds[static_cast<size_t>(b)]; }

std::optional<Button> parse_button(std::string_view name) {
    const std::string n = normalise(name);
    if (n.empty()) return std::nullopt;
    for (size_t i = 0; i < kButtonCount; ++i) {
        if (normalise(kButtonIds[i]) == n || (!kXboxIds[i].empty() && kXboxIds[i] == n)) return static_cast<Button>(i);
    }
    if (n == "select" || n == "create" || n == "view") return Button::Share;
    if (n == "menu") return Button::Options;
    return std::nullopt;
}

std::optional<int> parse_key(std::string_view name) {
    name = trim(name);
    if (name.empty()) return std::nullopt;
    const std::string n = normalise(name);
    if (n == "none") return 0;
    if (name.size() == 1) {
        const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return c;
    }
    if (n.size() >= 2 && n[0] == 'f' && std::all_of(n.begin() + 1, n.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) {
        const int f = std::stoi(n.substr(1));
        if (f >= 1 && f <= 24) return 0x70 + f - 1;
    }
    if (n.starts_with("numpad") && n.size() == 7 && std::isdigit(static_cast<unsigned char>(n[6]))) return 0x60 + (n[6] - '0');
    for (const auto& k : kKeys) {
        if (normalise(k.ini) == n || normalise(k.spoken) == n) return k.vk;
    }
    if (n == "pgup") return 0x21;
    if (n == "pgdn") return 0x22;
    if (n == "ins") return 0x2D;
    if (n == "del") return 0x2E;
    return std::nullopt;
}

std::optional<Button> button_from_engine_key(std::string_view key) {
    struct E {
        std::string_view name;
        Button b;
    };
    static constexpr E kEngine[] = {
        {"Gamepad_FaceButton_Bottom", Button::Cross},   {"Gamepad_FaceButton_Right", Button::Circle},
        {"Gamepad_FaceButton_Left", Button::Square},    {"Gamepad_FaceButton_Top", Button::Triangle},
        {"Gamepad_LeftShoulder", Button::L1},           {"Gamepad_RightShoulder", Button::R1},
        {"Gamepad_LeftTrigger", Button::L2},            {"Gamepad_RightTrigger", Button::R2},
        {"Gamepad_LeftTriggerAxis", Button::L2},        {"Gamepad_RightTriggerAxis", Button::R2},
        {"Gamepad_LeftThumbstick", Button::L3},         {"Gamepad_RightThumbstick", Button::R3},
        {"Gamepad_Special_Left", Button::Share},        {"Gamepad_Special_Right", Button::Options},
        {"Gamepad_DPad_Up", Button::DpadUp},            {"Gamepad_DPad_Down", Button::DpadDown},
        {"Gamepad_DPad_Left", Button::DpadLeft},        {"Gamepad_DPad_Right", Button::DpadRight},
    };
    for (const auto& e : kEngine) {
        if (e.name == key) return e.b;
    }
    return std::nullopt;
}

std::string key_ini_name(int vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, static_cast<char>(std::tolower(vk)));
    if (vk >= 0x70 && vk <= 0x87) return std::format("f{}", vk - 0x70 + 1);
    if (vk >= 0x60 && vk <= 0x69) return std::format("numpad{}", vk - 0x60);
    for (const auto& k : kKeys) {
        if (k.vk == vk) return std::string(k.ini);
    }
    return vk ? std::format("0x{:02X}", vk) : std::string("none");
}

std::string key_spoken_name(int vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, static_cast<char>(vk));
    if (vk >= 0x70 && vk <= 0x87) return std::format("F{}", vk - 0x70 + 1);
    if (vk >= 0x60 && vk <= 0x69) return std::format("numpad {}", vk - 0x60);
    for (const auto& k : kKeys) {
        if (k.vk == vk) return std::string(k.spoken);
    }
    return key_ini_name(vk);
}

CommandContext context_of(Command c) { return kCommands[static_cast<size_t>(c)].context; }

std::vector<Command> Config::commands_for_button(Button b) const {
    std::vector<Command> out;
    for (size_t i = 0; i < kCommandCount; ++i) {
        if (pad[i] == b) out.push_back(static_cast<Command>(i));
    }
    return out;
}

std::vector<Command> Config::commands_for_key(int vk) const {
    std::vector<Command> out;
    for (size_t i = 0; vk && i < kCommandCount; ++i) {
        if (keys[i] == vk) out.push_back(static_cast<Command>(i));
    }
    return out;
}

Config default_config() {
    Config c;
    apply_preset(c, ButtonNames::PlayStation);
    for (size_t i = 0; i < kCommandCount; ++i) {
        c.pad[i] = kCommands[i].pad;
        c.keys[i] = parse_key(kCommands[i].key).value_or(0);
    }
    return c;
}

Config parse_config(std::string_view text) {
    Config c = default_config();
    std::vector<Line> lines;
    std::string section;
    int number = 0;
    while (!text.empty()) {
        const size_t eol = text.find('\n');
        std::string_view raw = text.substr(0, eol);
        text = eol == std::string_view::npos ? std::string_view{} : text.substr(eol + 1);
        ++number;
        if (number == 1 && raw.starts_with("\xEF\xBB\xBF")) raw.remove_prefix(3);  // UTF-8 BOM
        const std::string_view s = trim(raw);
        // Comments are whole lines starting with #, so ";" can be a key binding.
        if (s.empty() || s.front() == '#') continue;
        if (s.front() == '[' && s.back() == ']' && s.size() > 2 && s.find('=') == std::string_view::npos) {
            section = normalise(s.substr(1, s.size() - 2));
            continue;
        }
        const size_t eq = s.find('=');
        if (eq == std::string_view::npos || eq == 0) {
            c.problems.push_back(std::format("line {}: expected name = value", number));
            continue;
        }
        lines.push_back({number, section, std::string(trim(s.substr(0, eq))), std::string(trim(s.substr(eq + 1)))});
    }

    // The name preset first, wherever it appears, so per-button names override it.
    for (const auto& l : lines) {
        if (l.section != "controller" || normalise(l.key) != "buttonnames") continue;
        const std::string v = normalise(l.value);
        if (v == "playstation" || v == "ps") apply_preset(c, ButtonNames::PlayStation);
        else if (v == "xbox") apply_preset(c, ButtonNames::Xbox);
        else c.problems.push_back(std::format("line {}: button_names must be playstation or xbox", l.number));
    }

    auto bad = [&](const Line& l, std::string_view why) {
        c.problems.push_back(std::format("line {}: {} ({} = {})", l.number, why, l.key, l.value));
    };
    for (const auto& l : lines) {
        const std::string key = normalise(l.key);
        if (l.section == "controller") {
            if (key == "buttonnames") continue;
            if (key == "modbutton") {
                if (auto b = parse_button(l.value)) c.mod_button = *b;
                else bad(l, "unknown button");
            } else if (key == "holdms") {
                int v = 0;
                try {
                    v = std::stoi(l.value);
                } catch (...) {
                    bad(l, "not a number");
                    continue;
                }
                c.hold_ms = std::clamp(v, 50, 1000);
                if (v != c.hold_ms) bad(l, "kept between 50 and 1000");
            } else if (key == "announcemodlayer") {
                if (auto v = parse_bool(l.value)) c.announce_mod_layer = *v;
                else bad(l, "use true or false");
            } else {
                bad(l, "unknown setting");
            }
        } else if (l.section == "combat") {
            if (key == "damage") {
                std::string v = l.value;
                for (auto& ch : v) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (v == "each") c.damage_per_hit = true;
                else if (v == "total") c.damage_per_hit = false;
                else bad(l, "use each or total");
            } else {
                bad(l, "unknown setting");
            }
        } else if (l.section == "buttonnames") {
            auto b = parse_button(l.key);
            if (!b) bad(l, "unknown button");
            else if (l.value.empty()) bad(l, "name is empty");
            else c.button_names[static_cast<size_t>(*b)] = l.value;
        } else if (l.section == "controllercommands" || l.section == "keyboardcommands") {
            auto cmd = parse_command(l.key);
            if (!cmd) {
                bad(l, "unknown command");
                continue;
            }
            const auto i = static_cast<size_t>(*cmd);
            if (l.section == "controllercommands") {
                if (normalise(l.value) == "none" || l.value.empty()) c.pad[i].reset();
                else if (auto b = parse_button(l.value)) c.pad[i] = *b;
                else bad(l, "unknown button");
            } else {
                if (l.value.empty()) c.keys[i] = 0;
                else if (auto k = parse_key(l.value)) c.keys[i] = *k;
                else bad(l, "unknown key");
            }
        } else {
            bad(l, l.section.empty() ? "setting outside a section" : "unknown section");
        }
    }

    // A chord on the mod button itself can never be pressed; two commands on one input would
    // fight. Keep the first and unbind the rest.
    for (size_t i = 0; i < kCommandCount; ++i) {
        if (c.pad[i] == c.mod_button) {
            c.problems.push_back(std::format("{} is on the mod button, so it is unbound", kCommands[i].id));
            c.pad[i].reset();
        }
        for (size_t j = 0; j < i; ++j) {
            if (!contexts_clash(kCommands[i].context, kCommands[j].context)) continue;
            if (c.pad[i] && c.pad[i] == c.pad[j]) {
                c.problems.push_back(std::format("{} and {} share {}; {} is unbound", kCommands[j].id, kCommands[i].id,
                                                 button_id(*c.pad[i]), kCommands[i].id));
                c.pad[i].reset();
            }
            if (c.keys[i] && c.keys[i] == c.keys[j]) {
                c.problems.push_back(std::format("{} and {} share key {}; {} is unbound", kCommands[j].id,
                                                 kCommands[i].id, key_ini_name(c.keys[i]), kCommands[i].id));
                c.keys[i] = 0;
            }
        }
    }
    return c;
}

std::string default_config_text() {
    const Config d = default_config();
    std::string s =
        "# Painted Access settings. Lines starting with # are comments.\n"
        "# Delete this file to get the defaults back; the mod writes a fresh one at the next start.\n"
        "\n"
        "[controller]\n"
        "# Hold this button to use the mod's commands; tap it to use it in the game as normal.\n"
        "# Buttons: cross circle square triangle l1 r1 l2 r2 l3 r3 share options\n"
        "#          dpad_up dpad_down dpad_left dpad_right (Xbox names a b x y lb rb lt rt ls rs back start also work)\n"
        "#          right_stick_up right_stick_down right_stick_left right_stick_right (for commands only)\n"
        "mod_button = share\n"
        "# How long, in milliseconds, the mod button must be held before it counts as held.\n"
        "hold_ms = 150\n"
        "# Say \"mod\" when the mod button has been held long enough.\n"
        "announce_mod_layer = false\n"
        "# What the mod calls the buttons when it speaks them: playstation or xbox.\n"
        "button_names = playstation\n"
        "\n"
        "[combat]\n"
        "# Damage from an attack with several hits: each (every hit, as the game shows them: 2, 2, 1)\n"
        "# or total (5).\n"
        "damage = each\n"
        "\n"
        "[button_names]\n"
        "# Your own name for any button, for example:\n"
        "# cross = X button\n"
        "\n"
        "[controller_commands]\n"
        "# Hold the mod button and press one of these. none = unbound.\n"
        "# A battle command (timeline, fighter review) may share a button with one used outside battle.\n";
    for (size_t i = 0; i < kCommandCount; ++i) {
        s += std::format("{} = {}\n", kCommands[i].id, d.pad[i] ? button_id(*d.pad[i]) : "none");
    }
    s += "\n"
         "[keyboard_commands]\n"
         "# Letters, digits, f1 to f24, numpad0 to numpad9, home end page_up page_down insert delete,\n"
         "# or one of [ ] ; ' \\ , . / - = `. none = unbound. Keys the game itself uses will do both.\n";
    for (size_t i = 0; i < kCommandCount; ++i) {
        s += std::format("{} = {}\n", kCommands[i].id, key_ini_name(d.keys[i]));
    }
    return s;
}

}  // namespace e33::core
