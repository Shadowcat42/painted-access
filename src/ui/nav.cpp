// Navigation in the explorable world: a scanner that lists nearby people, objects, exits and
// enemies by distance and direction. Guiding and walking to the chosen one is nav_route.cpp's
// (the mod's own map; the game's navmesh is built for AI and covers only patches). Directions are
// relative to the camera, because the left stick moves the character relative to the camera, or
// the level's compass points ([navigation] directions = compass).
//
// Categories come from the game's base classes (SDK, build 2025-12-01). Level-specific Blueprints
// weren't loaded when the SDK was dumped, so the first scan in each level logs a census of the
// Blueprint actor classes near the player ([census] lines) to refine the categories from.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>
#include <map>
#include <numbers>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/aim.h"
#include "core/marks.h"
#include "core/message.h"
#include "core/nav_math.h"
#include "core/strings.h"
#include "input/input.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"

namespace e33::ui {

namespace {

using engine::Vec3;
using Clock = std::chrono::steady_clock;
using core::Command;

// ---- The player ----

engine::Ref g_engine_ref;

// GWorld; if that address is wrong for a build, the game engine's viewport knows the world too.
Obj current_world() {
    Obj w = engine::world();
    if (w && engine::class_name(w) == "World") return w;
    Obj eng = engine::resolve(g_engine_ref);
    if (!eng) {
        eng = engine::find_object_of_class("GameEngine");
        g_engine_ref = engine::ref(eng);
    }
    return engine::obj_prop(engine::obj_prop(eng, "GameViewport"), "World");
}

std::optional<Vec3> location_of(Obj actor) {
    engine::Call c(actor, "K2_GetActorLocation");
    if (c && c.invoke()) return c.vec();
    return engine::vector_field(engine::struct_prop(engine::obj_prop(actor, "RootComponent"), "RelativeLocation"));
}

std::optional<Vec3> component_location(Obj component) {
    engine::Call c(component, "K2_GetComponentLocation");
    if (c && c.invoke()) return c.vec();
    return std::nullopt;
}

// Where to go to use something: its interaction point rather than its origin. Ropes have one at
// each end; the end nearer the player's height is the one they can reach.
struct TargetPoint {
    Vec3 pos;
    int end = 0;  // 0 not a two-ended object, 1 top, 2 bottom
};

// A climbing wall's handhold where it's got on or off (IsTopHold or IsBottomHold).
bool entry_hold(Obj a) {
    return engine::bool_prop(a, "IsTopHold").value_or(false) || engine::bool_prop(a, "IsBottomHold").value_or(false);
}

std::optional<TargetPoint> find_target_point(Obj a, const Vec3& from) {
    // A climbing wall's entry hold: where the climber stands to get on (its EnterExitLocation).
    if (engine::is_a(a, "BP_Holds_C")) {
        const auto at = component_location(engine::obj_prop(a, "EnterExitLocation"));
        if (!at) return std::nullopt;
        return TargetPoint{*at, engine::bool_prop(a, "IsTopHold").value_or(false) ? 1 : 2};
    }
    Obj top = engine::obj_prop(a, "TopInteractionPromptLocation");
    Obj bottom = engine::obj_prop(a, "BottomInteractionPromptLocation");
    if (top && bottom) {
        const auto t = component_location(top), b = component_location(bottom);
        if (t && b) {
            return std::fabs(t->z - from.z) <= std::fabs(b->z - from.z) ? TargetPoint{*t, 1} : TargetPoint{*b, 2};
        }
    }
    // A grapple point: where it's used from, the middle of its interaction range, not the anchor it
    // pulls the player to. The Blueprint puts the landing 1.5 m past the anchor and the range in front
    // of it; placed in a level, the range can be 30 m from its anchor (Lumière's harbour pair, where
    // "where is it" pointed one way and guide the other, 2026-12-14). Guide already went there.
    if (engine::is_a(a, "BP_GrapplePoint_C")) {
        if (auto v = component_location(engine::obj_prop(a, "InteractionRange"))) return TargetPoint{*v, 0};
    }
    if (Obj prompt = engine::obj_prop(a, "InteractionPromptLocation")) {
        if (auto v = component_location(prompt)) return TargetPoint{*v, 0};
    }
    // A story trigger zone: the middle of the box that's walked into.
    if (Obj box = engine::obj_prop(a, "TriggerBox")) {
        if (auto v = component_location(box)) return TargetPoint{*v, 0};
    }
    if (auto v = location_of(a)) return TargetPoint{*v, 0};
    return std::nullopt;
}

}  // namespace

namespace nav {
std::optional<TargetShape> target_shape(Obj a) {
    // A sphere is taken as the upright cylinder inside it (0.7 of the radius across and in height).
    auto sphere = [](Obj s, double scale) -> std::optional<TargetShape> {
        const auto c = component_location(s);
        const double r = engine::call_number(s, "GetScaledSphereRadius", "ReturnValue").value_or(0);
        if (!c || r < 50) return std::nullopt;
        return TargetShape{*c, r * scale, r * scale};
    };
    // BP_GameActionTriggerZone_Sphere: TriggerSphere (radius 300 by default); its TriggerBox is 0.
    if (Obj s = engine::obj_prop(a, "TriggerSphere")) {
        if (auto t = sphere(s, 0.7)) return t;
    }
    // BP_GameActionTriggerZone: TriggerBox (extent 200 by default, sized per zone). Across, the
    // smaller extent, so a turned box still holds the cylinder.
    if (Obj b = engine::obj_prop(a, "TriggerBox")) {
        engine::Call c(b, "GetScaledBoxExtent");
        const auto loc = component_location(b);
        if (c && c.invoke() && loc) {
            if (const auto e = c.vec(); e && e->x > 25 && e->y > 25) return TargetShape{*loc, std::min(e->x, e->y), e->z};
        }
    }
    // A grapple point: usable anywhere in its interaction range (its link uses 0.8 of the radius).
    if (engine::is_a(a, "BP_GrapplePoint_C")) {
        if (auto t = sphere(engine::obj_prop(a, "InteractionRange"), 0.8)) return t;
    }
    // A boulder in a passage is solid and over 6 m wide, so its middle can't be reached: arriving
    // is standing at its edge (its collision's half width, plus the player's own and a step).
    if (engine::is_a(a, "BP_DamageableLevelElement_Parent_C")) {
        engine::Call b(a, "GetActorBounds");
        if (b) b.bool_arg("bOnlyCollidingComponents", true);
        if (b && b.invoke()) {
            const auto at = b.vec("Origin"), e = b.vec("BoxExtent");
            if (at && e && e->x > 25 && e->y > 25) return TargetShape{*at, std::max(e->x, e->y) + 100, e->z};
        }
    }
    return std::nullopt;
}
}  // namespace nav

namespace {

struct Player {
    Obj controller;
    Obj pawn;
    Vec3 pos;
    double yaw = 0;  // what movement follows (route::movement_yaw)
};

std::optional<Player> player() {
    Obj gi = engine::obj_prop(current_world(), "OwningGameInstance");
    const auto locals = engine::obj_array_prop(gi, "LocalPlayers");
    if (locals.empty()) return std::nullopt;
    Player p;
    p.controller = engine::obj_prop(locals[0], "PlayerController");
    p.pawn = engine::obj_prop(p.controller, "AcknowledgedPawn");
    if (!p.pawn) p.pawn = engine::obj_prop(p.controller, "Pawn");
    if (!p.pawn) return std::nullopt;
    const auto pos = location_of(p.pawn);
    if (!pos) return std::nullopt;
    p.pos = *pos;
    p.yaw = route::movement_yaw(p.pawn, p.controller);
    return p;
}

double flat_distance(const Vec3& a, const Vec3& b) { return std::hypot(b.x - a.x, b.y - a.y); }

std::string offset_words(const Player& p, const Vec3& to) {
    // Height from the feet (p.pos is the body's middle): an object's location is its base, so a
    // chest on a ledge 18 m above the floor you stand on reads 18 m up.
    double dz = to.z - p.pos.z;
    if (const auto b = route::body()) dz = to.z - b->feet.z;
    return core::describe_offset(to.x - p.pos.x, to.y - p.pos.y, dz, p.yaw,
                                 route::compass_mode() ? std::optional<double>(route::north_yaw()) : std::nullopt);
}

// ---- Categories ----

// Marks aren't actors: the player's own spots (explore mode), listed from the marks file.
enum Category { kEverything = 0, kPeople, kObjects, kExits, kEnemies, kTriggers, kMarks, kCategoryCount };
static_assert(kCategoryCount == strings::categories.size());

// Class name -> category, or -1. By name, not address: classes unload, and another can be made at
// a freed one's address.
std::unordered_map<std::string, int> g_class_category;

int category_of(Obj o) {
    const std::string cls = engine::class_name(o);
    if (auto it = g_class_category.find(cls); it != g_class_category.end()) return it->second;
    int cat = -1;
    if (engine::is_a(o, "BP_jRPG_Enemy_World_Base_Seamless_C")) cat = kEnemies;
    // Lumière's mime is a dialogue NPC (BP_JrpgNPCDialog_Mime_LumiereAct1, parent BP_jRPG_NPC_Dialog)
    // that starts a fight when spoken to. Mimes elsewhere are BP_EnemyWorld_Mime, an enemy already.
    else if (cls.find("Mime") != std::string::npos && engine::is_a(o, "BP_jRPG_NPC_Base_C")) cat = kEnemies;
    // Story trigger zones: invisible, so not objects; their own category, left out of Everything.
    else if (engine::is_a(o, "BP_GameActionTriggerZone_C")) cat = kTriggers;
    else if (engine::is_a(o, "BP_jRPG_NPC_Base_C") || engine::is_a(o, "BP_Pawn_AICompanion_C") ||
             engine::is_a(o, "BP_Character_Camp_Maelle_C")) cat = kPeople;  // AI companions walk with or lead the player
    else if (engine::is_a(o, "BP_jRPG_MapTeleportPoint_C")) cat = kExits;
    // Expedition flags (rest points): a plain Actor with the interaction interface, so none of the
    // object base classes catch it (BP_jRPG_SavePointDialog's parent is Actor; read with assetdump).
    else if (engine::is_a(o, "BP_jRPG_SavePointDialog_C")) cat = kObjects;
    // Boulders that plug a passage until Paint Break shoots them (a plain Actor, so nothing above
    // catches it). Unlisted, the chest behind one sounded like a route failure (2026-12-19).
    else if (engine::is_a(o, "BP_DamageableLevelElement_Parent_C")) cat = kObjects;
    else if (engine::is_a(o, "BP_Holds_C")) cat = kObjects;  // climbing walls: only their entry holds are listed (scan)
    else if (engine::is_a(o, "BP_jRPG_InteractionObject_Base_C") || engine::is_a(o, "BP_InteractionObjectBase_C")) cat = kObjects;
    if (cat < 0 && engine::is_a(o, "Actor")) {
        // Ways up and down: short jumps (interact to hop a ledge), ladders, climbs, ropes.
        const std::string cn = engine::class_name(o);
        // Not the player's own grapple cable (BP_GrappleHook_Rope, spawned by the grapple ability).
        if (cn.find("GrappleHook") == std::string::npos) {
            for (const char* part : {"ShortJumper", "Ladder", "Climb", "Rope", "Grapple", "Jump"}) {
                if (cn.find(part) != std::string::npos && cn.ends_with("_C")) cat = kObjects;
            }
        }
    }
    g_class_category.emplace(cls, cat);
    return cat;
}

// Placed actors are usually auto-named after their base class ("BP_NPC_Dialogue_Empty_C_UAID_..."),
// while the class itself is specific ("BP_NPC_Dialogue_Empty_Gardens_GustaveFlower_C"). Use the
// class name then; a designer-chosen instance name otherwise.
std::string actor_name(Obj a) {
    const std::string n = engine::name(a);
    return core::readable_name(n.find("_C_") != std::string::npos ? engine::class_name(a) : n);
}

// A chest already looted. The game keeps each interaction object's "interacted" flag in its game
// instance (BP_jRPG_InteractionObject_Base GetObjectInteractionState reads InteractedObjects by the
// object's ID), and a chest sets it when looted (BP_Chest_Regular's graph: SetObjectInteractionState
// true). An open chest stays in the world, visibly open; the scanner leaves it out.
bool looted_chest(Obj a) {
    if (engine::class_name(a).find("Chest") == std::string::npos) return false;
    engine::Call c(a, "GetObjectInteractionState");
    return c && c.invoke() && c.boolean("InteractionState").value_or(false);
}

// ---- The game's own names for people and enemies ----
// Logged once each, so a wrong or missing name can be traced to its source.
void log_name(const std::string& key, const std::string& name, std::string_view source) {
    static std::set<std::string> logged;
    if (logged.insert(key).second) log::write("nav", std::format("name: {} -> \"{}\" ({})", key, name, source));
}

// What the subtitles call a talking character: its dialogue data's CharacterName, the name the
// game's dialogue shows for it (BP_DialogueSystemComponent.GetCurrentSpeakerName reads the same).
std::string dialogue_name(Obj a) {
    Obj data = engine::obj_prop(a, "DialogueCharacter");
    if (!data) return {};
    const std::string name = engine::text_prop(data, "CharacterName").value_or("");
    if (!name.empty()) log_name(engine::class_name(a), name, engine::name(data));
    return name;
}

// A companion's name, as the game's character data has it (the party's names): its character
// (GetCharacterEnum), that character's id (BP_FL_CharacterDataHelpers.ToHardcodedName), its data
// (the game instance's GetCharacterByID), then GetCharacterDisplayName. Asked once per class.
std::string companion_name(Obj a) {
    static std::map<std::string, std::string> cache;
    const std::string cls = engine::class_name(a);
    if (auto it = cache.find(cls); it != cache.end()) return it->second;
    std::string name;
    engine::Call which(a, "GetCharacterEnum");
    if (which && which.invoke()) {
        engine::Call id = engine::Call::on_class("BP_FL_CharacterDataHelpers_C", "ToHardcodedName");
        engine::Call gi = engine::Call::on_class("GameplayStatics", "GetGameInstance");
        if (id && gi) {
            id.number_arg("Character", which.number().value_or(0)).obj_arg("__WorldContext", a);
            gi.obj_arg("WorldContextObject", a);
            if (id.invoke() && gi.invoke()) {
                engine::Call data(gi.obj(), "GetCharacterByID");
                if (data) data.name_arg("CharacterId", id, "HardcodedName");
                if (data && data.invoke()) {
                    engine::Call shown(data.obj("CharacterData"), "GetCharacterDisplayName");
                    if (shown && shown.invoke()) name = shown.text("CharacterDisplayName").value_or("");
                }
            }
        }
    }
    cache[cls] = name;
    if (!name.empty()) log_name(cls, name, "character data");
    else log::write("nav", std::format("name: {} has no character data name; using its class name", cls));
    return name;
}

// An encounter's enemies by the names battle shows (each enemy's EnemyDisplayName), from the
// encounter's row: its Enemies map holds a row handle per enemy in the enemy table. Once per row.
std::string encounter_names(Obj a) {
    static std::map<std::string, std::string> cache;
    const auto handle = engine::struct_prop(a, "SelectedEncounter");
    const std::string row = engine::name_field(handle, "RowName").value_or("None");
    if (row == "None") return {};
    if (auto it = cache.find(row); it != cache.end()) return it->second;
    std::vector<std::string> names;
    for (const auto& enemy : engine::struct_map_values(engine::data_table_row(handle), "Enemies")) {
        names.push_back(engine::text_field(engine::data_table_row(enemy), "EnemyDisplayName").value_or(""));
    }
    const std::string label = core::enemy_group(names);
    cache[row] = label;
    if (!label.empty()) log_name(row, label, std::format("{} enemies", names.size()));
    else log::write("nav", std::format("name: encounter {} gave no enemy names ({} entries); using the row name", row, names.size()));
    return label;
}

std::string label_for(Obj a, int cat) {
    core::MessageBuilder mb;
    switch (cat) {
        case kExits: {
            const std::string area = engine::text_prop(a, "DestinationAreaName").value_or("");
            mb.add(area.empty() ? std::string(strings::exit_unnamed) : strings::exit_to(area));
            break;
        }
        case kEnemies: {
            const auto row = engine::name_field(engine::struct_prop(a, "SelectedEncounter"), "RowName");
            const std::string shown = encounter_names(a);
            mb.add(!shown.empty() ? shown : row && *row != "None" ? core::readable_name(*row) : actor_name(a));
            mb.add_if(engine::bool_prop(a, "Boss_").value_or(false), strings::boss);
            break;
        }
        case kObjects: {
            if (engine::is_a(a, "BP_Holds_C")) {
                mb.add(strings::climbing_wall);
                break;
            }
            if (engine::is_a(a, "BP_jRPG_SavePointDialog_C")) {
                mb.add(strings::expedition_flag);
                break;
            }
            if (engine::is_a(a, "BP_DamageableLevelElement_Parent_C")) {
                mb.add(engine::class_name(a).find("VersosDraft") != std::string::npos ? strings::candy_jar : strings::painted_boulder);
                break;
            }
            mb.add(actor_name(a));
            const std::string prompt = engine::text_prop(a, "PromptText").value_or("");
            mb.add(prompt);
            mb.add_if(!engine::bool_prop(a, "InteractionEnabled").value_or(true), strings::unavailable);
            break;
        }
        case kPeople: {
            std::string shown = dialogue_name(a);
            if (shown.empty() && engine::is_a(a, "BP_Pawn_AICompanion_C")) shown = companion_name(a);
            mb.add(!shown.empty() ? shown : actor_name(a));
            break;
        }
        default:
            mb.add(actor_name(a));
            break;
    }
    return mb.build();
}

// Actors placed in the current world: their outer is a level owned by it.
bool in_world(Obj actor, Obj world) {
    return engine::obj_prop(engine::outer(actor), "OwningWorld") == world;
}

// ---- Census (discovery) ----

engine::Ref g_census_world;
Vec3 g_census_pos;

struct ScanCtxAll {
    Obj world;
    bool census;
    std::vector<Obj> found;
};

struct CensusCtx {
    Obj world;
    Vec3 pos;
    std::map<std::string, std::pair<int, Obj>> classes;  // class -> count, a sample
};

// Every actor in the world, from the engine's actor list (GetAllActorsOfClass). Only if that call
// fails (untested in game so far) does it fall back to walking the whole object array, keeping
// only what's asked for: Blueprint actors for the census, actors with a scanner category otherwise.
std::vector<Obj> world_actors(const Player& p, Obj world, bool for_census) {
    auto actors = engine::actors_of_class(p.pawn, "Actor");
    if (!actors.empty()) return actors;
    static bool warned = false;
    if (!warned) {
        warned = true;
        log::warn("nav: the engine's actor list gave nothing; walking the object array instead");
    }
    ScanCtxAll ctx{world, for_census, {}};
    engine::for_each_object(
        [](Obj o, void* vctx) {
            auto& c = *static_cast<ScanCtxAll*>(vctx);
            if (c.census ? !engine::class_name(o).ends_with("_C") || !engine::is_a(o, "Actor") : category_of(o) < 0) return true;
            if (engine::name(o).starts_with("Default__")) return true;
            if (in_world(o, c.world)) c.found.push_back(o);
            return true;
        },
        &ctx);
    return ctx.found;
}

void census(const Player& p, Obj world, const std::vector<Obj>& actors) {
    CensusCtx ctx{world, p.pos, {}};
    for (Obj o : actors) {
        const std::string cls = engine::class_name(o);
        if (!cls.ends_with("_C")) continue;
        const auto pos = location_of(o);
        if (!pos || flat_distance(ctx.pos, *pos) > 6000) continue;
        auto& e = ctx.classes[cls];
        if (e.first++ == 0) e.second = o;
    }
    log::write("census", std::format("{} Blueprint actor classes within 60 m in {}; player at {:.0f} {:.0f} {:.0f}",
                                     ctx.classes.size(), engine::name(world), p.pos.x, p.pos.y, p.pos.z));
    for (const auto& [cls, e] : ctx.classes) {
        std::string texts;
        for (const auto& [n, t] : engine::text_props(e.second)) {
            if (!t.empty()) texts += std::format(" {}=\"{}\"", n, t.substr(0, 60));
        }
        log::write("census", std::format("  {} x{} category {} e.g. {}{}", cls, e.first, category_of(e.second),
                                         engine::name(e.second), texts));
    }
}

// ---- Scanner ----

struct Item {
    engine::Ref ref;
    int category = 0;
    std::string name;
    double distance = 0;
    int mark = -1;  // a mark: its index in g_marks
};

int g_category = kEverything;
std::vector<Item> g_items;
engine::Ref g_selected;
int g_selected_mark = -1;  // a mark is selected (g_selected is then empty)

// ---- Marks ----

core::Marks g_marks;
std::filesystem::path g_marks_path;

std::string level_name() {
    Obj w = current_world();
    return w ? engine::name(w) : std::string();
}

bool save_marks() {
    std::ofstream out{g_marks_path, std::ios::binary | std::ios::trunc};
    out << g_marks.text();
    if (!out) {
        log::error("marks: could not write {}", g_marks_path.string());
        speech::speak(strings::marks_unsaved, speech::Kind::Answer);
        return false;
    }
    return true;
}

Vec3 mark_pos(const core::Mark& m) { return {m.x, m.y, m.z}; }
std::string g_selected_name;
int g_selected_category = -1;

constexpr double kScanRange = 15000;  // 150 m
constexpr size_t kMaxItems = 50;

void scan(const Player& p) {
    if (g_category == kMarks) {
        g_items.clear();
        for (size_t i : g_marks.in_level(level_name())) {
            const auto& mk = g_marks.all()[i];
            g_items.push_back({{}, kMarks, mk.name, flat_distance(p.pos, mark_pos(mk)), static_cast<int>(i)});
        }
        std::sort(g_items.begin(), g_items.end(), [](const Item& a, const Item& b) { return a.distance < b.distance; });
        return;
    }
    Obj world = current_world();
    // Once per level, and again whenever the player has moved 40 m from the last census.
    if (engine::ref(world) != g_census_world || flat_distance(p.pos, g_census_pos) > 4000) {
        g_census_world = engine::ref(world);
        g_census_pos = p.pos;
        census(p, world, world_actors(p, world, true));
    }
    const std::vector<Obj> actors = world_actors(p, world, false);
    g_items.clear();
    for (Obj a : actors) {
        const int cat = category_of(a);
        if (cat < 0) continue;
        if (g_category == kEverything ? cat == kTriggers || cat == kMarks : cat != g_category) continue;
        const auto tp = find_target_point(a, p.pos);
        if (!tp) continue;
        const double d = flat_distance(p.pos, tp->pos);
        if (d > kScanRange) continue;
        if (cat == kObjects && looted_chest(a)) continue;
        // Shot and crumbling: the game removes it some seconds later.
        if (cat == kObjects && engine::bool_prop(a, "IsDestroyed").value_or(false)) continue;
        if (cat == kObjects && engine::is_a(a, "BP_Holds_C") && !entry_hold(a)) continue;
        // A beaten group: the game keeps the actor where it stood, hidden and without collision
        // (OnEnemyBattleStateLoaded), and shows it again if it respawns at a rest.
        if (cat == kEnemies && engine::bool_prop(a, "bHidden").value_or(false)) continue;
        // Other hidden actors are kept: the intro's Maelle is flagged hidden yet is the one to walk to.
        // Logged once each, to learn which hidden ones are clutter.
        static std::set<std::string> logged_hidden;
        if (engine::bool_prop(a, "bHidden").value_or(false) && logged_hidden.insert(engine::name(a)).second) {
            log::write("nav", std::format("hidden but listed: {} [{}] at {:.0f} m", engine::name(a), engine::class_name(a), d / 100));
        }
        std::string label = label_for(a, cat);
        if (tp->end) label = core::MessageBuilder().add(label).add(tp->end == 1 ? strings::top_end : strings::bottom_end).build();
        g_items.push_back({engine::ref(a), cat, std::move(label), d});
    }
    std::sort(g_items.begin(), g_items.end(), [](const Item& a, const Item& b) { return a.distance < b.distance; });
    if (g_items.size() > kMaxItems) g_items.resize(kMaxItems);
}

int selected_index() {
    for (size_t i = 0; i < g_items.size(); ++i) {
        if (g_items[i].mark >= 0 ? g_items[i].mark == g_selected_mark : g_selected_mark < 0 && g_items[i].ref == g_selected) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

std::optional<Vec3> item_pos(const Player& p, const Item& it) {
    if (it.mark >= 0) {
        if (static_cast<size_t>(it.mark) >= g_marks.all().size()) return std::nullopt;
        return mark_pos(g_marks.all()[static_cast<size_t>(it.mark)]);
    }
    Obj a = engine::resolve(it.ref);
    const auto tp = a ? find_target_point(a, p.pos) : std::nullopt;
    return tp ? std::optional<Vec3>(tp->pos) : std::nullopt;
}

std::string describe_item(const Player& p, const Item& it) {
    const auto pos = item_pos(p, it);
    core::MessageBuilder mb;
    mb.add(it.name);
    if (pos) mb.add(offset_words(p, *pos));
    return mb.build();
}

void select(const Player& p, int index, bool with_category) {
    std::string text;
    if (with_category) text = strings::category(strings::categories[static_cast<size_t>(g_category)], g_items.size());
    if (index >= 0 && index < static_cast<int>(g_items.size())) {
        const Item& it = g_items[static_cast<size_t>(index)];
        g_selected = it.ref;
        g_selected_mark = it.mark;
        g_selected_name = it.name;
        g_selected_category = it.category;
        core::MessageBuilder mb;
        mb.add(text);
        mb.add(describe_item(p, it));
        mb.add(strings::position(index, static_cast<int>(g_items.size())));
        text = mb.build();
    }
    speech::speak(text, speech::Kind::Answer);
}

// ---- Objective ----
// Like The Last of Us Part II's navigation assistance: the objective the game shows (its main quest
// objective text), and the nearest live story trigger zone that isn't only a tutorial, selected
// as the target so guide me and autowalk go to it. Live: it hasn't fired, and its condition (quest state) holds. Not
// necessarily the objective's own place: optional conversations count too (the player is fine with
// that). Untested in the game: that the text is the one shown on screen, and what "live" catches.

std::optional<std::string> objective_text(const Player& p) {
    engine::Call c = engine::Call::on_class("BP_FL_MainQuestHelper_C", "GetMainQuestObjectiveText");
    if (!c) return std::nullopt;
    c.obj_arg("__WorldContext", p.pawn);
    if (!c.invoke()) return std::nullopt;
    auto t = c.text("Text");
    if (t && t->empty()) return std::nullopt;
    return t;
}

// The zone's action when walked into (its GameActionOnOverlap: an inline action, or a reference).
Obj overlap_action(Obj z) {
    const auto w = engine::struct_prop(z, "GameActionOnOverlap");
    if (Obj a = engine::obj_field(w, "GameActionInline")) return a;
    return engine::obj_field(w, "GameActionReference");
}

// Only shows a tutorial: a hint or a tutorial card. Not a place the story sends the player:
// Spring Meadows' climbing hint, at the foot of the wall, was the objective's nearest zone after
// the climb, and sent the player back down (2026-12-15). 7 of its 25 zones are these.
bool tutorial_zone(Obj z) {
    Obj a = overlap_action(z);
    return a && (engine::is_a(a, "BP_GameAction_Hint_C") || engine::is_a(a, "BP_GameAction_DisplayTutorialCard_C"));
}

bool zone_live(Obj z) {
    if (engine::bool_prop(z, "IsBehaviorDone").value_or(false)) return false;
    // Done in an earlier session: the save keeps it (the zone's BP_Interaction_SerializableComponent;
    // on load the zone turns its trigger off), but IsBehaviorDone starts false again. A reloaded
    // save made the climbing hint, already shown, look live (2026-12-15).
    if (Obj saved = engine::obj_prop(z, "BP_Interaction_SerializableComponent")) {
        engine::Call c(saved, "ReadState");
        if (c && c.invoke() && c.boolean("State").value_or(false)) return false;
    }
    Obj checker = engine::obj_prop(z, "BP_ConditionCheckerComponent");
    if (!checker) return true;
    // No condition set: always live. Otherwise the component keeps CurrentValue up to date.
    if (!engine::obj_field(engine::struct_prop(checker, "ConditionChecker"), "ConditionChecker")) return true;
    return engine::bool_prop(checker, "CurrentValue").value_or(false);
}

// Turns the camera to one of the level's 8 compass points (as the game's compass shows them) and
// says which (only the point, "northeast"): the nearest (step 0), or the next one to the left (-1) or right (+1). The stick then
// moves along that point and its neighbours until the camera turns again. The pitch is kept.
void snap_camera(const Player& p, int step) {
    const auto rot = engine::struct_prop(p.controller, "ControlRotation");
    const double pitch = engine::number_field(rot, "Pitch").value_or(0);
    const double camera = engine::number_field(rot, "Yaw").value_or(p.yaw);
    const double north = route::north_yaw();
    const int k = core::snap_point(camera - north, step);
    const double yaw = north + k * 45.0;
    engine::Call c(p.controller, "SetControlRotation");
    if (!c || !c.rot_arg("NewRotation", pitch, yaw, 0).invoke()) {
        log::error("nav: SetControlRotation failed");
        return;
    }
    route::camera_turned_by_mod();
    log::write("nav", std::format("snap camera: yaw {:.0f} -> {:.0f} (north {:.0f})", camera, yaw, north));
    speech::speak(strings::compass_points[static_cast<size_t>(((k % 8) + 8) % 8)], speech::Kind::Answer);  // just the point: the player asked for it
}

// ---- Mark commands ----

// The selected mark, if one is selected and it's in this level.
std::optional<size_t> selected_mark() {
    if (g_selected_mark < 0 || static_cast<size_t>(g_selected_mark) >= g_marks.all().size()) return std::nullopt;
    if (g_marks.all()[static_cast<size_t>(g_selected_mark)].level != level_name()) return std::nullopt;
    return static_cast<size_t>(g_selected_mark);
}

void drop_mark(const Player& p) {
    const auto b = route::body();
    core::Mark mk;
    mk.level = level_name();
    const Vec3 at = b ? b->feet : p.pos;
    mk.x = at.x;
    mk.y = at.y;
    mk.z = at.z;
    mk.yaw = engine::number_field(engine::struct_prop(p.controller, "ControlRotation"), "Yaw").value_or(p.yaw);
    // Where and which way are taken now: the name is typed after.
    prompt::open(std::string(strings::mark_prompt), "", [mk](std::optional<std::string> name) mutable {
        if (!name) {
            speech::speak(strings::cancelled, speech::Kind::Answer);
            return;
        }
        mk.name = *name;
        const size_t i = g_marks.add(mk);
        const auto& m = g_marks.all()[i];
        log::write("marks", std::format("added \"{}\" in {} at {:.0f} {:.0f} {:.0f}, yaw {:.0f}", m.name, m.level, m.x, m.y, m.z, m.yaw));
        if (save_marks()) speech::speak(strings::marked(m.name), speech::Kind::Answer);
    });
}

void rename_mark() {
    const auto i = selected_mark();
    if (!i) {
        speech::speak(strings::no_mark_selected, speech::Kind::Answer);
        return;
    }
    const std::string old = g_marks.all()[*i].name;
    const size_t index = *i;
    prompt::open(strings::rename_prompt(old), old, [index, old](std::optional<std::string> name) {
        // The list can't change while the prompt is up (it takes every input), but check anyway.
        if (!name || index >= g_marks.all().size() || g_marks.all()[index].name != old) {
            speech::speak(strings::cancelled, speech::Kind::Answer);
            return;
        }
        g_marks.rename(index, *name);
        const std::string now = g_marks.all()[index].name;
        if (g_selected_mark == static_cast<int>(index)) g_selected_name = now;
        log::write("marks", std::format("renamed \"{}\" to \"{}\"", old, now));
        if (save_marks()) speech::speak(strings::renamed(now), speech::Kind::Answer);
    });
}

// Deleting asks for a second press within 2 s.
int g_delete_armed = -1;
uint64_t g_delete_at = 0;

void delete_mark() {
    const auto i = selected_mark();
    if (!i) {
        speech::speak(strings::no_mark_selected, speech::Kind::Answer);
        return;
    }
    const uint64_t now = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
    const std::string name = g_marks.all()[*i].name;
    if (g_delete_armed != static_cast<int>(*i) || now - g_delete_at > 2000) {
        g_delete_armed = static_cast<int>(*i);
        g_delete_at = now;
        speech::speak(strings::delete_again(name), speech::Kind::Answer);
        return;
    }
    g_delete_armed = -1;
    if (route::active()) route::stop();
    g_marks.remove(*i);
    g_selected_mark = -1;
    g_selected = {};
    g_items.clear();
    log::write("marks", std::format("deleted \"{}\"", name));
    if (save_marks()) speech::speak(strings::mark_deleted(name), speech::Kind::Answer);
}

void objective(const Player& p) {
    const auto text = objective_text(p);
    Obj best;
    Vec3 best_pos;
    double best_d = 1e18;
    int total = 0, live = 0;
    std::vector<std::string> logged;
    for (Obj z : engine::actors_of_class(p.pawn, "BP_GameActionTriggerZone_C")) {
        ++total;
        if (tutorial_zone(z) || !zone_live(z)) continue;
        ++live;
        const auto tp = find_target_point(z, p.pos);
        if (!tp) continue;
        const double d = std::hypot(flat_distance(p.pos, tp->pos), tp->pos.z - p.pos.z);
        if (logged.size() < 12) logged.push_back(std::format("  {} [{}] {:.0f} m", engine::name(z), engine::class_name(z), d / 100));
        if (d < best_d) {
            best_d = d;
            best = z;
            best_pos = tp->pos;
        }
    }
    log::write("nav", std::format("objective: {}; {} of {} story zones live", text ? "\"" + *text + "\"" : "unreadable", live, total));
    for (const auto& l : logged) log::write("nav", l);
    core::MessageBuilder mb;
    mb.add(text ? *text : std::string(strings::objective_unknown));
    if (best) {
        g_selected = engine::ref(best);
        g_selected_mark = -1;
        g_selected_name = std::string(strings::objective_target);
        g_selected_category = kTriggers;
        mb.add(strings::objective_place(offset_words(p, best_pos)));
    } else {
        mb.add(strings::objective_no_place);
    }
    speech::speak(mb.build(), speech::Kind::Answer);
}

}  // namespace

namespace nav {

void on_command(Command c) {
    const auto p = player();
    if (!p) {
        speech::speak(strings::not_in_world, speech::Kind::Answer);
        return;
    }
    switch (c) {
        case Command::NextItem:
        case Command::PreviousItem: {
            scan(*p);
            if (g_items.empty()) {
                select(*p, -1, true);
                break;
            }
            int i = selected_index();
            const int n = static_cast<int>(g_items.size());
            if (i < 0) i = c == Command::NextItem ? 0 : n - 1;
            else i = (i + (c == Command::NextItem ? 1 : n - 1)) % n;
            select(*p, i, false);
            break;
        }
        case Command::NextCategory:
        case Command::PreviousCategory:
            g_category = (g_category + (c == Command::NextCategory ? 1 : kCategoryCount - 1)) % kCategoryCount;
            scan(*p);
            select(*p, g_items.empty() ? -1 : 0, true);
            break;
        case Command::WhereIsItem: {
            if (const auto mi = selected_mark()) {
                const auto& mk = g_marks.all()[*mi];
                speech::speak(core::MessageBuilder().add(mk.name).add(offset_words(*p, mark_pos(mk))).build(), speech::Kind::Answer);
                break;
            }
            Obj a = engine::resolve(g_selected);
            const auto tp = a ? find_target_point(a, p->pos) : std::nullopt;
            const auto pos = tp ? std::optional<Vec3>(tp->pos) : std::nullopt;
            if (!pos) {
                speech::speak(g_selected.p ? strings::target_gone : strings::nothing_selected, speech::Kind::Answer);
                break;
            }
            log::write("nav", std::format("where: player {:.0f} {:.0f} {:.0f}, target {} at {:.0f} {:.0f} {:.0f}, camera yaw {:.0f}",
                                          p->pos.x, p->pos.y, p->pos.z, engine::name(a), pos->x, pos->y, pos->z, p->yaw));
            core::MessageBuilder mb;
            mb.add(g_selected_name);
            mb.add(offset_words(*p, *pos));
            speech::speak(mb.build(), speech::Kind::Answer);
            break;
        }
        case Command::Guide:
        case Command::AutoWalk: {
            const bool walk = c == Command::AutoWalk;
            if (route::active() && route::walking() == walk) {
                route::stop(strings::stopped, speech::Kind::Answer);
                break;
            }
            if (const auto mi = selected_mark()) {
                const auto& mk = g_marks.all()[*mi];
                route::start_point(mark_pos(mk), mk.name, walk, mk.yaw);
                break;
            }
            Obj target = engine::resolve(g_selected);
            if (!target) speech::speak(g_selected.p ? strings::target_gone : strings::nothing_selected, speech::Kind::Answer);
            else route::start(g_selected, g_selected_name, walk);
            break;
        }
        case Command::LedgeGuard:
            route::toggle_ledge_guard();
            break;
        case Command::Objective:
            objective(*p);
            break;
        case Command::SnapCamera:
            snap_camera(*p, 0);
            break;
        case Command::SnapCameraLeft:
            snap_camera(*p, -1);
            break;
        case Command::SnapCameraRight:
            snap_camera(*p, 1);
            break;
        case Command::DropMark:
            drop_mark(*p);
            break;
        case Command::RenameMark:
            rename_mark();
            break;
        case Command::DeleteMark:
            delete_mark();
            break;
        case Command::Facing:
            speech::speak(strings::facing(strings::compass_points[static_cast<size_t>(core::compass_sector(p->yaw - route::north_yaw()))]), speech::Kind::Answer);
            break;
        default:
            break;
    }
}

void on_screen_activated(Obj screen) {
    // Pop-ups that leave the player walking.
    for (const char* cls : {"WBP_HUD_LevelNameAnnounce_C", "WBP_ExplorationPrompt_C", "WBP_TutorialHint_C", "WBP_Loot_Base_C"}) {
        if (engine::is_a(screen, cls)) return;
    }
    route::on_screen_activated(screen, true);
}

void frame() { route::frame(); }

void set_marks_path(const std::filesystem::path& path) {
    g_marks_path = path;
    std::ifstream in{path, std::ios::binary};
    if (!in) {
        log::info("marks: no marks file yet ({})", path.string());
        return;
    }
    std::stringstream ss;
    ss << in.rdbuf();
    int bad = 0;
    g_marks = core::Marks::parse(ss.str(), &bad);
    log::info("marks: {} read from {}{}", g_marks.all().size(), path.string(), bad ? std::format(", {} lines skipped", bad) : "");
}

// Things explore mode pings: the scanner's people, objects and exits. Not companions walking with
// the player (they'd ping all the time), not the ways up and down (explore pings those from the
// route's traversal points), not climbing holds.
const std::vector<const char*>& pingable_classes() {
    static const std::vector<const char*> k{"BP_jRPG_InteractionObject_Base_C", "BP_InteractionObjectBase_C", "BP_jRPG_NPC_Base_C",
                                            "BP_Character_Camp_Maelle_C", "BP_jRPG_MapTeleportPoint_C", "BP_jRPG_SavePointDialog_C"};
    return k;
}

std::optional<Pingable> pingable(Obj a, const engine::Vec3& from, bool interactable) {
    int cat = category_of(a);
    // Usable through the game's interaction interface, but of a class the scanner doesn't know: a
    // thing to use. Logged once per class, so the scanner can learn it.
    if (cat < 0 && interactable && !engine::is_a(a, "Pawn")) {
        static std::set<std::string> logged;
        if (logged.insert(engine::class_name(a)).second) {
            log::write("explore", std::format("uncategorised interactable: {} [{}]", engine::name(a), engine::class_name(a)));
        }
        cat = kObjects;
    }
    if (cat != kPeople && cat != kObjects && cat != kExits) return std::nullopt;
    if (engine::bool_prop(a, "bHidden").value_or(false)) return std::nullopt;  // parity: not seen
    const std::string cls = engine::class_name(a);
    if (cat == kObjects) {
        if (engine::is_a(a, "BP_Holds_C")) return std::nullopt;
        for (const char* part : {"ShortJumper", "Ladder", "Climb", "Rope", "Grapple"}) {
            if (cls.find(part) != std::string::npos) return std::nullopt;
        }
        if (looted_chest(a)) return std::nullopt;
    }
    const auto tp = find_target_point(a, from);
    if (!tp) return std::nullopt;
    // Loot: chests. The level dumps (Lumière, Spring Meadows, Goblu) place no other pickup class;
    // the glowing items on the ground are chests too (BP_Chest_Regular). To revisit if a census shows more.
    // Smashable props (BP_EnviroDestructible_*, BP_Parent_BreakableLamp) carry the interaction
    // interface too; they stand in clusters round chests and drowned them out (2026-12-15).
    const bool breakable = cls.find("Destructible") != std::string::npos || cls.find("Breakable") != std::string::npos;
    const PingKind kind = breakable ? PingKind::Breakable
                          : cat == kPeople ? PingKind::Person
                          : cat == kExits ? PingKind::Exit
                          : cls.find("Chest") != std::string::npos ? PingKind::Loot
                                                                   : PingKind::Thing;
    return Pingable{kind, tp->pos, label_for(a, cat)};
}

std::optional<engine::Vec3> target_point(Obj actor, const engine::Vec3& from) {
    const auto tp = find_target_point(actor, from);
    return tp ? std::optional<engine::Vec3>(tp->pos) : std::nullopt;
}

// A world free-aim target as a sighted player would call it: an enemy group or a talking character
// by the game's own name (the Jar, the Portier), anything else by what it is ("barrel", "lamp").
std::string aim_target_name(Obj a) {
    const int cat = category_of(a);
    if (cat == kEnemies) return label_for(a, kEnemies);
    if (std::string shown = dialogue_name(a); !shown.empty()) return shown;
    return core::world_target_word(engine::class_name(a));
}

}  // namespace nav

}  // namespace e33::ui
