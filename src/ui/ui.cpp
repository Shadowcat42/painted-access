#include <windows.h>

#include <chrono>
#include <fstream>
#include "ui/ui.h"

#include <format>
#include <map>
#include <set>
#include <string>

#include "audio/audio.h"
#include "core/play_state.h"
#include "core/saved_file.h"
#include "core/settings_menu.h"
#include "core/strings.h"
#include "core/text_entry.h"
#include "input/input.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"
#include "update/maps.h"
#include "update/update.h"

namespace e33::ui {

namespace {

enum Event : int {
    kFocusReceived = 1,  // CommonButtonBase::BP_OnFocusReceived
    kActivated = 2,      // CommonActivatableWidget::BP_OnActivated: a screen or dialog opened
    kDeactivated = 3,    // CommonActivatableWidget::BP_OnDeactivated
    kBattleManager = 4,  // AC_jRPG_BattleManager_C, as a battle loads and at each turn
    kFallKill = 5,       // the player character's fall detector: a fall counted as a kill
    kActionBanner = 6,   // WBP_HUD_BattleActionTooltip_C.Disappear: the action-name banner leaves
    kModalInput = 7,     // WBP_ModalPopup_C.OnInputMethodChanged: keyboard <-> controller in a dialog
    kConstruct = 8,      // UserWidget::Construct of any Blueprint widget: the parry and dodge popups
    kQteWindow = 9,      // OnAppearAnimationFinished: a QTE's ring reached its target (WBP_HUD_QTE_C), a tutorial hint is up (WBP_TutorialHint_C)
    kSubtitle = 11,      // SF_SubtitlesWidget.OnSubtitleWidgetCreated_BP: a subtitle line appeared
    kEntrance = 12,      // a level entrance's TeleportBox: something walked in
    kCageLayer = 13,     // a paint cage layer's fade timeline, each frame it runs
    kDoorMoved = 14,     // a door, gate or barrier finished moving (its timeline ended)
    kLevelPart = 15,     // a data layer changed: the game put in or took out a part of the level
    kPlatform = 16,      // a moving platform set off or stopped
    kBoulder = 17,       // boulders dropped down a climbing wall
    kLeaveSlots = 19,    // the Pictos page: a move sideways off an equipped slot
    kLampLit = 40,       // the Lampmaster's Lamp Trial: one of its lamps flashed
    kJumpFlare = 41,     // an attack that must be jumped: the game's flare appeared
    kGradientGauge = 42, // the party's gradient gauge filled some, gained a charge or spent one
    kPartyToggle = 43,   // the game menu's first page: the button that adds or removes a party member
    kKeyRow = 44,        // the rebinding page: a row got focus (its key box isn't a CommonUI button)
    kCharacterSwitch = 45,  // exploring: the switch character button
    kVolleyShot = 30,    // Gestral Beach volleyball: the enemy sent a ball
    kPreConstruct = 10,  // UserWidget::PreConstruct: chapter title cards, which no screen event announces
};

// Diagnostic: log every Enhanced Input mapping context (each binding: key -> action), so we
// know which keys and controller buttons the game leaves free for the mod. Each context is
// logged once; it runs when the title screen or pause menu opens, when the game has loaded them.
std::set<std::string> g_dumped_contexts;

// Modules a fault turned off, by their timed() name. One module's fault turns off only that module:
// explore's traversal-point read faulted while the level streamed, and the old all-or-nothing
// guard took menu reading down with it (2026-12-16).
std::set<std::string_view> g_off;

bool module_off(std::string_view what) { return g_off.contains(what); }

void dump_input_mappings() {
    for (Obj imc : engine::find_objects_of_class("InputMappingContext")) {
        const std::string ctx = engine::name(imc);
        if (!g_dumped_contexts.insert(ctx).second) continue;
        std::map<std::string, std::string> by_key;  // key -> actions, sorted for reading
        for (const auto& m : engine::struct_array_prop(imc, "Mappings")) {
            const std::string key = engine::name_field(engine::struct_field(m, "Key"), "KeyName").value_or("?");
            std::string& actions = by_key[key];
            if (!actions.empty()) actions += ", ";
            actions += engine::name(engine::obj_field(m, "Action"));
        }
        log::write("input", std::format("context {} ({} keys)", ctx, by_key.size()));
        for (const auto& [key, actions] : by_key) log::write("input", std::format("  {} -> {}", key, actions));
    }
}

void on_event(Obj self, int event_id) {
    switch (event_id) {
        case kFocusReceived:
            focus::on_focus_received(self);
            break;
        case kActivated:
            log::write("screen", std::format("activated {} [{}]", engine::name(self), engine::class_name(self)));
            if (engine::is_a(self, "WBP_MM_TitleScreen_C")) {
                dump_input_mappings();
                bindings::find_input_subsystem();
                cutscenes::on_title();
            }  // diagnostics; walks every object, so once at the title only
            nav::on_screen_activated(self);
            focus::on_activated(self);
            screens::on_activated(self);
            battle::on_activated(self);
            break;
        case kDeactivated:
            screens::on_deactivated(self);
            break;
        case kBattleManager:
            battle::on_manager_event(self);
            break;
        case kFallKill:
            route::on_fall_kill();
            break;
        case kEntrance:
            nav::on_entrance(self);
            break;
        case kCageLayer:
            nav::on_cage_layer(self);
            break;
        case kDoorMoved:
            doors::on_moved(self);
            break;
        case kLevelPart:
            route::level_part_changed();
            break;
        case kPlatform:
            route::on_platform(self);
            break;
        case kBoulder:
            boulders::on_spawn(self);
            break;
        case kActionBanner:
            battle::on_action_banner_hidden(self);
            break;
        case kModalInput:
            focus::on_modal_input_changed(self);
            break;
        case kConstruct:
            cues::on_construct(self);
            battle::on_damage_popup(self);
            race::on_construct(self);
            volley::on_construct(self);
            break;
        case kVolleyShot:
            volley::on_shot(self);
            break;
        case kSubtitle:
            screens::on_subtitle(self);
            break;
        case kPreConstruct:
            screens::on_preconstruct(self);
            break;
        case kQteWindow:
            cues::on_qte_window(self);
            screens::on_appeared(self);
            break;
        case kLampLit:
            cues::on_lamp_lit(self);
            break;
        case kJumpFlare:
            press_cue::on_jump_flare();
            break;
        case kGradientGauge:
            battle::on_gradient_gauge();
            break;
        case kPartyToggle:
            party::on_toggle_pressed();
            break;
        case kCharacterSwitch:
            switching::on_pressed();
            break;
        case kKeyRow:
            keybinds::on_row_focus(self);
            break;
        case kLeaveSlots:
            tile_lists::on_leave_slots(self);
            break;
        default:
            break;
    }
}

core::Config g_config;
std::filesystem::path g_ini_path;

// Bindings, spoken: "Hold Select, then: R1, next item; ...". Keyboard keys follow. With `now`, only the
// commands that work right now; else all, those that don't work while exploring after the rest, by
// where they do.
void speak_help(const std::function<bool(core::Command)>& now = nullptr) {
    std::string chords, keys, battle, menus, both;
    auto append = [](std::string& list, const std::string& item) {
        if (!list.empty()) list += "; ";
        list += item;
    };
    for (size_t i = 0; i < core::kCommandCount; ++i) {
        const auto c = static_cast<core::Command>(i);
        const auto name = strings::command_names[i];
        const auto where = core::context_of(c);
        if (now && !now(c)) continue;
        if (!now && !core::overlap(where, core::CommandContext::World)) {
            std::string inputs;
            if (g_config.pad[i]) inputs = g_config.chord_name(*g_config.pad[i]);
            if (g_config.keys[i]) inputs += (inputs.empty() ? "" : " or ") + core::key_spoken_name(g_config.keys[i]);
            auto& list = where == core::CommandContext::Battle ? battle : where == core::CommandContext::Menu ? menus : both;
            if (!inputs.empty()) append(list, strings::binding(inputs, name));
            continue;
        }
        if (g_config.pad[i]) append(chords, strings::binding(g_config.chord_name(*g_config.pad[i]), name));
        if (g_config.keys[i]) append(keys, strings::binding(core::key_spoken_name(g_config.keys[i]), name));
    }
    std::string text = strings::help_controller(g_config.button_name(g_config.mod_button), chords);
    if (!keys.empty()) text += " " + strings::help_keyboard(keys);
    if (!both.empty()) text += " " + strings::help_battle_and_menus(both);
    if (!battle.empty()) text += " " + strings::help_battle(battle);
    if (!menus.empty()) text += " " + strings::help_menus(menus);
    speech::speak(text, speech::Kind::Answer);
}

// ---- Settings menu ----

core::SettingsMenu g_menu;
bool g_menu_open = false;

// A changed setting takes effect at once, everywhere, and is saved.
void apply_settings(const core::Config& c) {
    g_config = c;
    input::apply_config(c);
    bindings::set_config(c);
    screens::set_config(c);
    battle::set_config(c);
    cues::set_config(c);
    route::set_config(c);
    explore::set_config(c);
    assists::set_config(c);
    volley::set_config(c);
    switching::set_config(c);
    places::set_config(c);
    world_map::set_config(c);
    press_cue::set_config(c);
    nav::set_config(c);
    audio::set_volume(c.nav.cue_volume / 100.0);
    audio::set_volumes(c.sound_volumes);
    std::ofstream out{g_ini_path, std::ios::binary | std::ios::trunc};
    out << core::config_text(c);
    if (!out) log::error("settings: could not write {}", g_ini_path.string());
    else log::info("settings: saved");
}

void open_menu() {
    if (route::walking()) route::stop();  // the game no longer sees the controller
    drive::release();
    g_config.jump_button = bindings::pad_button(bindings::Deed::Jump).value_or(core::Button::Cross);
    g_config.jump_key = bindings::keyboard() ? bindings::for_deed(bindings::Deed::Jump) : std::string();
    g_menu.set_config(g_config);
    g_menu_open = true;
    input::set_menu_mode(true);
    speech::speak(g_menu.open().speech, speech::Kind::Answer);
}

void close_menu(std::string_view say) {
    g_menu_open = false;
    input::set_menu_mode(false);
    if (!say.empty()) speech::speak(say, speech::Kind::Answer);
}

core::MenuReply menu_key(core::MenuKey k) { return g_menu.press(k); }

bool is_modifier(int vk) {
    return vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || (vk >= VK_LSHIFT && vk <= VK_RMENU) || vk == VK_LWIN ||
           vk == VK_RWIN || vk == VK_CAPITAL || vk == VK_NUMLOCK;
}

// Controller: D-pad, Cross, Circle, Square clears a binding, Options closes. Keyboard: arrows,
// Enter, Escape, Delete or Backspace clears, the settings key closes. While a binding waits for
// its input, the input goes to it; the other device's back (Escape, Circle) cancels.
core::MenuReply menu_event(const input::MenuEvent& e) {
    using core::Button;
    using core::MenuKey;
    if (e.up && g_menu.capture() != core::Capture::PadButton) return {};
    switch (g_menu.capture()) {
        case core::Capture::PadButton:
            if (e.pad) return e.up ? g_menu.pad_up(e.button) : g_menu.pad_down(e.button, GetTickCount64());
            return e.vk == VK_ESCAPE ? g_menu.cancel() : core::MenuReply{};
        case core::Capture::Key:
            if (!e.pad) return is_modifier(e.vk) ? core::MenuReply{} : g_menu.key(e.vk | e.mods);
            return e.button == Button::Circle ? g_menu.cancel() : core::MenuReply{};
        case core::Capture::None: break;
    }
    if (e.pad) {
        switch (e.button) {
            case Button::DpadUp: return menu_key(MenuKey::Up);
            case Button::DpadDown: return menu_key(MenuKey::Down);
            case Button::DpadLeft: return menu_key(MenuKey::Left);
            case Button::DpadRight: return menu_key(MenuKey::Right);
            case Button::Cross: return menu_key(MenuKey::Confirm);
            case Button::Circle: return menu_key(MenuKey::Back);
            case Button::Square: return menu_key(MenuKey::Clear);
            case Button::Options: return {std::string(strings::settings_closed), false, true};
            default: return {};
        }
    }
    const int settings_key = g_config.keys[static_cast<size_t>(core::Command::Settings)];
    if (settings_key && (e.vk | e.mods) == settings_key) return {std::string(strings::settings_closed), false, true};
    switch (e.vk) {
        case VK_UP: return menu_key(MenuKey::Up);
        case VK_DOWN: return menu_key(MenuKey::Down);
        case VK_LEFT: return menu_key(MenuKey::Left);
        case VK_RIGHT: return menu_key(MenuKey::Right);
        case VK_RETURN: return menu_key(MenuKey::Confirm);
        case VK_ESCAPE: return menu_key(MenuKey::Back);
        case VK_DELETE:
        case VK_BACK: return menu_key(MenuKey::Clear);
        default: break;
    }
    if (e.vk == settings_key) {
        return {std::string(strings::settings_closed), false, true};
    }
    return {};
}

// ---- Text prompt ----

bool g_prompt_open = false;
core::TextEntry g_entry;
std::function<void(std::optional<std::string>)> g_prompt_done;

void close_prompt(std::optional<std::string> result) {
    g_prompt_open = false;
    input::set_menu_mode(false);
    auto done = std::move(g_prompt_done);
    g_prompt_done = nullptr;
    if (done) done(std::move(result));
}

void prompt_event(const input::MenuEvent& e) {
    using core::Button;
    if (e.up) return;
    if (e.pad) {
        if (e.button == Button::Cross) close_prompt(g_entry.text());
        else if (e.button == Button::Circle) close_prompt(std::nullopt);
        else if (e.button == Button::Square) speech::speak(g_entry.backspace(), speech::Kind::Answer);
        return;
    }
    switch (e.vk) {
        case VK_RETURN: close_prompt(g_entry.text()); return;
        case VK_ESCAPE: close_prompt(std::nullopt); return;
        case VK_BACK: speech::speak(g_entry.backspace(), speech::Kind::Answer); return;
        default: break;
    }
    if (const std::string said = g_entry.type(e.text); !said.empty()) speech::speak(said, speech::Kind::Answer);
}

void menu_frame() {
    if (g_prompt_open) {
        for (const auto& e : input::take_menu_events()) {
            if (!g_prompt_open) break;
            prompt_event(e);
        }
        return;
    }
    if (!g_menu_open) return;
    if (const auto said = g_menu.map_download(update::maps::progress(), GetTickCount64()); !said.empty()) speech::speak(said, speech::Kind::Answer);
    if (const core::MenuReply r = g_menu.pad_time(GetTickCount64()); r.changed || !r.speech.empty()) {
        if (r.changed) apply_settings(g_menu.config());
        speech::speak(r.speech, speech::Kind::Answer);
    }
    for (const auto& e : input::take_menu_events()) {
        const core::MenuReply r = menu_event(e);
        if (r.changed) apply_settings(g_menu.config());
        if (r.closed) {
            close_menu(r.speech);
            return;
        }
        if (r.play_cue >= 0) route::play_glossary_cue(static_cast<size_t>(r.play_cue));
        if (r.check_updates) {
            // The answer comes from the check's own thread, a moment later.
            if (update::check_now([](const std::string& said) { speech::speak(said, speech::Kind::Event); })) {
                speech::speak(strings::update_checking, speech::Kind::Answer);
            }
        }
        if (r.download_maps) {
            speech::speak(update::maps::fetch_now([](const std::string& said) { speech::speak(said, speech::Kind::Event); }), speech::Kind::Answer);
        }
        if (r.help) speak_help();
        else if (!r.speech.empty()) speech::speak(r.speech, speech::Kind::Answer);
    }
    input::set_key_capture(g_menu_open && g_menu.capture() == core::Capture::Key);
}

core::CommandContext context_now() {
    core::Situation s;
    s.buffers = results::open() || review::open();
    s.battle = battle::active();
    s.map_screen = world_map::open();
    if (!s.buffers && !s.battle && !s.map_screen) {
        const auto b = route::body();
        // The race's countdown holds the controls too, but guide and autowalk can be started in it.
        s.held = !b || (!race::counting() && !route::held_reason(*b).empty());
    }
    return core::context_now(s);
}

// A shared input queues a command for each context; only the one that applies now runs. In a menu the
// review commands and the resource need a page the mod reads: in a conversation, or a menu with no
// buffers, they rest.
bool applies_in(core::Command c, core::CommandContext now) {
    if (!core::overlap(core::context_of(c), now)) return false;
    switch (c) {
        case core::Command::NextFighter:
        case core::Command::PreviousFighter:
        case core::Command::NextLine:
        case core::Command::PreviousLine: return now == core::CommandContext::Battle || results::open() || review::open();
        case core::Command::Resource: return review::open();
        case core::Command::Describe: return looks::available();
        default: return true;
    }
}

// Buttons whose held command works here: a press of these waits for the release. In battle, say, they don't.
void tell_holdable() {
    uint32_t buttons = 0;
    const auto now = context_now();
    for (size_t i = 0; i < core::kCommandCount; ++i) {
        const auto& chord = g_config.pad[i];
        if (chord && chord->hold && applies_in(static_cast<core::Command>(i), now)) buttons |= core::bit(chord->button);
    }
    input::set_holdable(buttons);
}

void run_commands() {
    std::string unused;  // logged only if the press did nothing at all
    bool ran = false;
    for (core::Command c : input::take_commands()) {
        const auto now = context_now();  // each time: the command before may have changed it
        if (!applies_in(c, now)) {
            unused += std::format("{}{} ({})", unused.empty() ? "" : ", ", core::command_id(c), core::context_id(now));
            continue;
        }
        ran = true;
        log::write("input", std::format("command {}", core::command_id(c)));
        switch (c) {
            case core::Command::Help:
                speak_help([now](core::Command other) { return applies_in(other, now); });
                break;
            case core::Command::RepeatLast: {
                // A conversation box on screen first, whatever was said since (the user's call, 2026-12-31).
                std::string last = g_menu_open || battle::active() ? std::string() : screens::conversation_line();
                if (last.empty()) last = speech::last_line();
                speech::speak(last.empty() ? std::string(strings::nothing_to_repeat) : last, speech::Kind::Answer);
                break;
            }
            case core::Command::Settings:
                if (g_menu_open) close_menu(strings::settings_closed);
                else open_menu();
                break;
            case core::Command::ResetSpeech:
                speech::reset();
                speech::speak(strings::speech_reset, speech::Kind::Urgent);
                break;
            case core::Command::NextFighter:
            case core::Command::PreviousFighter:
            case core::Command::NextLine:
            case core::Command::PreviousLine:
                if (results::open()) results::on_review(c);
                else if (review::open()) review::on_review(c);
                else battle::on_review(c);
                break;
            case core::Command::ScreenButtons:
                prompts::speak();
                break;
            case core::Command::Mechanic:
                battle::speak_mechanic();
                break;
            case core::Command::Hp:
                battle::speak_hp();
                break;
            case core::Command::Ap:
                battle::speak_ap();
                break;
            case core::Command::Resource:
                review::speak_resource();
                break;
            case core::Command::Describe:
                looks::speak();
                break;
            case core::Command::NextItem:
            case core::Command::PreviousItem:
                if (cues::world_aiming()) cues::select_world_target(c == core::Command::NextItem ? 1 : -1);
                else nav::on_command(c);
                break;
            case core::Command::WhereAmI:
                if (module_off("places")) speech::speak(strings::feature_fault(strings::feature_places), speech::Kind::Answer);
                else places::where_am_i();
                break;
            case core::Command::Unexplored:
                if (module_off("unexplored")) speech::speak(strings::feature_fault(strings::feature_unexplored), speech::Kind::Answer);
                else nav::on_command(c);
                break;
            case core::Command::Explore:
                if (module_off("explore")) speech::speak(strings::feature_fault(strings::feature_explore), speech::Kind::Answer);
                else explore::toggle();
                break;
            default:
                nav::on_command(c);
                break;
        }
    }
    if (!ran && !unused.empty()) log::write("input", "nothing to do here for " + unused);
}

// Never leave the game without its controller, or a sound playing, when part of the mod stops.
// Only the mod's own state: nothing here calls into the game.
void release_everything() {
    close_menu("");
    g_prompt_open = false;
    g_prompt_done = nullptr;
    input::set_walk_stick(false);
    drive::stop_all();
    input::set_stick_block(false);
    audio::stop_loops();
}

// Each module timed (one over 4 ms is logged by name, to find what stalls the frame) and guarded.
template <class Fn>
void timed(const char* what, std::string_view spoken, Fn&& fn) {
    if (module_off(what)) return;
    const auto t0 = std::chrono::steady_clock::now();
    engine::set_stage(what);
    const bool ok = engine::guard(what, fn);
    engine::set_stage(nullptr);
    if (!ok) {
        g_off.insert(what);
        log::error("{} is off until the game restarts", what);
        release_everything();
        speech::speak(strings::feature_fault(spoken), speech::Kind::Urgent);
        return;
    }
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    if (us >= 4000) log::write("perf", std::format("{}: {:.1f} ms", what, us / 1000.0));
}

// Which device the game is showing prompts for: its input manager (BP_InputManager_C on the
// player controller) keeps CurrentInputType. The enum's values are unnamed in the game
// (NewEnumerator0..2), so for now this only logs changes, to learn which number is which.
// Commands run about every frame (5 ms), so a mod button press is acted on at once; the readers poll every
// 100 ms, which is plenty for them and keeps the per-frame cost down.
void on_tick() {
    timed("classes", strings::feature_nav, [] { engine::classes_frame(); });  // first: the mapping gives it its time
    timed("commands", strings::feature_commands, [] { run_commands(); });
    timed("settings", strings::feature_settings, [] { menu_frame(); });
    timed("race", strings::feature_race, [] { race::frame(); });  // before the route it affects
    timed("nav frame", strings::feature_nav, [] { nav::frame(); });
    timed("drive", strings::feature_nav, [] { drive::frame(); });  // after it: passes its stick on
    timed("explore", strings::feature_explore, [] { explore::frame(); });
    timed("places", strings::feature_places, [] { places::frame(); });
    timed("unexplored", strings::feature_unexplored, [] { unexplored::frame(); });
    timed("combat cues", strings::feature_combat_cues, [] { cues::frame(); });
    timed("press cue", strings::feature_press_cue, [] { press_cue::frame(); });
    timed("assists", strings::feature_assists, [] { assists::frame(); });
    timed("boulders", strings::feature_boulders, [] { boulders::frame(); });
    timed("cutscenes", strings::feature_cutscenes, [] { cutscenes::frame(); });
    timed("switching", strings::feature_switching, [] { switching::frame(); });
    timed("volley", strings::feature_volley, [] { volley::frame(); });
    timed("focus", strings::feature_focus, [] { tile_lists::frame(); });
    static auto last = std::chrono::steady_clock::time_point{};
    const auto now = std::chrono::steady_clock::now();
    if (now - last < std::chrono::milliseconds(100)) return;
    last = now;
    timed("commands", strings::feature_commands, [] { tell_holdable(); });
    timed("input type", strings::feature_input_type, [] {
        bindings::keyboard();  // logs each switch
        bindings::tick();
    });
    timed("focus", strings::feature_focus, [] { focus::tick(); });
    timed("screens", strings::feature_screens, [] { screens::tick(); });
    timed("battle", strings::feature_battle, [] { battle::tick(); });
}

void on_fault() {
    release_everything();
    speech::speak(strings::engine_fault, speech::Kind::Urgent);
}

}  // namespace

namespace prompt {
void open(std::string speech, std::string initial, std::function<void(std::optional<std::string>)> done) {
    if (g_menu_open) close_menu("");
    if (g_prompt_open) close_prompt(std::nullopt);
    if (route::walking()) route::stop();  // the game no longer sees the controller
    drive::release();
    g_entry = core::TextEntry(initial);
    g_prompt_done = std::move(done);
    g_prompt_open = true;
    input::set_menu_mode(true);
    speech::speak(speech, speech::Kind::Answer);
}
bool is_open() { return g_prompt_open; }
}  // namespace prompt

void register_with_engine(const core::Config& config, const std::filesystem::path& ini_path) {
    g_config = config;
    g_ini_path = ini_path;
    bindings::set_config(config);
    screens::set_config(config);
    battle::set_config(config);
    cues::set_config(config);
    route::set_config(config);
    explore::set_config(config);
    assists::set_config(config);
    volley::set_config(config);
    switching::set_config(config);
    places::set_config(config);
    world_map::set_config(config);
    press_cue::set_config(config);
    nav::set_config(config);
    const auto saved = [&](std::string_view name, std::string_view old_name) {
        std::string told;
        const auto path = core::saved_file(ini_path.parent_path(), name, old_name, told);
        if (!told.empty()) log::info("saved files: {}", told);
        return path;
    };
    nav::set_marks_path(saved("marks.txt", "paintedaccess_marks.txt"));
    nav::set_hidden_path(saved("hidden.txt", "paintedaccess_hidden.txt"));
    nav::set_travel_path(saved("entrances.txt", "paintedaccess_entrances.txt"));
    nav::set_numbers_path(saved("numbers.txt", "paintedaccess_numbers.txt"));
    places::set_known_path(saved("places.txt", "paintedaccess_places.txt"));
    unexplored::set_folder(ini_path.parent_path() / "explored");
    engine::watch_function("BP_OnFocusReceived", kFocusReceived);
    engine::watch_function("BP_OnActivated", kActivated);
    engine::watch_function("BP_OnDeactivated", kDeactivated);
    // The battle manager announces itself: these run on it as each battle loads and at every turn,
    // so it never has to be searched for (a search walks every object in the game).
    for (const char* f : {"OnBattleDependenciesFullyLoaded", "ProcessNextCharacterBattleStartEvent", "ProcessNextTurnStartListener"}) {
        engine::watch_function(f, kBattleManager);
    }
    engine::watch_function("Disappear", kActionBanner);
    engine::watch_function("OnInputMethodChanged", kModalInput);
    // A broken lock tells its cage Blueprint to Blueprint, unseen by the hook; the cage's layer then
    // fades on one of two timelines (BP_PaintCageLayer_Master), whose updates pass through it.
    engine::watch_function("Disappear__UpdateFunc", kCageLayer);
    engine::watch_function("DissapearBubble__UpdateFunc", kCageLayer);  // the game's spelling
    // Doors open Blueprint to Blueprint too; the end of their movement passes through the hook. Other
    // actors share the first name, so doors::on_moved checks the class.
    for (const char* f : {"Timeline__FinishedFunc", "TimelineDoorsAnimation__FinishedFunc", "Timeline_UpAnimation__FinishedFunc",
                          "Timeline_DownAnimation__FinishedFunc", "MaterialParams__FinishedFunc", "TimelineReverse__FinishedFunc"}) {
        engine::watch_function(f, kDoorMoved);
    }
    // Story parts of a level (the Curator's training, with the wall that shuts the manor's way out).
    engine::watch_function("OnDataLayerStateChanged", kLevelPart);
    engine::watch_function("OnPlatformMovementStart", kPlatform);
    engine::watch_function("OnPlatformMovementEnd", kPlatform);
    engine::watch_function("SpawnBoulder", kBoulder);  // by its timer; the very first is unseen by the hook
    engine::watch_function("ShootProjectile", kVolleyShot);  // on a timer, so it passes through
    // Popups are created and added to the viewport, so their Construct event passes through the
    // hook (every Blueprint widget's does; on_construct checks the class). The QTE ring's appear
    // animation ends through an animation delegate, which also passes through it.
    engine::watch_function("Construct", kConstruct);
    engine::watch_function("OnAppearAnimationFinished", kQteWindow);
    // Chapter title cards are placed by the level sequence, not opened as screens, and are filled
    // by Blueprint calls that never pass through the hook (SetTitleParameters didn't, 2026-12-10).
    // PreConstruct does: from there the card is watched like a screen.
    engine::watch_function("PreConstruct", kPreConstruct);
    // Called by the game's native subtitle code for each line (seen in the log, 2026-12-10).
    engine::watch_function("OnSubtitleWidgetCreated_BP", kSubtitle);
    engine::watch_function("BndEvt__BP_jRPG_Character_World_BP_FallDetectorComponent_K2Node_ComponentBoundEvent_2_OnKillByFallDetected__DelegateSignature", kFallKill);
    engine::watch_function("BndEvt__BP_jRPG_MapTeleportPoint_TeleportBox_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", kEntrance);
    // The Pictos page's own navigation, run when a move leaves an equipped slot sideways.
    engine::watch_function("DoCustomNavigationPictoSlots", kLeaveSlots);
    // Named after another button, but bound to the party's (its script adds or removes; seen in the log).
    engine::watch_function("WBP_GM_TeamOverview3D_Page_C.BndEvt__WBP_GM_TeamOverview_Page_WBP_GM_PromptGeneric_BackToExploration_1_K2Node_ComponentBoundEvent_0_OnPressed__DelegateSignature", kPartyToggle);
    engine::watch_function("WBP_Settings_MappingOptionEntry_C.OnAddedToFocusPath", kKeyRow);
    engine::watch_function("BP_jRPG_Character_World_C.InpActEvt_CharacterSwitchAction_K2Node_EnhancedInputActionEvent_19", kCharacterSwitch);
    // The Lamp Trial: the ritual's sequence calls these once per flash (the Alpha has its own).
    engine::watch_function("Idle2LampEvent", kLampLit);
    engine::watch_function("FXLampPuzzle_EventKey", kLampLit);
    engine::watch_function("BP_FX_JumpFlare_C.ReceiveBeginPlay", kJumpFlare);
    engine::watch_function("WBP_GradientChargeGauge_C.OnGradientGaugeChanged", kGradientGauge);
    // Not BP_OnHovered: it fires for whatever the mouse pointer rests on, which doubled every line.
    engine::set_event_handler(on_event);
    engine::set_tick_handler(on_tick, 5);  // ~every frame (the hook fires many times per frame); see on_tick
    engine::set_fault_handler(on_fault);
}

}  // namespace e33::ui
