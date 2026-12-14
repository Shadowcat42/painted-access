// Focus-driven menus: CommonUI buttons, settings rows with their value selectors, and modal
// dialogs. See docs/ui-map.md for how the game's menus behave.
#include <chrono>
#include <format>
#include <optional>
#include <string>
#include <vector>

#include "core/announce_gate.h"
#include "core/message.h"
#include "core/strings.h"
#include "engine/engine.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"

namespace e33::ui {

namespace {

using engine::Obj;

// ---- Settings value selectors ----

// A cheap number that changes whenever the selector's value does, polled by the tick.
std::optional<double> value_key(Obj sel) {
    if (engine::is_a(sel, "WBP_SliderSelector_C")) return engine::number_prop(sel, "CurrentValue");
    if (engine::is_a(sel, "WBP_NamedValueSelector_C")) {
        if (auto i = engine::int_prop(sel, "SelectedEntryIndex")) return static_cast<double>(*i);
    }
    return std::nullopt;
}

// with_position adds "2 of 19" for multi-choice values: wanted when the value changes, but not in
// the row's focus line, which already ends with the row's own position.
std::string value_text(Obj sel, bool with_position = true) {
    if (engine::is_a(sel, "WBP_SliderSelector_C")) {
        std::string shown = text_of(engine::obj_prop(sel, "TextBlock_ValueName"));
        if (!shown.empty()) return shown;
        const auto v = engine::number_prop(sel, "CurrentValue");
        if (!v) return {};
        return engine::text_prop(sel, "TextPrefix").value_or("") + format_number(*v) +
               engine::text_prop(sel, "TextSuffix").value_or("");
    }
    if (engine::is_a(sel, "WBP_NamedValueSelector_C")) {
        const auto names = engine::text_array_prop(sel, "AvailableNames");
        const auto index = engine::int_prop(sel, "SelectedEntryIndex");
        if (index && *index >= 0 && *index < static_cast<int>(names.size())) {
            core::MessageBuilder mb;
            mb.add(names[static_cast<size_t>(*index)]);
            // A two-way toggle doesn't need "1 of 2".
            if (with_position && !engine::is_a(sel, "WBP_NamedBoolSelector_C") && names.size() > 2) {
                mb.add(strings::position(*index, static_cast<int>(names.size())));
            }
            return mb.build();
        }
        return text_of(engine::obj_prop(sel, "TextBlock_ValueName"));
    }
    return text_of(sel);
}

// The value widget in a settings row's named slot.
Obj row_selector(Obj row) {
    Obj slot = engine::obj_prop(row, "NamedSlot_WidgetSelector");
    auto kids = panel_children(slot);
    return kids.empty() ? Obj{} : kids.front();
}

// ---- Describing the focused control ----

struct Description {
    std::string text;
    std::string value;  // the value part of text, for controls that have one
    Obj selector;       // value widget to watch, if any
    std::string page;   // settings category the control is on, if any
};

// The settings page (category) a row belongs to: walk the outer chain
// (row -> WidgetTree -> options list -> WidgetTree -> page).
std::string settings_category(Obj row) {
    Obj page = ancestor_of_class(row, "WBP_Settings_GenericPage_C");
    return page ? engine::text_prop(page, "SettingsCategoryName").value_or("") : std::string();
}

// Focus on the arrow buttons inside a value selector is the game's way of applying left/right;
// focus returns to the row right after, so these are never announced.
bool is_selector_part(Obj button, Obj owner) {
    return engine::is_a(button, "WBP_CommonVirtualButton_C") ||
           (owner && (engine::is_a(owner, "WBP_NamedValueSelector_C") || engine::is_a(owner, "WBP_SliderSelector_C")));
}

Description describe(Obj button) {
    Description d;
    core::MessageBuilder mb;
    Obj owner = owning_user_widget(button);

    if (owner && engine::is_a(owner, "WBP_Settings_OptionEntry_C")) {
        mb.add(engine::text_prop(owner, "OptionName").value_or(""));
        d.selector = row_selector(owner);
        if (d.selector) {
            d.value = value_text(d.selector);
            mb.add(value_text(d.selector, false));
        }
        mb.add_if(engine::bool_prop(owner, "ForceLocked").value_or(false), strings::state_disabled);
        mb.add(position_of(owner));
        d.text = mb.build();
        d.page = settings_category(owner);
        return d;
    }

    std::string label = text_of(button);
    // Title-screen style: the label is a sibling named after the button (ContinueButton -> ContinueText).
    if (label.empty() && owner) {
        if (auto prop = engine::prop_name_pointing_at(owner, button)) {
            if (prop->ends_with("Button")) {
                const std::string stem = prop->substr(0, prop->size() - 6);
                label = text_of(engine::obj_prop(owner, stem + "Text"));
                if (label.empty()) label = text_of(engine::obj_prop(owner, stem + "TextBlock"));
            }
        }
    }
    mb.add(label);
    mb.add_if(engine::is_a(button, "WBP_Button_TopMenu_Horizontal_C"), strings::role_tab);
    mb.add(position_of(button));
    d.text = mb.build();
    return d;
}

// ---- Dialogs ----

// WBP_ModalPopup_C: title, message, and the labels of whichever response buttons are shown.
// Its buttons answer to key bindings rather than taking focus, so the whole dialog is read when
// it opens.
// The dialog's buttons. With a controller the game makes them unfocusable and shows a button
// prompt beside each instead (WBP_ModalPopup.SetupInputMethod): each is pressed directly, so the
// prompts are read with the labels. The buttons come from the game's DT_CommonUIActionComposite
// rows CommonUI_Navigation_Modal_*: Confirm Cross, HoldConfirm Cross held for 1 s, Swap Triangle,
// Back (Cancel) Circle. With keyboard and mouse the buttons take focus and focus reads them.
std::string modal_buttons(Obj modal) {
    const auto shown = [&](const char* w) { Obj o = engine::obj_prop(modal, w); return o && !hidden(o); };
    const bool pad = shown("ConfirmActionBinding") || shown("CancelActionBinding");
    struct Stem { const char* name; const char* key; bool hold; };
    static constexpr Stem kStems[] = {{"Confirm", "Gamepad_FaceButton_Bottom", false},
                                      {"HoldConfirm", "Gamepad_FaceButton_Bottom", true},
                                      {"Swap", "Gamepad_FaceButton_Top", false},
                                      {"Cancel", "Gamepad_FaceButton_Right", false}};
    std::string out;
    for (const Stem& s : kStems) {
        Obj button = engine::obj_prop(modal, std::string(s.name) + "Button");
        if (!button || hidden(button)) continue;
        std::string label = text_of(engine::obj_prop(modal, std::string(s.name) + "TextBlock"));
        if (label.empty()) label = text_of(button);
        if (pad) {
            const std::string key = bindings::for_key(s.key);
            if (!key.empty()) label = strings::binding(s.hold ? strings::hold(key) : key, label);
        }
        if (!out.empty()) out += pad ? ". " : ", ";
        out += label;
    }
    return out;
}

std::string describe_modal(Obj modal) {
    core::MessageBuilder mb;
    std::string title = text_of(engine::obj_prop(modal, "PopupTitle"));
    if (title.empty()) title = engine::text_prop(modal, "PopupTitleText").value_or("");
    std::string message = text_of(engine::obj_prop(modal, "PopupMessage"));
    if (message.empty()) message = engine::text_prop(modal, "PopupMessageText").value_or("");
    mb.add(title).add(message).add(modal_buttons(modal));
    return mb.build();
}

// ---- State (game thread only) ----

core::AnnounceGate g_gate;
engine::Ref g_selector;
std::string g_focus_id;
// The control focused when a dialog opened. The game gives focus back to it when the dialog
// closes (after a confirm too, as the screen closes), and it was read just before: so that
// return is silent. Cleared once it happens, or when another screen opens.
std::string g_return_id;
std::optional<double> g_last_key;
std::string g_page;  // settings category last announced
std::chrono::steady_clock::time_point g_context_spoken_at{};
// Focus rescue: at startup the title screen asks for its focus target but no button gets focus
// until the player clicks. If nothing has focus a second after it opens, focus its target ourselves.
bool g_focus_seen = false;
engine::Ref g_rescue_screen;
std::chrono::steady_clock::time_point g_rescue_at{};

void say(const std::optional<core::Utterance>& u) {
    if (u) speech::speak(u->text);  // a focus move follows a press, so speech decides it interrupts
}

void rescue_focus() {
    Obj screen = engine::resolve(g_rescue_screen);
    g_rescue_screen = {};
    if (!screen || g_focus_seen) return;
    Obj target = engine::call_obj(screen, "BP_GetDesiredFocusTarget");
    const bool ok = target && engine::call(target, "SetFocus");
    log::write("focus", std::format("rescue: nothing focused on {}; SetFocus({}) {}", engine::class_name(screen),
                                    target ? engine::name(target) : "no target", ok ? "called" : "failed"));
}

}  // namespace

// A new screen, dialog or game event: resets the focus gate so the next focus move reads in full.
// Interrupting is decided by speech::speak (right after a press); `urgent` always interrupts.
void speak_context(std::string_view text, bool urgent) {
    if (text.empty()) return;
    g_gate.reset();
    g_selector = {};
    g_context_spoken_at = std::chrono::steady_clock::now();
    speech::speak(text, urgent);
}

namespace focus {

// The player switched between keyboard and controller with a dialog open: the game swaps its
// buttons for prompts (or back), so say the prompts. On keyboard, focus reads the buttons itself.
void on_modal_input_changed(Obj modal) {
    if (!engine::is_a(modal, "WBP_ModalPopup_C")) return;
    Obj confirm = engine::obj_prop(modal, "ConfirmActionBinding");
    Obj cancel = engine::obj_prop(modal, "CancelActionBinding");
    const bool pad = (confirm && !hidden(confirm)) || (cancel && !hidden(cancel));
    const std::string text = modal_buttons(modal);
    log::write("dialog", std::format("input method changed ({}): {}", pad ? "controller" : "keyboard", text));
    if (pad) speech::speak(text);
}

void on_activated(Obj self) {
    if (engine::is_a(self, "WBP_MM_TitleScreen_C")) {
        g_focus_seen = false;
        g_rescue_screen = engine::ref(self);
        g_rescue_at = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    }
    if (!engine::is_a(self, "WBP_ModalPopup_C")) {
        g_return_id.clear();
        return;
    }
    const std::string text = describe_modal(self);
    log::write("dialog", text);
    if (!g_focus_id.empty()) g_return_id = g_focus_id;
    // A confirmation dialog stops the game until it's answered, so it cuts off whatever was being
    // said (the player's call, 2026-12-14; they had first asked for dialogs to queue).
    speak_context(text, true);
}

void on_focus_received(Obj self) {
    if (!engine::is_a(self, "CommonButtonBase")) return;
    g_focus_seen = true;
    const Obj owner = owning_user_widget(self);
    if (is_selector_part(self, owner)) return;
    const Description d = describe(self);
    log::write("focus", std::format("{} [{}] owner {} panel {} page \"{}\" -> \"{}\"", engine::name(self),
                                    engine::class_name(self), engine::class_name(owner),
                                    engine::class_name(parent_panel(self)), d.page, d.text));
    if (d.text.empty()) return;
    const engine::Ref r = engine::ref(self);
    g_focus_id = std::format("{}:{}", r.index, r.p);
    g_selector = engine::ref(d.selector);
    g_last_key = d.selector ? value_key(d.selector) : std::nullopt;
    auto u = g_gate.on_focus(g_focus_id, d.text, d.value);
    if (!g_return_id.empty() && g_focus_id == g_return_id) {
        g_return_id.clear();
        log::write("focus", "back from a dialog: not repeated");
        u.reset();
    }
    // Switching settings tabs moves focus straight to the new page's first row, so the category
    // name is spoken with the first row focused on a new page.
    if (u && !d.page.empty() && d.page != g_page && u->text == d.text) {
        u->text = core::MessageBuilder().add(d.page).add(strings::role_tab).add(d.text).build();
    }
    if (u || d.page.empty()) g_page = d.page;
    if (u && std::chrono::steady_clock::now() - g_context_spoken_at < std::chrono::milliseconds(1500)) u->interrupt = false;
    say(u);
}

void tick() {
    if (g_rescue_screen.p && std::chrono::steady_clock::now() >= g_rescue_at) rescue_focus();
    if (!g_selector.p) return;
    Obj sel = engine::resolve(g_selector);
    if (!sel) {
        g_selector = {};
        return;
    }
    const auto key = value_key(sel);
    if (!key || key == g_last_key) return;
    g_last_key = key;
    say(g_gate.on_value(g_focus_id, value_text(sel)));
}

}  // namespace focus

}  // namespace e33::ui
