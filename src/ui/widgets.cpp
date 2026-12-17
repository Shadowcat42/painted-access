#include "ui/widgets.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <format>

#include "core/message.h"
#include "core/strings.h"

namespace e33::ui {

bool hidden(Obj w) {
    const auto v = engine::byte_prop(w, "Visibility");
    return v && (*v == 1 || *v == 2);
}

Obj owning_user_widget(Obj w) {
    Obj tree = engine::outer(w);
    if (!tree || engine::class_name(tree) != "WidgetTree") return {};
    return engine::outer(tree);
}

Obj ancestor_of_class(Obj w, std::string_view cls, int max_depth) {
    Obj o = w;
    for (int i = 0; i < max_depth && o; ++i, o = engine::outer(o)) {
        if (engine::is_a(o, cls)) return o;
    }
    return {};
}

Obj parent_panel(Obj w) { return engine::obj_prop(engine::obj_prop(w, "Slot"), "Parent"); }

std::vector<Obj> panel_children(Obj panel) {
    std::vector<Obj> out;
    for (Obj slot : engine::obj_array_prop(panel, "Slots")) {
        if (Obj c = engine::obj_prop(slot, "Content")) out.push_back(c);
    }
    return out;
}

namespace {
Obj find_named(Obj w, std::string_view name, int depth) {
    if (!w || depth > 16) return {};
    if (engine::name(w) == name) return w;
    for (Obj c : panel_children(w))
        if (Obj f = find_named(c, name, depth + 1)) return f;
    return {};
}
}  // namespace

Obj named_widget(Obj user_widget, std::string_view name) {
    return find_named(engine::obj_prop(engine::obj_prop(user_widget, "WidgetTree"), "RootWidget"), name, 0);
}

// Only what's on screen: a hidden box keeps its entries (the weapon card collapses its passives
// for Gustave, yet the list still holds Verso's: read out as spoilers, 2026-12-15).
std::vector<Obj> dynamic_entries(Obj box) {
    if (!box || hidden(box)) return {};
    auto out = engine::obj_array_field(engine::struct_prop(box, "EntryWidgetPool"), "ActiveWidgets");
    std::erase_if(out, [](Obj e) { return !e || hidden(e); });
    return out;
}

namespace {
void collect_text(Obj w, std::vector<std::string>& out, int depth) {
    if (!w || depth > 16 || hidden(w)) return;
    if (engine::is_a(w, "WBP_HeadingText_C") || engine::is_a(w, "WBP_WrappingText_C")) {
        if (auto t = engine::text_prop(w, "ContentText")) out.push_back(*t);
        return;
    }
    if (engine::is_a(w, "TextBlock") || engine::is_a(w, "RichTextBlock")) {
        if (auto t = engine::text_prop(w, "Text")) out.push_back(*t);
        return;
    }
    if (engine::is_a(w, "UserWidget")) {
        collect_text(engine::obj_prop(engine::obj_prop(w, "WidgetTree"), "RootWidget"), out, depth + 1);
        return;
    }
    if (engine::is_a(w, "PanelWidget")) {
        for (Obj c : panel_children(w)) collect_text(c, out, depth + 1);
    }
    // Not a panel: its entries are made at run time and kept in a pool (lists of party members,
    // loot, pictos).
    if (engine::is_a(w, "DynamicEntryBoxBase")) {
        for (Obj c : dynamic_entries(w)) collect_text(c, out, depth + 1);
    }
}
}  // namespace

std::vector<std::string> text_parts(Obj w) {
    std::vector<std::string> parts;
    collect_text(w, parts, 0);
    return parts;
}

std::string text_of(Obj w) {
    const std::vector<std::string> parts = text_parts(w);
    core::MessageBuilder mb;
    for (const auto& p : parts) mb.add(p);
    return mb.build();
}

std::string text_of_prop(Obj owner, std::string_view prop) {
    if (Obj w = engine::obj_prop(owner, prop)) return text_of(w);
    return engine::text_prop(owner, prop).value_or("");
}

namespace {
// Where a canvas panel child sits on screen: (top, left) of its slot's offsets.
std::pair<double, double> canvas_position(Obj child) {
    const auto offsets = engine::struct_field(engine::struct_prop(engine::obj_prop(child, "Slot"), "LayoutData"), "Offsets");
    return {engine::number_field(offsets, "Top").value_or(0), engine::number_field(offsets, "Left").value_or(0)};
}
}  // namespace

namespace {
// A list item: a button, or a widget of the game's that wraps one (the flag menu's Upgrade
// Attributes and Learn Skills are each a user widget around a button; Rest is a bare button).
bool holds_button(Obj w, int depth = 0) {
    if (!w || depth > 4) return false;
    if (engine::is_a(w, "CommonButtonBase")) return true;
    if (Obj root = engine::obj_prop(engine::obj_prop(w, "WidgetTree"), "RootWidget")) return holds_button(root, depth + 1);
    for (Obj c : panel_children(w))
        if (holds_button(c, depth + 1)) return true;
    return false;
}
}  // namespace

// "2 of 4" among the shown items beside it: those of its own kind, and any other button or widget
// wrapping one. A button alone inside a wrapper widget counts as the wrapper.
std::string position_of(Obj item) {
    Obj panel = parent_panel(item);
    if (!panel) {
        item = owning_user_widget(item);
        panel = parent_panel(item);
    }
    if (!panel) return {};
    const std::string cls = engine::class_name(item);
    const bool button_like = holds_button(item);
    std::vector<Obj> peers;
    for (Obj c : panel_children(panel)) {
        if (hidden(c)) continue;
        if (engine::class_name(c) == cls || (button_like && holds_button(c))) peers.push_back(c);
    }
    // Boxes lay children out in order; a canvas places them by coordinates, so its child order
    // can differ from what's on screen; so can a grid's.
    if (engine::is_a(panel, "CanvasPanel")) {
        std::stable_sort(peers.begin(), peers.end(), [](Obj a, Obj b) { return canvas_position(a) < canvas_position(b); });
    } else if (engine::is_a(panel, "GridPanel") || engine::is_a(panel, "UniformGridPanel")) {
        // Grids place children by row and column (the pause menu, where Photo Mode is added last).
        auto cell = [](Obj c) {
            Obj slot = engine::obj_prop(c, "Slot");
            return std::pair{engine::int_prop(slot, "Row").value_or(0), engine::int_prop(slot, "Column").value_or(0)};
        };
        std::stable_sort(peers.begin(), peers.end(), [&](Obj a, Obj b) { return cell(a) < cell(b); });
    }
    const auto it = std::find(peers.begin(), peers.end(), item);
    if (it == peers.end() || peers.size() < 2) return {};
    return strings::position(static_cast<int>(it - peers.begin()), static_cast<int>(peers.size()));
}

std::string character_name(Obj c) {
    static std::vector<std::pair<engine::Ref, std::string>> cache;
    if (!c) return {};
    const engine::Ref r = engine::ref(c);
    for (const auto& [ref, name] : cache)
        if (ref == r) return name;
    engine::Call call(c, "GetCharacterDisplayName");
    if (!call || !call.invoke()) return {};
    std::string name = call.text("CharacterDisplayName").value_or("");
    if (!name.empty()) cache.emplace_back(r, name);
    if (cache.size() > 16) cache.erase(cache.begin());
    return name;
}

std::string_view customization_kind(Obj icon) {
    if (!icon) return {};
    Obj hair = engine::obj_prop(icon, "HairBackground");
    return hair && !hidden(hair) ? strings::haircut : strings::outfit;
}

// WBP_PictoIcon.LoadPassiveEffectLearnState sets the scalar parameters Pip0State..Pip3State on
// LearnStateRetainerBox's effect material: 1 for each battle won with the picto equipped (its
// progression's LearntSteps), all 1 once learnt. The victory screen fills the next pip as it
// animates (TransitionToNextStep), so reading the values gives what's drawn at that moment.
std::string picto_mastery(Obj icon) {
    if (!icon || hidden(icon)) return {};
    Obj box = engine::obj_prop(icon, "LearnStateRetainerBox");
    if (!box || hidden(box)) return {};
    Obj mat = engine::call_obj(box, "GetEffectMaterial");
    if (!mat) mat = engine::obj_prop(box, "EffectMaterial");
    int pips = 0, seen = 0;
    for (const auto& p : engine::struct_array_prop(mat, "ScalarParameterValues")) {
        const auto n = engine::name_field(engine::struct_field(p, "ParameterInfo"), "Name");
        if (!n || !n->starts_with("Pip") || !n->ends_with("State")) continue;
        ++seen;
        if (engine::number_field(p, "ParameterValue").value_or(0) >= 0.5) ++pips;
    }
    return seen ? strings::picto_mastery(pips) : std::string();
}

std::string format_number(double v) {
    if (std::fabs(v - std::round(v)) < 1e-6) return std::format("{}", static_cast<long long>(std::llround(v)));
    return std::format("{:.2f}", v);
}

}  // namespace e33::ui
