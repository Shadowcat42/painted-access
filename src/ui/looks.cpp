// The describe command: what the focused weapon (core/weapon_looks.h), outfit or haircut
// (core/wardrobe_looks.h) looks like.
// Where the game shows a weapon's picture (WBP_WeaponIcon, whose WeaponIcon image LoadWeaponIcon fills):
// - the weapons list, also the Curator's (WBP_Panel_WeaponElement.WeaponIcon);
// - the character page's weapon slot (WBP_COV_WeaponElement.WeaponIcon);
// - the Curator's upgrade of a picked weapon (WBP_BS_WeaponUpgrade: the cards beside it);
// - the shop, on the focused row's card (WBP_ItemDetailsPanel.WBP_WeaponTooltip.WeaponIcon).
// Outfits and haircuts: the wardrobe (WBP_SlotSquare_CustomizationPanel.ItemStaticData), and the shop's
// rows (WBP_Merchant_Item_Row.MerchantItem.Item), unless the row is still locked: those draw no picture.
#include <format>
#include <string>

#include "core/strings.h"
#include "core/wardrobe_looks.h"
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

// The focused outfit's or haircut's item name ("SkinLune_Default"), or empty.
std::string wardrobe_item() {
    Obj owner = review::focused_any();
    if (!owner || !prompts::live(owner)) return {};
    engine::StructRef item;
    if (engine::is_a(owner, "WBP_SlotSquare_CustomizationPanel_C")) {
        item = engine::struct_prop(owner, "ItemStaticData");
    } else if (engine::is_a(owner, "WBP_Merchant_Item_Row_C")) {
        const engine::StructRef row = engine::struct_prop(owner, "MerchantItem");
        if (!engine::bool_field(row, "IsVisible").value_or(false)) return {};
        item = engine::struct_field(row, "Item");
    }
    if (!item) return {};
    // An item's data asset says which it is, as LoadCustomizationIcon tells them apart.
    Obj data = engine::obj_field(item, "Pictos_Data");
    if (!engine::is_a(data, "BP_DataAsset_Item_CharacterSkin_C") && !engine::is_a(data, "BP_DataAsset_Item_CharacterFace_C")) return {};
    return engine::name_field(item, "Item_HardcodedName").value_or(std::string());
}

}  // namespace

bool available() { return picture() || !wardrobe_item().empty(); }

void speak() {
    if (const std::string item = wardrobe_item(); !item.empty()) {
        std::string text(core::wardrobe_look(item));
        log::write("looks", std::format("{} -> {}", item, text.empty() ? "no description" : "described"));
        if (text.empty()) text = strings::no_look;
        speech::speak(text, speech::Kind::Answer);
        return;
    }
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
