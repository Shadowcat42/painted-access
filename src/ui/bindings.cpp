// The game's own input bindings, for speaking which button does what: Enhanced Input mapping
// contexts list each input action (IA_Battle_Defense_Parry) with its keys (Gamepad_RightShoulder,
// E). We name the controller button with the player's chosen names (PlayStation by default), and
// fall back to the keyboard key. Rich text in tutorials shows these as icon tags, which
// resolve_icon turns into words.
#include <algorithm>
#include <cctype>
#include <chrono>
#include <format>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/text.h"
#include "log.h"
#include "ui/modules.h"

namespace e33::ui {

namespace {

using Clock = std::chrono::steady_clock;

core::Config g_config;
std::map<std::string, std::vector<std::string>> g_keys;  // action -> keys, in mapping order
Clock::time_point g_built{};
Clock::time_point g_live_read{};
bool g_scanned = false;
// CommonUI's input subsystem: CurrentInputType is what the game's own prompts follow
// (WBP_ModalPopup asks it via GetCurrentInputType). ECommonInputType: 0 keyboard and mouse,
// 1 gamepad, 2 touch. Lives on the local player for the whole session: found once, at the title.
engine::Ref g_input;
int g_input_logged = -1;

// "SpaceBar" -> "Space Bar", "LeftMouseButton" -> "Left Mouse Button".
std::string spaced(std::string_view key) {
    std::string out;
    for (size_t i = 0; i < key.size(); ++i) {
        if (i > 0 && std::isupper(static_cast<unsigned char>(key[i])) && !std::isupper(static_cast<unsigned char>(key[i - 1]))) out += ' ';
        out += key[i];
    }
    return out;
}
std::set<std::string> g_logged_tags;

void build() {
    g_keys.clear();
    g_built = Clock::now();
    for (Obj imc : engine::find_objects_of_class("InputMappingContext")) {
        for (const auto& m : engine::struct_array_prop(imc, "Mappings")) {
            const std::string action = engine::name(engine::obj_field(m, "Action"));
            const auto key = engine::name_field(engine::struct_field(m, "Key"), "KeyName");
            if (action.empty() || !key) continue;
            auto& keys = g_keys[action];
            if (std::find(keys.begin(), keys.end(), *key) == keys.end()) keys.push_back(*key);
        }
    }
    log::write("bindings", std::format("{} input actions", g_keys.size()));
}

// The player's input object keeps the live key mappings of every active input context, with any
// remaps applied (EnhancedPlayerInput.EnhancedActionMappings): one short list, reached directly.
// These replace what the startup scan found for the same actions.
void merge_live() {
    g_live_read = Clock::now();
    Obj gi = engine::obj_prop(engine::world(), "OwningGameInstance");
    const auto locals = engine::obj_array_prop(gi, "LocalPlayers");
    if (locals.empty()) return;
    Obj input = engine::obj_prop(engine::obj_prop(locals[0], "PlayerController"), "PlayerInput");
    std::map<std::string, std::vector<std::string>> live;
    for (const auto& m : engine::struct_array_prop(input, "EnhancedActionMappings")) {
        const std::string action = engine::name(engine::obj_field(m, "Action"));
        const auto key = engine::name_field(engine::struct_field(m, "Key"), "KeyName");
        if (action.empty() || !key) continue;
        auto& keys = live[action];
        if (std::find(keys.begin(), keys.end(), *key) == keys.end()) keys.push_back(*key);
    }
    // The live list can lack a device's keys (log, 2026-12-20: with the skill wheel open, the
    // column actions had only the keyboard's R; why is unknown). Then the scan's keys for it stay.
    const auto pad = [](const std::string& k) { return k.starts_with("Gamepad"); };
    for (auto& [action, keys] : live) {
        const std::vector<std::string> scanned = g_keys[action];
        for (const bool kind : {true, false}) {
            if (std::any_of(keys.begin(), keys.end(), [&](const auto& k) { return pad(k) == kind; })) continue;
            for (const auto& k : scanned) if (pad(k) == kind) keys.push_back(k);
        }
        g_keys[action] = std::move(keys);
    }
}

const std::vector<std::string>* keys_of(std::string_view action) {
    auto find = [&]() -> const std::vector<std::string>* {
        auto it = g_keys.find(std::string(action));
        return it == g_keys.end() ? nullptr : &it->second;
    };
    // Once per session: every input context the game has loaded, including ones not active now
    // (a tutorial can name a button for a context that isn't on yet). This walks every object, so
    // it never runs again; after it, the live list fills gaps.
    if (!g_scanned) {
        g_scanned = true;
        build();
        merge_live();
    }
    if (auto k = find()) return k;
    if (Clock::now() - g_live_read > std::chrono::seconds(1)) {
        merge_live();
        return find();
    }
    return nullptr;
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string spoken_key(const std::string& key) {
    if (auto b = core::button_from_engine_key(key)) return std::string(g_config.button_name(*b));
    if (key == "Gamepad_LeftX" || key == "Gamepad_LeftY" || key == "Gamepad_Left2D") return "left stick";
    if (key == "Gamepad_RightX" || key == "Gamepad_RightY" || key == "Gamepad_Right2D") return "right stick";
    return {};
}

}  // namespace

namespace bindings {

std::string for_key(std::string_view engine_key) { return spoken_key(std::string(engine_key)); }

std::string for_prompt(std::string_view pad_key, std::string_view keyboard_key) {
    if (keyboard() && !keyboard_key.empty()) return spaced(keyboard_key);
    return for_key(pad_key);
}

// WBP_InputActionBinding.CurrentKey is what the game picked for the icon (UpdateInputKey), and it
// follows the input device.
std::string shown_by(Obj prompt) { return shown_key(engine::obj_prop(prompt, "WBP_InputActionBinding")); }

std::string shown_key(Obj input) {
    const auto key = engine::name_field(engine::struct_prop(input, "CurrentKey"), "KeyName");
    if (!key || key->empty() || *key == "None") return {};
    return key->starts_with("Gamepad") ? for_key(*key) : spaced(*key);
}

void find_input_subsystem() {
    if (engine::resolve(g_input)) return;
    g_input = engine::ref(engine::find_object_of_class("CommonInputSubsystem"));
    log::write("input", std::format("CommonInputSubsystem {}", g_input.p ? "found" : "not found"));
}

bool keyboard() {
    Obj sub = engine::resolve(g_input);
    const int type = sub ? engine::byte_prop(sub, "CurrentInputType").value_or(1) : 1;
    if (type != g_input_logged) {
        g_input_logged = type;
        log::write("input", std::format("game input type -> {}", type == 0 ? "keyboard and mouse" : type == 1 ? "controller" : "touch"));
    }
    return type == 0;
}

void set_config(const core::Config& config) {
    g_config = config;
    core::set_icon_resolver(&resolve_icon);
}

std::string for_action(std::string_view action) {
    const auto* keys = keys_of(action);
    if (!keys) return {};
    if (keyboard()) {  // the game shows keyboard prompts: name the key
        for (const auto& k : *keys) {
            if (!k.starts_with("Gamepad")) return spaced(k);
        }
    }
    for (const auto& k : *keys) {  // a button first, then a stick
        if (core::button_from_engine_key(k)) return spoken_key(k);
    }
    for (const auto& k : *keys) {
        if (auto s = spoken_key(k); !s.empty()) return s;
    }
    for (const auto& k : *keys) {
        if (!k.starts_with("Gamepad") && !k.starts_with("Mouse")) return k;  // keyboard: "E", "SpaceBar"
    }
    return {};
}

std::string resolve_icon(std::string_view tag) {
    // Every quoted attribute value is a candidate: an input action, part of one, or a key name.
    std::vector<std::string> values;
    for (size_t q = tag.find('"'); q != std::string_view::npos;) {
        const size_t e = tag.find('"', q + 1);
        if (e == std::string_view::npos) break;
        values.emplace_back(tag.substr(q + 1, e - q - 1));
        q = tag.find('"', e + 1);
    }
    std::string words;
    for (const auto& v : values) {
        if (!(words = spoken_key(v)).empty()) break;
        if (!(words = for_action(v)).empty()) break;
        if (!(words = for_action("IA_" + v)).empty()) break;
        const std::string suffix = "_" + lower(v);
        for (const auto& [action, keys] : g_keys) {
            if (lower(action).ends_with(suffix) && !(words = for_action(action)).empty()) break;
        }
        if (!words.empty()) break;
    }
    if (g_logged_tags.insert(std::string(tag)).second) {
        log::write("bindings", std::format("icon <{}/> -> \"{}\"", tag, words));
    }
    return words;
}

}  // namespace bindings

}  // namespace e33::ui
