// The world map screen (WBP_MiniMap_Main), read from its scripts and widget tree (2026-12-19).
// What it shows:
// - the land, with the parts not yet discovered masked: a picture, not readable;
// - the player's arrow, turned the way the character faces;
// - an icon per level entrance (WBP_LevelEntrancePOI), made as the map opens, for the entrances in
//   discovered parts and the objective's: the level's name if it's been visited or is the objective,
//   and the objective's mark. LevelPOIWidgets holds them by map tag and level;
// - a reticle in the middle: the icon under it lights up (Is Hovered) as the map is panned;
// - five prompts down the side (pan, show objective, reset, zoom in and out) and Back.
// Nothing on it takes focus. nav.cpp turns the icons into scanner items, so a place picked here is
// the target once the map closes. North is up, the world's +X.
#include <chrono>
#include <format>
#include <string>
#include <vector>

#include "core/message.h"
#include "core/settled_flag.h"
#include "core/strings.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"
#include "ui/widgets.h"

namespace e33::ui::world_map {

namespace {

using Clock = std::chrono::steady_clock;

engine::Ref g_map;
bool g_open_said = false;
Clock::time_point g_opened{};
std::string g_hover;          // the icon under the reticle, as last seen
std::string g_hover_said;     // ...and as last said
Clock::time_point g_hover_since{};

Obj live_map() {
    Obj m = engine::resolve(g_map);
    return m && engine::bool_prop(m, "bIsActive").value_or(false) ? m : Obj{};
}

// Panning to the objective passes over other icons: one counts once the reticle rests on it.
constexpr auto kHoverSettle = std::chrono::milliseconds(200);
// The icons are made by the same event that opens the map, after the mod hears of it.
constexpr auto kOpenSettle = std::chrono::milliseconds(150);
// The icon the map opens on is said after the opening line rather than over it.
constexpr auto kOpening = std::chrono::milliseconds(1500);

// The HUD's camp prompt (WBP_WorldMapPromptContainer): there once camping is unlocked, greyed while
// it isn't possible (in the air, on water, an enemy within 10 m, some zones). The controller's tick
// works that out and hands it to the UI manager, whose CanCamp is what the prompt shows; those calls
// stay inside the game's scripts, so it's looked at 5 times a second.
core::SettledFlag g_camp(1000);

void camp_tick() {
    static uint64_t last = 0;
    static bool button_said = false;
    const auto now = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
    if (now - last < 200) return;
    last = now;
    const auto body = route::body();
    if (!body || !route::quiet_reason(*body).empty()) return g_camp.interrupt();
    if (!route::on_world_map(body->controller)) return g_camp.reset();  // in a level
    Obj hud = engine::obj_prop(body->controller, "ExplorationHUDWidget");
    Obj overlay = engine::obj_prop(hud, "HUDOverlay");
    Obj corner = engine::obj_prop(hud, "WorldMapHUDContainer");
    Obj prompt = engine::obj_prop(engine::obj_prop(hud, "WBP_WorldMapPromptContainer"), "WBP_TextualInputActionBinding_Camp");
    const auto can = engine::bool_prop(engine::obj_prop(body->controller, "BP_WorldMapUIManager"), "CanCamp");
    const char* why = !can ? "can't be read" : !overlay || !corner || !prompt ? "not found"
                      : hidden(overlay) || hidden(corner) ? "HUD hidden" : hidden(prompt) ? "not unlocked" : "";
    static std::string last_why;
    if (why != last_why) {
        last_why = why;
        log::write("screen", std::format("camp prompt: {}", *why ? why : "on screen"));
    }
    if (*why) return g_camp.interrupt();
    const auto say = g_camp.update(now, *can);
    if (!say) return;
    log::write("screen", std::format("camp prompt: {}", *say ? "possible" : "greyed"));
    std::string text(*say ? strings::can_camp : strings::cannot_camp);
    if (*say && !button_said) {
        button_said = true;
        if (const std::string key = bindings::for_action("WorldMap_CampAction"); !key.empty()) text = strings::binding(key, text);
    }
    speech::speak(text, speech::Kind::Event);
}

}  // namespace

void on_activated(Obj screen) {
    if (!engine::is_a(screen, "WBP_MiniMap_Main_C")) return;
    g_map = engine::ref(screen);
    g_open_said = false;
    g_opened = Clock::now();
    g_hover.clear();
    g_hover_said.clear();
}

bool open() { return static_cast<bool>(live_map()); }

std::vector<Place> places() {
    std::vector<Place> out;
    for (const auto& [key, icon] : engine::struct_object_map_prop(live_map(), "LevelPOIWidgets")) {
        if (!icon) continue;
        Place p;
        p.tag = engine::name_field(engine::struct_field(key, "MiniMapIdentifierTag"), "TagName").value_or("None");
        p.level = engine::name_field(key, "LevelName").value_or("None");
        p.objective = engine::bool_prop(icon, "bIsQuestObjective").value_or(false);
        p.hovered = engine::bool_prop(icon, "Is Hovered").value_or(false);
        // Its own parts only: the whole icon is collapsed while it's off the side of the view.
        Obj title = engine::obj_prop(icon, "TitleTextContainer");
        if (title && !hidden(title)) p.title = engine::text_prop(engine::obj_prop(icon, "LevelTitleText"), "Text").value_or("");
        Obj picture = engine::obj_prop(icon, "LevelIcon");
        if (p.title.empty() && !p.objective && (!picture || hidden(picture))) continue;  // nothing of it shows
        out.push_back(std::move(p));
    }
    return out;
}

std::string controls() {
    Obj map = live_map();
    core::MessageBuilder mb;
    // The first two are named the wrong way round in the game: CenterOnObjective is the pan prompt.
    for (const char* w : {"WBP_TextualInputActionBinding_CenterOnObjective", "WBP_TextualInputActionBinding_CenterOnObjective_1",
                          "WBP_TextualInputActionBinding_CenterOnPlayer", "WBP_TextualInputActionBinding_ZoomIn",
                          "WBP_TextualInputActionBinding_ZoomOut"}) {
        Obj prompt = engine::obj_prop(map, w);
        if (!prompt || hidden(prompt)) continue;
        const std::string label = engine::text_prop(prompt, "ForcedInputText").value_or("");
        const std::string name = w;
        std::string key;
        if (name.ends_with("ZoomIn")) key = bindings::for_prompt("Gamepad_RightTrigger", "MouseScrollUp");
        else if (name.ends_with("ZoomOut")) key = bindings::for_prompt("Gamepad_LeftTrigger", "MouseScrollDown");
        else key = bindings::for_action(engine::name(engine::obj_field(engine::struct_prop(prompt, "InputBindingParameters"), "EnhancedInputAction")));
        if (label.empty()) continue;
        mb.add(key.empty() ? label : strings::binding(key, label));
    }
    // The game's action bar at the bottom: Back is all this screen puts there.
    const std::string back = text_of(named_widget(map, "CommonActionBarContainer"));
    if (!back.empty()) mb.add(strings::binding(bindings::for_prompt("Gamepad_FaceButton_Right", "Escape"), back));
    return mb.build();
}

void tick() {
    camp_tick();
    if (!g_map.p) return;
    if (!live_map()) {
        // Closed. The widget is kept and activated again the next time.
        if (Clock::now() - g_opened > kOpening) g_map = {};
        return;
    }
    const auto now = Clock::now();
    if (now - g_opened < kOpenSettle) return;
    const auto shown = places();
    if (!g_open_said) {
        g_open_said = true;
        log::write("screen", std::format("world map: {} places", shown.size()));
        for (const auto& p : shown) {
            log::write("screen", std::format("  {} ({}) \"{}\"{}{}", p.tag, p.level, p.title, p.objective ? ", objective" : "", p.hovered ? ", under the reticle" : ""));
        }
        nav::on_map_opened();
    }
    const Place* under = nullptr;
    for (const auto& p : shown) {
        if (p.hovered) under = &p;
    }
    const std::string id = under ? under->tag + " " + under->level : std::string();
    if (id != g_hover) {
        g_hover = id;
        g_hover_since = now;
        return;
    }
    if (id == g_hover_said || now - g_hover_since < kHoverSettle) return;
    g_hover_said = id;
    if (under) nav::on_map_hover(*under, now - g_opened < kOpening);
}

}  // namespace e33::ui::world_map
