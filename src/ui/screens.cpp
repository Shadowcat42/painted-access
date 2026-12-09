// Screens whose text appears on its own rather than through focus: dialogue lines, tutorials,
// notifications, interaction prompts, area names, game over. When one activates we start
// watching the fields listed for its class, and speak their joined text whenever it changes,
// because the game often fills the text in after activation or updates it in place.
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
    Context,  // the player opened or advanced it: interrupt, as for a new screen
    Queue,    // appeared by itself (prompts, area names): queue behind current speech
};

struct Spec {
    const char* cls;
    std::vector<const char*> fields;  // widget or FText properties, read in order; empty = whole widget
    Mode mode;
    std::function<std::string(Obj)> custom = nullptr;  // overrides fields when set
    int settle_ms = 0;  // speak only once the text has stopped changing this long (counters that animate)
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
        {"WBP_Loot_Generic_C", {"ItemName", "QuantityText", "ItemDescription"}, Mode::Queue},
        // Every other loot pop-up (currency, weapons, pictos, upgrades, ...): all its text, once it
        // stops changing; the currency one shows "Currency Name" as it activates.
        {"WBP_Loot_Base_C", {}, Mode::Queue, nullptr, 400},
        {"WBP_jRPG_GameOverScreen_C", {"FailText"}, Mode::Context},
        // XP and loot counters tick up for a moment; read the final numbers once.
        {"WBP_HUD_GM_EndBattle_Panel_C", {}, Mode::Context, nullptr, 1200},
        {"WBP_MM_LoadScreen_C", {"ScreenHeading"}, Mode::Context},
        {"WBP_Tooltip_BattleScreen_C", {"TooltipName", "TooltipDescription"}, Mode::Queue},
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
    log::write("screen", std::format("{} -> \"{}\"", w.spec->cls, text));
    if (w.spec->mode == Mode::Context) speak_context(text);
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
    const auto not_before = Clock::now() + std::chrono::milliseconds(200);
    for (auto& w : g_watches) {
        if (w.ref == r) {
            w.last.clear();
            w.not_before = not_before;
            return;
        }
    }
    g_watches.push_back({r, spec, {}, not_before});
}

void on_deactivated(Obj screen) {
    const engine::Ref r = engine::ref(screen);
    std::erase_if(g_watches, [&](const Watch& w) { return w.ref == r; });
}

void tick() {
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

}  // namespace screens

}  // namespace e33::ui
