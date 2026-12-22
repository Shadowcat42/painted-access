// The expedition flag's menu (WBP_SavePointMenu, "Rest Point"). Its buttons take focus (focus.cpp);
// the rest of what it shows takes none and is read here:
// - the title, as it opens: "Expedition", the flag's number (FlagNumberImage, two digits drawn by a
//   material from SavePointNumber), "Rest Point", and the zone and area names;
// - the party's health (TeamStatus.CharacterBox of WBP_TeamStatusEntry: a portrait and a health bar),
//   the Chroma Elixirs and, while someone is hurt and one is left, the button that heals the party
//   (OverlayHealCartridge: HealPrompt at full opacity; dimmed or invisible otherwise);
// - the tints (ConsumablesOverview.ConsumablesEntryBox of WBP_ConsumableItem: an icon, "1 / 2").
// Health, elixirs and tints are buffers (review.cpp), and what changes is said when it does: resting
// and healing refill them on screen.
//
// Order of events (the menu's scripts and the log, 2026-12-19): Appear activates the menu, then
// fills in the names, which hold "Zone Name" until then; focus reaches the first button after that.
// So the title is said just before the first focus line, not on activation. The same widget is
// activated again after resting and after a page opened from it closes: the title isn't repeated.
#include <algorithm>
#include <format>
#include <string>
#include <vector>

#include "core/message.h"
#include "core/strings.h"
#include "core/text.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"
#include "ui/widgets.h"

namespace e33::ui::rest_point {

namespace {

struct Item {
    std::string name, value;
    std::string line() const { return name.empty() ? value : name + " " + value; }
};

engine::Ref g_menu;     // the menu last activated
engine::Ref g_titled;   // the menu whose title was said
std::vector<Item> g_items;  // as last seen, to tell what changed

std::string shown(Obj w) { return w && !hidden(w) ? text_of(w) : std::string(); }

Obj live_menu() {
    Obj m = engine::resolve(g_menu);
    if (!m || hidden(m) || !engine::bool_prop(m, "bIsActive").value_or(false)) return {};
    return m;
}

std::string title(Obj menu) {
    std::string name = shown(named_widget(menu, "HeadingTitle"));
    Obj image = engine::obj_prop(menu, "FlagNumberImage");
    if (auto n = engine::int_prop(menu, "SavePointNumber"); n && image && !hidden(image)) name += std::format(" {}", *n);
    return core::MessageBuilder().add(name).add(shown(named_widget(menu, "HeadingSubtitle"))).build();
}

std::string place(Obj menu) {
    return core::MessageBuilder()
        .add(shown(engine::obj_prop(menu, "WBP_HeadingText_Zone")))
        .add(shown(engine::obj_prop(menu, "WBP_HeadingText_Subzone")))
        .build();
}

std::vector<Item> party(Obj menu) {
    std::vector<Item> out;
    for (Obj e : dynamic_entries(engine::obj_prop(engine::obj_prop(menu, "TeamStatus"), "CharacterBox")))
        out.push_back({character_name(engine::obj_prop(engine::obj_prop(e, "WBP_CharacterMarker"), "CharacterData")),
                       shown(engine::obj_prop(e, "WBP_HealthBar"))});
    return out;
}

Obj elixir_overlay(Obj menu) {
    Obj o = engine::obj_prop(engine::obj_prop(menu, "TeamStatus"), "OverlayHealCartridge");
    return o && !hidden(o) ? o : Obj{};
}

std::vector<Item> elixirs(Obj menu) {
    Obj count = engine::obj_prop(elixir_overlay(menu), "HealingElixirCount");
    if (!count || hidden(count)) return {};  // none found yet
    return {{shown(named_widget(count, "ElixirText")), shown(engine::obj_prop(count, "QuantityText"))}};
}

// "hold Triangle: Heal Party", while the game shows the prompt as usable.
std::string heal_prompt(Obj menu) {
    Obj prompt = engine::obj_prop(elixir_overlay(menu), "HealPrompt");
    if (!prompt || hidden(prompt) || engine::number_prop(prompt, "RenderOpacity").value_or(0) < 0.9) return {};
    const std::string key = bindings::for_action("IA_UI_HealParty");
    const std::string label = engine::text_prop(prompt, "BottomText").value_or("");
    return key.empty() || label.empty() ? std::string() : strings::binding(strings::hold(key), label);
}

std::vector<Item> tints(Obj menu) {
    std::vector<Item> out;
    for (Obj e : dynamic_entries(engine::obj_prop(engine::obj_prop(menu, "ConsumablesOverview"), "ConsumablesEntryBox"))) {
        Obj icon = engine::obj_prop(e, "ConsumableIcon");
        const std::string texture = engine::name(engine::obj_field(engine::struct_prop(icon, "Brush"), "ResourceObject"));
        out.push_back({core::tint_from_texture(texture), shown(engine::obj_prop(e, "QuantityText"))});
    }
    return out;
}

std::vector<Item> all_items(Obj menu) {
    std::vector<Item> out = party(menu);
    for (auto& i : elixirs(menu)) out.push_back(std::move(i));
    for (auto& i : tints(menu)) out.push_back(std::move(i));
    return out;
}

}  // namespace

void on_activated(Obj screen) {
    if (!engine::is_a(screen, "WBP_SavePointMenu_C")) return;
    const engine::Ref r = engine::ref(screen);
    if (!(r == g_menu)) g_items.clear();
    g_menu = r;
}

void before_focus() {
    if (g_menu == g_titled) return;
    Obj menu = live_menu();
    if (!menu) return;
    g_titled = g_menu;
    const std::string text = core::MessageBuilder().add(title(menu)).add(place(menu)).build();
    log::write("screen", std::format("rest point -> \"{}\"", text));
    speak_context(text, speech::Kind::Answer);
    g_items = all_items(menu);
    for (const Item& i : g_items) log::write("screen", std::format("rest point: {}", i.line()));
}

// The game refills the rows inside its own script (resting: before it activates the menu again;
// healing: in the elixir's OnHealSuccess), with no event of theirs through the hook, so they're
// compared here while the menu is up.
void tick() {
    if (!(g_menu == g_titled)) return;
    Obj menu = live_menu();
    if (!menu) return;
    std::vector<Item> now = all_items(menu);
    core::MessageBuilder changed;
    if (now.size() == g_items.size())
        for (size_t i = 0; i < now.size(); ++i)
            if (now[i].value != g_items[i].value) changed.add(now[i].line());
    g_items = std::move(now);
    if (const std::string text = changed.build(); !text.empty()) {
        log::write("screen", std::format("rest point changed -> \"{}\"", text));
        speech::speak(text, speech::Kind::Event);
    }
}

// The Chroma Elixirs, which healing the party there uses.
std::string to_spend(Obj menu) {
    core::MessageBuilder mb;
    for (const Item& i : elixirs(menu)) mb.add(i.line());
    return mb.build();
}

std::vector<review::Section> sections(Obj menu) {
    std::vector<review::Section> out;
    review::Section team{std::string(strings::health), {}};
    for (const Item& i : party(menu)) team.lines.push_back(i.line());
    out.push_back(std::move(team));
    review::Section supplies{"", {}};
    for (const Item& i : elixirs(menu)) supplies.lines.push_back(i.line());
    if (std::string heal = heal_prompt(menu); !heal.empty()) supplies.lines.push_back(std::move(heal));
    for (const Item& i : tints(menu)) supplies.lines.push_back(i.line());
    out.push_back(std::move(supplies));
    out.push_back({"", {title(menu), place(menu)}});
    return out;
}

}  // namespace e33::ui::rest_point
