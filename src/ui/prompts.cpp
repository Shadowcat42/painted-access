// Which button does what on the screen that's up, from the prompts the game draws there.
//
// The game draws a prompt with one of three widgets (their scripts and trees, 2026-12-20):
// - WBP_TextualInputActionBinding: an icon and its words (the merchant's Buy Item, Fight Merchant
//   and Back; WBP_GM_PromptGeneric wraps one). The words are ForcedInputText, else the DisplayName of
//   its CommonUI action (a row of DT_CommonUIActionComposite).
// - WBP_CommonBoundActionButton: an entry of the action bar at the bottom of the menus
//   (InputActionBinding, ActionNameText).
// - WBP_InputActionBinding alone: an icon with no words of its own (the arrows beside the tabs, the
//   sort and filter boxes, the battle wheel's buttons). Named here by what holds it.
// All three draw WBP_InputActionBinding, whose CurrentKey is the button the icon shows. Whether it
// has to be held is in the action's row (bActionRequiresHold) or on the button around it
// (bRequiresHold); on screen that's the ring that fills.
// A prompt that can't be used is dimmed (the merchant's Buy Item: opacity 0.3) or disabled; one that
// doesn't apply is hidden, with the button around it.
//
// Walked only when asked for: a menu holds a few thousand widgets.
#include <algorithm>
#include <chrono>
#include <deque>
#include <format>
#include <string>
#include <vector>

#include "core/message.h"
#include "core/strings.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"
#include "ui/widgets.h"

namespace e33::ui::prompts {

namespace {

std::deque<engine::Ref> g_active;  // activated screens, newest first
engine::Ref g_focus;               // the button focused last

// The action's row in the game's table, for the prompts that name one.
engine::StructRef action_row(Obj input) {
    return engine::data_table_row(engine::struct_field(engine::struct_prop(input, "InputBindingParameters"), "CommonUIInputAction"));
}

bool row_holds(engine::StructRef row) {
    const char* device = bindings::keyboard() ? "KeyboardInputTypeInfo" : "DefaultGamepadInputTypeInfo";
    return engine::bool_field(engine::struct_field(row, device), "bActionRequiresHold").value_or(false);
}

std::string line(Obj input, const std::string& label, bool hold, bool usable) {
    const std::string key = bindings::shown_key(input);
    if (key.empty() || label.empty()) return {};
    core::MessageBuilder mb;
    mb.add(strings::binding(hold || row_holds(action_row(input)) ? strings::hold(key) : key, label));
    mb.add_if(!usable, strings::state_disabled);
    return mb.build();
}

std::string textual_label(Obj prompt) {
    std::string label;
    for (const char* w : {"Text_Prompt_Horizontal", "Text_Prompt_Vertical_Above", "Text_Prompt_Vertical_Below"}) {
        Obj text = engine::obj_prop(prompt, w);
        if (label.empty() && text && !hidden(text)) label = text_of(text);
    }
    if (label.empty()) label = engine::text_prop(prompt, "ForcedInputText").value_or("");
    if (label.empty()) label = engine::text_field(action_row(engine::obj_prop(prompt, "WBP_InputActionBinding")), "DisplayName").value_or("");
    return label;
}

// An icon with no words: named by the button it's drawn on ("Edit Pictos"), else by what it's part of.
std::string icon_label(Obj input, Obj button) {
    std::string name = engine::name(input);
    Obj holder = owning_user_widget(input);
    if (engine::is_a(holder, "WBP_ButtonBinding_C")) {
        name = engine::name(holder);
        holder = owning_user_widget(holder);
    }
    if (!holder) return {};
    const std::string cls = engine::class_name(holder);
    if (const auto known = strings::icon_prompt(cls, name); !known.empty()) return std::string(known);
    auto parts = text_parts(button);
    if (parts.empty() || parts.size() > 4) parts = text_parts(holder);
    // A whole panel's text is no name.
    if (parts.empty() || parts.size() > 4) {
        log::write("prompts", std::format("unnamed prompt {} in {}", name, cls));
        return {};
    }
    core::MessageBuilder mb;
    for (const auto& p : parts) mb.add(p);
    return mb.build();
}

struct Walk {
    std::vector<std::string> lines;
    int seen = 0;

    void add(std::string s) {
        if (!s.empty() && std::find(lines.begin(), lines.end(), s) == lines.end()) lines.push_back(std::move(s));
    }

    void visit(Obj w, int depth, double opacity, bool enabled, bool hold, Obj button = {}) {
        if (!w || depth > 48 || seen > 20000 || hidden(w)) return;
        ++seen;
        opacity *= engine::number_prop(w, "RenderOpacity").value_or(1);
        if (opacity < 0.05) return;
        enabled = enabled && engine::bool_prop(w, "bIsEnabled").value_or(true);
        const bool usable = enabled && opacity >= 0.5;
        if (engine::is_a(w, "WBP_TextualInputActionBinding_C")) {
            add(line(engine::obj_prop(w, "WBP_InputActionBinding"), textual_label(w), hold, usable));
            return;
        }
        if (engine::is_a(w, "WBP_CommonBoundActionButton_C")) {
            add(line(engine::obj_prop(w, "InputActionBinding"), text_of_prop(w, "ActionNameText"), hold, usable));
            return;
        }
        if (engine::is_a(w, "WBP_InputActionBinding_C")) {
            add(line(w, icon_label(w, button), hold, usable));
            return;
        }
        if (engine::is_a(w, "CommonButtonBase")) {
            hold = engine::bool_prop(w, "bRequiresHold").value_or(false);
            button = w;
        }
        const auto into = [&](Obj c) { visit(c, depth + 1, opacity, enabled, hold, button); };
        if (engine::is_a(w, "UserWidget")) {
            // A page kept behind the one that's up.
            if (depth > 0 && engine::is_a(w, "CommonActivatableWidget") && !engine::bool_prop(w, "bIsActive").value_or(true)) return;
            into(engine::obj_prop(engine::obj_prop(w, "WidgetTree"), "RootWidget"));
        } else if (engine::is_a(w, "WidgetSwitcher")) {
            const auto kids = panel_children(w);
            const auto i = engine::int_prop(w, "ActiveWidgetIndex").value_or(0);
            if (i >= 0 && static_cast<size_t>(i) < kids.size()) into(kids[static_cast<size_t>(i)]);
        } else if (engine::is_a(w, "ExpandableArea")) {
            into(engine::obj_prop(w, "HeaderContent"));
            if (engine::bool_prop(w, "bIsExpanded").value_or(false)) into(engine::obj_prop(w, "BodyContent"));
        } else if (engine::is_a(w, "PanelWidget")) {
            for (Obj c : panel_children(w)) into(c);
        } else if (engine::is_a(w, "DynamicEntryBoxBase")) {
            for (Obj c : dynamic_entries(w)) into(c);
        } else if (engine::is_a(w, "CommonActivatableWidgetContainerBase")) {
            into(engine::obj_prop(w, "DisplayedWidget"));
        }
    }
};

// The whole screen `w` is part of: its tabs and action bar are often the parent's.
Obj whole_screen(Obj w) {
    Obj top = w;
    for (Obj o = w; o; o = engine::outer(o))
        if (engine::is_a(o, "UserWidget")) top = o;
    return top;
}

std::vector<std::string> read(Obj w) {
    Walk walk;
    walk.visit(w, 0, 1, true, false);
    if (Obj screen = whole_screen(w); !(screen == w)) walk.visit(screen, 0, 1, true, false);
    return std::move(walk.lines);
}

// A dialog's first; then the screen with the focus; then whatever opened last and shows any (loot
// pop-ups and the like open over a screen and show none).
std::vector<std::string> find_lines() {
    for (const engine::Ref& r : g_active) {
        Obj s = engine::resolve(r);
        if (!s || !engine::is_a(s, "WBP_ModalPopup_C") || !live(s)) continue;
        if (std::string b = focus::modal_prompts(s); !b.empty()) return {std::move(b)};
    }
    if (Obj f = engine::resolve(g_focus); live(f)) {
        Obj page = whole_screen(f);
        for (Obj o = f; o; o = engine::outer(o))
            if (engine::is_a(o, "CommonActivatableWidget")) {
                page = o;
                break;
            }
        if (auto out = read(page); !out.empty()) return out;
    }
    for (const engine::Ref& r : g_active) {
        Obj s = engine::resolve(r);
        if (!live(s)) continue;
        if (auto out = read(s); !out.empty()) return out;
    }
    return {};
}

}  // namespace

// Neither `w` nor anything that holds it is hidden or put away.
bool live(Obj w) {
    if (!w) return false;
    for (Obj o = w; o; o = engine::outer(o)) {
        if (!engine::is_a(o, "Widget")) continue;
        if (hidden(o)) return false;
        if (engine::is_a(o, "CommonActivatableWidget") && !engine::bool_prop(o, "bIsActive").value_or(true)) return false;
    }
    return true;
}

void on_activated(Obj screen) {
    const engine::Ref r = engine::ref(screen);
    std::erase_if(g_active, [&](const engine::Ref& a) { return a == r || !engine::resolve(a); });
    g_active.push_front(r);
}

void on_deactivated(Obj screen) { std::erase(g_active, engine::ref(screen)); }

void on_focus(Obj button) { g_focus = engine::ref(button); }

std::string one(Obj textual, bool hold) {
    return textual ? line(engine::obj_prop(textual, "WBP_InputActionBinding"), textual_label(textual), hold, true) : std::string();
}

std::vector<std::string> lines() {
    const auto start = std::chrono::steady_clock::now();
    auto out = find_lines();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    if (ms >= 5) log::write("prompts", std::format("{} read in {} ms", out.size(), ms));
    return out;
}

void speak() {
    std::string text;
    for (const auto& l : lines()) text += (text.empty() ? "" : ". ") + l;
    log::write("prompts", std::format("\"{}\"", text));
    speech::speak(text.empty() ? std::string(strings::no_prompts) : text, speech::Kind::Answer);
}

}  // namespace e33::ui::prompts
