// The describe command: what the focused weapon looks like (core/weapon_looks.h). Where the game
// shows a weapon's picture (WBP_WeaponIcon, whose WeaponIcon image LoadWeaponIcon fills):
// - the weapons list, also the Curator's (WBP_Panel_WeaponElement.WeaponIcon);
// - the character page's weapon slot (WBP_COV_WeaponElement.WeaponIcon);
// - the Curator's upgrade of a picked weapon (WBP_BS_WeaponUpgrade: the cards beside it);
// - the shop, on the focused row's card (WBP_ItemDetailsPanel.WBP_WeaponTooltip.WeaponIcon).
#include <format>
#include <string>

#include "core/strings.h"
#include "core/weapon_looks.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"
#include "ui/widgets.h"

namespace e33::ui::looks {

namespace {

// The shop's card, if the one showing is a weapon's: the switcher keeps the last weapon's card
// behind an item's or a picto's.
Obj shop_card(Obj row) {
    Obj details = engine::obj_prop(ancestor_of_class(row, "WBP_Merchant_Panel_C", 24), "WBP_ItemDetailsPanel");
    Obj sw = engine::obj_prop(details, "WidgetSwitcher_ItemDetails");
    if (!sw || hidden(sw)) return {};
    const auto cards = panel_children(sw);
    const auto i = engine::int_prop(sw, "ActiveWidgetIndex").value_or(0);
    if (i < 0 || static_cast<size_t>(i) >= cards.size()) return {};
    Obj card = cards[static_cast<size_t>(i)];
    return engine::is_a(card, "WBP_WeaponTooltip_C") ? card : Obj{};
}

// The focused weapon's picture (a WBP_WeaponIcon), or null.
Obj picture() {
    Obj owner = review::focused_owner();
    if (!owner) return {};
    Obj holder;
    if (engine::is_a(owner, "WBP_Panel_WeaponElement_C") || engine::is_a(owner, "WBP_COV_WeaponElement_C")) holder = owner;
    else if (engine::is_a(owner, "WBP_BS_WeaponUpgrade_C"))
        holder = engine::obj_prop(ancestor_of_class(owner, "WBP_Panel_Blacksmith_C", 32), "CurrentWeaponTooltip");
    else if (engine::is_a(owner, "WBP_Merchant_Item_Row_C")) holder = shop_card(owner);
    Obj icon = engine::obj_prop(holder, "WeaponIcon");
    return icon && !hidden(icon) ? icon : Obj{};
}

}  // namespace

bool available() { return static_cast<bool>(picture()); }

void speak() {
    Obj icon = picture();
    if (!icon) return;
    const std::string texture =
        engine::name(engine::obj_field(engine::struct_prop(engine::obj_prop(icon, "WeaponIcon"), "Brush"), "ResourceObject"));
    std::string text(core::weapon_look(texture));
    log::write("looks", std::format("{} -> {}", texture.empty() ? "no texture" : texture, text.empty() ? "no description" : "described"));
    if (text.empty()) text = strings::no_look;
    speech::speak(text, speech::Kind::Answer);
}

}  // namespace e33::ui::looks
