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
#include "core/text.h"
#include "engine/engine.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"

namespace e33::ui {

namespace {

using engine::Obj;

// ---- Settings value selectors ----

// A cheap number that changes whenever the selector's value does, polled by the tick.
std::string attribute_change(Obj row);

std::optional<double> value_key(Obj sel) {
    if (engine::is_a(sel, "WBP_GM_LuminaElementShort_C")) return lumina::state_key(sel);
    if (engine::is_a(sel, "WBP_Raw_Attributes_Display_C")) {
        if (auto i = engine::int_prop(sel, "CurrentPreviewValue")) return static_cast<double>(*i);
    }
    if (engine::is_a(sel, "WBP_SliderSelector_C")) return engine::number_prop(sel, "CurrentValue");
    if (engine::is_a(sel, "WBP_NamedValueSelector_C")) {
        if (auto i = engine::int_prop(sel, "SelectedEntryIndex")) return static_cast<double>(*i);
    }
    return std::nullopt;
}

// with_position adds "2 of 19" for multi-choice values: wanted when the value changes, but not in
// the row's focus line, which already ends with the row's own position.
std::string value_text(Obj sel, bool with_position = true) {
    if (engine::is_a(sel, "WBP_GM_LuminaElementShort_C")) return lumina::state(sel, true);
    if (engine::is_a(sel, "WBP_Raw_Attributes_Display_C")) return attribute_change(sel);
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

// The character page's slots (WBP_GM_CharacterOverview): the weapon and pictos
// (WBP_GM_COV_WeaponPictosPanel: WeaponHeading, PictosHeading) and skills (WBP_GM_AssignedSkillsShort:
// Heading). An empty slot shows a dash. The section's heading is said when focus moves into it.
// Kept a pure function of the focused slot: the section said last changes only when the slot does.
engine::Ref g_slot;
std::string g_slot_section, g_prev_section;
engine::Ref g_custo_item, g_custo_category, g_custo_prev_category;  // the wardrobe item focused, its list, the list before

std::string slot_join(Obj w) {
    if (!w || hidden(w)) return {};
    std::string out;
    for (const std::string& p : text_parts(w)) out += (out.empty() ? "" : " ") + p;
    return out;
}

bool is_dash(const std::string& s) { return s.empty() || s == "\xE2\x80\x93" || s == "-"; }

// ---- Attribute points (WBP_AttributesStatsPanel) ----
// A row per attribute (WBP_Raw_Attributes_Display): name, value and, while points are being
// added, the value it will have; a grade letter where the weapon scales with it. Left and right
// change it, and the game then focuses the row again (OnAttributeChanged has already updated every
// preview), so a refocus with a new preview is said as the change: the new value, the combat stats
// it changes (WBP_Raw_Stats_Display: value and preview) and the points left. The panel's previews
// are all filled in LoadPreviewCharacterState before that refocus.
engine::Ref g_attr_row;
std::optional<int> g_attr_preview;
std::string g_attr_line;

// "Vitality 0" or, with points pending, "Vitality 0 to 2".
std::string attribute_value(Obj row) {
    const std::string now = text_of_prop(row, "TextBlock_Number_Stat");
    std::string out = std::format("{} {}", text_of_prop(row, "TextBlock_Name"), now);
    if (Obj mod = engine::obj_prop(row, "HorizontalBox_ValueModificationContainer"); mod && !hidden(mod)) {
        const std::string next = text_of_prop(row, "TextBlock_Number_Stat_UpgradeResult");
        if (!next.empty() && next != now) out = strings::value_to(out, next);
    }
    return out;
}

std::string attribute_change(Obj row) {
    core::MessageBuilder mb;
    mb.add(attribute_value(row));
    Obj panel = owning_user_widget(row);
    for (const char* name : {"HealthStatDisplay", "APStatDisplay", "SpeedStatDisplay", "DefenseStatDisplay", "CritRateStatDisplay"}) {
        Obj s = engine::obj_prop(panel, name);
        if (!s) continue;
        const std::string now = text_of_prop(s, "TextBlock_Number_Stat");
        const std::string next = text_of_prop(s, "TextBlock_Number_Stat_PreviewValue");
        // The game shows the preview arrow only when the value differs (SetPreviewPanelVisibility).
        if (!next.empty() && next != now)
            mb.add(strings::value_to(std::format("{} {}", text_of_prop(s, "TextBlock_Name"), now), next));
    }
    if (std::string pts = text_of_prop(panel, "AttributePointsText"); !pts.empty())
        mb.add(std::format("{} {}", pts, text_of(named_widget(panel, "CommonTextBlock"))));
    return mb.build();
}

std::optional<Description> describe_attribute(Obj owner) {
    if (!engine::is_a(owner, "WBP_Raw_Attributes_Display_C")) return std::nullopt;
    Description d;
    d.selector = owner;
    const auto preview = engine::int_prop(owner, "CurrentPreviewValue");
    // The game refocuses the row after each change: say the change, not the row again.
    if (engine::ref(owner) == g_attr_row && preview != g_attr_preview) {
        g_attr_preview = preview;
        g_attr_line = attribute_change(owner);
        d.text = g_attr_line;
        d.value = g_attr_line;  // the gate drops it if the tick already said this change
        return d;
    }
    if (engine::ref(owner) == g_attr_row) {
        d.text = g_attr_line;  // the same focus reported again: the same line, which the gate drops
        d.value = g_attr_line;
        return d;
    }
    g_attr_row = engine::ref(owner);
    g_attr_preview = preview;
    // The tick reads each change as attribute_change(); the gate needs the line as it stands now,
    // or it takes the first change for the row's starting value and says nothing (log, 2026-12-16:
    // the first point added or removed after moving to a row was silent).
    d.value = attribute_change(owner);
    core::MessageBuilder mb;
    mb.add(attribute_value(owner));
    if (Obj grade = engine::obj_prop(owner, "AttributeScaling"); grade && !hidden(grade))
        if (std::string g = text_of(grade); !g.empty()) mb.add(std::format("{} {}", strings::scaling, g));
    mb.add(position_of(owner));
    g_attr_line = mb.build();
    d.text = g_attr_line;
    return d;
}

// ---- Skill tree (WBP_Panel_SkillTree) ----
// A node (WBP_SkillTreeElement) shows the skill's icon and, unless learnt, its cost in skill
// points; the name is in the tooltip beside the tree. Its state (ESkillNodeState: 1 Learnt,
// 2 Learnable, 3 Locked, 4 Unaffordable) shows as the cost's colour. A secret skill hides its icon
// (SetSkillSecretLocked) and the tooltip hides its name: then the mod says neither. The name is
// read from the node's own skill (SkillUnlock.Skill.Name), so it's right however the tooltip's
// update is timed; the tooltip's details follow (screens: WBP_SkillTooltip_C).
std::optional<std::string> describe_skill_node(Obj owner) {
    if (!engine::is_a(owner, "WBP_SkillTreeElement_C")) return std::nullopt;
    if (Obj panel = ancestor_of_class(owner, "WBP_Panel_SkillTree_C"))
        if (Obj tip = engine::obj_prop(panel, "SkillTooltip")) screens::watch(tip);
    core::MessageBuilder mb;
    Obj icon = engine::obj_prop(owner, "SkillIcon");
    const bool secret = icon && hidden(icon);
    if (secret) {
        mb.add(strings::locked);
        return mb.build();
    }
    Obj skill = engine::obj_field(engine::struct_prop(owner, "SkillUnlock"), "Skill");
    mb.add(engine::text_prop(skill, "Name").value_or(""));
    const auto state = engine::byte_prop(owner, "SkillNodeState").value_or(0);
    Obj cost = engine::obj_prop(owner, "CostText");
    const std::string points = cost && !hidden(cost) ? text_of(cost) : std::string();
    if (state == 1) mb.add(strings::learned);
    else if (!points.empty()) mb.add(strings::skill_points(points));
    mb.add_if(state == 3, strings::locked);
    mb.add_if(state == 4, strings::cant_afford);
    return mb.build();
}

std::optional<std::string> describe_slot(Obj owner) {
    const bool weapon = engine::is_a(owner, "WBP_COV_WeaponElement_C");
    const bool pictos = engine::is_a(owner, "WBP_COV_PictosElement_C");
    const bool skill = engine::is_a(owner, "WBP_GM_SkillElementShort_C");
    if (!weapon && !pictos && !skill) {
        g_slot = {};
        g_slot_section.clear();
        return std::nullopt;
    }
    Obj panel = owning_user_widget(owner);
    const std::string section = text_of(named_widget(panel, weapon ? "WeaponHeading" : pictos ? "PictosHeading" : "Heading"));
    if (engine::ref(owner) != g_slot) {
        g_slot = engine::ref(owner);
        g_prev_section = g_slot_section;
        g_slot_section = section;
    }
    core::MessageBuilder mb;
    mb.add_if(section != g_prev_section, section);
    const std::string name = text_of_prop(owner, weapon ? "WeaponName" : pictos ? "PictoName" : "SkillName");
    // The skills page shows the designer's sample skill for a frame as it opens ("Crippling
    // Tsunami, 9" in every slot, seen spoken 2026-12-15): a named slot with no skill behind it.
    if (skill && !is_dash(name) && !engine::obj_prop(owner, "SkillData")) return std::string();
    // On the skills page, list or slots: the tooltip (WBP_GM_SkillsList.SkillTooltip) is read after.
    if (skill) {
        loadout::watch_tooltip(owner);
    }
    if (is_dash(name)) {
        mb.add(strings::empty_slot);
    } else if (skill) {
        mb.add(name);
        if (std::string ap = text_of_prop(owner, "APIcon"); !ap.empty()) mb.add(strings::ap_cost(ap));
    } else {
        mb.add(name).add(slot_join(engine::obj_prop(owner, weapon ? "WeaponLevel" : "PictoLevel")));
        if (pictos) mb.add(picto_mastery(engine::obj_prop(owner, "PictoIcon")));
    }
    if (skill) {
        // In the skills page's list, an equipped one is the selected button, its name drawn differently.
        if (ancestor_of_class(owner, "WBP_GM_SkillsList_C", 32) && !loadout::just_equipped()) {
            engine::Call sel(engine::obj_prop(owner, "BaseButton"), "GetSelected");
            mb.add_if(sel && sel.invoke() && sel.boolean().value_or(false), strings::equipped);
        }
        mb.add(loadout::skill_position(owner));
    }
    return mb.build();
}

// Upgrade Attributes and Learn Skills on the expedition flag's menu: the star (WBP_NotificationBullet)
// shown from a level gained until the page is looked at.
bool notified(Obj owner) {
    for (const char* name : {"AttributesNotificationBullet", "SkillsNotificationBullet"})
        if (Obj b = engine::obj_prop(owner, name); b && !hidden(b)) return true;
    return false;
}

// A settings row can't be changed: the game's own test, which also picks the tooltip saying why.
bool setting_locked(Obj row) {
    engine::Call c(row, "GetIsLocked");
    if (c && c.invoke()) return c.boolean().value_or(false);
    return engine::bool_prop(row, "ForceLocked").value_or(false);
}

// A settings row's tooltip, as the page shows it for the row in focus (WBP_Settings_GenericPage's
// OnOptionEntryFocused): the locked one if the row is locked and has one.
std::vector<std::string> setting_tooltip(Obj row) {
    engine::Call c(row, "GetOptionDescription");
    if (!c || !c.invoke()) return {};
    return core::description_lines(c.text("DescriptionText").value_or(""));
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
        mb.add_if(setting_locked(owner), strings::state_disabled);
        mb.add(position_of(owner));
        // The tooltip comes last, so moving on cuts it off. A changed value is said without it.
        d.text = strings::with_tooltip(mb.build(), setting_tooltip(owner));
        d.page = settings_category(owner);
        return d;
    }

    // A challenge on the expedition flag's menu (WBP_ChallengeEntry): its name and, as in the
    // settings, a value changed with left and right.
    if (owner && engine::is_a(owner, "WBP_ChallengeEntry_C")) {
        mb.add(text_of_prop(owner, "ChallengeLabel"));
        d.selector = engine::obj_prop(owner, "ChallengeSelector");
        if (d.selector) {
            d.value = value_text(d.selector);
            mb.add(value_text(d.selector, false));
        }
        d.text = mb.add(position_of(owner)).build();
        return d;
    }

    if (owner && engine::is_a(owner, "WBP_Merchant_Item_Row_C")) {
        d.text = merchant::describe_row(owner);
        return d;
    }
    if (owner && engine::is_a(owner, "WBP_BS_WeaponUpgrade_C")) {
        d.text = curator::describe_upgrade_button(owner);
        if (!d.text.empty()) return d;
    }
    if (owner && (engine::is_a(owner, "WBP_LuminaConsumableEntry_C") || engine::is_a(owner, "WBP_TintUpgradeEntry_C"))) {
        d.text = curator::describe_card(owner);
        return d;
    }
    if (owner && engine::is_a(owner, "WBP_CharacterCardButton_C")) {
        d.text = merchant::describe_character(owner);
        return d;
    }

    // Expedition journal (WBP_JournalEntry): an entry not found yet still holds its real title,
    // drawn at 10% opacity (WBP_JournalEntry: SelectFloat(1.0, 0.1, IsOwned)), a faint ghost on
    // screen. Its name would be a spoiler the screen doesn't give, so it's just "locked".
    if (owner && engine::is_a(owner, "WBP_JournalEntry_C") &&
        engine::number_prop(engine::obj_prop(owner, "JournalEntryIndex"), "RenderOpacity").value_or(1) < 0.5) {
        mb.add(strings::locked);
        mb.add(position_of(button));
        d.text = mb.build();
        return d;
    }

    // Pictos page (WBP_Panel_Pictos): an empty slot (WBP_PictoSlot.IsEmpty) keeps the designer's
    // sample picto card ("Lorem Ipsum") but scales it to nothing (ToggleEmptyState:
    // WBP_PictoCartridge.SetRenderScale(0, 0)) and shows EmptyText instead.
    if (engine::is_a(button, "WBP_PictoSlot_C")) {
        core::MessageBuilder pm;
        if (engine::bool_prop(button, "IsEmpty").value_or(false)) {
            pm.add(text_of_prop(button, "EmptyText"));
        } else if (auto s = review::picto_section(engine::obj_prop(button, "WBP_PictoCartridge"))) {
            // Its whole card, as the slot shows it: name, level, stats, Lumina cost, description.
            pm.add(s->name);
            for (size_t i = 0; i < s->lines.size(); ++i) {
                pm.add(s->lines[i]);
                if (i == 0) pm.add(picto_mastery(engine::obj_prop(button, "WBP_PictoIcon")));  // after the level
            }
        }
        d.text = pm.add(position_of(button)).build();
        return d;
    }
    // A character on the game menu's first page.
    if (owner && engine::is_a(owner, "WBP_TeamCard_CharacterStatus_C")) {
        d.text = core::MessageBuilder().add(party::line(owner)).add(position_of(button)).build();
        return d;
    }
    // A weapon in the weapons list: name and level; its card (WeaponsList.NavigatedWeaponTooltip,
    // loaded on navigation) follows.
    if (owner && engine::is_a(owner, "WBP_Panel_WeaponElement_C")) {
        for (Obj o = owner; o; o = engine::outer(o)) {
            if (engine::is_a(o, "WBP_WeaponsList_C")) {
                if (Obj tip = engine::obj_prop(o, "NavigatedWeaponTooltip")) screens::watch(tip);
                break;
            }
        }
        core::MessageBuilder wm;
        wm.add(text_of_prop(owner, "WeaponName")).add(slot_join(engine::obj_prop(owner, "WeaponLevel")));
        d.text = wm.build();
        return d;
    }
    // A picto in the pictos list: name and level; its card (PictosList.PictoTooltip) follows.
    if (owner && engine::is_a(owner, "WBP_Panel_PictosElement_C")) {
        for (Obj o = owner; o; o = engine::outer(o)) {
            if (engine::is_a(o, "WBP_PictosList_C")) {
                if (Obj tip = engine::obj_prop(o, "PictoTooltip")) screens::watch(tip);
                break;
            }
        }
        core::MessageBuilder pm;
        pm.add(text_of_prop(owner, "PictoName")).add(slot_join(engine::obj_prop(owner, "PictoLevel")));
        pm.add(picto_mastery(engine::obj_prop(owner, "PictoIcon")));
        // The portrait of who has it equipped.
        if (Obj m = engine::obj_prop(owner, "CharacterMarker"); m && !hidden(m) && !loadout::just_equipped())
            if (const std::string who = character_name(engine::obj_prop(m, "CharacterData")); !who.empty())
                pm.add(strings::equipped_by(who));
        d.text = pm.build();
        return d;
    }
    // A Lumina: name, cost and state; on the Lumina page its description (the list's
    // NavigatedLuminaTooltip) follows, and its state is the value said when it's toggled.
    if (owner && (engine::is_a(owner, "WBP_GM_LuminaElementShort_C") || engine::is_a(owner, "WBP_GM_COV_LuminaElement_C"))) {
        if (std::string line = lumina::entry_line(owner); !line.empty()) {
            if (engine::is_a(owner, "WBP_GM_LuminaElementShort_C")) {
                d.selector = owner;
                d.value = lumina::state(owner, true);
                for (Obj o = owner; o; o = engine::outer(o)) {
                    if (engine::is_a(o, "WBP_GM_LuminasList_C")) {
                        if (Obj tip = engine::obj_prop(o, "NavigatedLuminaTooltip")) screens::watch(tip);
                    }
                    if (engine::is_a(o, "WBP_GM_Luminas_Panel_C")) {
                        if (Obj pts = engine::obj_prop(o, "LuminaPoints")) screens::watch(pts);
                        break;
                    }
                }
            }
            d.text = line;
            return d;
        }
    }
    // The wardrobe (WBP_Panel_CharacterCustomization): two lists, Outfit and Haircut
    // (WBP_Category_Customization: CategoryText, CustomizationEntryBox), of
    // WBP_SlotSquare_CustomizationPanel. The worn one is the selected button (CheckSelectedState:
    // BaseButton.SetIsSelected where the item is GetEquippedItem), drawn with EquippedOverlay.
    // The list's name is said when focus moves into it.
    if (owner && engine::is_a(owner, "WBP_SlotSquare_CustomizationPanel_C")) {
        Obj cat = owner;
        while (cat && !engine::is_a(cat, "WBP_Category_Customization_C")) cat = engine::outer(cat);
        core::MessageBuilder cm;
        // The game focuses each item twice in a row: the list name depends only on which item
        // has focus, so the repeat says the same.
        if (engine::ref(owner) != g_custo_item) {
            g_custo_item = engine::ref(owner);
            g_custo_prev_category = g_custo_category;
            g_custo_category = engine::ref(cat);
        }
        if (cat && g_custo_category != g_custo_prev_category) cm.add(text_of_prop(cat, "CategoryText"));
        cm.add(text_of_prop(owner, "CustomizationName"));
        engine::Call sel(engine::obj_prop(owner, "BaseButton"), "GetSelected");
        cm.add_if(sel && sel.invoke() && sel.boolean().value_or(false), strings::equipped);
        if (cat) {
            const auto items = dynamic_entries(engine::obj_prop(cat, "CustomizationEntryBox"));
            const auto it = std::find(items.begin(), items.end(), owner);
            if (it != items.end() && items.size() > 1)
                cm.add(strings::position(static_cast<int>(it - items.begin()), static_cast<int>(items.size())));
        }
        d.text = cm.build();
        return d;
    }
    g_custo_item = g_custo_category = g_custo_prev_category = {};
    if (auto slot = describe_slot(owner)) {
        d.text = *slot;
        return d;
    }
    if (auto node = describe_skill_node(owner)) {
        d.text = *node;
        return d;
    }
    if (auto attr = describe_attribute(owner)) return *attr;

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
    mb.add_if(notified(owner), strings::notified);
    mb.add_if(engine::is_a(button, "WBP_Button_TopMenu_Horizontal_C"), strings::role_tab);
    // Fast travel points (WBP_SpawnPointListWidget) are entries of a box that isn't a panel.
    if (Obj list = ancestor_of_class(owner, "WBP_SpawnPointListWidget_C")) {
        const auto points = dynamic_entries(engine::obj_prop(list, "SpawnPointsEntryBox"));
        const auto it = std::find(points.begin(), points.end(), owner);
        if (it != points.end() && points.size() > 1)
            mb.add(strings::position(static_cast<int>(it - points.begin()), static_cast<int>(points.size())));
    } else {
        mb.add(position_of(button));
    }
    d.text = mb.build();
    d.page = keybinds::tab(owner);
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
uint64_t g_context_presses = 0;  // speech::press_count() when it was spoken
// Focus rescue: at startup the title screen asks for its focus target but no button gets focus
// until the player clicks. If nothing has focus a second after it opens, focus its target ourselves.
bool g_focus_seen = false;
engine::Ref g_rescue_screen;
std::chrono::steady_clock::time_point g_rescue_at{};

// Focus moves and value changes answer the player's input, so they interrupt even when found a
// frame or more after the press (a slider's value is read by tick); a line just after a new
// screen's title queues behind it (the gate's interrupt is false then).
void say(const std::optional<core::Utterance>& u) {
    if (u) speech::speak(u->text, u->interrupt ? speech::Kind::Answer : speech::Kind::Event);
}

// ---- Focus on a page that isn't up yet ----
// A page can move focus while it's still being built, before it activates: opening Learn Skills,
// the skill tree's LoadCharacter focuses its first node, then the selected one, and only then does
// the panel activate (both were read, 2026-12-15). Such a line waits for the page's activation and
// only the last one is said; pages that focus after activating (most) are unaffected. If the page
// never activates, the line is said anyway after kHoldMax.
struct Held {
    core::Utterance u;
    engine::Ref page;
    std::chrono::steady_clock::time_point at;
};
std::optional<Held> g_held;
constexpr auto kHoldMax = std::chrono::milliseconds(500);

// The nearest activatable page (CommonActivatableWidget: has bIsActive) holding `w`, if it isn't active.
Obj inactive_page(Obj w) {
    for (Obj o = w; o; o = engine::outer(o)) {
        if (auto active = engine::bool_prop(o, "bIsActive")) return *active ? Obj{} : o;
    }
    return {};
}

void release_held(const char* why) {
    if (!g_held) return;
    log::write("focus", std::format("held line said ({}): \"{}\"", why, g_held->u.text));
    say(g_held->u);
    g_held.reset();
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
// `kind` decides whether it interrupts (see speech::Kind).
void speak_context(std::string_view text, speech::Kind kind) {
    if (text.empty()) return;
    g_gate.reset();
    g_selector = {};
    g_context_spoken_at = std::chrono::steady_clock::now();
    g_context_presses = speech::press_count();
    speech::speak(text, kind);
}

namespace focus {

std::optional<review::Section> setting(Obj row) {
    if (!row || !engine::is_a(row, "WBP_Settings_OptionEntry_C")) return std::nullopt;
    review::Section s{engine::text_prop(row, "OptionName").value_or(""), {}};
    core::MessageBuilder mb;
    if (Obj sel = row_selector(row)) mb.add(value_text(sel));
    mb.add_if(setting_locked(row), strings::state_disabled);
    if (!mb.empty()) s.lines.push_back(mb.build());
    for (std::string& l : setting_tooltip(row)) s.lines.push_back(std::move(l));
    if (s.lines.empty()) return std::nullopt;
    return s;
}

// Focus went to something that isn't a button (a rebinding row): coming back to the last one reads it again.
void left_buttons() {
    g_gate.reset();
    g_focus_id.clear();
    g_selector = {};
    g_held.reset();
}

std::string modal_prompts(Obj modal) { return modal_buttons(modal); }

// The player switched between keyboard and controller with a dialog open: the game swaps its
// buttons for prompts (or back), so say the prompts. On keyboard, focus reads the buttons itself.
void on_modal_input_changed(Obj modal) {
    if (!engine::is_a(modal, "WBP_ModalPopup_C")) return;
    Obj confirm = engine::obj_prop(modal, "ConfirmActionBinding");
    Obj cancel = engine::obj_prop(modal, "CancelActionBinding");
    const bool pad = (confirm && !hidden(confirm)) || (cancel && !hidden(cancel));
    const std::string text = modal_buttons(modal);
    log::write("dialog", std::format("input method changed ({}): {}", pad ? "controller" : "keyboard", text));
    if (pad) speech::speak(text, speech::Kind::Event);
}

void on_activated(Obj self) {
    if (g_held && g_held->page == engine::ref(self)) release_held("page activated");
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
    speak_context(text, speech::Kind::Urgent);
}

void on_focus_received(Obj self) {
    if (!engine::is_a(self, "CommonButtonBase")) return;
    g_focus_seen = true;
    const Obj owner = owning_user_widget(self);
    if (is_selector_part(self, owner)) return;
    if (tile_lists::on_focus(self, owner)) return;
    review::on_focus(self, owner);
    prompts::on_focus(self);
    rest_point::before_focus();
    merchant::before_focus();
    party::on_focus(owner);
    keybinds::on_button_focus(self, owner);
    const std::string where = loadout::prefix(self, owner);  // before describe(), which asks what it said
    Description d = describe(self);
    if (!where.empty() && !d.text.empty()) d.text = core::MessageBuilder().add(where).add(d.text).build();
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
    // Focus the page moves by itself as it opens queues behind its title; a move the player makes
    // after the title answers that press (character overview, 2026-12-16: moves within 1.5 s of
    // its summary queued).
    if (u && std::chrono::steady_clock::now() - g_context_spoken_at < std::chrono::milliseconds(1500) &&
        speech::press_count() == g_context_presses)
        u->interrupt = false;
    if (Obj page = u ? inactive_page(self) : Obj{}) {
        log::write("focus", std::format("held until {} activates", engine::class_name(page)));
        g_held = Held{*u, engine::ref(page), std::chrono::steady_clock::now()};
        return;
    }
    if (u) g_held.reset();  // focus moved on, to a page that's up: the held line is out of date
    say(u);
}

void tick() {
    if (Obj button = tile_lists::stuck()) on_focus_received(button);
    loadout::tick();
    party::tick();
    keybinds::tick();
    if (g_held && std::chrono::steady_clock::now() - g_held->at > kHoldMax) release_held("page never activated");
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
