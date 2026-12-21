// The merchant's shop (WBP_Merchant_Panel), from its scripts and widget tree (2026-12-20).
// What it shows:
// - "Merchant", and the player's Chroma in a corner (WBP_GoldAmount);
// - a row per item (WBP_Merchant_Item_Row): name, level for weapons and pictos, stock ("x5", an
//   infinity sign when unlimited), price, and under "Owned" how many the player has, or the level of
//   the same weapon or picto. The row is drawn dark red when it can't be bought (CanBuyItem: too
//   little Chroma, none left, or the one owned is as good);
// - a row not unlocked yet shows what unlocks it in place of its name ("Fight the Merchant"), in
//   blue with a crossed-swords icon, and "?" for stock and price;
// - the focused row's card (WBP_ItemDetailsPanel, a switcher): an item's description, a weapon's or
//   picto's card, or what unlocks it. OnMerchantItemFocused fills it;
// - Buy Item, Fight Merchant (gone while the fight isn't offered) and Back, with their buttons
//   (prompts.cpp). Fighting asks for one character first (WBP_CharacterSelectorPanel).
// Buying runs inside the panel's own script and focuses nothing again, so what it changed is
// compared here while the shop is up. The Chroma counts down on screen; TargetValue is where it's
// going.
#include <chrono>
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

namespace e33::ui::merchant {

namespace {

using Clock = std::chrono::steady_clock;

engine::Ref g_panel, g_titled;
engine::Ref g_row;        // the focused row
std::string g_chroma;     // as last said
std::string g_row_state;  // the focused row's stock and owned, as last said
std::string g_pending;    // Chroma that changed, until it stays put
Clock::time_point g_pending_since;
engine::Ref g_picker;  // the character picker whose Select button was said

std::string shown(Obj w) { return w && !hidden(w) ? text_of(w) : std::string(); }

std::string joined(Obj w) {
    std::string out;
    if (w && !hidden(w))
        for (const std::string& p : text_parts(w)) out += (out.empty() ? "" : " ") + p;
    return out;
}

Obj live_panel() {
    Obj p = engine::resolve(g_panel);
    return p && !hidden(p) && engine::bool_prop(p, "bIsActive").value_or(false) ? p : Obj{};
}

// A row still to be unlocked shows the fight icon in place of the item's.
bool locked(Obj row) {
    Obj icon = engine::obj_prop(row, "FightIcon");
    return icon && !hidden(icon);
}

std::string stock(Obj row) {
    const std::string n = shown(engine::obj_prop(row, "TextBlock_AvailableQuantity"));
    const auto left = core::shown_number(n);
    if (!left) return n.empty() ? std::string() : std::string(strings::unlimited_stock);
    return *left == 0 ? std::string(strings::sold_out) : strings::in_stock(std::to_string(*left));
}

std::string owned(Obj row) {
    Obj box = engine::obj_prop(row, "OwnedBox");
    if (!box || hidden(box)) return {};
    std::string what = joined(engine::obj_prop(row, "OwnedLevel"));
    if (what.empty())
        if (const auto n = core::shown_number(shown(engine::obj_prop(row, "TextBlock_OwnedQuantity")))) what = std::to_string(*n);
    return what.empty() ? what : std::format("{} {}", text_of_prop(row, "OwnedLabel"), what);
}

std::string state(Obj row) {
    return locked(row) ? std::string() : core::MessageBuilder().add(stock(row)).add(owned(row)).build();
}

// Why the row is drawn red, when the screen shows why; "sold out" already says it.
std::string_view cannot_buy(Obj row, Obj panel) {
    engine::Call can(row, "CanBuyItem");
    if (!can || !can.invoke() || can.boolean().value_or(true)) return {};
    const auto price = core::shown_number(shown(engine::obj_prop(row, "TextBlock_Price")));
    const auto have = engine::int_prop(engine::obj_prop(panel, "WBP_GoldAmount"), "TargetValue");
    const auto left = core::shown_number(shown(engine::obj_prop(row, "TextBlock_AvailableQuantity")));
    if (left && *left == 0) return {};
    return price && have && *price > *have ? strings::cant_afford : strings::state_disabled;
}

// The row as lines: name, level, price, why it can't be bought, stock, owned.
std::vector<std::string> row_lines(Obj row, Obj panel) {
    std::vector<std::string> out{shown(engine::obj_prop(row, "ItemName"))};
    if (locked(row)) return out;
    const auto add = [&](std::string s) {
        if (!s.empty()) out.push_back(std::move(s));
    };
    add(joined(engine::obj_prop(row, "ItemLevel")));
    if (std::string price = shown(engine::obj_prop(row, "TextBlock_Price")); !price.empty()) add(strings::chroma(price));
    add(std::string(cannot_buy(row, panel)));
    add(stock(row));
    add(owned(row));
    return out;
}

std::vector<std::string> paragraph(Obj w) {
    if (!w || hidden(w)) return {};
    for (const char* prop : {"ContentText", "Text"})
        if (const auto raw = engine::text_prop(w, prop); raw && !raw->empty()) return core::description_lines(*raw);
    return core::description_lines(text_of(w));
}

// The focused row's card, without what the row has said: its name and level.
std::vector<std::string> card(Obj details, Obj row) {
    Obj sw = engine::obj_prop(details, "WidgetSwitcher_ItemDetails");
    if (!sw || hidden(sw)) return {};
    const auto kids = panel_children(sw);
    const auto i = engine::int_prop(sw, "ActiveWidgetIndex").value_or(0);
    if (i < 0 || static_cast<size_t>(i) >= kids.size()) return {};
    Obj up = kids[static_cast<size_t>(i)];
    std::vector<std::string> out;
    if (engine::is_a(up, "WBP_ItemDetailsCard_C")) {
        out = paragraph(engine::obj_prop(up, "ItemDescription"));
    } else if (engine::is_a(up, "WBP_ItemUnlockConditionCard_C")) {
        out = paragraph(engine::obj_prop(up, "ConditionDescription"));
    } else if (auto s = engine::is_a(up, "WBP_WeaponTooltip_C")
                            ? review::weapon_section(up)
                            : review::picto_section(engine::obj_prop(engine::obj_prop(details, "WBP_PictoTooltip"), "WBP_PictoCartridge"))) {
        out = std::move(s->lines);
        const auto level = core::shown_number(joined(engine::obj_prop(row, "ItemLevel")));
        if (level && !out.empty() && core::shown_number(out.front()) == level) out.erase(out.begin());
    }
    const std::string name = shown(engine::obj_prop(row, "ItemName"));
    std::erase_if(out, [&](const std::string& l) { return core::iequals(l, name); });
    return out;
}

// "hold Square, Fight Merchant", while the shop offers the fight.
std::string fight_prompt(Obj panel) {
    Obj button = engine::obj_prop(panel, "FightMerchantButton");
    return button && !hidden(button) ? prompts::one(engine::obj_prop(panel, "FightMerchantBinding"), true) : std::string();
}

std::string chroma_line(Obj panel) {
    const std::string n = chroma(engine::obj_prop(panel, "WBP_GoldAmount"));
    return n.empty() ? n : strings::chroma(n);
}

std::string place(const std::vector<Obj>& items, Obj item) {
    for (size_t i = 0; i < items.size(); ++i)
        if (items[i] == item && items.size() > 1) return strings::position(static_cast<int>(i), static_cast<int>(items.size()));
    return {};
}

}  // namespace

// The number as the game writes it. While it counts up or down the text isn't there yet, but
// TargetValue is (without the thousands separators).
std::string chroma(Obj gold) {
    if (!gold || hidden(gold)) return {};
    const std::string text = shown(engine::obj_prop(gold, "ValueText"));
    const auto target = engine::int_prop(gold, "TargetValue");
    const auto now = core::shown_number(text);
    return target && *target > 0 && now && *now != *target ? std::to_string(*target) : text;
}

void on_activated(Obj screen) {
    if (!engine::is_a(screen, "WBP_Merchant_Panel_C")) return;
    g_panel = engine::ref(screen);
    g_titled = {};
}

// Said with the first row focused, when the panel has been filled.
void before_focus() {
    if (g_panel == g_titled) return;
    Obj panel = live_panel();
    if (!panel) return;
    g_titled = g_panel;
    g_chroma = g_pending = chroma_line(panel);
    speak_context(core::MessageBuilder().add(strings::merchant).add(g_chroma).build(), speech::Kind::Answer);
}

std::string describe_row(Obj row) {
    Obj panel = ancestor_of_class(row, "WBP_Merchant_Panel_C", 24);
    g_row = engine::ref(row);
    g_row_state = state(row);
    if (Obj details = engine::obj_prop(panel, "WBP_ItemDetailsPanel")) screens::watch(details);
    core::MessageBuilder mb;
    for (const auto& l : row_lines(row, panel)) mb.add(l);
    return mb.add(place(dynamic_entries(engine::obj_prop(panel, "DynamicEntryBox_Items")), row)).build();
}

// A card of the picker the fight opens (WBP_CharacterCardButton). It's chosen by holding a button,
// which the game shows on the focused card; said with the first.
std::string describe_character(Obj card_button) {
    core::MessageBuilder mb;
    mb.add(text_of_prop(card_button, "CharacterNameText"))
        .add(shown(engine::obj_prop(card_button, "WBP_HealthBar")))
        .add(joined(engine::obj_prop(card_button, "WBP_CharacterLevel")));
    mb.add_if(!engine::bool_prop(engine::obj_prop(card_button, "BaseButton"), "bIsEnabled").value_or(true), strings::state_disabled);
    Obj picker = ancestor_of_class(card_button, "WBP_CharacterSelectorPanel_C", 24);
    mb.add(place(dynamic_entries(engine::obj_prop(picker, "CharacterCardBox")), card_button));
    if (picker && !(engine::ref(picker) == g_picker)) {
        g_picker = engine::ref(picker);
        mb.add(prompts::one(engine::obj_prop(card_button, "SelectBinding"), true));
    }
    return mb.build();
}

// What follows the row's line: its card, and for a locked row the button that starts the fight.
// Nothing once the shop is gone, so that the same card is read again next time.
std::string read_details(Obj details) {
    Obj panel = live_panel();
    Obj row = engine::resolve(g_row);
    if (!panel || !row) return {};
    core::MessageBuilder mb;
    for (const auto& l : card(details, row)) mb.add(l);
    if (locked(row)) mb.add(fight_prompt(panel));
    return mb.build();
}

// After buying: the Chroma left, and the row's stock and owned. Waits for the count to rest.
void tick() {
    if (!g_panel.p || !(g_panel == g_titled)) return;
    Obj panel = live_panel();
    if (!panel) return;
    std::string now = chroma_line(panel);
    if (now != g_pending) {
        g_pending = std::move(now);
        g_pending_since = Clock::now();
        return;
    }
    if (core::shown_number(g_pending) == core::shown_number(g_chroma) || Clock::now() - g_pending_since < std::chrono::milliseconds(250)) return;
    g_chroma = g_pending;
    core::MessageBuilder mb;
    mb.add(g_chroma);
    if (Obj row = engine::resolve(g_row))
        if (std::string s = state(row); s != g_row_state) {
            g_row_state = s;
            mb.add(s);
        }
    const std::string text = mb.build();
    log::write("screen", std::format("merchant: Chroma changed -> \"{}\"", text));
    speech::speak(text, speech::Kind::Answer);
}

std::vector<review::Section> sections(Obj panel, Obj row) {
    std::vector<review::Section> out;
    if (row) {
        auto lines = row_lines(row, panel);
        review::Section s{lines.front(), {lines.begin() + 1, lines.end()}};
        for (auto& l : card(engine::obj_prop(panel, "WBP_ItemDetailsPanel"), row)) s.lines.push_back(std::move(l));
        if (locked(row))
            if (std::string f = fight_prompt(panel); !f.empty()) s.lines.push_back(std::move(f));
        if (s.lines.empty()) s.lines.push_back(std::move(s.name)), s.name.clear();
        out.push_back(std::move(s));
    }
    out.push_back({"", {chroma_line(panel)}});
    return out;
}

}  // namespace e33::ui::merchant
