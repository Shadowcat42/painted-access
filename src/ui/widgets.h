// Shared helpers for reading UMG widget trees, used by every reader in src/ui.
// Game thread only, like everything that touches engine objects.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "engine/engine.h"

namespace e33::ui {

using engine::Obj;

// Collapsed or Hidden (ESlateVisibility 1 or 2).
bool hidden(Obj w);

// The UserWidget whose designer tree contains `w` (widget -> WidgetTree -> UserWidget).
Obj owning_user_widget(Obj w);

// Walks the outer chain from `w` and returns the first object of class `cls`, or null.
Obj ancestor_of_class(Obj w, std::string_view cls, int max_depth = 12);

Obj parent_panel(Obj w);
std::vector<Obj> panel_children(Obj panel);

// Visible text under `w`, in tree order, joined with ", ". Composite text widgets are read
// through their own content field rather than their children (see docs/ui-map.md).
std::string text_of(Obj w);
// Each visible text in reading order, unjoined.
std::vector<std::string> text_parts(Obj w);
// A widget in a UserWidget's own designer tree, by its name there ("PictosHeading"), for the
// ones the Blueprint doesn't expose as a variable. Walks panels only, from the root.
Obj named_widget(Obj user_widget, std::string_view name);
// A DynamicEntryBox's entries (widgets it made at run time), in order.
std::vector<Obj> dynamic_entries(Obj box);  // the shown entries of a shown box

// Text of the named property on `owner`: a widget (read with text_of) or an FText field.
std::string text_of_prop(Obj owner, std::string_view prop);

// "N of M" among visible siblings of the same class, or empty when alone.
std::string position_of(Obj item);
// A character's display name from its BP_CharacterData (cached), as its portrait shows it.
std::string character_name(Obj character_data);
// "Outfit" or "Haircut", from a WBP_CustomizationIcon: LoadCustomizationIcon shows HairBackground
// for a face item (BP_DataAsset_Item_CharacterFace) and collapses it for a skin.
std::string_view customization_kind(Obj icon);
// A picto's mastery as its icon (WBP_PictoIcon) draws it, "2 of 4 wins" or "mastered"; empty when
// the icon shows no pips.
std::string picto_mastery(Obj icon);

// 12 -> "12", 0.4 -> "0.40".
std::string format_number(double v);

}  // namespace e33::ui
