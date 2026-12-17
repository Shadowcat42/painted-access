// The Lumina page (WBP_GM_Luminas_Panel) and the character page's Lumina list.
//
// From the game's Blueprints:
// - An entry (WBP_GM_LuminaElementShort; WBP_GM_COV_LuminaElement on the character page) shows
//   LuminaName and LuminaCost. OnListItemObjectSet selects its BaseButton when the Lumina is on
//   (IsEquipped; clicking toggles it), shows PictoOwnerIcon when it comes from an equipped picto
//   (IsFromGear and the owner's item type is a picto: it can't be turned off, and its cost is
//   greyed), and draws it at half opacity when it can't be afforded (SetIsForbidden). The list's
//   entries also have a FavoriteBullet, shown for a favourite.
// - Navigating an entry fills the list's NavigatedLuminaTooltip (WBP_LuminaTooltip: LuminaName,
//   LuminaDescription) through OnLuminaElementShortNavigated -> ShowLuminaTooltip.
// - The page's points: LuminaPoints (WBP_GM_LuminaHeader: "Available Lumina Points" and
//   TextBlock_AvailablePoint).
#include <format>
#include <optional>
#include <string>
#include <vector>

#include "core/message.h"
#include "core/strings.h"
#include "core/text.h"
#include "ui/modules.h"
#include "ui/widgets.h"

namespace e33::ui::lumina {

namespace {

bool shown(Obj owner, const char* prop) {
    Obj w = engine::obj_prop(owner, prop);
    return w && !hidden(w);
}

bool is_on(Obj entry) {
    engine::Call c(engine::obj_prop(entry, "BaseButton"), "GetSelected");
    return c && c.invoke() && c.boolean().value_or(false);
}

bool forbidden(Obj entry) { return engine::number_prop(entry, "RenderOpacity").value_or(1) < 0.75; }

bool is_list_entry(Obj entry) { return engine::is_a(entry, "WBP_GM_LuminaElementShort_C"); }

}  // namespace

std::string state(Obj entry, bool with_off) {
    core::MessageBuilder mb;
    // On the character page every Lumina listed is on: only the list says which are.
    if (is_list_entry(entry)) mb.add_if(is_on(entry) || with_off, is_on(entry) ? strings::lumina_on : strings::lumina_off);
    mb.add_if(shown(entry, "PictoOwnerIcon"), strings::lumina_from_pictos);
    mb.add_if(is_list_entry(entry) && forbidden(entry), strings::state_disabled);
    mb.add_if(shown(entry, "FavoriteBullet"), strings::favourite);
    return mb.build();
}

std::optional<double> state_key(Obj entry) {
    if (!is_list_entry(entry)) return std::nullopt;
    return (is_on(entry) ? 1 : 0) + (shown(entry, "FavoriteBullet") ? 2 : 0) + (forbidden(entry) ? 4 : 0);
}

std::string entry_line(Obj entry, bool with_off) {
    const std::string name = text_of_prop(entry, "LuminaName");
    if (name.empty()) return {};
    core::MessageBuilder mb;
    mb.add(name);
    if (std::string cost = text_of_prop(entry, "LuminaCost"); !cost.empty()) mb.add(strings::lumina_cost(cost));
    return mb.add(state(entry, with_off)).build();
}

std::vector<std::string> description(Obj tooltip) {
    if (!tooltip || hidden(tooltip)) return {};
    Obj d = engine::obj_prop(tooltip, "LuminaDescription");
    if (!d || hidden(d)) return {};
    if (auto raw = engine::text_prop(d, "ContentText"); raw && !raw->empty()) return core::description_lines(*raw);
    return {};
}

}  // namespace e33::ui::lumina
