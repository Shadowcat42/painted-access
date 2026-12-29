// The game's rebinding pages (settings, Controls: Keybinds for keyboard and mouse, Controller).
//
// From the scripts (2026-12-29): each page's list (WBP_Settings_InputOptionsList and
// WBP_Settings_GampadInputOptionsList, the game's spelling) holds an EditBindingsButton and a ScrollBox of
// headings (Exploration, Interface, Battle) and rows (WBP_Settings_MappingOptionEntry). The rows are
// disabled until Edit Bindings is pressed (IsEditMode); then that button says Apply Bindings, and
// down goes to the first row. A row's focus is on its key box, an InputKeySelector, which isn't
// a CommonUI button and so never gives BP_OnFocusReceived: the row's OnAddedToFocusPath is the event.
// Confirm on it makes it wait for a key ("..."); one of its EscapeKeys calls that off. A key already used by
// an action in the same category opens a dialog (ConflictModal): yes sets the others to None, no
// puts this one back, or to None if its old key has been taken.
//
// So what a key was set to is said once no such dialog is open, with every action that lost its own.
// While waiting, only the box knows (GetIsSelectingKey), and the controller's tells nobody:
// it's asked each tick, for the one row in focus.
#include <chrono>
#include <format>
#include <string>
#include <utility>
#include <vector>

#include "core/key_rows.h"
#include "core/message.h"
#include "core/strings.h"
#include "core/text.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"
#include "ui/widgets.h"

namespace e33::ui::keybinds {

namespace {

engine::Ref g_row;          // the row in focus
engine::Ref g_list;         // the list its page has, or the one whose Edit Bindings button has focus
std::string g_heading;      // the heading said last
core::KeyList g_before;     // the list's keys before the one being set
std::string g_key;          // the key of the row in focus, as last said
bool g_waiting = false;     // the box waits for a key
bool g_editing = false;

bool is_row(Obj w) { return w && engine::is_a(w, "WBP_Settings_MappingOptionEntry_C"); }
bool is_list(Obj w) {
    return w && (engine::is_a(w, "WBP_Settings_InputOptionsList_C") || engine::is_a(w, "WBP_Settings_GampadInputOptionsList_C"));
}

Obj list_of(Obj row) {
    for (Obj o = row; o; o = engine::outer(o))
        if (is_list(o)) return o;
    return {};
}

bool for_pad(Obj row) { return engine::byte_prop(row, "MappingInputType").value_or(0) == 1; }
Obj key_box(Obj row) { return engine::obj_prop(row, for_pad(row) ? "GamepadInputSelector" : "InputKeySelector"); }

std::string key_name(Obj row) {
    return engine::name_field(engine::struct_field(engine::struct_prop(key_box(row), "SelectedKey"), "Key"), "KeyName").value_or("");
}

std::string key_words(Obj row) {
    std::string key = key_name(row);
    // Confirm on the controller reaches the box as a mouse click; the row's script turns it back.
    if (for_pad(row) && key == "LeftMouseButton") key = "Gamepad_FaceButton_Bottom";
    const std::string words = bindings::key_words(key);
    return words.empty() ? std::string(strings::no_key) : words;
}

std::string label(Obj row) { return engine::text_prop(row, "OptionName").value_or(""); }

struct Entry {
    Obj row;
    std::string heading;
};
std::vector<Entry> entries(Obj list) {
    std::vector<Entry> out;
    std::string heading;
    for (Obj c : panel_children(engine::obj_prop(list, "ScrollBox"))) {
        if (hidden(c)) continue;
        if (is_row(c)) out.push_back({c, heading});
        else if (engine::is_a(c, "TextBlock")) heading = text_of(c);
    }
    return out;
}

core::KeyList keys(Obj list) {
    core::KeyList out;
    for (const Entry& e : entries(list)) out.emplace_back(label(e.row), key_name(e.row));
    return out;
}

bool waiting(Obj row) {
    engine::Call c(key_box(row), "GetIsSelectingKey");
    return c && c.invoke() && c.boolean().value_or(false);
}

// The conflict dialog is up. The list lets go of it when it's answered, but not when the game closes it
// itself (a switch of device): then it's there and not active, for good.
bool deciding(Obj list) {
    static engine::Ref seen;
    static std::chrono::steady_clock::time_point since;
    Obj modal = engine::obj_prop(list, "ConflictModal");
    if (!modal) return false;
    if (!(engine::ref(modal) == seen)) {
        seen = engine::ref(modal);
        since = std::chrono::steady_clock::now();
    }
    // New, it may take a moment to become active.
    return engine::bool_prop(modal, "bIsActive").value_or(false) || std::chrono::steady_clock::now() - since < std::chrono::milliseconds(700);
}

// The key the row has now, and the actions that lost theirs to it.
void say_result(Obj list, Obj row) {
    const auto all = entries(list);
    const auto now = keys(list);
    core::MessageBuilder mb;
    mb.add(key_words(row));
    for (const size_t i : core::lost_keys(g_before, now))
        if (i < all.size() && !(all[i].row == row)) mb.add(strings::now_no_key(now[i].first));
    const std::string text = mb.build();
    log::write("keybinds", std::format("{} set: {} -> \"{}\"", label(row), key_name(row), text));
    g_before = now;
    g_key = key_name(row);
    speech::speak(text, speech::Kind::Answer);
}

}  // namespace

void on_row_focus(Obj row) {
    // Back from a dialog, or its key box passing focus around: it was read already.
    if (!is_row(row) || engine::ref(row) == g_row) return;
    Obj list = list_of(row);
    if (!list) return;
    const bool from_button = !engine::resolve(g_row);
    g_row = engine::ref(row);
    g_list = engine::ref(list);
    g_waiting = false;
    g_before = keys(list);
    g_key = key_name(row);
    if (from_button) g_heading.clear();
    const auto all = entries(list);
    core::MessageBuilder mb;
    for (size_t i = 0; i < all.size(); ++i) {
        if (!(all[i].row == row)) continue;
        if (all[i].heading != g_heading) mb.add(g_heading = all[i].heading);
        mb.add(label(row)).add(key_words(row)).add(strings::position(static_cast<int>(i), static_cast<int>(all.size())));
    }
    const std::string text = mb.build();
    log::write("keybinds", std::format("row {} ({}) -> \"{}\"", engine::name(row), key_name(row), text));
    focus::left_buttons();
    review::on_focus({}, row);
    if (!text.empty()) speech::speak(text, speech::Kind::Answer);
}

void on_button_focus(Obj button, Obj owner) {
    // A dialog's own buttons (keyboard): the row is still the one behind it.
    if (ancestor_of_class(button, "WBP_ModalPopup_C", 32)) return;
    const bool from_row = g_row.p != nullptr;
    g_row = {};
    g_waiting = false;
    const engine::Ref list = is_list(owner) ? engine::ref(owner) : engine::Ref{};
    if (from_row || !(list == g_list)) g_editing = engine::bool_prop(engine::resolve(list), "IsEditMode").value_or(false);
    g_list = list;
}

std::string tab(Obj list) {
    if (!is_list(list)) return {};
    std::string page, name;
    if (Obj p = ancestor_of_class(list, "WBP_Settings_GenericPage_C", 32)) page = engine::text_prop(p, "SettingsCategoryName").value_or("");
    if (Obj p = ancestor_of_class(list, "WBP_Settings_ControlsPage_C", 48)) {
        engine::Call c(engine::obj_prop(p, "ControlsWidgetSwitcher"), "GetActiveWidgetIndex");
        const auto tabs = panel_children(engine::obj_prop(engine::obj_prop(p, "WBP_Top_MenuHorizontal_ControlsCategories"), "HorizontalBox_MenuItems"));
        const int i = c && c.invoke() ? static_cast<int>(c.number().value_or(-1)) : -1;
        if (i >= 0 && i < static_cast<int>(tabs.size())) name = text_of(tabs[i]);
    }
    return core::MessageBuilder().add(page).add(name).build();
}

void tick() {
    Obj list = engine::resolve(g_list);
    if (!list) return;
    const bool editing = engine::bool_prop(list, "IsEditMode").value_or(false);
    const bool changed = editing != g_editing;
    g_editing = editing;
    if (changed) log::write("keybinds", editing ? "editing" : "not editing");
    Obj row = engine::resolve(g_row);
    if (!row) {
        // The button has focus and stays there: it's Apply Bindings now, or Edit Bindings again.
        if (changed && !g_row.p) speech::speak(text_of(engine::obj_prop(list, "EditBindingsText")), speech::Kind::Answer);
        return;
    }
    if (!editing) {  // applied, reverted or reset: the rows are off, and focus goes to the button
        g_row = {};
        g_waiting = false;
        return;
    }
    if (waiting(row)) {
        if (!g_waiting) speech::speak(for_pad(row) ? strings::press_a_button : strings::press_a_key, speech::Kind::Answer);
        g_waiting = true;
        return;
    }
    if (deciding(list)) return;
    // Called off, it says the key it still has. One pressed between two ticks was never seen waiting.
    if (!g_waiting && key_name(row) == g_key) return;
    g_waiting = false;
    say_result(list, row);
}

std::optional<review::Section> focused(Obj row) {
    if (!is_row(row)) return std::nullopt;
    review::Section s{label(row), {key_words(row)}};
    engine::Call c(row, "GetOptionDescription");
    if (c && c.invoke())
        for (std::string& l : core::description_lines(c.text("OptionDescription").value_or(""))) s.lines.push_back(std::move(l));
    return s;
}

std::vector<review::Section> sections(Obj page) {
    std::vector<review::Section> out;
    Obj list = engine::obj_prop(page, "WBP_Settings_InputOptionsList");
    if (!list) list = engine::obj_prop(page, "WBP_Settings_GampadInputOptionsList");
    if (!is_list(list)) return out;
    for (const Entry& e : entries(list)) {
        if (out.empty() || out.back().name != e.heading) out.push_back({e.heading, {}});
        out.back().lines.push_back(core::MessageBuilder().add(label(e.row)).add(key_words(e.row)).build());
    }
    return out;
}

}  // namespace e33::ui::keybinds
