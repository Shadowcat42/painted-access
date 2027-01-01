// Screens whose text appears on its own rather than through focus: dialogue lines, tutorials,
// notifications, interaction prompts, area names, game over. When one activates we start
// watching the fields listed for its class, and speak their joined text whenever it changes,
// because the game often fills the text in after activation or updates it in place.
#include <algorithm>
#include <array>
#include <cctype>
#include <deque>
#include <chrono>
#include <format>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

#include "core/message.h"
#include "core/text.h"
#include "log.h"
#include "speech/speech.h"
#include "core/strings.h"
#include "ui/modules.h"

namespace e33::ui {

namespace {

enum class Mode {
    Context,  // a new screen or event: resets the focus gate (interrupting is speech's call)
    Queue,    // appeared by itself (prompts, area names): just spoken
};

struct Spec {
    const char* cls;
    std::vector<const char*> fields;  // widget or FText properties, read in order; empty = whole widget
    Mode mode;
    std::function<std::string(Obj)> custom = nullptr;  // overrides fields when set
    int settle_ms = 0;  // speak only once the text has stopped changing this long (counters that animate)
    // Read the moment it opens, before the focused button is spoken (a screen's name comes first).
    // Only for static headings: other widgets can show placeholder text for a frame or two.
    bool immediate = false;
};

bool g_prompt_targets = true;  // [speech] prompt_targets

// World interaction prompts show as a bare point while far away; their text is ActionText.
// The prompt itself doesn't say what it's for: a sighted player sees that. The interaction system on the controller
// knows (ActiveInteraction, set just before the prompt is shown: BP_InteractionSystem.UpdateActiveInteraction).
std::string read_exploration_prompt(Obj w) {
    if (engine::bool_prop(w, "IsFarAway").value_or(false)) return {};
    const std::string text = engine::text_prop(w, "ActionText").value_or("");
    // Where the player was when it came up: the climb prompt's reach, for the planner (2026-12-20).
    // Read again and again while it shows: a gap means it went and came back.
    static std::string shown;
    static Obj shown_in{};
    static auto last = std::chrono::steady_clock::time_point{};
    const auto now = std::chrono::steady_clock::now();
    const bool again = now - last > std::chrono::milliseconds(1500);
    last = now;
    // Named once per showing and thing: a name that changes, or a thing let go of as the prompt leaves, must not have
    // the whole line said again.
    static engine::Ref target;
    static std::string target_name;
    const bool fresh = text != shown || w != shown_in || again;
    Obj active = engine::interface_prop(engine::obj_prop(engine::player_controller(), "BP_InteractionSystem"), "ActiveInteraction");
    if (fresh) target = {};
    if (fresh || (active && !(engine::ref(active) == target))) {
        target = engine::ref(active);
        target_name = nav::usable_name(active);
        if (active) log::write("screen", std::format("prompt is for {} [{}]: \"{}\"", engine::name(active), engine::class_name(active), target_name));
    }
    if (fresh) {
        shown = text;
        shown_in = w;
        if (!text.empty()) route::log_where(std::format("prompt \"{}\"", text));
    }
    // The prompt shows its button icon too: WBP_ButtonBinding > WBP_InputActionBinding > InputBindingParameters.
    Obj binding = engine::obj_prop(engine::obj_prop(w, "WBP_ButtonBinding"), "WBP_InputActionBinding");
    const std::string action =
        engine::name(engine::obj_field(engine::struct_prop(binding, "InputBindingParameters"), "EnhancedInputAction"));
    const std::string button = action.empty() ? std::string() : bindings::for_action(action);
    if (text.empty()) return text;
    core::MessageBuilder mb;
    mb.add(button.empty() ? text : strings::binding(button, text));
    // "Grapple, Grapple Point" and "Climb, climbing wall" would only say it twice.
    if (g_prompt_targets && !core::contains_ignoring_case(target_name, text)) mb.add(target_name);
    return mb.build();
}

// Tutorial collection (pause menu > Expedition Basics): focus reads each entry's title; its body
// is the rich text in WBP_TutorialContent, queued after the title whenever it changes.
std::string read_tutorial_collection(Obj w) {
    return text_of_prop(engine::obj_prop(w, "WBP_TutorialContent"), "TutorialEntryContent");
}

// Cutscene pause (WBP_CinematicControls, read with tools/assetdump). The controls are active for
// the whole cutscene but invisible (CanvasPanel_All at opacity 0) until the player presses Cross
// (its Pause prompt, CommonUI_Navigation_Confirm), which pauses and shows them. Each prompt is its
// own button, from DT_CommonUIActionComposite: Continue Cross, Skip Circle held (bRequiresHold),
// Photo Mode Triangle (only when the game enables it).
std::string read_cinematic_controls(Obj w) {
    Obj all = engine::obj_prop(w, "CanvasPanel_All");
    if (!all || hidden(all) || engine::number_prop(all, "RenderOpacity").value_or(0) < 0.5) return {};
    core::MessageBuilder mb;
    mb.add(text_of_prop(w, "Text_Pause"));
    struct Prompt { const char* widget; const char* pad; const char* keyboard; bool hold; };
    static constexpr Prompt kPrompts[] = {{"WBP_GM_PromptGeneric_Pause", "Gamepad_FaceButton_Bottom", "F", false},
                                          {"WBP_GM_PromptGeneric_Skip", "Gamepad_FaceButton_Right", "Escape", true},
                                          {"WBP_GM_PromptGeneric_PhotoMode", "Gamepad_FaceButton_Top", "P", false}};
    for (const Prompt& p : kPrompts) {
        Obj prompt = engine::obj_prop(w, p.widget);
        if (!prompt || hidden(prompt) || !engine::bool_prop(prompt, "bIsEnabled").value_or(true)) continue;
        const std::string label = engine::text_prop(prompt, "BottomText").value_or("");
        if (label.empty()) continue;
        const std::string key = bindings::for_prompt(p.pad, p.keyboard);
        mb.add(key.empty() ? label : strings::binding(p.hold ? strings::hold(key) : key, label));
    }
    return mb.build();
}

// A chapter title card (WBP_SequencerTitleWidget): "Prologue", "Lumière". Nothing until the game
// has replaced the designer's "Primary Title" / "Secondary Title" placeholders.
std::string read_title_card(Obj w) {
    const std::string primary = text_of_prop(w, "PrimaryTitle");
    const std::string secondary = text_of_prop(w, "SecondaryTitle");
    if (primary == "Primary Title" || secondary == "Secondary Title") return {};
    return core::MessageBuilder().add(primary).add(secondary).build();
}

// Pick-ups. Weapons, pictos, upgrades and Lumina have a heading on screen ("New Weapon"); plain
// items and currency have only the name, so the mod says "obtained" after it. The quantity
// ("x2") shows only when the game shows it.
std::string read_loot_item(Obj w) {
    std::string what = text_of_prop(w, "ItemName");
    if (what.empty()) return {};
    if (std::string qty = text_of_prop(w, "QuantityText"); !qty.empty()) what += " " + qty;
    return core::MessageBuilder().add(strings::obtained(what)).add(text_of_prop(w, "ItemDescription")).build();
}

// An outfit or haircut found while exploring (WBP_Loot_Customization): a fixed heading ("New Outfit
// Unlocked", for haircuts too), the portrait of whose it is (CharacterIcon, loaded in SetItemData)
// and the item's icon. No item name is shown.
std::string read_loot_customization(Obj w) {
    Obj icon = engine::obj_prop(w, "WBP_CustomizationIcon");
    if (!icon) return {};
    const std::string who = character_name(engine::obj_prop(engine::obj_prop(w, "CharacterIcon"), "CharacterData"));
    if (who.empty()) return {};  // not loaded yet
    return core::MessageBuilder().add(text_of_prop(w, "LootHeading")).add(who).add(customization_kind(icon)).build();
}

// A pop-up's fixed heading ("New Weapon"): its first text, where the Blueprint doesn't expose it.
std::string loot_heading(Obj w) {
    if (std::string h = text_of(named_widget(w, "LootHeading")); !h.empty()) return h;
    const auto parts = text_parts(w);
    return parts.empty() ? std::string() : parts.front();
}

// A weapon (WBP_Loot_Weapon): the portrait of whose it is (CharacterIcon, loaded in SetItemData and
// SetBoughtItemData), and a card with the same fields as the weapons page's. It opens hidden behind
// the victory screen and shows once that closes.
std::string read_loot_weapon(Obj w) {
    if (hidden(w)) return {};
    auto s = review::weapon_section(w);
    if (!s) return {};
    core::MessageBuilder mb;
    mb.add(loot_heading(w)).add(s->name);
    const std::string who = character_name(engine::obj_prop(engine::obj_prop(w, "CharacterIcon"), "CharacterData"));
    if (!who.empty()) mb.add(strings::for_character(who));
    for (const auto& l : s->lines) mb.add(l);
    return mb.build();
}

// A picto (WBP_Loot_Picto): the same card as its slot's.
std::string read_loot_picto(Obj w) {
    if (hidden(w)) return {};
    auto s = review::picto_section(engine::obj_prop(w, "WBP_PictoCartridge"));
    if (!s) return {};
    core::MessageBuilder mb;
    mb.add(loot_heading(w)).add(s->name);
    for (const auto& l : s->lines) mb.add(l);
    return mb.build();
}

// Lumina learnt (WBP_Loot_PassiveEffect): a list, each name after a dash.
std::string read_loot_lumina(Obj w) {
    if (hidden(w)) return {};
    core::MessageBuilder mb;
    for (std::string p : text_parts(w)) {
        if (p.starts_with("- ")) p.erase(0, 2);
        mb.add(p);
    }
    return mb.build();
}

// The Lumina page: the focused Lumina's description (its name was just said), and the points
// left, said again whenever toggling a Lumina changes them.
std::string read_lumina_tooltip(Obj t) {
    core::MessageBuilder mb;
    for (const auto& l : lumina::description(t)) mb.add(l);
    return mb.build();
}

std::string read_lumina_points(Obj h) {
    const std::string n = text_of_prop(h, "TextBlock_AvailablePoint");
    if (n.empty() || hidden(h)) return {};
    return std::format("{} {}", text_of_prop(h, "CommonTextBlock_34"), n);
}

std::string read_loot_currency(Obj w) {
    std::string what = text_of_prop(w, "CurrencyName");
    if (what.empty() || what == "Currency Name") return {};  // the designer's placeholder, for a frame
    // The game shows "x125"; said the natural way round: "125 Chroma".
    std::string qty = text_of_prop(w, "CurrencyQuantity");
    if (!qty.empty() && (qty[0] == 'x' || qty[0] == 'X')) qty.erase(0, 1);
    if (!qty.empty()) what = qty + " " + what;
    return strings::obtained(what);
}

// In-world dialogue: party lines while exploring, with no conversation box (story triggers,
// pick-up remarks). BP_DialogueSystemComponent.PlayInWorldDialogue adds a WBP_DialogNotifBox to
// the viewport; for each line it spawns a WBP_DialogNotifLine (outer: the box) and sets its
// DialogText. The speaker shows only as a portrait, picked by the box's CharacterWhoTalk
// (E_DialoguesPortraitsCharacters); the mod says that character's name. The enum's names are
// internal ("Noah" is Gustave's portrait, T_HUD_Gustave), so the names here are the game's.
// The last value, "Unknown", is a hooded portrait with no name: nothing is said for it.
constexpr std::array<std::string_view, 9> kPortraitNames = {
    "Gustave", "Maelle", "Lune", "Verso", "Sciel", "Monoco", "Noco", "Esquie", "Sophie"};

// The box keeps earlier lines on screen while later ones play, and CharacterWhoTalk is the box's,
// so it names whoever speaks now. Each line keeps the speaker it had when its text was set;
// otherwise a change of speaker re-read every line still showing, under the new name (log,
// 2026-12-16: "Gustave, Come on Gustave, speed up a bit.", Maelle's line, said again).
struct NotifSpeaker {
    engine::Ref line;
    std::string text;
    std::string speaker;
};
std::deque<NotifSpeaker> g_notif_speakers;  // newest last; a box shows only a few lines

std::string read_notif_line(Obj line) {
    const std::string text = text_of_prop(line, "DialogText");
    // The designer's sample line, there until the box sets the real one (seen read once,
    // 2026-12-14): never on screen.
    if (text.empty() || text.starts_with("Hey Lucien look at frey")) return {};
    // The box's layout holds a sample line (outer: its WidgetTree) that its start-up code removes
    // with ClearChildren before anything shows; each real line is spawned with the box as outer
    // (WBP_DialogNotifBox's ubergraph, read 2026-12-16). The sample's leftover text was read at the
    // start of every conversation, with no speaker ("An advantage.").
    Obj box = engine::outer(line);
    if (!box || !engine::is_a(box, "WBP_DialogNotifBox_C")) return {};
    const engine::Ref r = engine::ref(line);
    auto it = std::find_if(g_notif_speakers.begin(), g_notif_speakers.end(),
                           [&](const NotifSpeaker& n) { return n.line == r && n.text == text; });
    if (it == g_notif_speakers.end()) {
        std::string speaker;
        if (auto who = engine::byte_prop(box, "CharacterWhoTalk"); who && *who < kPortraitNames.size())
            speaker = kPortraitNames[*who];
        std::erase_if(g_notif_speakers, [&](const NotifSpeaker& n) { return n.line == r; });
        g_notif_speakers.push_back({r, text, std::move(speaker)});
        if (g_notif_speakers.size() > 32) g_notif_speakers.pop_front();
        it = std::prev(g_notif_speakers.end());
    }
    return core::MessageBuilder().add(it->speaker).add(text).build();
}

// The skill tooltip beside the skill tree (WBP_SkillTooltip, from WBP_Panel_SkillTree's
// OnSkillNodeSelected: SetSkillUnlockData). Its name is said by the focused node (focus.cpp), so
// this is the rest: description and AP cost. For a secret skill the game hides all that
// (TooltipGrid) and shows only LockedBox (LockItemText: what unlocks it).
std::string read_skill_tooltip(Obj t) {
    auto s = review::skill_section(t);
    if (!s) return {};
    // On the skills page focus already said the AP cost ("Immolation, 2 AP"); the skill tree's
    // node says name and state, so there the tooltip's cost is new.
    bool in_list = false;
    for (Obj o = engine::outer(t); o && !in_list; o = engine::outer(o)) in_list = engine::is_a(o, "WBP_GM_SkillsList_C");
    const std::string ap = strings::ap_cost(text_of_prop(t, "APIcon"));
    core::MessageBuilder mb;
    // A secret skill's section is "locked" and what unlocks it; the node already said "locked".
    for (const auto& l : s->lines)
        if (!(in_list && l == ap)) mb.add(l);
    return mb.build();
}

// The weapons list's card for the focused weapon (WBP_WeaponsList.NavigatedWeaponTooltip): name
// and level were said by focus, so the rest. Hidden when the player hides the cards (TooltipGrid).
std::string read_weapon_tooltip(Obj t) {
    for (Obj o = engine::outer(t); o; o = engine::outer(o))
        if (engine::is_a(o, "WBP_WeaponsList_C")) {
            if (Obj grid = engine::obj_prop(o, "TooltipGrid"); grid && hidden(grid)) return {};
            break;
        }
    // At the Curator's: what the upgrade needs comes first. Once a weapon is picked, its two cards are
    // read instead (curator.cpp).
    if (curator::upgrading(t)) return {};
    auto s = review::weapon_section(t);
    if (!s) return {};
    core::MessageBuilder mb;
    mb.add(curator::cost_beside(t));
    for (size_t i = 1; i < s->lines.size(); ++i) mb.add(s->lines[i]);
    return mb.build();
}

// The attributes page as it opens, and when points are confirmed: the points to spend ("3 Points
// Available"). The shown number is the preview's, which changes with every point moved (and was
// said twice, 2026-12-15); the character's own count changes only when points are confirmed.
std::string read_attribute_points(Obj panel) {
    const auto pts = engine::call_number(engine::obj_prop(panel, "CurrentCharacterData"), "GetAttributePointsToAssign", "ReturnValue");
    if (!pts) return {};
    return std::format("{} {}", static_cast<int>(*pts), text_of(named_widget(panel, "CommonTextBlock")));
}

// The character menu's portraits (WBP_CharacterSelector): the selected character's name, said as
// the menu opens and on each switch. The portraits are pictures only; the name stands in for them.
// The game's own name (GetCharacterDisplayName), cached per character: polled every tick.
// Their portrait has a badge if they're in the party; only its absence is said, to keep switching short.
std::string read_selected_character(Obj selector) {
    Obj who = engine::obj_prop(selector, "SelectedCharacter");
    core::MessageBuilder mb;
    mb.add(character_name(who));
    if (!who) return mb.build();
    for (Obj e : panel_children(engine::obj_prop(selector, "HorizontalBox_PortraitSelector"))) {
        if (!engine::is_a(e, "WBP_CharacterSelectorEntry_C") || engine::obj_prop(e, "CharacterData") != who) continue;
        Obj badge = engine::obj_prop(e, "PartyIndicator");
        mb.add_if(badge && hidden(badge), strings::not_in_party);
        break;
    }
    return mb.build();
}

// The pictos list's card for the focused picto (WBP_PictoTooltip): name and level were said by
// focus, so the rest: stats, Lumina cost, description.
std::string read_picto_tooltip(Obj t) {
    if (hidden(t)) return {};
    auto s = review::picto_section(engine::obj_prop(t, "WBP_PictoCartridge"));
    if (!s) return {};
    core::MessageBuilder mb;
    for (size_t i = 1; i < s->lines.size(); ++i) mb.add(s->lines[i]);
    return mb.build();
}

// The skill tree (WBP_Panel_SkillTree) as it opens: the points to spend and, away from a Rest
// Point, the notice that skills can't be learnt here (ReadOnlyText, shown only then).
std::string read_skill_tree(Obj p) {
    core::MessageBuilder mb;
    if (std::string pts = text_of_prop(p, "AvailableSkillPoints"); !pts.empty())
        mb.add(std::format("{} {}", pts, text_of_prop(p, "AvailableSkillPointsTitle")));
    mb.add(text_of_prop(p, "ReadOnlyText"));
    return mb.build();
}

// The main menu before the title's buttons come up: "Press Any Button". The key press hides it
// (TransitionFromStart), and only then does the title screen activate and take focus.
std::string read_press_any_button(Obj menu) {
    Obj prompt = engine::obj_prop(engine::obj_prop(menu, "TitleScreen"), "PressAnyButtonText");
    return !prompt || hidden(prompt) ? std::string{} : text_of(prompt);
}

// The line above a list on the expedition flag's menu: "Select fast travel point."
std::string read_list_heading(Obj list) { return text_of(named_widget(list, "WBP_HeadingText_Title")); }

// Class names and fields from the SDK (see docs/ui-map.md, "Coverage").
const std::vector<Spec>& specs() {
    static const std::vector<Spec> s = {
        {"WBP_DialogueContainer_C", {"SF_RichText_Name", "SF_RichText_DialogueLine"}, Mode::Context},
        {"WBP_TutorialCard_C", {"Text_Title", "RichText_Description"}, Mode::Context},
        {"WBP_TutorialHint_C", {}, Mode::Queue},
        {"WBP_TutorialCollection_C", {}, Mode::Queue, read_tutorial_collection},
        {"WBP_FullScreenNotification_Generic_C", {"NotificationHeader", "NotificationDescription"}, Mode::Context},
        {"WBP_HUD_LevelNameAnnounce_C", {"TextBlock_LevelName"}, Mode::Queue},
        {"WBP_ExplorationPrompt_C", {}, Mode::Queue, read_exploration_prompt},
        {"WBP_Loot_Generic_C", {}, Mode::Queue, read_loot_item},
        {"WBP_Loot_Currency_C", {}, Mode::Queue, read_loot_currency, 400},
        {"WBP_Loot_Customization_C", {}, Mode::Queue, read_loot_customization, 400},
        {"WBP_Loot_Weapon_C", {}, Mode::Queue, read_loot_weapon, 400},
        {"WBP_Loot_Picto_C", {}, Mode::Queue, read_loot_picto, 400},
        {"WBP_Loot_PassiveEffect_C", {}, Mode::Queue, read_loot_lumina, 400},
        // Every other loot pop-up (upgrades, ones already owned, ...): all its text, once it
        // stops changing; the currency one shows "Currency Name" as it activates.
        {"WBP_Loot_Base_C", {}, Mode::Queue, nullptr, 400},
        {"WBP_jRPG_GameOverScreen_C", {"FailText"}, Mode::Context},
        // XP and loot counters tick up for a moment; read the final numbers once.
        {"WBP_HUD_GM_EndBattle_Panel_C", {}, Mode::Context, results::summary, 1200},
        {"WBP_MM_MainMenu_C", {}, Mode::Queue, read_press_any_button},
        {"WBP_MM_LoadScreen_C", {"ScreenHeading"}, Mode::Context, nullptr, 0, true},
        // The expedition flag's Fast Travel and Challenges lists: the line above each.
        {"WBP_SpawnPointListWidget_C", {}, Mode::Context, read_list_heading, 0, true},
        {"WBP_ChallengesListWidget_C", {}, Mode::Context, read_list_heading, 0, true},
        {"WBP_CinematicControls_C", {}, Mode::Context, read_cinematic_controls},
        {"WBP_SequencerTitleWidget_C", {}, Mode::Context, read_title_card, 300},
        {"WBP_Tooltip_BattleScreen_C", {"TooltipName", "TooltipDescription"}, Mode::Queue},
        {"WBP_DialogNotifLine_C", {}, Mode::Queue, read_notif_line, 150},
        // The game menu's character page; again when the character is switched. Its numbers count
        // up, so it's read after the focused item: it queues behind it rather than cutting it off
        // (switching character, the name before it resets the focus gate).
        {"WBP_GM_CharacterOverview_C", {}, Mode::Queue, sheet::summary, 300},
        // Started by focus on a skill tree node; queued after the node's own line.
        {"WBP_SkillTooltip_C", {}, Mode::Queue, read_skill_tooltip, 200},
        {"WBP_PictoTooltip_C", {}, Mode::Queue, read_picto_tooltip, 200},
        {"WBP_WeaponTooltip_C", {}, Mode::Queue, read_weapon_tooltip, 200},
        {"WBP_LuminaTooltip_C", {}, Mode::Queue, read_lumina_tooltip, 200},
        {"WBP_GM_LuminaHeader_C", {}, Mode::Queue, read_lumina_points, 300},
        // The shop's card for the focused item, started by focus on its row.
        {"WBP_ItemDetailsPanel_C", {}, Mode::Queue, merchant::read_details, 200},
        // The Curator's upgrade of the picked weapon; its cards refill for a moment after each upgrade.
        {"WBP_BS_WeaponUpgrade_C", {}, Mode::Queue, curator::read_upgrade, 400},
        {"WBP_CharacterSelectorPanel_C", {"TextBlock_Title"}, Mode::Context, nullptr, 0, true},
        {"WBP_AttributesStatsPanel_C", {}, Mode::Context, read_attribute_points, 300},
        {"WBP_CharacterSelector_C", {}, Mode::Context, read_selected_character},
        {"WBP_Panel_SkillTree_C", {}, Mode::Context, read_skill_tree, 300},
    };
    return s;
}

using Clock = std::chrono::steady_clock;

struct Watch {
    engine::Ref ref;
    const Spec* spec;
    std::string last;
    // Widgets show their designer placeholder ("Hello, this is an amazing dialogue") for a frame
    // or two after activating, so the first read waits a moment.
    Clock::time_point not_before;
    bool diagnosed = false;
    std::string pending;  // for settle_ms: the text waiting to stay unchanged
    Clock::time_point pending_since{};
};

std::vector<Watch> g_watches;
// The character overview's summary as last said. The game activates the overview again each time a
// page under it is closed (log, 2026-12-16), and the summary is the same: it's said again only when
// it changes (another character, a level gained). Forgotten when the game menu opens.
std::string g_sheet_said;
// The same for the character's name: equipping a picto or skill locks the portraits, then activates
// them again (OnRequestLockCharacterSwitch), and the name cut off the item (log, 2026-12-23).
std::pair<engine::Ref, std::string> g_character_said;
bool g_read_dialogue = true;
bool g_read_subtitles = true;

// ---- Subtitles ----
// WBP_Subtitles_C (native SF_SubtitlesWidget) is always in the viewport. Each line is a widget it
// creates (an SF_SubtitlesLineWidget: SpeakerSubtitleText, MainSubtitleText) in SubLinesContainer,
// and the native code then calls OnSubtitleWidgetCreated_BP, which passes through the hook (every
// cutscene line, confirmed 2026-12-14). From that event the lines are read until the container is
// empty again; a line's text may be set just after the event, so it's read when it appears. A line
// just said by the conversation box (the same speaker and text) isn't said again.
engine::Ref g_subtitles;
std::vector<std::pair<engine::Ref, std::string>> g_sub_said;  // each line widget, and what it said

void subtitle_frame() {
    Obj subs = engine::resolve(g_subtitles);
    if (!subs) return;
    std::vector<std::pair<engine::Ref, std::string>> now;
    for (Obj line : panel_children(engine::obj_prop(subs, "SubLinesContainer"))) {
        if (!line || hidden(line)) continue;
        std::string speaker = text_of_prop(line, "SpeakerSubtitleText");
        while (!speaker.empty() && (speaker.back() == ':' || speaker.back() == ' ')) speaker.pop_back();
        const std::string text = core::MessageBuilder().add(speaker).add(text_of_prop(line, "MainSubtitleText")).build();
        if (text.empty() || text == speaker) continue;
        const engine::Ref r = engine::ref(line);
        now.emplace_back(r, text);
        const bool said = std::any_of(g_sub_said.begin(), g_sub_said.end(), [&](const auto& p) { return p.first == r && p.second == text; });
        if (said) continue;
        if (!g_read_subtitles) {
            speech::remember(text);  // turned off, but still there for "repeat last line"
            continue;
        }
        log::write("screen", std::format("subtitle -> \"{}\"", text));
        if (!speech::said_recently(text, 8000)) speech::speak(text, speech::Kind::Event);
    }
    g_sub_said = std::move(now);
    if (g_sub_said.empty()) g_subtitles = {};  // nothing showing: wait for the next line's event
}

const Spec* spec_for(Obj w) {
    for (const auto& s : specs()) {
        if (engine::is_a(w, s.cls)) return &s;
    }
    return nullptr;
}

std::string read(Obj w, const Spec& spec) {
    if (spec.custom) return spec.custom(w);
    if (hidden(w)) return {};
    if (spec.fields.empty()) return text_of(w);
    core::MessageBuilder mb;
    for (const char* f : spec.fields) mb.add(text_of_prop(w, f));
    return mb.build();
}

// The sound of the conversation line on screen; null if it has none (narration, prompts). For each line,
// BP_DialogueSystemComponent.PlayNextDialogueLine sets the text, empties the last speaker's Audio_Dialogue
// (StopSoundForCharacter), and gives the new speaker's the line's sound, if it has one, all in one call. The
// sound stays there after it has played (scripts read 2026-12-31). Only BP_jRPG_NPC_Dialog and
// BP_jRPG_Character_World can speak, and both have Audio_Dialogue; with any other speaker nothing plays.
Obj conversation_sound() {
    Obj system = engine::obj_prop(engine::player_controller(), "BP_DialogueSystemComponent");
    Obj speaker = system ? engine::obj_prop(system, "CurrentSpeakerActor") : Obj{};
    Obj audio = speaker ? engine::obj_prop(speaker, "Audio_Dialogue") : Obj{};
    return audio ? engine::obj_prop(audio, "Sound") : Obj{};
}

void check(Watch& w, Obj obj) {
    if (Clock::now() < w.not_before) return;
    std::string text = read(obj, *w.spec);
    if (text.empty() && !w.diagnosed) {
        w.diagnosed = true;
        log::write("screen", std::format("{} has no text yet (hidden {}, sample \"{}\")", w.spec->cls, hidden(obj),
                                         text_of(obj).substr(0, 200)));
    }
    if (w.spec->settle_ms > 0) {
        if (text != w.pending) {
            w.pending = text;
            w.pending_since = Clock::now();
            return;
        }
        if (Clock::now() - w.pending_since < std::chrono::milliseconds(w.spec->settle_ms)) return;
    }
    if (text == w.last) return;
    w.last = text;
    if (text.empty()) return;  // hidden or cleared: speak again when it comes back
    if (engine::is_a(obj, "WBP_GM_CharacterOverview_C")) {
        if (text == g_sheet_said) return;
        g_sheet_said = text;
    }
    if (engine::is_a(obj, "WBP_CharacterSelector_C")) {
        if (std::pair now{engine::ref(obj), text}; now == g_character_said) return;
        else g_character_said = std::move(now);
    }
    const bool conversation = engine::is_a(obj, "WBP_DialogueContainer_C");
    const Obj sound = conversation ? conversation_sound() : Obj{};
    if (conversation) log::write("screen", std::format("line's sound: {}", sound ? engine::name(sound) : "none"));
    // Turned off by the player: not said, but kept for "repeat last line". A conversation line with no sound is
    // still said, or nothing would tell the player it's there; a gestral's noises do (the user's call, 2026-12-31).
    if ((!g_read_dialogue && conversation && sound) || (!g_read_subtitles && engine::is_a(obj, "WBP_DialogNotifLine_C"))) {
        speech::remember(text);
        return;
    }
    log::write("screen", std::format("{} -> \"{}\"", w.spec->cls, text));
    // A new conversation line cuts off the last one, so skipping through (on a replay) keeps up.
    // Other screens' titles answer the press that opened them (or queue if the game opened them);
    // text that appears on a screen follows its title or the focus line.
    if (w.spec->mode == Mode::Context) speak_context(text, conversation ? speech::Kind::Urgent : speech::Kind::Answer);
    else speech::speak(text, speech::Kind::Event);
}

}  // namespace

namespace screens {

void on_activated(Obj screen) {
    review::on_activated(screen);
    rest_point::on_activated(screen);
    merchant::on_activated(screen);
    curator::on_activated(screen);
    prompts::on_activated(screen);
    world_map::on_activated(screen);
    if (engine::is_a(screen, "WBP_GameMenu_v3_C")) g_sheet_said.clear();
    if (engine::is_a(screen, "WBP_GM_CharacterMenuContainer_C")) g_character_said = {};
    const Spec* spec = spec_for(screen);
    if (!spec) {
        // Unknown screen: log a sample of its text so the next version can read it properly.
        std::string sample = text_of(screen);
        if (sample.size() > 300) sample.resize(300);
        log::write("screen", std::format("activated {} [{}] text \"{}\"", engine::name(screen),
                                         engine::class_name(screen), sample));
        return;
    }
    const engine::Ref r = engine::ref(screen);
    std::string first;
    if (spec->immediate) {
        first = read(screen, *spec);
        log::write("screen", std::format("{} at once -> \"{}\"", spec->cls, first));
        if (!first.empty()) speak_context(first, speech::Kind::Answer);
    }
    const auto not_before = Clock::now() + std::chrono::milliseconds(200);
    for (auto& w : g_watches) {
        if (w.ref == r) {
            w.last = first;
            w.not_before = not_before;
            return;
        }
    }
    g_watches.push_back({r, spec, first, not_before});
}

void watch(Obj widget) {
    const engine::Ref r = engine::ref(widget);
    for (const auto& w : g_watches)
        if (w.ref == r) return;
    if (const Spec* spec = spec_for(widget)) g_watches.push_back({r, spec, {}, Clock::now()});
}

void on_deactivated(Obj screen) {
    prompts::on_deactivated(screen);
    const engine::Ref r = engine::ref(screen);
    std::erase_if(g_watches, [&](const Watch& w) { return w.ref == r; });
}

void set_config(const core::Config& c) {
    g_read_dialogue = c.read_dialogue;
    g_read_subtitles = c.read_subtitles;
    g_prompt_targets = c.prompt_targets;
}

// "Repeat last line" says this first, whatever was said since. Not while a shop opened from the conversation is
// up (MerchantWindow), nor while the script has put the box away (ActionPauseDialogue hides DialogueUI).
std::string conversation_line() {
    Obj system = engine::obj_prop(engine::player_controller(), "BP_DialogueSystemComponent");
    if (!system || !engine::obj_prop(system, "ActiveDialogue") || engine::obj_prop(system, "MerchantWindow")) return {};
    Obj overlay = engine::obj_prop(system, "DialogueUI");
    if (!overlay || hidden(overlay)) return {};
    for (const auto& w : g_watches) {
        Obj o = engine::resolve(w.ref);
        if (!o || !engine::is_a(o, "WBP_DialogueContainer_C")) continue;
        core::MessageBuilder mb;
        mb.add(w.last);
        // The reply in focus too: often there's only one, so moving to it again can't bring it back.
        Obj reply = engine::obj_prop(o, "Focused Option Widget");
        for (Obj c : engine::obj_array_prop(o, "CurrentChoiceWidgets"))
            if (reply && c.p == reply.p) mb.add(text_of_prop(c, "ChoiceText"));
        return mb.build();
    }
    return {};
}

void on_subtitle(Obj widget) {
    if (engine::is_a(widget, "SF_SubtitlesWidget")) g_subtitles = engine::ref(widget);
}

void tick() {
    subtitle_frame();
    rest_point::tick();
    merchant::tick();
    curator::tick();
    world_map::tick();
    for (size_t i = 0; i < g_watches.size();) {
        Obj o = engine::resolve(g_watches[i].ref);
        if (!o) {
            g_watches.erase(g_watches.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        check(g_watches[i], o);
        ++i;
    }
}

// The short tutorial hints the game pops up in the world ("HINT_Climb", "HINT_Grapple", from
// BP_GameAction_Hint trigger zones) are never activated as screens: none was ever read (Spring
// Meadows, 2026-12-15: the grapple hint showed for 3.8 s, silent). Their appear animation ends
// each time one shows, so that starts the reading. The widget may be reused for the next hint;
// on_activated starts its reading afresh each time.
void on_appeared(Obj widget) {
    if (engine::is_a(widget, "WBP_TutorialHint_C")) {
        log::write("screen", std::format("tutorial hint shown {}", engine::name(widget)));
        on_activated(widget);
    }
}

void on_preconstruct(Obj widget) {
    // Neither is ever activated: a title card, and an in-world dialogue line (made per line).
    if (engine::is_a(widget, "WBP_SequencerTitleWidget_C") || engine::is_a(widget, "WBP_DialogNotifLine_C"))
        on_activated(widget);
}

}  // namespace screens
}  // namespace e33::ui
