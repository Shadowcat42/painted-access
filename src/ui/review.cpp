// The review buffer for menu pages, as in Say the Spire: the buffers follow what's focused. The
// focused item's own details come first, then the page's, then the character sheet; moving focus
// starts them over at the first. Read with the battle review commands (next/previous fighter:
// buffer; next/previous line).
//
// What each focused item shows, from the game's Blueprints (the game fills these on focus):
// - Skill tree node (WBP_SkillTreeElement): the tree's SkillTooltip (WBP_SkillTooltip).
// - Skill on the skills page (WBP_GM_SkillElementShort, list or slots): SkillsList.SkillTooltip.
// - Picto in the pictos list (WBP_Panel_PictosElement): PictosList.PictoTooltip's card.
// - Equipped picto (WBP_PictoSlot): the slot's own card (WBP_PictoCartridge), unless empty.
// - Weapon in the weapons list (WBP_Panel_WeaponElement): WeaponsList.NavigatedWeaponTooltip,
//   while the cards are shown (TooltipGrid).
// - Lumina on the Lumina page (WBP_GM_LuminaElementShort): its cost and state, then
//   LuminasList.NavigatedLuminaTooltip's description (lumina.cpp).
// Page details: the skill tree's points and Rest Point notice; the weapons page's equipped weapon
// card (EquippedWeaponTooltip); the expedition flag's menu (rest_point.cpp); the shop
// (merchant.cpp); the Curator (curator.cpp); the settings pages, the rebinding ones by keybinds.cpp; the player's Chroma on the game menu's first page. Last on every page: the
// buttons the game shows there (prompts.cpp). The character sheet
// (WBP_GM_CharacterSheet, on every page here) is in sheet.cpp.
#include <algorithm>
#include <array>
#include <cctype>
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

namespace e33::ui::review {

namespace {

constexpr std::array<std::string_view, 18> kPages = {"WBP_GM_CharacterOverview_C", "WBP_GM_SkillsPanel_C", "WBP_Panel_SkillTree_C",
                                                    "WBP_Panel_Pictos_C",         "WBP_Panel_Weapon_C",   "WBP_Panel_Stats_C",
                                                    "WBP_GM_Luminas_Panel_C",     "WBP_SavePointMenu_C",
                                                    "WBP_Merchant_Panel_C",       "WBP_Panel_Blacksmith_Consumables_C",
                                                    "WBP_Settings_InputOptions_C", "WBP_Settings_GamepadInputOptions_C",
                                                    "WBP_Settings_GeneralOptions_C", "WBP_Settings_GameplayOptions_C",
                                                    "WBP_Settings_GraphicsOptions_C", "WBP_Settings_SoundOptions_C",
                                                    "WBP_Settings_AccessibilityOptions_C", "WBP_Settings_StartGameOptions_C"};

engine::Ref g_page;
engine::Ref g_owner, g_button;  // what has focus: its buffer comes first
size_t g_section = 0;
size_t g_line = 0;
bool g_reviewing = false;

std::string shown(Obj w) { return w && !hidden(w) ? text_of(w) : std::string(); }

std::string joined(Obj w) {
    if (!w || hidden(w)) return {};
    std::string out;
    for (const std::string& p : text_parts(w)) out += (out.empty() ? "" : " ") + p;
    return out;
}

// A description's lines: from its raw text where the widget keeps it (a WrappingRichText's
// ContentText, a TextBlock's Text), so the game's line breaks survive; else its shown text.
std::vector<std::string> description(Obj w) {
    if (!w || hidden(w)) return {};
    for (const char* prop : {"ContentText", "Text"})
        if (auto raw = engine::text_prop(w, prop); raw && !raw->empty()) return core::description_lines(*raw);
    return core::sentences(text_of(w));
}

bool has_words(const std::string& s) {
    return std::any_of(s.begin(), s.end(), [](unsigned char c) { return std::isalpha(c) || c >= 0x80; });
}

std::optional<Section> attribute_section(Obj row);
std::string attribute_points(Obj panel);

std::optional<Section> focused_section(Obj page) {
    Obj owner = engine::resolve(g_owner);
    Obj button = engine::resolve(g_button);
    if (!owner && !button) return std::nullopt;
    if (auto s = keybinds::focused(owner)) return s;
    if (auto s = focus::setting(owner)) return s;
    if (owner && engine::is_a(owner, "WBP_SkillTreeElement_C") && engine::is_a(page, "WBP_Panel_SkillTree_C"))
        return skill_section(engine::obj_prop(page, "SkillTooltip"));
    if (owner && engine::is_a(owner, "WBP_GM_SkillElementShort_C") && engine::is_a(page, "WBP_GM_SkillsPanel_C"))
        return skill_section(engine::obj_prop(engine::obj_prop(page, "SkillsList"), "SkillTooltip"));
    // A picto's card, with its mastery (the pips on its icon) after the level.
    auto with_mastery = [](std::optional<Section> s, Obj icon) {
        if (std::string m = picto_mastery(icon); s && !m.empty())
            s->lines.insert(s->lines.begin() + std::min<size_t>(1, s->lines.size()), m);
        return s;
    };
    if (button && engine::is_a(button, "WBP_PictoSlot_C") && !engine::bool_prop(button, "IsEmpty").value_or(false))
        return with_mastery(picto_section(engine::obj_prop(button, "WBP_PictoCartridge")), engine::obj_prop(button, "WBP_PictoIcon"));
    if (owner && engine::is_a(owner, "WBP_Raw_Attributes_Display_C") && engine::is_a(page, "WBP_Panel_Stats_C"))
        return attribute_section(owner);
    if (owner && engine::is_a(owner, "WBP_Panel_WeaponElement_C") && engine::is_a(page, "WBP_Panel_Weapon_C")) {
        // The list's card for the focused weapon; the player can hide it (TooltipGrid).
        Obj list = engine::obj_prop(page, "WeaponsList");
        Obj grid = engine::obj_prop(list, "TooltipGrid");
        if (!grid || hidden(grid)) return std::nullopt;
        Obj tip = engine::obj_prop(list, "NavigatedWeaponTooltip");
        auto s = weapon_section(tip);
        // At the Curator's, what its upgrade needs, after the level.
        if (std::string cost = curator::cost_beside(tip); s && !cost.empty())
            s->lines.insert(s->lines.begin() + std::min<size_t>(1, s->lines.size()), std::move(cost));
        return s;
    }
    if (owner && engine::is_a(owner, "WBP_GM_LuminaElementShort_C") && engine::is_a(page, "WBP_GM_Luminas_Panel_C")) {
        Section s{text_of_prop(owner, "LuminaName"), {}};
        if (std::string cost = text_of_prop(owner, "LuminaCost"); !cost.empty()) s.lines.push_back(strings::lumina_cost(cost));
        if (std::string st = lumina::state(owner, true); !st.empty()) s.lines.push_back(st);
        for (auto& l : lumina::description(engine::obj_prop(engine::obj_prop(page, "LuminasList"), "NavigatedLuminaTooltip")))
            s.lines.push_back(std::move(l));
        return s;
    }
    if (owner && engine::is_a(owner, "WBP_Panel_PictosElement_C") && engine::is_a(page, "WBP_Panel_Pictos_C")) {
        Obj tip = engine::obj_prop(engine::obj_prop(page, "PictosList"), "PictoTooltip");
        if (tip && !hidden(tip))
            return with_mastery(picto_section(engine::obj_prop(tip, "WBP_PictoCartridge")), engine::obj_prop(owner, "PictoIcon"));
    }
    return std::nullopt;
}

// The focused attribute on the attributes page (WBP_AttributesStatsPanel): its value and what it
// will become, its grade, then the combat stats it affects, which the game highlights on focus
// (SetHighlightedForStats: the stat's name turns amber, from the character's scaling profile),
// each with what it will become, its breakdown and its description; then the points left.
bool highlighted(Obj stat) {
    const auto colour = engine::struct_field(engine::struct_prop(engine::obj_prop(stat, "TextBlock_Name"), "ColorAndOpacity"), "SpecifiedColor");
    const auto blue = engine::number_field(colour, "B");
    return blue && *blue < 0.9;  // white 1.0, highlighted 0.37
}

std::optional<Section> attribute_section(Obj row) {
    const std::string name = shown(engine::obj_prop(row, "TextBlock_Name"));
    if (name.empty()) return std::nullopt;
    Obj panel = owning_user_widget(row);
    const std::string now = shown(engine::obj_prop(row, "TextBlock_Number_Stat"));
    Section sec{std::format("{} {}", name, now), {}};
    if (Obj mod = engine::obj_prop(row, "HorizontalBox_ValueModificationContainer"); mod && !hidden(mod))
        if (std::string next = shown(engine::obj_prop(row, "TextBlock_Number_Stat_UpgradeResult")); !next.empty() && next != now)
            sec.name = strings::value_to(sec.name, next);
    if (std::string g = shown(engine::obj_prop(row, "AttributeScaling")); !g.empty()) sec.lines.push_back(std::format("{} {}", strings::scaling, g));

    struct Stat { const char* display; const char* desc; };
    static constexpr Stat kStats[] = {{"HealthStatDisplay", "HealthDesc"},   {"APStatDisplay", "APDesc"},
                                      {"SpeedStatDisplay", "SpeedDesc"},     {"DefenseStatDisplay", "DefenseDesc"},
                                      {"CritRateStatDisplay", "CritRateDesc"}};
    for (const Stat& st : kStats) {
        Obj s = engine::obj_prop(panel, st.display);
        if (!s || !highlighted(s)) continue;
        const std::string stat = shown(engine::obj_prop(s, "TextBlock_Name"));
        const std::string value = shown(engine::obj_prop(s, "TextBlock_Number_Stat"));
        std::string line = std::format("{} {}", stat, value);
        if (std::string next = shown(engine::obj_prop(s, "TextBlock_Number_Stat_PreviewValue")); !next.empty() && next != value)
            line = strings::value_to(line, next);
        // Attack Power's breakdown, "(17 + 32)": attributes plus weapon (DetailBox, shown with gear).
        if (std::string detail = joined(engine::obj_prop(s, "DetailBox")); !detail.empty()) line += " " + detail;
        sec.lines.push_back(std::move(line));
        for (auto& l : description(named_widget(panel, st.desc))) sec.lines.push_back(std::move(l));
    }
    if (std::string pts = attribute_points(panel); !pts.empty()) sec.lines.push_back(std::move(pts));
    if (sec.lines.empty()) sec.lines.push_back(sec.name);
    return sec;
}

// What the item that resets skills or attributes says is owned, while the game offers the reset.
std::string reset_item(Obj panel) {
    for (const char* part : {"ResetOverlay", "ResetButton"})
        if (Obj w = engine::obj_prop(panel, part); w && hidden(w)) return {};
    return curator::in_hand(engine::obj_prop(panel, "DynamicEntryBox_ResourceCost"));
}

std::string skill_points(Obj tree) {
    const std::string n = shown(engine::obj_prop(tree, "AvailableSkillPoints"));
    return n.empty() ? n : strings::amount(n, shown(engine::obj_prop(tree, "AvailableSkillPointsTitle")));
}

std::string attribute_points(Obj panel) {
    const std::string n = shown(engine::obj_prop(panel, "AttributePointsText"));
    return n.empty() ? n : strings::amount(n, shown(named_widget(panel, "CommonTextBlock")));
}

std::string lumina_points(Obj page) {
    Obj h = engine::obj_prop(page, "LuminaPoints");
    const std::string n = shown(engine::obj_prop(h, "TextBlock_AvailablePoint"));
    return n.empty() ? n : std::format("{} {}", shown(engine::obj_prop(h, "CommonTextBlock_34")), n);
}

// What the page spends, and how much of it the player has, as the page shows it. Empty if it spends nothing.
std::string resource_of(Obj page) {
    Obj owner = engine::resolve(g_owner);
    if (engine::is_a(page, "WBP_Merchant_Panel_C")) {
        const std::string n = merchant::chroma(engine::obj_prop(page, "WBP_GoldAmount"));
        return n.empty() ? n : strings::chroma(n);
    }
    if (engine::is_a(page, "WBP_SavePointMenu_C")) return rest_point::to_spend(page);
    if (engine::is_a(page, "WBP_Panel_SkillTree_C"))
        return core::MessageBuilder().add(skill_points(page)).add(reset_item(page)).build();
    if (engine::is_a(page, "WBP_Panel_Stats_C")) {
        Obj panel = engine::obj_prop(page, "WBP_CenterList_Stats");
        return core::MessageBuilder().add(attribute_points(panel)).add(reset_item(panel)).build();
    }
    if (engine::is_a(page, "WBP_GM_Luminas_Panel_C")) return lumina_points(page);
    if (engine::is_a(page, "WBP_GM_CharacterOverview_C") || engine::is_a(page, "WBP_Panel_Pictos_C")) {
        Obj panel = engine::obj_prop(page, "WBP_GM_COV_LuminaPanel");
        Obj points = engine::obj_prop(panel, "WBP_GM_LuminaPoints");
        if (!panel || hidden(panel) || !points || hidden(points)) return {};
        const std::string used = shown(engine::obj_prop(points, "UsedPoints")), all = shown(engine::obj_prop(points, "MaxPoints"));
        return used.empty() || all.empty() ? std::string() : strings::lumina_used(used, all);
    }
    // The game menu: its first page and the inventory each show the Chroma, one of them at a time.
    if (engine::is_a(page, "WBP_GM_MainMenuContainer_C")) {
        for (const char* part : {"WBP_GM_TeamOverview3D_Page", "WBP_Items_Panel"}) {
            Obj gold = engine::obj_prop(engine::obj_prop(page, part), "WBP_GoldAmount");
            if (!prompts::live(gold)) continue;
            if (const std::string n = merchant::chroma(gold); !n.empty()) return strings::chroma(n);
        }
        return {};
    }
    return curator::to_spend(page, owner);
}

std::vector<Section> sections_of(Obj page) {
    std::vector<Section> out;
    if (auto s = focused_section(page)) out.push_back(std::move(*s));
    if (engine::is_a(page, "WBP_Panel_SkillTree_C")) {
        Section head{"", {}};
        if (std::string pts = skill_points(page); !pts.empty()) head.lines.push_back(std::move(pts));
        if (std::string ro = shown(engine::obj_prop(page, "ReadOnlyText")); !ro.empty()) head.lines.push_back(ro);
        out.push_back(std::move(head));
    }
    for (auto& s : keybinds::sections(page)) out.push_back(std::move(s));
    // The Lumina page's points left.
    if (engine::is_a(page, "WBP_GM_Luminas_Panel_C")) out.push_back({"", {lumina_points(page)}});
    // The expedition flag's menu: health, elixirs and tints, where you are (rest_point.cpp).
    if (engine::is_a(page, "WBP_SavePointMenu_C"))
        for (auto& s : rest_point::sections(page)) out.push_back(std::move(s));
    if (engine::is_a(page, "WBP_Merchant_Panel_C")) {
        Obj row = engine::resolve(g_owner);
        for (auto& s : merchant::sections(page, engine::is_a(row, "WBP_Merchant_Item_Row_C") ? row : Obj{})) out.push_back(std::move(s));
    }
    if (engine::is_a(page, "WBP_Panel_Weapon_C"))
        for (auto& s : curator::upgrade_sections(page)) out.push_back(std::move(s));
    if (engine::is_a(page, "WBP_Panel_Blacksmith_Consumables_C"))
        for (auto& s : curator::resource_sections(page, engine::resolve(g_owner))) out.push_back(std::move(s));
    // The first page's cards; the inventory, in the same menu, doesn't show them.
    if (engine::is_a(page, "WBP_GM_MainMenuContainer_C"))
        if (Obj team = engine::obj_prop(page, "WBP_GM_TeamOverview3D_Page"); prompts::live(engine::obj_prop(team, "CharacterStatusGrid")))
            out.push_back({std::string(strings::results_party), party::lines(team)});
    if (engine::is_a(page, "WBP_GM_MainMenuContainer_C"))
        if (std::string n = merchant::chroma(engine::obj_prop(engine::obj_prop(page, "WBP_GM_TeamOverview3D_Page"), "WBP_GoldAmount")); !n.empty())
            out.push_back({"", {strings::chroma(n)}});
    // The weapons page also shows the equipped weapon's card, beside the list (not in blacksmith mode).
    if (engine::is_a(page, "WBP_Panel_Weapon_C"))
        if (auto s = weapon_section(engine::obj_prop(page, "EquippedWeaponTooltip"))) out.push_back(std::move(*s));
    for (auto& s : sheet::sections(engine::obj_prop(page, "WBP_GM_CharacterSheet"))) out.push_back(std::move(s));
    out.push_back({std::string(strings::prompts_title), prompts::lines()});
    std::erase_if(out, [](const Section& s) { return s.lines.empty() || (s.lines.size() == 1 && s.lines[0].empty()); });
    return out;
}

Obj live_page() {
    Obj p = engine::resolve(g_page);
    if (p && !hidden(p) && engine::bool_prop(p, "bIsActive").value_or(true)) return p;
    // The game menu's first page never reports being opened (no BP_OnActivated of its own).
    Obj menu = ancestor_of_class(engine::resolve(g_button), "WBP_GM_MainMenuContainer_C", 32);
    return prompts::live(menu) ? menu : Obj{};
}

}  // namespace

// A row of stain icons (WBP_SkillButtonModifier_RequiredStains: StainBox of
// WBP_GenericElement_StainIconeOnly, one per stain), read from the textures they draw: the icon
// keeps its element only inside its event graph. Looks inside `root` (an effect box's NamedSlot
// holds the row) or takes `root` itself.
std::string produced_stains(Obj root) {
    if (!root || hidden(root)) return {};
    Obj row = engine::is_a(root, "WBP_SkillButtonModifier_RequiredStains_C") ? root : Obj{};
    if (!row)
        for (Obj c : panel_children(engine::obj_prop(root, "NamedSlot")))
            if (engine::is_a(c, "WBP_SkillButtonModifier_RequiredStains_C")) row = c;
    if (!row) return {};
    std::vector<std::string> textures;
    for (Obj icon : dynamic_entries(engine::obj_prop(row, "StainBox")))
        textures.push_back(engine::name(engine::obj_field(engine::struct_prop(engine::obj_prop(icon, "Stain"), "Brush"), "ResourceObject")));
    return core::stains_from_textures(textures);
}

// An entry of a skill's extra-effects row as words: Lune's stains, or another character's icon
// (an Image in the effect box's slot), or Monoco's arrow and number (WBP_WheelButton_RequiredMask).
std::string skill_extra(Obj entry) {
    if (std::string st = produced_stains(entry); !st.empty()) return strings::generates(st);
    if (!entry || hidden(entry)) return {};
    for (Obj c : panel_children(engine::obj_prop(entry, "NamedSlot"))) {
        if (!c || hidden(c)) continue;
        if (engine::is_a(c, "WBP_WheelButton_RequiredMask_C")) {
            const int steps = static_cast<int>(engine::int_prop(c, "AdvanceMeter").value_or(0));
            return steps ? strings::mask_steps(steps) : std::string();
        }
        if (engine::is_a(c, "Image"))
            return core::skill_icon(engine::name(engine::obj_field(engine::struct_prop(c, "Brush"), "ResourceObject")));
    }
    return {};
}

// A skill tooltip (WBP_SkillTooltip) as a buffer: the name, then AP cost, the description a
// sentence at a time, and extra effects. A secret skill shows only what unlocks it.
std::optional<Section> skill_section(Obj t) {
    if (!t || hidden(t)) return std::nullopt;
    if (Obj locked = engine::obj_prop(t, "LockedBox"); locked && !hidden(locked))
        return Section{std::string(strings::locked), {shown(engine::obj_prop(t, "LockItemText"))}};
    if (Obj grid = engine::obj_prop(t, "TooltipGrid"); grid && hidden(grid)) return std::nullopt;
    Section s{shown(engine::obj_prop(t, "SkillName")), {}};
    if (s.name.empty()) return std::nullopt;
    // Only the skill tree has gradient attacks (ESkillType 2), which cost charges; the tooltip doesn't
    // keep its skill, but the tree does.
    Obj tree = ancestor_of_class(t, "WBP_Panel_SkillTree_C", 12);
    const bool gradient = engine::byte_prop(engine::obj_prop(tree, "SelectedSkillAsset"), "SkillType").value_or(0) == 2;
    if (std::string ap = shown(engine::obj_prop(t, "APIcon")); !ap.empty())
        s.lines.push_back(gradient ? strings::charge_cost(ap) : strings::ap_cost(ap));
    for (auto& l : description(engine::obj_prop(t, "SkillDescription"))) s.lines.push_back(std::move(l));
    // Extra effects: icons (skill_extra) or text; an entry with neither is a decoration ("+").
    for (Obj e : dynamic_entries(engine::obj_prop(t, "DynamicEntryBox_AdditionalEffects"))) {
        if (std::string icon = skill_extra(e); !icon.empty()) s.lines.push_back(std::move(icon));
        else if (std::string x = text_of(e); has_words(x)) s.lines.push_back(std::move(x));
    }
    return s;
}

// A picto card (WBP_PictoCartridge) as a buffer: the name, then level, each stat, Lumina cost and
// the description a sentence at a time.
std::optional<Section> picto_section(Obj c) {
    Section s{shown(engine::obj_prop(c, "PictoName")), {}};
    if (s.name.empty()) return std::nullopt;
    if (std::string level = joined(engine::obj_prop(c, "WBP_PictoLevel")); !level.empty()) s.lines.push_back(level);
    for (Obj stat : dynamic_entries(engine::obj_prop(c, "StatsList")))
        s.lines.push_back(std::format("{} {}", shown(engine::obj_prop(stat, "StatLabel")), shown(engine::obj_prop(stat, "StatValue"))));
    if (Obj box = engine::obj_prop(c, "LuminaCostBox"); box && !hidden(box))
        if (std::string cost = shown(engine::obj_prop(c, "LuminaCost")); !cost.empty()) s.lines.push_back(strings::lumina_cost(cost));
    for (auto& l : description(engine::obj_prop(c, "LuminaDescription"))) s.lines.push_back(std::move(l));
    return s;
}

// A weapon card (WBP_WeaponTooltip, filled by LoadWeapon) as a buffer: the name, then level,
// power, element, each attribute it scales with, and its passive effects by upgrade level.
std::optional<Section> weapon_section(Obj t) {
    if (!t || hidden(t)) return std::nullopt;
    Section s{shown(engine::obj_prop(t, "WeaponName")), {}};
    if (s.name.empty()) return std::nullopt;
    if (std::string level = joined(engine::obj_prop(t, "WeaponLevelTooltip")); !level.empty()) s.lines.push_back(level);
    if (std::string power = joined(engine::obj_prop(t, "WBP_WeaponPower")); !power.empty()) s.lines.push_back(power);
    // The element is an icon only (GetAttackElementTypeIcon): named from the texture it draws.
    if (Obj type = engine::obj_prop(t, "WBP_WeaponAttackType"); type && !hidden(type)) {
        Obj icon = engine::obj_prop(type, "ElementIcon");
        const std::string element = icon && !hidden(icon)
            ? core::element_from_texture(engine::name(engine::obj_field(engine::struct_prop(icon, "Brush"), "ResourceObject")))
            : std::string();
        if (!element.empty()) s.lines.push_back(core::MessageBuilder().add(shown(engine::obj_prop(type, "PowerTitle"))).add(element).build());
    }
    // "Vitality, C, (+12)": attribute, grade, and the power it adds when it adds any.
    for (Obj e : dynamic_entries(engine::obj_prop(t, "WeaponScalingList")))
        s.lines.push_back(core::MessageBuilder()
                              .add(shown(engine::obj_prop(e, "AttributeLabelText")))
                              .add(shown(engine::obj_prop(e, "AttributeScaling")))
                              .add(shown(engine::obj_prop(e, "PowerValue")))
                              .build());
    // Passives: "Level 4", then the effect; a lock icon marks the ones not reached yet.
    for (Obj e : dynamic_entries(engine::obj_prop(t, "WeaponLuminaList"))) {
        Obj lock = engine::obj_prop(e, "LockedIcon");
        core::MessageBuilder mb;
        mb.add_if(lock && !hidden(lock), strings::locked).add(joined(engine::obj_prop(e, "LuminaLevel")));
        const auto desc = description(engine::obj_prop(e, "LuminaDesc"));
        if (desc.empty()) continue;
        s.lines.push_back(mb.add(desc.front()).build());
        for (size_t i = 1; i < desc.size(); ++i) s.lines.push_back(desc[i]);
    }
    return s;
}

void on_focus(Obj button, Obj owner) {
    g_button = engine::ref(button);
    g_owner = engine::ref(owner);
    g_reviewing = false;
}

void on_activated(Obj screen) {
    const std::string cls = engine::class_name(screen);
    if (std::find(kPages.begin(), kPages.end(), cls) == kPages.end()) return;
    g_page = engine::ref(screen);
    g_reviewing = false;
}

bool open() { return static_cast<bool>(live_page()); }

Obj focused_owner() { return live_page() ? engine::resolve(g_owner) : Obj{}; }

Obj focused_any() { return engine::resolve(g_owner); }

void speak_resource() {
    Obj page = live_page();
    if (!page) return;
    std::string text = resource_of(page);
    if (text.empty()) text = strings::nothing_to_spend;
    log::write("review", std::format("to spend on {} -> \"{}\"", engine::class_name(page), text));
    speech::speak(text, speech::Kind::Answer);
}

// Next/previous fighter: the next section, said with its first line; next/previous line: the
// lines within it, stopping at the ends.
void on_review(core::Command c) {
    Obj page = live_page();
    if (!page) return;
    const auto secs = sections_of(page);
    if (secs.empty()) return;
    const size_t n = secs.size();
    const bool moving_section = c == core::Command::NextFighter || c == core::Command::PreviousFighter;
    if (!g_reviewing || moving_section) {
        if (!g_reviewing) g_section = c == core::Command::PreviousFighter ? n - 1 : 0;
        else g_section = c == core::Command::PreviousFighter ? (g_section + n - 1) % n : (g_section + 1) % n;
        g_reviewing = true;
        g_line = 0;
        const Section& s = secs[std::min(g_section, n - 1)];
        const std::string text = core::MessageBuilder().add(s.name).add(s.lines.front()).build();
        log::write("review", std::format("section -> \"{}\"", text));
        speech::speak(text, speech::Kind::Answer);
        return;
    }
    g_section = std::min(g_section, n - 1);
    const auto& lines = secs[g_section].lines;
    if (c == core::Command::NextLine && g_line + 1 < lines.size()) ++g_line;
    if (c == core::Command::PreviousLine && g_line > 0) --g_line;
    g_line = std::min(g_line, lines.size() - 1);
    log::write("review", std::format("line {} -> \"{}\"", g_line, lines[g_line]));
    speech::speak(lines[g_line], speech::Kind::Answer);
}

}  // namespace e33::ui::review
