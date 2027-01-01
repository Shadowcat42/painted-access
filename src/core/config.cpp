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
    std::optional<Chord> pad;  // nullopt: no default chord
    std::string_view key;
    CommandContext context;
};

// Defaults, as the player set them up (2026-12-12; 2026-12-17: Stop dropped, since guide and
// autowalk stop when pressed again; repeat on Circle; help unbound, as it's in the settings menu). Every button pressed with the mod button held is
// hidden from the game, the D-pad included; left on it stays free. The keys are the player's own layout too (2026-12-29).
constexpr std::array<CommandDefault, kCommandCount> kCommands{{
    {"next_item", Button::R1, ".", CommandContext::World},
    {"previous_item", Button::L1, ",", CommandContext::World},
    {"next_category", Button::R2, "]", CommandContext::World},
    {"previous_category", Button::L2, "[", CommandContext::World},
    {"where_is_it", Button::Cross, "/", CommandContext::World},
    {"guide", Button::Square, "shift+/", CommandContext::World},
    {"auto_walk", Button::Triangle, "ctrl+/", CommandContext::World},
    {"facing", Button::R3, "insert", CommandContext::World},
    {"snap_camera", Button::RStickUp, "none", CommandContext::World},
    {"snap_camera_left", Button::RStickLeft, "alt+a", CommandContext::World},
    {"snap_camera_right", Button::RStickRight, "alt+d", CommandContext::World},
    {"ledge_guard", Button::DpadUp, "f6", CommandContext::World},
    {"objective", Button::DpadRight, "f8", CommandContext::World},
    // Reads the commands that work right now. No default chord: the settings menu's Help reads them all.
    {"help", std::nullopt, "f1", CommandContext::Everywhere},
    {"settings", Button::Options, "f2", CommandContext::Everywhere},
    {"repeat_last", Button::Circle, "`", CommandContext::Everywhere},
    {"reset_speech", Button::L3, "f9", CommandContext::Everywhere},
    // Review lists, in battle and on pages with buffers: right stick left/right between fighters, up/down through a fighter's lines.
    {"next_fighter", Button::RStickRight, "ctrl+right", CommandContext::BattleAndMenu},
    {"previous_fighter", Button::RStickLeft, "ctrl+left", CommandContext::BattleAndMenu},
    {"next_line", Button::RStickDown, "ctrl+down", CommandContext::BattleAndMenu},
    {"previous_line", Button::RStickUp, "ctrl+up", CommandContext::BattleAndMenu},
    // The current character's gauge (Overcharge, Stains, Stance...). HP and AP are at the end.
    {"mechanic", Button::Triangle, "g", CommandContext::Battle},
    // Explore mode. Right stick down is the last free world chord; marks are named by typing, so
    // their commands are on the keyboard (bind a button in the settings menu if wanted).
    {"explore", Button::RStickDown, "l", CommandContext::World},
    {"drop_mark", std::nullopt, "k", CommandContext::World},
    {"delete_mark", std::nullopt, "j", CommandContext::World},
    {"rename_mark", std::nullopt, "h", CommandContext::World},
    // Every world button is taken; held, they're free (2026-12-25).
    {"hide_item", Chord{Button::Cross, true}, "delete", CommandContext::World},
    // The prompts the game draws on the screen that's up (prompts.cpp).
    {"screen_buttons", Button::DpadDown, "f7", CommandContext::Everywhere},
    // How much the player has of what the open page spends (review.cpp).
    {"resource", Button::Cross, "\\", CommandContext::Menu},
    // The current character's, in battle.
    {"hp", Button::Cross, "h", CommandContext::Battle},
    {"ap", Button::Square, "m", CommandContext::Battle},
    // The level, the nearest place with a name, and the ways on from here (places.cpp).
    {"where_am_i", Button::DpadLeft, "n", CommandContext::World},
    // What the focused weapon, outfit or haircut looks like (looks.cpp).
    {"describe", Button::Square, "home", CommandContext::Menu},
    // The map_travel assist: to the selected entrance on the world map (nav.cpp).
    {"travel", Chord{Button::DpadRight, true}, "b", CommandContext::World},
    // The nearest place in the level not walked to yet (unexplored.cpp).
    {"unexplored", Chord{Button::DpadLeft, true}, "shift+n", CommandContext::World},
}};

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
    {0xDD, "]", "right bracket"},     {0xDE, "'", "apostrophe"},          {0x25, "left", "Left Arrow"},
    {0x26, "up", "Up Arrow"},         {0x27, "right", "Right Arrow"},    {0x28, "down", "Down Arrow"},
};

struct Modifier {
    int bit;
    std::string_view ini, spoken;
};
constexpr Modifier kModifiers[] = {{kKeyCtrl, "ctrl", "Control"}, {kKeyAlt, "alt", "Alt"}, {kKeyShift, "shift", "Shift"}};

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

void apply_button_names(Config& c, ButtonNames preset) {
    apply_preset(c, preset);
    c.names = preset;
}

bool contexts_clash(Command a, Command b) {
    return overlap(context_of(a), context_of(b));
}

bool bindable_key(int key) {
    const int vk = key_code(key), mods = key_mods(key);
    if (arrow_key(key) && !mods) return false;
    // Windows' own: Alt+F4 and Ctrl+Alt+Delete. With Shift, the numpad's digits arrive as other keys.
    if (vk == 0x73 && (mods & kKeyAlt)) return false;
    if (vk == 0x2E && (mods & kKeyAlt) && (mods & kKeyCtrl)) return false;
    if (vk >= 0x60 && vk <= 0x69 && (mods & kKeyShift)) return false;
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return true;
    if (vk >= 0x70 && vk <= 0x87) return true;
    if (vk >= 0x60 && vk <= 0x69) return true;
    for (const auto& k : kKeys) {
        if (k.vk == vk) return true;
    }
    return false;
}
std::string_view climb_guide_id(ClimbGuide g) {
    switch (g) {
        case ClimbGuide::Speech: return "speech";
        case ClimbGuide::Sounds: return "sounds";
        case ClimbGuide::Off: return "off";
        default: return "both";
    }
}

std::string_view guide_directions_id(GuideDirections g) {
    return g == GuideDirections::Speech ? "speech" : g == GuideDirections::Sound ? "sound" : "both";
}

std::string_view awareness_id(Awareness a) {
    switch (a) {
        case Awareness::Reduced: return "reduced";
        case Awareness::None: return "none";
        default: return "normal";
    }
}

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

std::string chord_id(Chord c) { return (c.hold ? "hold " : "") + std::string(button_id(c.button)); }

std::optional<Chord> parse_chord(std::string_view name) {
    if (const auto b = parse_button(name)) return Chord{*b};
    const std::string n = normalise(name);
    if (!n.starts_with("hold")) return std::nullopt;
    const auto b = parse_button(std::string_view(n).substr(4));
    return b ? std::optional<Chord>(Chord{*b, true}) : std::nullopt;
}

namespace {
std::optional<int> parse_plain_key(std::string_view name);
}

std::optional<int> parse_key(std::string_view name) {
    int mods = 0;
    for (size_t plus; (plus = name.find('+')) != std::string_view::npos; name.remove_prefix(plus + 1)) {
        const std::string m = normalise(trim(name.substr(0, plus)));
        int bit = 0;
        for (const auto& k : kModifiers)
            if (m == k.ini || m == normalise(k.spoken)) bit = k.bit;
        if (!bit) return std::nullopt;
        mods |= bit;
    }
    const auto vk = parse_plain_key(name);
    if (!vk || (!*vk && !mods)) return vk;
    return *vk && bindable_key(*vk | mods) ? std::optional<int>(*vk | mods) : std::nullopt;
}

namespace {
std::optional<int> parse_plain_key(std::string_view name) {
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
}  // namespace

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

std::string key_ini_name(int key) {
    const int vk = key_code(key);
    if (vk && key_mods(key)) {
        std::string out;
        for (const auto& m : kModifiers)
            if (key & m.bit) out += std::string(m.ini) + "+";
        return out + key_ini_name(vk);
    }
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, static_cast<char>(std::tolower(vk)));
    if (vk >= 0x70 && vk <= 0x87) return std::format("f{}", vk - 0x70 + 1);
    if (vk >= 0x60 && vk <= 0x69) return std::format("numpad{}", vk - 0x60);
    for (const auto& k : kKeys) {
        if (k.vk == vk) return std::string(k.ini);
    }
    return vk ? std::format("0x{:02X}", vk) : std::string("none");
}

std::string key_spoken_name(int key) {
    const int vk = key_code(key);
    if (vk && key_mods(key)) {
        std::string out;
        for (const auto& m : kModifiers)
            if (key & m.bit) out += std::string(m.spoken) + " ";
        return out + key_spoken_name(vk);
    }
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, static_cast<char>(vk));
    if (vk >= 0x70 && vk <= 0x87) return std::format("F{}", vk - 0x70 + 1);
    if (vk >= 0x60 && vk <= 0x69) return std::format("numpad {}", vk - 0x60);
    for (const auto& k : kKeys) {
        if (k.vk == vk) return std::string(k.spoken);
    }
    return key_ini_name(vk);
}

CommandContext context_of(Command c) { return kCommands[static_cast<size_t>(c)].context; }

std::string_view context_id(CommandContext c) {
    switch (c) {
        case CommandContext::World: return "world";
        case CommandContext::Battle: return "battle";
        case CommandContext::Menu: return "menu";
        default: return "several";
    }
}

std::string Config::chord_name(Chord c) const {
    return c.hold ? strings::hold(button_name(c.button)) : std::string(button_name(c.button));
}

std::vector<Command> Config::commands_for_button(Chord b) const {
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
    bool no_cutscene_sounds = false;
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

    // A file from before the range could be set: it stays the 150 m it was then, not a new install's.
    if (!lines.empty() && std::none_of(lines.begin(), lines.end(), [](const Line& l) { return l.section == "navigation" && normalise(l.key) == "scanrange"; })) {
        c.nav.scan_range = kScanRangeMax;
    }

    // The name preset first, wherever it appears, so per-button names override it.
    for (const auto& l : lines) {
        if (l.section != "controller" || normalise(l.key) != "buttonnames") continue;
        const std::string v = normalise(l.value);
        if (v == "playstation" || v == "ps") apply_button_names(c, ButtonNames::PlayStation);
        else if (v == "xbox") apply_button_names(c, ButtonNames::Xbox);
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
        } else if (l.section == "speech" || l.section == "verbosity" || l.section == "combat") {  // three sections up to 0.3.0
            static constexpr std::pair<std::string_view, bool Config::*> kFlags[] = {
                {"dialogue", &Config::read_dialogue},
                {"subtitles", &Config::read_subtitles},
                {"repeatskills", &Config::repeat_skills},
                {"prompttargets", &Config::prompt_targets},
                {"characterswitch", &Config::character_switch},
                {"saydistance", &Config::say_distance},
                {"saysearch", &Config::say_search},
                {"sayfacing", &Config::say_facing},
                {"saypace", &Config::say_pace},
                {"sayridecamp", &Config::say_ride_camp},
                {"sayflags", &Config::say_flags},
            };
            const auto it = std::find_if(std::begin(kFlags), std::end(kFlags), [&](const auto& f) { return f.first == key; });
            if (it != std::end(kFlags)) {
                if (auto v = parse_bool(l.value)) c.*(it->second) = *v;
                else bad(l, "use true or false");
            } else if (key == "cutscenesounds") {  // up to 0.3.0: their volumes do this now
                if (auto v = parse_bool(l.value)) no_cutscene_sounds = !*v;
                else bad(l, "use true or false");
            } else if (key == "damage") {
                std::string v = l.value;
                for (auto& ch : v) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (v == "each") c.damage = DamageMode::Each;
                else if (v == "total") c.damage = DamageMode::Total;
                else if (v == "instant") c.damage = DamageMode::Instant;
                else bad(l, "use each, total or instant");
            } else {
                bad(l, "unknown setting");
            }
        } else if (l.section == "soundvolumes") {
            size_t i = 0;
            while (i < kSoundCount && normalise(sound_ids[i]) != key) ++i;
            if (i == kSoundCount) {
                bad(l, "no such sound");
                continue;
            }
            int v = 0;
            try {
                v = std::stoi(l.value);
            } catch (...) {
                bad(l, "not a number");
                continue;
            }
            c.sound_volumes[i] = std::clamp(v, 0, kSoundVolumeMax);
            if (v != c.sound_volumes[i]) bad(l, std::format("kept between 0 and {}", kSoundVolumeMax));
        } else if (l.section == "navigation") {
            auto set_number = [&](int& out, int lo, int hi) {
                int v = 0;
                try {
                    v = std::stoi(l.value);
                } catch (...) {
                    bad(l, "not a number");
                    return;
                }
                out = std::clamp(v, lo, hi);
                if (v != out) bad(l, std::format("kept between {} and {}", lo, hi));
            };
            auto set_flag = [&](bool& out) {
                if (auto v = parse_bool(l.value)) out = *v;
                else bad(l, "use true or false");
            };
            auto& n = c.nav;
            if (key == "automoves") set_flag(n.auto_moves);
            else if (key == "ledgeguard") set_flag(n.ledge_guard);
            else if (key == "guidedirections") {
                std::string v = l.value;
                for (auto& ch : v) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (v == "both") n.guide = GuideDirections::Both;
                else if (v == "speech") n.guide = GuideDirections::Speech;
                else if (v == "sound") n.guide = GuideDirections::Sound;
                else bad(l, "use both, speech or sound");
            }
            else if (key == "beacon") {  // a file from up to 0.3.0: the beacon on or off
                bool on = true;
                set_flag(on);
                n.guide = on ? GuideDirections::Both : GuideDirections::Speech;
            }
            else if (key == "cuevolume") set_number(n.cue_volume, 0, 100);
            else if (key == "scanrange") set_number(n.scan_range, kScanRangeStep, kScanRangeMax);
            else if (key == "directions") {
                std::string v = l.value;
                for (auto& ch : v) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (v == "camera") n.directions = DirectionWords::Camera;
                else if (v == "compass") n.directions = DirectionWords::Compass;
                else bad(l, "use camera or compass");
            }
            else if (key == "climbguide") {
                std::string v = l.value;
                for (auto& ch : v) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (v == "both") n.climb_guide = ClimbGuide::Both;
                else if (v == "speech") n.climb_guide = ClimbGuide::Speech;
                else if (v == "sounds") n.climb_guide = ClimbGuide::Sounds;
                else if (v == "off") n.climb_guide = ClimbGuide::Off;
                else bad(l, "use both, speech, sounds or off");
            }
            else if (key == "explore") set_flag(n.explore);
            else if (key == "explorewalls") set_flag(n.explore_walls);
            else if (key == "explorethings") set_flag(n.explore_things);
            else if (key == "explorepeople") set_flag(n.explore_people);
            else if (key == "exploreexits") set_flag(n.explore_exits);
            else if (key == "exploretraversal") set_flag(n.explore_traversal);
            else if (key == "explorepings") {
                std::string v = l.value;
                for (auto& ch : v) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (v == "together") n.explore_pings = ExplorePings::Together;
                else if (v == "in_turn") n.explore_pings = ExplorePings::InTurn;
                else bad(l, "use together or in_turn");
            }
            else if (key == "exploreenemies") set_flag(n.explore_enemies);
            else if (key == "exploreways") set_flag(n.explore_ways);
            else if (key == "explorebreakables") set_flag(n.explore_breakables);
            else bad(l, "unknown setting");
        } else if (l.section == "assists") {
            auto set_flag = [&](bool& out) {
                if (auto v = parse_bool(l.value)) out = *v;
                else bad(l, "use true or false");
            };
            auto& a = c.assists;
            if (key == "widerwindows") set_flag(a.wider_windows);
            else if (key == "presscue") set_flag(a.press_cue);
            else if (key == "presslead") {
                int v = 0;
                try {
                    v = std::stoi(l.value);
                } catch (...) {
                    bad(l, "not a number");
                    continue;
                }
                a.press_lead = std::clamp(v, 100, 800);
                if (v != a.press_lead) bad(l, "kept between 100 and 800");
            }
            else if (key == "strikereach") set_flag(a.strike_reach);
            else if (key == "enemiesstay") set_flag(a.enemies_stay);
            else if (key == "strikeping") set_flag(a.strike_ping);
            else if (key == "jumphelp") set_flag(a.jump_help);
            else if (key == "maptravel") set_flag(a.map_travel);
            else if (key == "autoaim") set_flag(a.auto_aim);
            else if (key == "enemyawareness") {
                const std::string v = normalise(l.value);
                if (v == "normal") a.awareness = Awareness::Normal;
                else if (v == "reduced") a.awareness = Awareness::Reduced;
                else if (v == "none") a.awareness = Awareness::None;
                else bad(l, "use normal, reduced or none");
            }
            else bad(l, "unknown setting");
        } else if (l.section == "updates") {
            if (key == "check") {
                if (auto v = parse_bool(l.value)) c.update_check = *v;
                else bad(l, "use true or false");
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
                else if (auto b = parse_chord(l.value)) c.pad[i] = *b;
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
        if (c.pad[i] && c.pad[i]->button == c.mod_button) {
            c.problems.push_back(std::format("{} is on the mod button, so it is unbound", kCommands[i].id));
            c.pad[i].reset();
        }
        for (size_t j = 0; j < i; ++j) {
            if (!overlap(kCommands[i].context, kCommands[j].context)) continue;
            if (c.pad[i] && c.pad[i] == c.pad[j]) {
                c.problems.push_back(std::format("{} and {} share {}; {} is unbound", kCommands[j].id, kCommands[i].id,
                                                 chord_id(*c.pad[i]), kCommands[i].id));
                c.pad[i].reset();
            }
            if (c.keys[i] && c.keys[i] == c.keys[j]) {
                c.problems.push_back(std::format("{} and {} share key {}; {} is unbound", kCommands[j].id,
                                                 kCommands[i].id, key_ini_name(c.keys[i]), kCommands[i].id));
                c.keys[i] = 0;
            }
        }
    }
    if (no_cutscene_sounds) c.sound_volumes[sound_index("control_lost")] = c.sound_volumes[sound_index("control_back")] = 0;
    return c;
}

std::string default_config_text() { return config_text(default_config()); }

std::string config_text(const Config& d) {
    std::string volumes;
    for (size_t i = 0; i < kSoundCount; ++i) volumes += std::format("{} = {}\n", sound_ids[i], d.sound_volumes[i]);
    const char* damage = d.damage == DamageMode::Total ? "total" : d.damage == DamageMode::Instant ? "instant" : "each";
    const auto flag = [](bool b) { return b ? "true" : "false"; };
    std::string s =
        "# Painted Access settings. Lines starting with # are comments.\n"
        "# The in-game settings menu (hold Select, press Start; or F2) changes these and rewrites\n"
        "# this file, so comments of your own are not kept.\n"
        "# Delete this file to get the defaults back; the mod writes a fresh one at the next start.\n"
        "\n"
        "[controller]\n"
        "# Hold this button to use the mod's commands; tap it to use it in the game as normal.\n"
        "# Buttons: cross circle square triangle l1 r1 l2 r2 l3 r3 share options\n"
        "#          dpad_up dpad_down dpad_left dpad_right (Xbox names a b x y lb rb lt rt ls rs back start also work)\n"
        "#          right_stick_up right_stick_down right_stick_left right_stick_right (for commands only)\n"
        "mod_button = " + std::string(button_id(d.mod_button)) + "\n"
        "# How long, in milliseconds, the mod button must be held before it counts as held.\n"
        "hold_ms = " + std::to_string(d.hold_ms) + "\n"
        "# Say \"mod\" when the mod button has been held long enough.\n"
        "announce_mod_layer = " + flag(d.announce_mod_layer) + "\n"
        "# What the mod calls the buttons when it speaks them: playstation or xbox.\n"
        "button_names = " + (d.names == ButtonNames::Xbox ? "xbox" : "playstation") + "\n"
        "\n"
        "[speech]\n"
        "# Read conversation boxes (who speaks and their line) as they appear. Off: only lines with no sound are read.\n"
        "dialogue = " + flag(d.read_dialogue) + "\n"
        "# Read subtitles: lines spoken without a conversation box, in battle and cutscenes.\n"
        "subtitles = " + flag(d.read_subtitles) + "\n"
        "# In battle, read your skills, items and gradient attacks every time you open them. false: once per\n"
        "# battle, and again only when something in them has changed.\n"
        "repeat_skills = " + flag(d.repeat_skills) + "\n"
        "# Damage numbers. each: when the target's health settles, every hit together, as the game\n"
        "# showed them (2, 2, 1). total: the same, added up (5). instant: each number the moment it\n"
        "# appears; review the target for its health.\n"
        "damage = " + damage + "\n"
        "# While exploring. Interaction prompts also say what they're for: \"Square, Interact, Expedition flag\".\n"
        "prompt_targets = " + flag(d.prompt_targets) + "\n"
        "# The name of the character you switch to.\n"
        "character_switch = " + flag(d.character_switch) + "\n"
        "# Guide: the metres left, counted down.\n"
        "say_distance = " + flag(d.say_distance) + "\n"
        "# Guide and autowalk: how the search for a route is going.\n"
        "say_search = " + flag(d.say_search) + "\n"
        "# \"Facing north\" when the game turns the camera by itself.\n"
        "say_facing = " + flag(d.say_facing) + "\n"
        "# \"Walking\" and \"Running\" when the pace changes.\n"
        "say_pace = " + flag(d.say_pace) + "\n"
        "# On the world map: when camping, and riding with Esquie, become possible or stop being so.\n"
        "say_ride_camp = " + flag(d.say_ride_camp) + "\n"
        "# \"Near ...\" as the player comes to a flag.\n"
        "say_flags = " + flag(d.say_flags) + "\n"
        "\n"
        "[sound_volumes]\n"
        "# Each sound's own volume, 0 to 200 percent, on top of cue_volume below. The names are the files' in\n"
        "# the sounds folder.\n" +
        volumes + "\n"
        "[navigation]\n"
        "# Autowalk does the jumps, climbs and traversal points itself. false: it stops before each\n"
        "# one and tells you what to press.\n"
        "auto_moves = " + flag(d.nav.auto_moves) + "\n"
        "# Ledge guard: a warning sound when you walk towards a drop, and the stick held back at the edge.\n"
        "# Keep pushing for 2 seconds to drop anyway. Also toggled by its command.\n"
        "ledge_guard = " + flag(d.nav.ledge_guard) + "\n"
        "# How guide says which way to go and how far. speech: in words. sound: a tick from the direction of the\n"
        "# next turn. both. What to do, such as a jump or a climb, is always said.\n"
        "guide_directions = " + std::string(guide_directions_id(d.nav.guide)) + "\n"
        "# Sound cues, navigation and battle, 0 to 100 (0 = none). They're files in the sounds\n"
        "# folder next to this file; swap any for your own (the readme.txt there says how).\n"
        "cue_volume = " + std::to_string(d.nav.cue_volume) + "\n"
        "# How far the scanner lists things, in metres (25 to 150). Used flags, known exits, marks, what you've hidden and the\n"
        "# world map's known entrances are listed at any distance.\n"
        "scan_range = " + std::to_string(d.nav.scan_range) + "\n"
        "# How guide and the scanner say where things are. camera: relative to where the camera looks\n"
        "# (\"ahead left\"). compass: the level's compass points, as the game's compass shows them\n"
        "# (\"northwest\"); the snap camera command turns the camera to one.\n"
        "directions = " + std::string(d.nav.directions == DirectionWords::Compass ? "compass" : "camera") + "\n"
        "# On a climbing wall, the ways on from each handhold: both, speech, sounds (one per way,\n"
        "# panned left or right, higher for up; climb_hold.wav) or off.\n"
        "climb_guide = " + std::string(climb_guide_id(d.nav.climb_guide)) + "\n"
        "# Explore sounds, for walking about without guide: on at start (its command toggles them).\n"
        "explore = " + flag(d.nav.explore) + "\n"
        "# How they ping. together: everything at once, every 0.6 seconds; several of a kind come just after\n"
        "# each other, at slightly different pitches when they're close together. in_turn: one after another.\n"
        "explore_pings = " + std::string(d.nav.explore_pings == ExplorePings::InTurn ? "in_turn" : "together") + "\n"
        "# Which ones: a hum from walls close by, ahead, right, left and behind each in its own pitch\n"
        "# (wall.wav); pings from things in sight within 20 metres: loot and other things to use\n"
        "# (loot.wav, thing.wav), people (person.wav), exits (exit.wav), and ladders, ropes, grapples,\n"
        "# jump spots and climbing walls (jump.wav, action.wav). Behind you sounds lower.\n"
        "# Pétanks and their bases (petank.wav, petank_base.wav) sound whenever explore sounds are on.\n"
        "explore_walls = " + flag(d.nav.explore_walls) + "\n"
        "explore_things = " + flag(d.nav.explore_things) + "\n"
        "explore_people = " + flag(d.nav.explore_people) + "\n"
        "explore_exits = " + flag(d.nav.explore_exits) + "\n"
        "explore_traversal = " + flag(d.nav.explore_traversal) + "\n"
        "# At a fork, one sound towards each way on in sight, one after another (way.wav).\n"
        "explore_ways = " + flag(d.nav.explore_ways) + "\n"
        "# Enemies (strike.wav; strike_ping below plays it twice as fast once one is in reach).\n"
        "explore_enemies = " + flag(d.nav.explore_enemies) + "\n"
        "# Crates, barrels and lamps you can smash: a quieter knock (breakable.wav), after everything else.\n"
        "explore_breakables = " + flag(d.nav.explore_breakables) + "\n"
        "\n"
        "[assists]\n"
        "# Help beyond what a sighted player gets. All off unless you turn them on.\n"
        "# Dodge and parry windows as wide as on Story difficulty, whatever the difficulty.\n"
        "wider_windows = " + flag(d.assists.wider_windows) + "\n"
        "# A sound just before an enemy's hit lands, in time to dodge or parry (defend.wav), jump\n"
        "# (defend_jump.wav) or gradient parry (gradient.wav). Only some attacks so far: silence doesn't\n"
        "# mean you're safe.\n"
        "press_cue = " + flag(d.assists.press_cue) + "\n"
        "# How long before the hit, in milliseconds (100 to 800). More if you press late, less if early.\n"
        "press_lead = " + std::to_string(d.assists.press_lead) + "\n"
        "# Your strike in the world (to start a battle with the first turn) reaches twice as far and wide.\n"
        "strike_reach = " + flag(d.assists.strike_reach) + "\n"
        "# A ping (strike.wav) from the nearest enemy within strike reach, from its direction:\n"
        "# centre it with the camera, or push the stick that way, and strike. The strike turns you to\n"
        "# the enemy if you're within 45 degrees of it. In beach volleyball: when to strike a ball you can\n"
        "# reach, and the strike turns you to it.\n"
        "strike_ping = " + flag(d.assists.strike_ping) + "\n"
        "# Enemies in the world stay where they are instead of wandering. One that notices you still\n"
        "# chases you: see enemy_awareness.\n"
        "enemies_stay = " + flag(d.assists.enemies_stay) + "\n"
        "# How readily enemies notice you. normal: as the game has it. reduced: they see half as far\n"
        "# and take twice as long to notice you. none: they never notice you; walking into one, or\n"
        "# striking it, still starts the battle.\n"
        "enemy_awareness = " + std::string(awareness_id(d.assists.awareness)) + "\n"
        "# With guide on, stand still at a jump or climb it names and hold X (Cross), or your jump key: that one move is\n"
        "# done for you, then you have control again. A tap is your own jump, as always.\n"
        "jump_help = " + flag(d.assists.jump_help) + "\n"
        "# On the world map, on foot: select an entrance you've been to and press travel twice to go straight\n"
        "# there. You arrive outside it.\n"
        "map_travel = " + flag(d.assists.map_travel) + "\n"
        "# When you aim to shoot, in battle or outside it, the camera turns to the target and stays on it: the one\n"
        "# you've picked, else the nearest to where you're aiming. You still shoot. Move the camera to aim elsewhere.\n"
        "auto_aim = " + flag(d.assists.auto_aim) + "\n"
        "\n"
        "[updates]\n"
        "# When the game starts, ask GitHub whether a newer Painted Access is out, and if so show its\n"
        "# changes and offer to install it. Nothing about you or your game is sent.\n"
        "check = " + flag(d.update_check) + "\n"
        "\n"
        "[button_names]\n"
        "# Your own name for any button, for example:\n"
        "# cross = X button\n";
    {
        Config preset;
        apply_preset(preset, d.names);
        for (size_t i = 0; i < kButtonCount; ++i) {
            if (d.button_names[i] != preset.button_names[i]) s += std::format("{} = {}\n", kButtonIds[i], d.button_names[i]);
        }
    }
    s += "\n"
        "[controller_commands]\n"
        "# Hold the mod button and press one of these. none = unbound.\n"
        "# hold cross means cross held for half a second; it's a separate binding from cross pressed.\n"
        "# Commands that never work at the same time may share a button: one for exploring, and one for\n"
        "# battles or menus (from next_fighter to mechanic, resource, hp, ap and describe).\n";
    for (size_t i = 0; i < kCommandCount; ++i) {
        s += std::format("{} = {}\n", kCommands[i].id, d.pad[i] ? chord_id(*d.pad[i]) : "none");
    }
    s += "\n"
         "[keyboard_commands]\n"
         "# Letters, digits, f1 to f24, numpad0 to numpad9, home end page_up page_down insert delete,\n"
         "# or one of [ ] ; ' \\ , . / - = `. none = unbound. Keys the game itself uses will do both.\n"
         "# With ctrl+, alt+ or shift+ in front, also up down left right: ctrl+up, ctrl+shift+k. The game doesn't\n"
         "# see the key then, but it does see ctrl, alt and shift.\n";
    for (size_t i = 0; i < kCommandCount; ++i) {
        s += std::format("{} = {}\n", kCommands[i].id, key_ini_name(d.keys[i]));
    }
    return s;
}

}  // namespace e33::core
