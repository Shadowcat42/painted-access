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
//
// Expedition Status (Triangle while exploring) is the same TeamStatus widget in WBP_Exploration_HUD, with
// the area and the objective (WBP_OverlayQuestObjective), up for 4 s and 4 s more after healing. Its
// scripts (2026-12-30): ShowTeamOverlay fills the rows, activates OverlayHealCartridge, fills the area and
// the objective, then an animation shows it; HideOverlay collapses it. 4 s is too short to hear it all and
// still heal, so the mod pauses the game's timer and closes it itself (CloseOverlay, what the timer calls)
// after kOverlayStay, or on a tap of its button; the game does nothing with that press. Healing is the same
// button held for 1 s, and sets a new 4 s timer. While healing is possible its prompt keeps the button's presses
// from the game's own action (log, 2026-12-30: taps went unseen), so they're read from the input layer.
#include <windows.h>

#include <algorithm>
#include <format>
#include <string>
#include <vector>

#include "core/message.h"
#include "core/strings.h"
#include "core/text.h"
#include "input/input.h"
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

// Below, `team` is a WBP_HUD_TeamStatus: the flag menu's, or Expedition Status's.
Obj team_of(Obj menu) { return engine::obj_prop(menu, "TeamStatus"); }

std::vector<Item> party(Obj team) {
    std::vector<Item> out;
    for (Obj e : dynamic_entries(engine::obj_prop(team, "CharacterBox")))
        out.push_back({character_name(engine::obj_prop(engine::obj_prop(e, "WBP_CharacterMarker"), "CharacterData")),
                       shown(engine::obj_prop(e, "WBP_HealthBar"))});
    return out;
}

Obj elixir_overlay(Obj team) {
    Obj o = engine::obj_prop(team, "OverlayHealCartridge");
    return o && !hidden(o) ? o : Obj{};
}

std::vector<Item> elixirs(Obj team) {
    Obj count = engine::obj_prop(elixir_overlay(team), "HealingElixirCount");
    if (!count || hidden(count)) return {};  // none found yet
    return {{shown(named_widget(count, "ElixirText")), shown(engine::obj_prop(count, "QuantityText"))}};
}

// "hold Triangle: Heal Party", while the game shows the prompt as usable.
std::string heal_prompt(Obj team) {
    Obj prompt = engine::obj_prop(elixir_overlay(team), "HealPrompt");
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

std::vector<Item> team_items(Obj team) {
    std::vector<Item> out = party(team);
    for (auto& i : elixirs(team)) out.push_back(std::move(i));
    return out;
}

std::vector<Item> all_items(Obj menu) {
    std::vector<Item> out = team_items(team_of(menu));
    for (auto& i : tints(menu)) out.push_back(std::move(i));
    return out;
}

// What changed since `before`, which becomes `now`.
std::string changes(std::vector<Item>& before, std::vector<Item> now) {
    core::MessageBuilder changed;
    if (now.size() == before.size())
        for (size_t i = 0; i < now.size(); ++i)
            if (now[i].value != before[i].value) changed.add(now[i].line());
    before = std::move(now);
    return changed.build();
}

// ---- Expedition Status ----

enum class Overlay { Closed, Opening, Open };
Overlay g_overlay = Overlay::Closed;
uint64_t g_overlay_asked = 0;   // ms
bool g_overlay_kept = false;    // the game's timer is paused: closing it is up to the mod
constexpr uint64_t kOverlayStay = 10000;
uint64_t now_ms() { return GetTickCount64(); }
std::vector<Item> g_overlay_items;  // as last seen

Obj exploration_hud() { return engine::obj_prop(engine::player_controller(), "ExplorationHUDWidget"); }
Obj overlay_team() { return engine::obj_prop(exploration_hud(), "WBP_HUD_TeamStatus"); }

// Pauses the timer that would close it. Without that it closes after the game's 4 s.
bool keep_overlay(Obj hud) {
    engine::Call pause = engine::Call::on_class("KismetSystemLibrary", "K2_PauseTimerHandle");
    const bool ok = pause && pause.obj_arg("WorldContextObject", hud).struct_arg("Handle", engine::struct_prop(hud, "OverlayTimer")).invoke();
    if (!ok) log::warn("expedition status: its timer couldn't be paused");
    return ok;
}

void close_overlay(std::string_view why) {
    engine::Call close(exploration_hud(), "CloseOverlay");
    const bool ok = close && close.invoke();
    log::write("screen", std::format("expedition status closed ({}){}", why, ok ? "" : ": failed"));
    g_overlay_kept = false;
}

void overlay_tick() {
    const bool tapped = input::take_watched_tap() > g_overlay_asked + 100;  // not the press that opened it
    if (g_overlay == Overlay::Closed) return;
    Obj team = overlay_team();
    if (!team || hidden(team)) {
        // Opening: collapsed until its animation's first frame.
        if (g_overlay == Overlay::Open || now_ms() - g_overlay_asked > 1000) g_overlay = Overlay::Closed;
        return;
    }
    if (g_overlay == Overlay::Open) {
        if (const std::string text = changes(g_overlay_items, team_items(team)); !text.empty()) {
            log::write("screen", std::format("expedition status changed -> \"{}\"", text));
            speech::speak(text, speech::Kind::Event);
        }
        if (tapped) {
            speech::stop();
            close_overlay("tapped");
        } else if (g_overlay_kept && now_ms() - g_overlay_asked > kOverlayStay && !input::watched_held()) {  // held: healing
            close_overlay("time");
        }
        return;
    }
    g_overlay = Overlay::Open;
    g_overlay_kept = keep_overlay(exploration_hud());
    g_overlay_items = team_items(team);
    core::MessageBuilder items;
    for (const Item& i : g_overlay_items) items.add(i.line());
    Obj quest = engine::obj_prop(exploration_hud(), "WBP_OverlayQuestObjective");
    const std::string text = strings::sentences({items.build(), heal_prompt(team), shown(engine::obj_prop(quest, "LevelName")),
                                                 shown(engine::obj_prop(quest, "ObjectiveBox"))});
    log::write("screen", std::format("expedition status -> \"{}\"", text));
    if (!text.empty()) speech::speak(text, speech::Kind::Answer);
}

}  // namespace

void on_activated(Obj screen) {
    if (engine::is_a(screen, "WBP_OverlayHealCartridge_C")) {
        if (engine::obj_prop(overlay_team(), "OverlayHealCartridge").p != screen.p) return;  // the flag menu's
        g_overlay = Overlay::Opening;
        g_overlay_asked = now_ms();
        bindings::watch_action("IA_UI_Exploration_ShowTeamStatus");
        return;
    }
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
    overlay_tick();
    if (!(g_menu == g_titled)) return;
    Obj menu = live_menu();
    if (!menu) return;
    if (const std::string text = changes(g_items, all_items(menu)); !text.empty()) {
        log::write("screen", std::format("rest point changed -> \"{}\"", text));
        speech::speak(text, speech::Kind::Event);
    }
}

// The Chroma Elixirs, which healing the party there uses.
std::string to_spend(Obj menu) {
    core::MessageBuilder mb;
    for (const Item& i : elixirs(team_of(menu))) mb.add(i.line());
    return mb.build();
}

std::vector<review::Section> sections(Obj menu) {
    std::vector<review::Section> out;
    review::Section team{std::string(strings::health), {}};
    for (const Item& i : party(team_of(menu))) team.lines.push_back(i.line());
    out.push_back(std::move(team));
    review::Section supplies{"", {}};
    for (const Item& i : elixirs(team_of(menu))) supplies.lines.push_back(i.line());
    if (std::string heal = heal_prompt(team_of(menu)); !heal.empty()) supplies.lines.push_back(std::move(heal));
    for (const Item& i : tints(menu)) supplies.lines.push_back(i.line());
    out.push_back(std::move(supplies));
    out.push_back({"", {title(menu), place(menu)}});
    return out;
}

}  // namespace e33::ui::rest_point
