// The Curator's two screens, from their scripts and widget trees (2026-12-21).
//
// Upgrade Weapons (WBP_Panel_Blacksmith) is the weapons page (WBP_Panel_Weapon) with an extra panel,
// WBP_BS_WeaponUpgrade, in two stages:
// - Browsing the list. The panel shows "Required Materials" for the focused weapon: a
//   WBP_ResourceQuantity per material (name, owned / needed, the owned count red when it's too few),
//   or a line saying the weapon is at its highest level. Loaded by OnWeaponItemNavigated, just after
//   focus. X on a weapon that can't be upgraded does nothing at all.
// - Upgrading. The panel is activated, its button takes focus, and the weapon's card is shown twice:
//   as it is (CurrentWeaponTooltip) and as it would be (PreviewWeaponTooltip). After an upgrade the
//   game stays here with everything refilled, or goes back to the list if there can't be another.
//
// Upgrade Expedition resources (WBP_Panel_Blacksmith_Consumables):
// - a card per character: name and Lumina points; at the top, the Colour of Lumina owned / needed;
// - a card per tint: name, and the item it needs, owned / needed (hidden once it can't go further).
// Each is upgraded by holding a button shown on the focused card. That refills the cards and moves
// no focus, so what it changed is compared here.
#include <chrono>
#include <format>
#include <optional>
#include <string>
#include <vector>

#include "core/message.h"
#include "core/strings.h"
#include "core/text.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"
#include "ui/widgets.h"

namespace e33::ui::curator {

namespace {

using Clock = std::chrono::steady_clock;

engine::Ref g_panel;     // the resources screen last activated
engine::Ref g_entry;     // its focused card
std::string g_line;      // that card's focus line
std::string g_state;     // what upgrading changes on it, as last said
std::string g_pending;   // the same, changed, until it stays put
Clock::time_point g_pending_since;
bool g_on_lumina = false, g_on_tints = false;  // the group focus is in

std::string shown(Obj w) { return w && !hidden(w) ? text_of(w) : std::string(); }

struct Material {
    std::string name, owned, needed;
    bool enough() const { return core::shown_number(owned).value_or(0) >= core::shown_number(needed).value_or(0); }
    std::string line() const { return strings::needs(needed, name, owned); }
};

// Its counters are in a switcher whose other page (a plain "x3") is never the one shown here.
std::vector<Material> materials(Obj box) {
    std::vector<Material> out;
    for (Obj e : dynamic_entries(box)) {
        Material m{shown(engine::obj_prop(e, "TextBlock_Name")), shown(engine::obj_prop(e, "TextBlock_Owned")),
                   shown(engine::obj_prop(e, "TextBlock_Requirement"))};
        if (!m.name.empty()) out.push_back(std::move(m));
    }
    return out;
}

std::string lines_of(const std::vector<Material>& ms) {
    core::MessageBuilder mb;
    for (const auto& m : ms) mb.add(m.line());
    return mb.build();
}

std::string owned_of(const std::vector<Material>& ms) {
    core::MessageBuilder mb;
    for (const auto& m : ms) mb.add(strings::amount(m.owned, m.name));
    return mb.build();
}

// The materials the panel shows, or that the weapon is at its highest level.
std::string weapon_cost(Obj upgrade) {
    if (!upgrade || hidden(upgrade)) return {};
    Obj box = engine::obj_prop(upgrade, "UpgradeBox");
    if (!box || hidden(box)) return {};
    Obj sw = engine::obj_prop(upgrade, "WidgetSwitcher_UpgradeWindowContent");
    if (engine::int_prop(sw, "ActiveWidgetIndex").value_or(0) == 1) {
        const auto pages = panel_children(sw);
        return pages.size() > 1 ? shown(pages[1]) : std::string();
    }
    return lines_of(materials(engine::obj_prop(upgrade, "DynamicEntryBox_ResourceCost")));
}

Obj blacksmith(Obj inside) { return ancestor_of_class(inside, "WBP_Panel_Blacksmith_C", 32); }

bool is_upgrading(Obj panel) {
    return engine::bool_prop(engine::obj_prop(panel, "WBP_BS_WeaponUpgrade"), "bIsActive").value_or(false);
}

std::vector<std::string> changes(Obj panel) {
    const auto now = review::weapon_section(engine::obj_prop(panel, "CurrentWeaponTooltip"));
    const auto after = review::weapon_section(engine::obj_prop(panel, "PreviewWeaponTooltip"));
    return now && after ? core::changed_lines(now->lines, after->lines) : std::vector<std::string>{};
}

// ---- Resources ----

Obj resources_panel(Obj inside) { return ancestor_of_class(inside, "WBP_Panel_Blacksmith_Consumables_C", 32); }

bool is_lumina(Obj entry) { return engine::is_a(entry, "WBP_LuminaConsumableEntry_C"); }
bool is_tint(Obj entry) { return engine::is_a(entry, "WBP_TintUpgradeEntry_C"); }

std::vector<Material> lumina_cost(Obj panel) {
    return materials(engine::obj_prop(engine::obj_prop(panel, "WBP_LuminaConsumablePanel"), "ResourcesEntryBox"));
}

std::string points(Obj entry) { return strings::lumina_points(shown(engine::obj_prop(entry, "TextBlock_LuminaPoints"))); }

std::string tint_cost(Obj entry) {
    const std::string cost = lines_of(materials(engine::obj_prop(entry, "ResourcesEntryBox")));
    return cost.empty() ? std::string(strings::fully_upgraded) : cost;
}

std::string card_name(Obj entry) { return shown(engine::obj_prop(entry, is_lumina(entry) ? "CharacterNameText" : "TintNameText")); }

// What upgrading changes on the card, with what's left to spend.
std::string state(Obj panel, Obj entry) {
    core::MessageBuilder mb;
    if (is_lumina(entry)) {
        mb.add(points(entry));
        for (const auto& m : lumina_cost(panel)) mb.add(strings::left(m.owned, m.name));
    } else {
        mb.add(card_name(entry)).add(tint_cost(entry));
    }
    return mb.build();
}

std::string place(Obj panel, Obj entry) {
    const auto all = is_lumina(entry)
        ? dynamic_entries(engine::obj_prop(engine::obj_prop(panel, "WBP_LuminaConsumablePanel"), "LuminaConsumablesEntryBox"))
        : dynamic_entries(engine::obj_prop(engine::obj_prop(panel, "WBP_TintUpgradePanel"), "TintUpgradeEntryBox"));
    for (size_t i = 0; i < all.size(); ++i)
        if (all[i] == entry && all.size() > 1) return strings::position(static_cast<int>(i), static_cast<int>(all.size()));
    return {};
}

}  // namespace

// ---- Weapons ----

std::string in_hand(Obj box) { return !box || hidden(box) ? std::string() : owned_of(materials(box)); }

// The materials in hand for what's focused; where the game shows none, why (it's fully upgraded).
std::string to_spend(Obj page, Obj entry) {
    if (Obj panel = blacksmith(page); panel && engine::is_a(page, "WBP_Panel_Weapon_C")) {
        Obj upgrade = engine::obj_prop(panel, "WBP_BS_WeaponUpgrade");
        const std::string cost = weapon_cost(upgrade);
        const bool highest = engine::int_prop(engine::obj_prop(upgrade, "WidgetSwitcher_UpgradeWindowContent"), "ActiveWidgetIndex").value_or(0) == 1;
        return cost.empty() || highest ? cost : in_hand(engine::obj_prop(upgrade, "DynamicEntryBox_ResourceCost"));
    }
    if (!engine::is_a(page, "WBP_Panel_Blacksmith_Consumables_C")) return {};
    if (entry && is_tint(entry)) {
        const std::string owned = in_hand(engine::obj_prop(entry, "ResourcesEntryBox"));
        return owned.empty() ? std::string(strings::fully_upgraded) : owned;
    }
    return owned_of(lumina_cost(page));
}

// For the weapon list's card: what upgrading the focused weapon needs. Empty outside the Curator's.
std::string cost_beside(Obj tooltip) {
    Obj panel = blacksmith(tooltip);
    return panel ? weapon_cost(engine::obj_prop(panel, "WBP_BS_WeaponUpgrade")) : std::string();
}

bool upgrading(Obj inside) {
    Obj panel = blacksmith(inside);
    return panel && is_upgrading(panel);
}

std::string describe_upgrade_button(Obj upgrade) { return prompts::one(engine::obj_prop(upgrade, "UpgradeWeaponBinding"), true); }

// What the upgrade changes and needs. Read again after each upgrade, when both cards move on a level.
std::string read_upgrade(Obj upgrade) {
    Obj panel = blacksmith(upgrade);
    if (!panel || !is_upgrading(panel)) return {};
    core::MessageBuilder mb;
    for (const auto& l : changes(panel)) mb.add(l);
    return mb.add(weapon_cost(upgrade)).build();
}

// Buffers for the upgrading stage: what changes and what it needs, then both cards whole.
std::vector<review::Section> upgrade_sections(Obj page) {
    std::vector<review::Section> out;
    Obj panel = blacksmith(page);
    if (!panel || !is_upgrading(panel)) return out;
    auto now = review::weapon_section(engine::obj_prop(panel, "CurrentWeaponTooltip"));
    review::Section s{now ? now->name : std::string(), changes(panel)};
    if (std::string cost = weapon_cost(engine::obj_prop(panel, "WBP_BS_WeaponUpgrade")); !cost.empty()) s.lines.push_back(std::move(cost));
    out.push_back(std::move(s));
    if (auto after = review::weapon_section(engine::obj_prop(panel, "PreviewWeaponTooltip")))
        out.push_back({std::string(strings::after_upgrade), std::move(after->lines)});
    if (now) out.push_back({std::string(strings::before_upgrade), std::move(now->lines)});
    return out;
}

// ---- Resources ----

void on_activated(Obj screen) {
    if (!engine::is_a(screen, "WBP_Panel_Blacksmith_Consumables_C")) return;
    g_panel = engine::ref(screen);
    g_entry = {};
    g_on_lumina = g_on_tints = false;
}

// A card. Coming into its group, the group's heading, what a point costs, and the button to hold.
std::string describe_card(Obj entry) {
    Obj panel = resources_panel(entry);
    const engine::Ref r = engine::ref(entry);
    std::string now = state(panel, entry);
    // The game often reports the same focus twice; the second must say nothing new.
    if (r == g_entry && now == g_state) return g_line;
    g_entry = r;
    g_state = g_pending = std::move(now);
    const bool lumina = is_lumina(entry);
    const bool entering = !(lumina ? g_on_lumina : g_on_tints);
    g_on_lumina = lumina;
    g_on_tints = !lumina;

    core::MessageBuilder mb;
    if (entering) {
        Obj group = engine::obj_prop(panel, lumina ? "WBP_LuminaConsumablePanel" : "WBP_TintUpgradePanel");
        mb.add(shown(engine::obj_prop(group, lumina ? "LuminaConsumableHeading" : "TintUpgradeHeading")));
        if (lumina) mb.add(lines_of(lumina_cost(panel)));
    }
    mb.add(card_name(entry)).add(lumina ? points(entry) : tint_cost(entry));
    const auto needs = lumina ? lumina_cost(panel) : materials(engine::obj_prop(entry, "ResourcesEntryBox"));
    for (const auto& m : needs)
        if (!m.enough()) {
            mb.add(strings::cant_afford);
            break;
        }
    mb.add(place(panel, entry));
    if (entering) mb.add(prompts::one(engine::obj_prop(entry, "UpgradeBinding"), true));
    return g_line = mb.build();
}

// After an upgrade: the card's new state. Waits until it's settled, as the cards are refilled.
void tick() {
    if (!g_panel.p || !g_entry.p) return;
    Obj panel = engine::resolve(g_panel);
    Obj entry = engine::resolve(g_entry);
    if (!panel || !entry || hidden(panel) || !engine::bool_prop(panel, "bIsActive").value_or(false)) return;
    std::string now = state(panel, entry);
    if (now != g_pending) {
        g_pending = std::move(now);
        g_pending_since = Clock::now();
        return;
    }
    if (g_pending == g_state || Clock::now() - g_pending_since < std::chrono::milliseconds(300)) return;
    g_state = g_pending;
    log::write("screen", std::format("curator: upgraded -> \"{}\"", g_state));
    speech::speak(g_state, speech::Kind::Answer);
}

std::vector<review::Section> resource_sections(Obj panel, Obj entry) {
    std::vector<review::Section> out;
    if (entry && (is_lumina(entry) || is_tint(entry)))
        out.push_back({card_name(entry), {is_lumina(entry) ? points(entry) : tint_cost(entry)}});
    Obj lumina = engine::obj_prop(panel, "WBP_LuminaConsumablePanel");
    out.push_back({shown(engine::obj_prop(lumina, "LuminaConsumableHeading")), {lines_of(lumina_cost(panel))}});
    return out;
}

}  // namespace e33::ui::curator
