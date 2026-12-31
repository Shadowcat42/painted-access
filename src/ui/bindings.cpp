// The game's own input bindings, for speaking which button does what: Enhanced Input mapping
// contexts list each input action (IA_Battle_Defense_Parry) with its keys (Gamepad_RightShoulder,
// E); the player can move most of them (the game's Keybinds and Controller pages), which the scan of
// the contexts doesn't show: the input settings keep where each is now, by name ("Jump"). We name the controller button with the player's chosen names (PlayStation by default), and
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

#include "core/key_rows.h"
#include "core/strings.h"
#include "core/text.h"
#include "input/input.h"
#include "log.h"
#include "ui/modules.h"

namespace e33::ui {

namespace {

using Clock = std::chrono::steady_clock;

core::Config g_config;
// An action's key as the game came, and the name its row in the input settings goes by (empty: it
// can't be moved). `live`: taken from the active mappings instead, so it's the key of that moment.
struct Mapped {
    std::string key, name;
    bool live = false;
};
std::map<std::string, std::vector<Mapped>> g_keys;               // action -> its keys, in mapping order
std::map<std::string, std::vector<std::string>> g_live;          // action -> its keys in the contexts active now
std::map<std::string, engine::Ref> g_live_actions;               // ... and the action itself
std::set<std::string> g_live_negated;                            // "action key" of those that push the other way
Clock::time_point g_live_read{};
bool g_scanned = false;
// CommonUI's input subsystem: CurrentInputType is what the game's own prompts follow
// (WBP_ModalPopup asks it via GetCurrentInputType). ECommonInputType: 0 keyboard and mouse,
// 1 gamepad, 2 touch. Lives on the local player for the whole session: found once, at the title.
engine::Ref g_input;
engine::Ref g_enhanced;  // EnhancedInputLocalPlayerSubsystem: holds the input settings (UserSettings)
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

std::string key_of(engine::StructRef m, std::string_view field) {
    return engine::name_field(engine::struct_field(m, field), "KeyName").value_or("");
}

// The name a mapping's row goes by: its own settings', else its action's.
std::string row_name(engine::StructRef mapping) {
    Obj settings = engine::obj_field(mapping, "PlayerMappableKeySettings");
    if (!settings) settings = engine::obj_prop(engine::obj_field(mapping, "Action"), "PlayerMappableKeySettings");
    std::string n = settings ? engine::name_prop(settings, "Name").value_or("") : std::string();
    return n == "None" ? std::string() : n;
}

// A row of the input settings' profile (EnhancedPlayerMappableKeyProfile.PlayerMappedKeys).
std::vector<core::KeyRow> rows_of(std::string_view name) {
    std::vector<core::KeyRow> out;
    if (name.empty()) return out;
    Obj settings = engine::obj_prop(engine::resolve(g_enhanced), "UserSettings");
    const auto profiles = engine::struct_object_map_prop(settings, "SavedKeyProfiles");
    if (profiles.empty()) return out;
    const auto id = engine::name_field(engine::struct_prop(settings, "CurrentProfileIdentifier"), "TagName").value_or("");
    Obj profile = profiles.front().second;
    for (const auto& [tag, p] : profiles)
        if (engine::name_field(tag, "TagName").value_or("") == id) profile = p;
    for (const auto& k : engine::struct_set_field(engine::name_struct_map_find(profile, "PlayerMappedKeys", name), "Mappings"))
        out.push_back({key_of(k, "DefaultKey"), key_of(k, "CurrentKey")});
    return out;
}

void add_key(std::vector<Mapped>& keys, Mapped m) {
    const bool known = std::any_of(keys.begin(), keys.end(), [&](const Mapped& k) { return k.key == m.key && k.name == m.name; });
    if (known) return;
    // Jump on foot is said before Esquie's take-off, the same action with a button of its own.
    const auto at = m.name.starts_with("Esquie") ? keys.end() : std::find_if(keys.begin(), keys.end(), [](const Mapped& k) { return k.name.starts_with("Esquie"); });
    keys.insert(at, std::move(m));
}

void build() {
    g_keys.clear();
    for (Obj imc : engine::find_objects_of_class("InputMappingContext")) {
        for (const auto& m : engine::struct_array_prop(imc, "Mappings")) {
            const std::string action = engine::name(engine::obj_field(m, "Action"));
            const std::string key = key_of(m, "Key");
            if (!action.empty() && !key.empty()) add_key(g_keys[action], {key, row_name(m)});
        }
    }
    log::write("bindings", std::format("{} input actions", g_keys.size()));
}

// The player's input object keeps the live key mappings of every active input context, with any
// remaps applied (EnhancedPlayerInput.EnhancedActionMappings): one short list, reached directly.
// Read at most twice a second, when something asks.
void read_live() {
    if (Clock::now() - g_live_read < std::chrono::milliseconds(500)) return;
    g_live_read = Clock::now();
    g_live.clear();
    g_live_actions.clear();
    g_live_negated.clear();
    Obj gi = engine::obj_prop(engine::world(), "OwningGameInstance");
    const auto locals = engine::obj_array_prop(gi, "LocalPlayers");
    if (locals.empty()) return;
    Obj input = engine::obj_prop(engine::obj_prop(locals[0], "PlayerController"), "PlayerInput");
    for (const auto& m : engine::struct_array_prop(input, "EnhancedActionMappings")) {
        const std::string action = engine::name(engine::obj_field(m, "Action"));
        const std::string key = key_of(m, "Key");
        if (action.empty() || core::no_key(key)) continue;
        auto& keys = g_live[action];
        if (action.ends_with("MovementAction"))
            for (Obj mod : engine::obj_array_field(m, "Modifiers"))
                if (engine::class_name(mod) == "InputModifierNegate") g_live_negated.insert(action + ' ' + key);
        if (keys.empty()) g_live_actions[action] = engine::ref(engine::obj_field(m, "Action"));
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) keys.push_back(key);
        // A context the scan came too early for: remembered for when it's off again.
        if (g_scanned && (!g_keys.contains(action) || g_keys[action].front().live)) add_key(g_keys[action], {key, row_name(m), true});
    }
}

bool on_pad(const std::string& key) { return core::pad_key(key); }

// The action's keys now: in the active contexts, and for a device they have none for, where the
// input settings have moved the scan's. (The live list can lack a device's keys: log, 2026-12-20, with
// the skill wheel open the column actions had only the keyboard's R; why is unknown.)
std::vector<std::string> keys_of(std::string_view action) {
    // Once per session: every input context the game has loaded, including ones not active now
    // (a tutorial can name a button for a context that isn't on yet). This walks every object, so
    // it never runs again; after it, the live list fills gaps.
    if (!g_scanned) {
        g_scanned = true;
        build();
    }
    read_live();
    std::vector<std::string> out;
    if (const auto it = g_live.find(std::string(action)); it != g_live.end()) out = it->second;
    const bool has_pad = std::any_of(out.begin(), out.end(), on_pad);
    const bool has_keyboard = std::any_of(out.begin(), out.end(), [](const auto& k) { return !on_pad(k); });
    const auto it = g_keys.find(std::string(action));
    if (it == g_keys.end() || (has_pad && has_keyboard)) return out;
    for (const Mapped& m : it->second) {
        const bool pad = on_pad(m.key);
        if (pad ? has_pad : has_keyboard) continue;
        const auto rows = rows_of(m.name);
        std::string key = core::bound_key(rows, m.key);
        if (m.live && !rows.empty()) key = core::device_key(rows, pad);
        if (!core::no_key(key) && std::find(out.begin(), out.end(), key) == out.end()) out.push_back(key);
    }
    return out;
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
    if (key.starts_with("Gamepad_LeftStick_")) return "left stick " + lower(key.substr(18));
    if (key.starts_with("Gamepad_RightStick_")) return "right stick " + lower(key.substr(19));
    return {};
}

struct DeedKeys {
    std::string_view action, row, spoken;
    const char* usual;
};
const DeedKeys& deed_keys(bindings::Deed d) {
    static constexpr DeedKeys kDeeds[] = {{"JumpAction", "Jump", strings::deed_jump, "Gamepad_FaceButton_Bottom"},
                                          {"SprintAction", "Run", strings::deed_sprint, "Gamepad_RightTrigger"},
                                          {"IA_UI_Interact", "ExplorationInteract", strings::deed_interact, "Gamepad_FaceButton_Left"}};
    return kDeeds[static_cast<size_t>(d)];
}

// Where a deed is on the controller or the keyboard, without the scan (it's asked for all the time):
// in the active contexts, where riding has rows of its own; else in the input settings. Unknown to
// both, the controller's is the one the game came with.
std::string deed_key(bindings::Deed d, bool pad) {
    const DeedKeys& k = deed_keys(d);
    read_live();
    if (const auto it = g_live.find(std::string(k.action)); it != g_live.end())
        for (const std::string& key : it->second)
            if (on_pad(key) == pad) return key;
    const auto rows = rows_of(k.row);
    if (rows.empty()) return pad ? k.usual : "";
    return core::device_key(rows, pad);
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
    if (engine::resolve(g_input) && engine::resolve(g_enhanced)) return;
    g_enhanced = engine::ref(engine::find_object_of_class("EnhancedInputLocalPlayerSubsystem"));
    log::write("input", std::format("input settings {}, jump's row has {} keys, moving without a controller {}", engine::obj_prop(engine::resolve(g_enhanced), "UserSettings") ? "found" : "not found",
                                    rows_of("Jump").size(), drive::can_feed() ? "possible" : "not possible"));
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
    const auto keys = keys_of(action);
    if (keyboard()) {  // the game shows keyboard prompts: name the key
        for (const auto& k : keys) {
            if (!on_pad(k)) return spaced(k);
        }
    }
    for (const auto& k : keys) {  // a button first, then a stick
        if (core::button_from_engine_key(k)) return spoken_key(k);
    }
    for (const auto& k : keys) {
        if (auto s = spoken_key(k); !s.empty()) return s;
    }
    for (const auto& k : keys) {
        if (!on_pad(k) && !k.starts_with("Mouse")) return k;  // keyboard: "E", "SpaceBar"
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

void watch_action(std::string_view action) {
    uint32_t buttons = 0;
    std::vector<int> keys;
    for (const std::string& k : keys_of(action)) {
        if (const auto b = core::button_from_engine_key(k)) buttons |= core::bit(*b);
        else if (const int vk = on_pad(k) ? 0 : input::key_from_engine(k)) keys.push_back(vk);
    }
    input::watch_button(buttons, std::move(keys));
}

int interact_key() { return input::key_from_engine(deed_key(Deed::Interact, false)); }
Obj input_subsystem() { return engine::resolve(g_enhanced); }

Obj live_action(std::string_view action) {
    read_live();
    const auto it = g_live_actions.find(std::string(action));
    return it == g_live_actions.end() ? Obj{} : engine::resolve(it->second);
}

std::string_view deed_name(Deed d) { return deed_keys(d).spoken; }
std::optional<core::Button> pad_button(Deed d) { return core::button_from_engine_key(deed_key(d, true)); }
std::string for_pad(Deed d) { return key_words(deed_key(d, true)); }

std::string for_deed(Deed d) {
    if (keyboard())
        if (const std::string key = key_words(deed_key(d, false)); !key.empty()) return key;
    return for_pad(d);
}

std::string key_words(std::string_view engine_key) {
    if (core::no_key(engine_key)) return {};
    const std::string key(engine_key);
    if (auto s = spoken_key(key); !s.empty()) return s;
    return spaced(on_pad(key) ? key.substr(key.find('_') + 1) : key);
}

void tick() {
    static Clock::time_point last{};
    static std::string said;
    if (Clock::now() - last < std::chrono::seconds(1)) return;
    last = Clock::now();
    if (!engine::resolve(g_enhanced)) return;  // the title screen hasn't been up
    input::set_game_buttons(pad_button(Deed::Jump), pad_button(Deed::Interact));
    // The movement keys, kept while a menu has them off.
    static std::vector<core::MoveKey> moves;
    std::vector<core::MoveKey> found;
    std::string words;
    for (const char* action : {"ForwardMovementAction", "RightMovementAction", "IA_CustomMovement_ForwardMovementAction", "IA_CustomMovement_RightMovementAction"}) {
        const auto it = g_live.find(action);
        if (it == g_live.end()) continue;
        const bool forward = std::string_view(action).find("Forward") != std::string_view::npos;
        // S and A push the other way by a modifier. With none seen, which way is which isn't known: no direction.
        const bool known = std::any_of(it->second.begin(), it->second.end(), [&](const auto& k) { return !on_pad(k) && g_live_negated.contains(it->first + ' ' + k); });
        for (const std::string& key : it->second) {
            const int vk = on_pad(key) ? 0 : input::key_from_engine(key);
            if (!vk) continue;
            const float push = !known ? 0.0f : g_live_negated.contains(it->first + ' ' + key) ? -1.0f : 1.0f;
            const core::MoveKey k{vk, forward ? 0 : push, forward ? push : 0};
            if (std::find(found.begin(), found.end(), k) != found.end()) continue;
            found.push_back(k);
            words += std::format(" {} {}", key, push == 0 ? "?" : forward ? (push > 0 ? "forward" : "back") : push > 0 ? "right" : "left");
        }
    }
    if (!found.empty() && found != moves) {
        moves = found;
        log::write("bindings", "movement keys:" + words);
    }
    input::set_game_keys(interact_key(), input::key_from_engine(deed_key(Deed::Jump, false)), moves);
    const std::string now = std::format("jump {}, sprint {}, interact {}", deed_key(Deed::Jump, true), deed_key(Deed::Sprint, true), deed_key(Deed::Interact, true));
    if (now != said) log::write("bindings", "controller: " + now);
    said = now;
}

}  // namespace bindings

}  // namespace e33::ui
