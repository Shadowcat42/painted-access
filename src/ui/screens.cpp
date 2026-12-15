// Screens whose text appears on its own rather than through focus: dialogue lines, tutorials,
// notifications, interaction prompts, area names, game over. When one activates we start
// watching the fields listed for its class, and speak their joined text whenever it changes,
// because the game often fills the text in after activation or updates it in place.
#include <algorithm>
#include <array>
#include <chrono>
#include <format>
#include <functional>
#include <string>
#include <vector>

#include "core/message.h"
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

// World interaction prompts show as a bare point while far away; their text is ActionText.
std::string read_exploration_prompt(Obj w) {
    if (engine::bool_prop(w, "IsFarAway").value_or(false)) return {};
    const std::string text = engine::text_prop(w, "ActionText").value_or("");
    // The prompt shows its button icon too: WBP_ButtonBinding > WBP_InputActionBinding > InputBindingParameters.
    Obj binding = engine::obj_prop(engine::obj_prop(w, "WBP_ButtonBinding"), "WBP_InputActionBinding");
    const std::string action =
        engine::name(engine::obj_field(engine::struct_prop(binding, "InputBindingParameters"), "EnhancedInputAction"));
    const std::string button = action.empty() ? std::string() : bindings::for_action(action);
    if (text.empty() || button.empty()) return text;
    return strings::binding(button, text);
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

std::string read_notif_line(Obj line) {
    const std::string text = text_of_prop(line, "DialogText");
    // The designer's sample line, there until the box sets the real one (seen read once,
    // 2026-12-14): never on screen.
    if (text.empty() || text.starts_with("Hey Lucien look at frey")) return {};
    std::string speaker;
    if (Obj box = engine::outer(line); box && engine::is_a(box, "WBP_DialogNotifBox_C")) {
        if (auto who = engine::byte_prop(box, "CharacterWhoTalk"); who && *who < kPortraitNames.size())
            speaker = kPortraitNames[*who];
    }
    return core::MessageBuilder().add(speaker).add(text).build();
}

// The skill tooltip beside the skill tree (WBP_SkillTooltip, from WBP_Panel_SkillTree's
// OnSkillNodeSelected: SetSkillUnlockData). Its name is said by the focused node (focus.cpp), so
// this is the rest: description and AP cost. For a secret skill the game hides all that
// (TooltipGrid) and shows only LockedBox (LockItemText: what unlocks it).
std::string read_skill_tooltip(Obj t) {
    if (Obj locked = engine::obj_prop(t, "LockedBox"); locked && !hidden(locked)) return text_of_prop(t, "LockItemText");
    if (Obj grid = engine::obj_prop(t, "TooltipGrid"); grid && hidden(grid)) return {};
    core::MessageBuilder mb;
    if (std::string ap = text_of_prop(t, "APIcon"); !ap.empty()) mb.add(strings::ap_cost(ap));
    mb.add(text_of_prop(t, "SkillDescription"));
    for (Obj e : dynamic_entries(engine::obj_prop(t, "DynamicEntryBox_AdditionalEffects"))) mb.add(text_of(e));
    return mb.build();
}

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
        // Every other loot pop-up (currency, weapons, pictos, upgrades, ...): all its text, once it
        // stops changing; the currency one shows "Currency Name" as it activates.
        {"WBP_Loot_Base_C", {}, Mode::Queue, nullptr, 400},
        {"WBP_jRPG_GameOverScreen_C", {"FailText"}, Mode::Context},
        // XP and loot counters tick up for a moment; read the final numbers once.
        {"WBP_HUD_GM_EndBattle_Panel_C", {}, Mode::Context, results::summary, 1200},
        {"WBP_MM_LoadScreen_C", {"ScreenHeading"}, Mode::Context, nullptr, 0, true},
        {"WBP_CinematicControls_C", {}, Mode::Context, read_cinematic_controls},
        {"WBP_SequencerTitleWidget_C", {}, Mode::Context, read_title_card, 300},
        {"WBP_Tooltip_BattleScreen_C", {"TooltipName", "TooltipDescription"}, Mode::Queue},
        {"WBP_DialogNotifLine_C", {}, Mode::Queue, read_notif_line, 150},
        // The game menu's character page; again when the character is switched.
        {"WBP_GM_CharacterOverview_C", {}, Mode::Context, sheet::summary, 300},
        // Started by focus on a skill tree node; queued after the node's own line.
        {"WBP_SkillTooltip_C", {}, Mode::Queue, read_skill_tooltip, 200},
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
        if (said || !g_read_subtitles) continue;
        log::write("screen", std::format("subtitle -> \"{}\"", text));
        if (!speech::said_recently(text, 8000)) speech::speak(text);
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
    const bool conversation = engine::is_a(obj, "WBP_DialogueContainer_C");
    if (!g_read_dialogue && conversation) return;  // the player turned it off
    if (!g_read_subtitles && engine::is_a(obj, "WBP_DialogNotifLine_C")) return;
    log::write("screen", std::format("{} -> \"{}\"", w.spec->cls, text));
    // A new conversation line cuts off the last one, so skipping through (on a replay) keeps up.
    if (w.spec->mode == Mode::Context) speak_context(text, conversation);
    else speech::speak(text, false);
}

}  // namespace

namespace screens {

void on_activated(Obj screen) {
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
        if (!first.empty()) speak_context(first);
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
    const engine::Ref r = engine::ref(screen);
    std::erase_if(g_watches, [&](const Watch& w) { return w.ref == r; });
}

void set_config(const core::Config& c) {
    g_read_dialogue = c.read_dialogue;
    g_read_subtitles = c.read_subtitles;
}

void on_subtitle(Obj widget) {
    if (engine::is_a(widget, "SF_SubtitlesWidget")) g_subtitles = engine::ref(widget);
}

void tick() {
    subtitle_frame();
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

void on_preconstruct(Obj widget) {
    // Neither is ever activated: a title card, and an in-world dialogue line (made per line).
    if (engine::is_a(widget, "WBP_SequencerTitleWidget_C") || engine::is_a(widget, "WBP_DialogNotifLine_C"))
        on_activated(widget);
}

}  // namespace screens
}  // namespace e33::ui
