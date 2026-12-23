// The Pictos page (WBP_Panel_Pictos) and the skills page (WBP_GM_SkillsPanel): which panel has
// focus, what the page is waiting for while something is being equipped, and what came of it.
//
// Both pages show the equipped slots beside the list of everything owned, and equip in two steps,
// in either order (from the pages' scripts):
// - An item picked in the list: SelectedPictoViewItem / SelectedSkillData is set, then focus goes to
//   a slot (GoToSlotSelectionState). Picking a slot equips it there.
// - A slot picked: SelectedSlot is set, then focus goes to the list (GoToPictoSelectionState,
//   GoToSkillSelectionState). Picking an item equips it in that slot.
// Equipping and cancelling both end in StopEquip, which gives focus back to what was picked first
// and clears the selection only after that. So a selection counts as a step only while focus is in
// the other panel, and what the slots hold before and after tells equipping from cancelling.
// Unequipping (ProcessUnequipSlot) empties the focused slot without moving focus: found by tick.
#include <format>
#include <optional>
#include <string>
#include <vector>

#include "core/message.h"
#include "core/strings.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"
#include "ui/widgets.h"

namespace e33::ui::loadout {

namespace {

enum class Zone { None, Slots, List, Luminas };

struct Place {
    Obj page{};
    bool pictos = false;
    Zone zone = Zone::None;
};

struct Step {
    bool pick_slot;    // waiting for a slot; else for an item
    std::string item;  // the item picked, when waiting for a slot
    int slot;          // the slot picked, when waiting for an item
    std::vector<std::string> before;  // what each slot held
};

engine::Ref g_focus;         // the button focused, and what it held
std::string g_name;
std::string g_prefix;        // said before it: the same again when the game reports the same focus twice
bool g_equipped = false;     // ... and it says the item was just equipped
std::string g_label;         // the panel or step said last
std::string g_list_item;     // the list's item focused last: the one picked
std::optional<Step> g_step;
engine::Ref g_slot, g_page, g_character;  // the slot focused, for unequipping

Place locate(Obj button, Obj owner) {
    Place p;
    if (engine::is_a(button, "WBP_PictoSlot_C")) p = {ancestor_of_class(button, "WBP_Panel_Pictos_C", 32), true, Zone::Slots};
    else if (!owner) return {};
    else if (engine::is_a(owner, "WBP_Panel_PictosElement_C")) p = {ancestor_of_class(owner, "WBP_Panel_Pictos_C", 32), true, Zone::List};
    else if (engine::is_a(owner, "WBP_GM_COV_LuminaElement_C")) p = {ancestor_of_class(owner, "WBP_Panel_Pictos_C", 32), true, Zone::Luminas};
    else if (engine::is_a(owner, "WBP_GM_SkillElementShort_C"))
        p = {ancestor_of_class(owner, "WBP_GM_SkillsPanel_C", 32), false,
             ancestor_of_class(owner, "WBP_GM_SkillsList_C", 32) ? Zone::List : Zone::Slots};
    return p.page ? p : Place{};
}

std::string skill_name(Obj element) {
    Obj skill = engine::obj_prop(element, "SkillData");
    return skill ? engine::text_prop(skill, "Name").value_or("") : std::string();
}

// What a slot holds; empty when nothing.
std::string slot_holds(Obj slot, bool pictos) {
    if (!slot) return {};
    if (!pictos) return skill_name(slot);
    if (engine::bool_prop(slot, "IsEmpty").value_or(false)) return {};
    return text_of_prop(engine::obj_prop(slot, "WBP_PictoCartridge"), "PictoName");
}

std::vector<std::string> all_slots(const Place& p) {
    std::vector<std::string> out;
    Obj holder = p.pictos ? p.page : engine::obj_prop(p.page, "AssignedSkills");
    const int count = p.pictos ? 3 : kSkillSlots;
    for (int i = 0; i < count; ++i)
        out.push_back(slot_holds(engine::obj_prop(holder, std::format("{}{}", p.pictos ? "WBP_PictoSlot" : "Skill", i)), p.pictos));
    return out;
}

std::string zone_name(const Place& p) {
    switch (p.zone) {
        case Zone::Slots: return std::string(p.pictos ? strings::equipped_pictos : strings::equipped_skills);
        case Zone::List: return std::string(p.pictos ? strings::all_pictos : strings::all_skills);
        case Zone::Luminas: return text_of(named_widget(engine::obj_prop(p.page, "WBP_GM_COV_LuminaPanel"), "LuminaHeading"));
        default: return {};
    }
}

void left() {
    g_focus = g_slot = g_page = g_character = {};
    g_name.clear();
    g_prefix.clear();
    g_label.clear();
    g_list_item.clear();
    g_equipped = false;
    g_step.reset();
}

}  // namespace

std::string prefix(Obj button, Obj owner) {
    const Place p = locate(button, owner);
    if (p.zone == Zone::None) {
        // The question asked when someone else has the picto comes in the middle of a step. With
        // keyboard and mouse its buttons take focus: the step goes on after it.
        if (ancestor_of_class(button, "WBP_ModalPopup_C", 32)) return {};
        left();
        return {};
    }
    // The skills page's sample skills, shown for a frame as it opens, aren't read (focus.cpp).
    const bool skill = !p.pictos;
    if (skill && !engine::obj_prop(owner, "SkillData"))
        if (const std::string t = text_of_prop(owner, "SkillName"); !t.empty() && t != "\xE2\x80\x93" && t != "-") return {};

    Obj slot = p.zone == Zone::Slots ? (skill ? owner : button) : Obj{};
    const std::string name = slot ? slot_holds(slot, p.pictos)
                             : skill ? skill_name(owner)
                                     : text_of_prop(owner, p.zone == Zone::List ? "PictoName" : "LuminaName");
    if (engine::ref(button) == g_focus && name == g_name) return g_prefix;
    g_focus = engine::ref(button);
    g_name = name;
    g_equipped = false;
    g_slot = engine::ref(slot);
    g_page = engine::ref(p.page);
    g_character = engine::ref(engine::obj_prop(p.page, "CurrentCharacterData"));

    Obj picked_slot = engine::obj_prop(p.page, "SelectedSlot");
    Obj picked_item = engine::obj_prop(p.page, p.pictos ? "SelectedPictoViewItem" : "SelectedSkillData");
    const bool pick_slot = p.zone == Zone::Slots && picked_item;
    const bool pick_item = p.zone == Zone::List && picked_slot;

    core::MessageBuilder mb;
    std::string label;
    if (pick_slot || pick_item) {
        if (!g_step || g_step->pick_slot != pick_slot) {
            g_step = Step{pick_slot, g_list_item, engine::int_prop(picked_slot, "SlotIndex").value_or(0) + 1, all_slots(p)};
            log::write("loadout", pick_slot ? std::format("picked \"{}\", waiting for a slot", g_step->item)
                                            : std::format("picked slot {}, waiting for an item", g_step->slot));
        }
        label = pick_slot ? strings::choose_slot(g_step->item) : strings::choose_for_slot(p.pictos, g_step->slot);
    } else {
        label = zone_name(p);
        // Back in the panel the step started from: equipped if the slots changed, else cancelled.
        if (g_step && p.zone == (g_step->pick_slot ? Zone::List : Zone::Slots)) {
            const auto now = all_slots(p);
            g_equipped = now != g_step->before;
            if (g_equipped && g_step->pick_slot) {
                int at = 0;
                for (size_t i = 0; i < now.size(); ++i)
                    if (now[i] == g_step->item && g_step->before[i] != now[i]) at = static_cast<int>(i) + 1;
                mb.add(at ? strings::equipped_in_slot(at) : std::string(strings::equipped));
            } else if (g_equipped) {
                mb.add(strings::equipped);
                g_label = label;  // "equipped" and the slot's position say where this is
            }
            log::write("loadout", g_equipped ? "equipped" : "cancelled");
            g_step.reset();
        }
    }
    mb.add_if(label != g_label, label);
    g_label = label;
    if (p.zone == Zone::List) g_list_item = name;
    g_prefix = mb.build();
    return g_prefix;
}

bool just_equipped() { return g_equipped; }

std::string skill_position(Obj element) {
    const Place p = locate({}, element);
    if (p.pictos || p.zone != Zone::Slots) return {};
    return strings::position(engine::int_prop(element, "SlotIndex").value_or(0), kSkillSlots);
}

void watch_tooltip(Obj element) {
    const Place p = locate({}, element);
    if (p.pictos || !p.page) return;
    if (Obj tip = engine::obj_prop(engine::obj_prop(p.page, "SkillsList"), "SkillTooltip")) screens::watch(tip);
}

void tick() {
    if (!g_slot.p || g_step) return;
    Obj slot = engine::resolve(g_slot);
    Obj page = engine::resolve(g_page);
    if (!slot || !page) {
        g_slot = {};
        return;
    }
    const std::string now = slot_holds(slot, engine::is_a(slot, "WBP_PictoSlot_C"));
    if (now == g_name) return;
    const engine::Ref character = engine::ref(engine::obj_prop(page, "CurrentCharacterData"));
    const bool unequipped = now.empty() && character == g_character;
    g_name = now;
    g_character = character;
    if (!unequipped) return;  // another character's slots
    log::write("loadout", "unequipped");
    speech::speak(strings::unequipped, speech::Kind::Answer);
}

}  // namespace e33::ui::loadout
