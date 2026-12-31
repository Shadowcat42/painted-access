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
#include <tuple>
#include <unordered_map>
#include <vector>

#include "core/aim.h"
#include "core/marks.h"
#include "core/message.h"
#include "core/nav_math.h"
#include "core/strings.h"
#include "core/travel.h"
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

}  // namespace

namespace nav {
// The game's rope (IsInteractionAvailable): once activated, usable from either end; still rolled up, usable only from an
// end it can be activated from. CanBeActivatedFrom* isn't "usable from": Lumière's cliff rope has both off (it's let down
// by the story) and the mod left it out, so routes never went down it (2026-12-11).
RopeState rope_state(Obj a) {
    engine::Call c(engine::obj_prop(a, "BP_GPE_InternalActivationComponent"), "IsActivated");
    const bool down = c && c.invoke() && c.boolean().value_or(false);
    return {down, down || engine::bool_prop(a, "CanBeActivatedFromTop").value_or(false), down || engine::bool_prop(a, "CanBeActivatedFromBottom").value_or(false)};
}
}  // namespace nav

namespace {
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
            // Rolled up at the top, there's nothing at the bottom yet: guide led to the ground under it, and Square did
            // nothing there (Stone Wave Cliffs, 2026-12-28).
            if (engine::is_a(a, "BP_GPE_Rope_C")) {
                const auto r = nav::rope_state(a);
                if (r.from_top != r.from_bottom) return r.from_top ? TargetPoint{*t, 1} : TargetPoint{*b, 2};
            }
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
    if (const auto v = nav::talk_spot(a)) return TargetPoint{*v, 0};
    if (Obj prompt = engine::obj_prop(a, "InteractionPromptLocation")) {
        if (auto v = component_location(prompt)) return TargetPoint{*v, 0};
    }
    // A story trigger zone: the middle of the box that's walked into.
    if (Obj box = engine::obj_prop(a, "TriggerBox")) {
        if (auto v = component_location(box)) return TargetPoint{*v, 0};
    }
    // A level exit or entrance: the middle of the box that's walked into, at the box's foot. On the
    // world map the box is up to 4 m to one side of the actor and stands on its height (the
    // Blueprint's TeleportBox offset, times the actor's scale of about 8-15).
    if (Obj box = engine::obj_prop(a, "TeleportBox")) {
        engine::Call e(box, "GetScaledBoxExtent");
        const auto v = component_location(box);
        if (v && e && e.invoke()) {
            if (const auto half = e.vec()) return TargetPoint{{v->x, v->y, v->z - half->z}, 0};
        }
    }
    // The race's finish: the box the runner passes through.
    if (race::is_finish(a)) {
        if (auto v = component_location(engine::obj_prop(a, "FinishLine"))) return TargetPoint{*v, 0};
    }
    // A world map bridge: where it's switched on, not its model's origin.
    if (engine::is_a(a, "BP_GPE_InteractibleBridge_C")) {
        if (auto v = component_location(engine::obj_prop(a, "InteractionTriggerSphere"))) return TargetPoint{*v, 0};
    }
    if (auto v = location_of(a)) return TargetPoint{*v, 0};
    return std::nullopt;
}

}  // namespace

namespace nav {
std::optional<Vec3> talk_spot(Obj a) {
    if (!a || !engine::is_a(a, "BP_jRPG_NPC_Base_C")) return std::nullopt;
    const auto body = location_of(a);
    const auto at = component_location(engine::obj_prop(a, "InteractionRange"));
    if (!body || !at || std::fabs(at->z - body->z) < 300) return std::nullopt;
    return at;
}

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
    // smaller extent, so a turned box still holds the cylinder. Level exits and entrances: their
    // TeleportBox, the same way. The race's finish: its FinishLine.
    for (const char* box : {"TriggerBox", "TeleportBox", "FinishLine"}) {
        Obj b = engine::obj_prop(a, box);
        if (!b) continue;
        engine::Call c(b, "GetScaledBoxExtent");
        const auto loc = component_location(b);
        if (c && c.invoke() && loc) {
            if (const auto e = c.vec(); e && e->x > 25 && e->y > 25) return TargetShape{*loc, std::min(e->x, e->y), e->z};
        }
    }
    // A world map bridge: used from anywhere in its sphere.
    if (engine::is_a(a, "BP_GPE_InteractibleBridge_C")) {
        if (auto t = sphere(engine::obj_prop(a, "InteractionTriggerSphere"), 0.7)) return t;
    }
    // A grapple point: usable anywhere in its interaction range (its link uses 0.8 of the radius).
    if (engine::is_a(a, "BP_GrapplePoint_C")) {
        if (auto t = sphere(engine::obj_prop(a, "InteractionRange"), 0.8)) return t;
    }
    if (doors::is_door(a)) return doors::shape(a);
    // A paint cage is a solid sphere round its chest: arriving is standing at its edge.
    if (engine::is_a(a, "BP_PaintCage_C")) {
        engine::Call b = engine::Call::on_class("KismetSystemLibrary", "GetComponentBounds");
        Obj ball = engine::obj_prop(a, "SM_HalfSphere");
        if (b && ball && b.obj_arg("Component", ball).invoke()) {
            const auto at = b.vec("Origin"), e = b.vec("BoxExtent");
            if (at && e && e->x > 25) return TargetShape{*at, e->x + 100, e->z};
        }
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
                                 route::compass_mode() || world_map::open() ? std::optional<double>(route::north_yaw()) : std::nullopt);
}

// ---- Categories ----

// Marks aren't actors: the player's own spots (explore mode), listed from the marks file.
enum Category { kEverything = 0, kPeople, kObjects, kExits, kEnemies, kTriggers, kFlags, kMarks, kHidden, kCategoryCount };
static_assert(kCategoryCount == strings::categories.size());

// Class name -> category, or -1. By name, not address: classes unload, and another can be made at
// a freed one's address.
std::unordered_map<std::string, int> g_class_category;

// The rock crystals the Hexga in Stone Wave Cliffs asks for: shot or struck, one leaves its loot behind. The game makes them
// from its crates and barrels, but they stand alone, glow, and are what a quest is after. Of the 35 levels copied so far, only that one has them.
bool rock_crystal(Obj a) { return engine::is_a(a, "BP_EnviroDestructible_Crystal_A_C"); }

// A talking character: people, unless its conversation is one of the things in strings::talk_spots. One class can be both,
// so each is looked at by itself. Only ever kept in g_class_category: category_of gives the answer.
constexpr int kTalker = -2;

// The entry for a spot with nobody set up there, by the conversation it starts; null for anyone else.
const strings::TalkSpot* spot_of(Obj a) {
    if (!engine::is_a(a, "BP_jRPG_NPC_Dialog_C")) return nullptr;
    Obj talk = engine::class_prop(a, "DialogueToPlay");
    if (!talk) return nullptr;
    const std::string conversation = engine::name(talk);
    const auto it = std::find_if(std::begin(strings::talk_spots), std::end(strings::talk_spots), [&](const auto& s) { return s.conversation == conversation; });
    return it == std::end(strings::talk_spots) ? nullptr : it;
}

int talker_category(Obj a) {
    const auto* s = spot_of(a);
    return s && s->thing ? kObjects : kPeople;
}

int category_of(Obj o) {
    const std::string cls = engine::class_name(o);
    if (auto it = g_class_category.find(cls); it != g_class_category.end()) return it->second == kTalker ? talker_category(o) : it->second;
    int cat = -1;
    if (engine::is_a(o, "BP_jRPG_Enemy_World_Base_Seamless_C")) cat = kEnemies;
    // Lumière's mime is a dialogue NPC (BP_JrpgNPCDialog_Mime_LumiereAct1, parent BP_jRPG_NPC_Dialog)
    // that starts a fight when spoken to. Mimes elsewhere are BP_EnemyWorld_Mime, an enemy already.
    else if (cls.find("Mime") != std::string::npos && engine::is_a(o, "BP_jRPG_NPC_Base_C")) cat = kEnemies;
    // Things that use the talking characters' class: the camp's fire and gramophone.
    else if (engine::is_a(o, "BP_jRPG_NPC_CampFire_C") || engine::is_a(o, "BP_GPE_Manor_Gramophone_C")) cat = kObjects;
    // Story trigger zones: invisible, so not objects; their own category, left out of Everything.
    else if (engine::is_a(o, "BP_GameActionTriggerZone_C")) cat = kTriggers;
    else if (engine::is_a(o, "BP_jRPG_NPC_Dialog_C")) cat = kTalker;
    else if (engine::is_a(o, "BP_jRPG_NPC_Base_C") || engine::is_a(o, "BP_Pawn_AICompanion_C") ||
             engine::is_a(o, "BP_Character_Camp_Maelle_C")) cat = kPeople;  // AI companions walk with or lead the player
    else if (engine::is_a(o, "BP_jRPG_MapTeleportPoint_C")) cat = kExits;
    // Expedition flags (rest points): a plain Actor with the interaction interface, so none of the
    // object base classes catch it (BP_jRPG_SavePointDialog's parent is Actor; read with assetdump).
    else if (engine::is_a(o, "BP_jRPG_SavePointDialog_C")) cat = kObjects;
    // Boulders that plug a passage until Paint Break shoots them (a plain Actor, so nothing above
    // catches it). Unlisted, the chest behind one sounded like a route failure (2026-12-19).
    else if (engine::is_a(o, "BP_DamageableLevelElement_Parent_C")) cat = kObjects;
    // The world map's bridges: a plain Actor with the interaction interface.
    else if (engine::is_a(o, "BP_GPE_InteractibleBridge_C")) cat = kObjects;
    // Elevators, balloons and locomotives to ride: plain Actors too.
    else if (engine::is_a(o, "BP_GPE_InteractibleMovingPlatform_C")) cat = kObjects;
    else if (race::is_finish(o)) cat = kObjects;
    // Where a Pétank has to be driven to: a plain Actor too.
    else if (petank::is_base(o)) cat = kObjects;
    // Paint cages: a plain Actor, so nothing above catches it. Their locks are interaction objects.
    else if (engine::is_a(o, "BP_PaintCage_C")) cat = kObjects;
    else if (rock_crystal(o)) cat = kObjects;
    // Doors and gates that a switch or the story opens: plain Actors too.
    else if (doors::is_door(o)) cat = kObjects;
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
    return cat == kTalker ? talker_category(o) : cat;
}

// Smashable props (BP_EnviroDestructible_*, BP_Parent_BreakableLamp) carry the interaction interface
// too; they stand in clusters round chests and would drown the rest.
bool breakable(Obj a) {
    if (rock_crystal(a)) return false;
    const std::string cls = engine::class_name(a);
    return cls.find("Destructible") != std::string::npos || cls.find("Breakable") != std::string::npos;
}

// Whether the game offers to talk to them: its own rule, which its prompt goes by. In Gestral Village 21 of the
// 104 gestrals have no conversation at all, and guiding to one ended in silence (2026-12-25). Someone who is
// being talked to has something to say.
bool talks(Obj a) {
    if (!engine::is_a(a, "BP_jRPG_NPC_Dialog_C") || engine::bool_prop(a, "IsInDialog").value_or(false)) return true;
    engine::Call c(a, "IsInteractionAvailable");
    return !c || !c.invoke() || c.boolean("Available").value_or(true);
}

// ---- Paint cages ----
// BP_PaintCage: solid round its chest until NumberOfRequiredActivations of its locks
// (BP_FreeAimTarget_Button) are shot. Each one strips a layer, so how many are left can be seen.
int cage_locks_left(Obj cage) {
    return engine::int_prop(cage, "NumberOfRequiredActivations").value_or(0) - engine::int_prop(cage, "ActivationCount").value_or(0);
}

// An actor the game lets the player interact with (it has the interaction interface), of a class
// nothing above knows: an object from now on, for the scanner and the explore sounds alike. Logged
// once per class, so it can be given a proper name.
void learn_usable(Obj a) {
    if (category_of(a) >= 0 || engine::is_a(a, "Pawn") || breakable(a)) return;
    // The swimming manta rays name the interface but have no answer to being used: scenery.
    if (!engine::Call(a, "OnInteractionRequested")) return;
    log::write("nav", std::format("new usable thing: {} [{}]", engine::name(a), engine::class_name(a)));
    g_class_category[engine::class_name(a)] = kObjects;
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

// A crystal with nothing left in it: broken and crumbling, or standing again after a reload with its loot already taken (seen
// 2026-12-28). The loot is a chest it leaves behind, whose "interacted" flag is kept under the crystal's ChestID.
bool spent_crystal(Obj a) {
    if (!rock_crystal(a)) return false;
    if (engine::bool_prop(a, "IsDestroyed").value_or(false)) return true;
    const auto id = engine::name_prop(a, "ChestID");
    if (!id || !engine::name_bool_map_find(engine::obj_prop(current_world(), "OwningGameInstance"), "InteractedObjects", *id).value_or(false)) return false;
    static std::set<std::string> logged;
    if (logged.insert(engine::name(a)).second) log::write("nav", std::format("crystal already emptied, left out: {}", engine::name(a)));
    return true;
}

// A chest kept out of sight until a scene brings it in. The game doesn't mark these as hidden, nor in any other way: of all
// the scenes and scripts that name a chest, two move one (docs/navigation.md, "Chests kept out of the way"). Left out only
// while it's still at its waiting place, so it's there the moment the scene moves it.
bool waiting_chest(Obj a) {
    struct Waiting {
        std::string_view name;
        Vec3 at;
    };
    static const std::array<Waiting, 2> k{{
        {"BP_Chest_Regular_C_UAID_C87F5451AA5EAEE201_1880833981", {-9619, 6039, 100}},     // The Small Bourgeon: LS_BourgeonReward
        {"BP_Chest_Regular_C_UAID_C87F5451AA5E10E201_1741175969", {-29832, 3283, -2183}},  // Stone Wave Cliffs: IWS_SeaCliff_HexgaMoves
    }};
    const std::string name = engine::name(a);
    const auto it = std::find_if(k.begin(), k.end(), [&](const Waiting& w) { return w.name == name; });
    if (it == k.end()) return false;
    const auto at = location_of(a);
    if (!at || std::hypot(at->x - it->at.x, at->y - it->at.y, at->z - it->at.z) > 100) return false;
    static std::set<std::string> logged;
    if (logged.insert(name).second) log::write("nav", std::format("chest waiting for its scene, left out: {}", name));
    return true;
}

// ---- The game's own names for people and enemies ----
// The same for one placed actor in every session; empty for one the game makes as it runs.
std::string hidden_id(Obj a) { return a ? core::lasting_id(engine::name(a), engine::name(engine::outer(engine::outer(a)))) : std::string(); }

// Logged once each, so a wrong or missing name can be traced to its source.
void log_name(const std::string& key, const std::string& name, std::string_view source) {
    static std::set<std::string> logged;
    if (logged.insert(key).second) log::write("nav", std::format("name: {} -> \"{}\" ({})", key, name, source));
}

// What the subtitles call a talking character: its dialogue data's CharacterName, the name the
// game's dialogue shows for it (BP_DialogueSystemComponent.GetCurrentSpeakerName reads the same).
// But each line names its own speaker (StartRichDialogueLines), and many people have no character set, or a plain
// "Gestral" where the subtitles say "Gestral Gambler" (Gestral Village, 2026-12-25). So who speaks in the conversation
// counts too: the characters its script mentions, the party's left out (Gustave's data is called Noah).
const std::vector<std::string>& conversation_speakers(Obj a) {
    static std::map<std::string, std::vector<std::string>> cache;
    static const std::vector<std::string> none;
    Obj talk = engine::class_prop(a, "DialogueToPlay");
    if (!talk) return none;
    const std::string cls = engine::name(talk);
    if (auto it = cache.find(cls); it != cache.end()) return it->second;
    std::vector<std::string> names;
    std::string logged;
    for (Obj who : engine::script_objects(talk, "BP_DataAsset_DialogueCharacter_C")) {
        const std::string id = engine::name(who);
        logged += " " + id;
        bool party = false;
        for (const char* p : {"DA_0_WorldCharacter", "DA_Gustave", "DA_Noah_", "DA_Lune_", "DA_Maelle", "DA_Sciel", "DA_Verso"}) party = party || id.starts_with(p);
        const std::string name = engine::text_prop(who, "CharacterName").value_or("");
        if (!party && !name.empty() && std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
    }
    log::write("nav", std::format("speakers of {}:{}", cls, logged.empty() ? " none found" : logged));
    return cache[cls] = std::move(names);
}

// A spot with nobody standing there that strings::talk_spots doesn't have: goes by its class, not by who speaks
// (docs/navigation.md, "Names from the conversation"). Only the kinds made for one such thing: the plain one has no name of its own to go by, and
// is also put where somebody does stand (the Gestral Gambler).
bool unnamed_spot(Obj a) { return engine::is_a(a, "BP_NPC_Dialogue_Empty_C") && engine::class_name(a) != "BP_NPC_Dialogue_Empty_C"; }

std::string dialogue_name(Obj a) {
    if (const auto* s = spot_of(a)) {
        log_name(engine::name(a), std::string(s->name), "spot, by its conversation");
        return std::string(s->name);
    }
    if (unnamed_spot(a)) return {};
    Obj data = engine::obj_prop(a, "DialogueCharacter");
    const std::string own = data ? engine::text_prop(data, "CharacterName").value_or("") : std::string();
    const std::string name = core::talker_name(own, conversation_speakers(a));
    if (!name.empty()) log_name(engine::class_name(a) + " " + name, name, name != own ? "the conversation's speaker" : engine::name(data));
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

// ---- The world map's level entrances ----
// BP_jRPG_MapTeleportPoint_Interactible: smoke over a box that's walked into, then "Enter".

bool world_entrance(Obj a) { return engine::is_a(a, "BP_jRPG_MapTeleportPoint_Interactible_C"); }

std::string entrance_tag(Obj a) { return engine::name_field(engine::struct_prop(a, "MiniMapIdentifierTag"), "TagName").value_or("None"); }

// The map tags of the levels the game marks as the current objective: what the map screen marks its
// entrances by (WBP_LevelEntrancePOI, "Check Is Quest Objective"). Asked at most once a second.
const std::vector<std::string>& quest_tags(Obj pawn) {
    static std::vector<std::string> tags;
    static Clock::time_point at{};
    static engine::ArrayBuffer buffer;
    if (at != Clock::time_point{} && Clock::now() - at < std::chrono::seconds(1)) return tags;
    at = Clock::now();
    tags.clear();
    engine::Call c = engine::Call::on_class("BP_FL_MainQuestHelper_C", "GetCurrentQuestLevelIdentifiers");
    if (!c) return tags;
    c.obj_arg("__WorldContext", pawn).array_arg("LevelIdentifiers", buffer);
    if (!c.invoke()) return tags;
    buffer = c.array("LevelIdentifiers");
    for (const auto& t : c.struct_array("LevelIdentifiers")) {
        if (auto n = engine::name_field(t, "TagName"); n && *n != "None") tags.push_back(*n);
    }
    static std::string logged;
    std::string line;
    for (const auto& t : tags) line += " " + t;
    if (line != logged) {
        logged = line;
        log::write("nav", "objective's levels on the map:" + (line.empty() ? std::string(" none") : line));
    }
    return tags;
}

// Marked as the objective on the game's map.
bool entrance_marked(Obj a, Obj pawn) {
    const auto& tags = quest_tags(pawn);
    return std::find(tags.begin(), tags.end(), entrance_tag(a)) != tags.end();
}

std::string destination(Obj entrance) {
    return engine::name_field(engine::struct_prop(entrance, "LevelDestination"), "RowName").value_or("None");
}

std::string arrives_at(Obj entrance) {
    return engine::name_field(engine::struct_prop(entrance, "DestinationSpawnPointTag"), "TagName").value_or("None");
}

bool been_at(Obj entrance, Obj pawn);

// The entrances to the objective (core::objective_ends). Worked out at most once a second.
const std::vector<engine::Ref>& objective_entrances(Obj pawn) {
    static std::vector<engine::Ref> refs;
    static Clock::time_point at{};
    if (at != Clock::time_point{} && Clock::now() - at < std::chrono::seconds(1)) return refs;
    at = Clock::now();
    refs.clear();
    if (quest_tags(pawn).empty()) return refs;
    std::vector<engine::Ref> found;
    std::vector<core::EntranceEnd> ends;
    for (Obj a : engine::actors_of_class(pawn, "BP_jRPG_MapTeleportPoint_Interactible_C")) {
        core::EntranceEnd e{destination(a), arrives_at(a), entrance_marked(a, pawn)};
        e.been = e.marked && core::far_end(e.spawn) && been_at(a, pawn);
        found.push_back(engine::ref(a));
        ends.push_back(std::move(e));
    }
    std::string line;
    for (size_t i : core::objective_ends(ends)) {
        refs.push_back(found[i]);
        line += " " + ends[i].spawn;
    }
    static std::string logged;
    if (line != logged) {
        logged = line;
        log::write("nav", "objective's entrances:" + (line.empty() ? std::string(" none") : line));
    }
    return refs;
}

bool entrance_objective(Obj a, Obj pawn) {
    const auto& refs = objective_entrances(pawn);
    return std::find(refs.begin(), refs.end(), engine::ref(a)) != refs.end();
}

// Is the player in the box? (The game's own overlap, which its name display goes by.)
bool in_entrance(Obj a, Obj pawn) {
    engine::Call c(engine::obj_prop(a, "TeleportBox"), "IsOverlappingActor");
    return c && c.obj_arg("Other", pawn).invoke() && c.boolean().value_or(false);
}

// The level's name as the game shows it on arrival (GetLevelName: the level table's DisplayName).
// Once per level: each call leaks its text.
std::string entrance_level(Obj a) {
    static std::map<std::string, std::string> cache;
    const std::string row = engine::name_field(engine::struct_prop(a, "LevelDestination"), "RowName").value_or("None");
    if (auto it = cache.find(row); it != cache.end()) return it->second;
    std::string name;
    engine::Call c(a, "GetLevelName");
    if (c && c.invoke()) name = c.text("Name").value_or("");
    if (name.starts_with("<")) name.clear();  // "<Level Name>": not in the table
    log_name(row, name, "level entrance");
    return cache[row] = name;
}

// Would the game name this entrance to the player now? Its map does once the level has been
// visited or is the objective, except for four second exits (WBP_LevelEntrancePOI
// .SetTitleTextVisibility); and it names the one the player stands in. Four more second exits have
// no tag, so no icon to name: they go by the visit alone (the user's choice, 2026-12-24), or the way
// the player has just come out of would be "Unknown entrance".
bool entrance_named(Obj a, Obj pawn) {
    if (in_entrance(a, pawn)) return true;
    const std::string tag = entrance_tag(a);
    for (const char* t : {"OldLumiereExit", "MonocoStation2", "MonocoStation3", "ForgottenBattlefieldExit"}) {
        if (tag == std::string("UI.MinimapPOI.") + t) return false;
    }
    if (entrance_marked(a, pawn) || entrance_objective(a, pawn)) return true;
    engine::Call c(engine::obj_prop(current_world(), "OwningGameInstance"), "HasVisitedLevel");
    if (!c) return false;
    c.name_arg("LevelName", engine::struct_prop(a, "LevelDestination"), "RowName");
    return c.invoke() && c.boolean().value_or(false);
}

// 1 about the party's level, 2 well above it, 3 well below, 0 unknown (GetLevelDifficulty).
int entrance_difficulty(Obj a) {
    engine::Call c(a, "GetLevelDifficulty");
    return c && c.invoke() ? static_cast<int>(c.number("Difficulty").value_or(0)) : 0;
}

std::string entrance_label(Obj a, Obj pawn) {
    const std::string level = entrance_named(a, pawn) ? entrance_level(a) : std::string();
    if (level.empty()) return std::string(strings::entrance_unknown);
    return core::far_end(arrives_at(a)) ? strings::exit_of(level) : strings::entrance_to(level);
}

// What a sighted player sees of it besides the name: the map's objective mark and, near enough to
// see, the smoke's colour. (The game colours the smoke as the map loads; a party that has levelled
// up since may see the old colour until the next time.)
std::string entrance_notes(Obj a, Obj pawn, bool near) {
    core::MessageBuilder mb;
    mb.add_if(entrance_objective(a, pawn), strings::entrance_objective);
    if (near) {
        const int d = entrance_difficulty(a);
        mb.add_if(d == 2, strings::smoke_red);
        mb.add_if(d == 3, strings::smoke_blue);
    }
    return mb.build();
}

std::string person_name(Obj a) {
    std::string shown = dialogue_name(a);
    if (shown.empty() && engine::is_a(a, "BP_Pawn_AICompanion_C")) shown = companion_name(a);
    return !shown.empty() ? shown : actor_name(a);
}

std::string level_name();

core::NameNumbers g_numbers;  // for people who share a name
std::filesystem::path g_numbers_path;

// A level's exit. All of them are in the level's main part, so they're there to compare from the start.
std::string exit_label(Obj exit) {
    std::vector<core::LevelExit> all;
    size_t at = 0;
    for (Obj a : engine::actors_of_class(engine::player_pawn(), "BP_jRPG_MapTeleportPoint_C")) {
        if (world_entrance(a)) continue;
        if (a == exit) at = all.size();
        all.push_back({engine::name(a), arrives_at(a), engine::text_prop(a, "DestinationAreaName").value_or("")});
    }
    if (all.empty()) return std::string(strings::exit_unnamed);
    const std::string name = core::exit_names(all)[at];
    log_name(engine::name(exit), name, "exit to " + all[at].spawn);
    return name;
}

// `prompt`: with the words of the game's own prompt for it, when it has some.
std::string label_for(Obj a, int cat, bool prompt = true) {
    core::MessageBuilder mb;
    switch (cat) {
        case kExits: {
            if (world_entrance(a)) {
                mb.add(entrance_label(a, engine::player_pawn()));
                break;
            }
            mb.add(exit_label(a));
            break;
        }
        case kEnemies: {
            const auto row = engine::name_field(engine::struct_prop(a, "SelectedEncounter"), "RowName");
            const std::string shown = encounter_names(a);
            mb.add(!shown.empty() ? shown : row && *row != "None" ? core::readable_name(*row) : actor_name(a));
            mb.add_if(engine::bool_prop(a, "Boss_").value_or(false), strings::boss);
            if (petank::is(a)) mb.add(petank::colour(a));
            break;
        }
        case kObjects: {
            if (spot_of(a)) {
                mb.add(g_numbers.label(level_name(), hidden_id(a), person_name(a)));
                break;
            }
            if (engine::is_a(a, "BP_Holds_C")) {
                mb.add(strings::climbing_wall);
                break;
            }
            if (engine::is_a(a, "BP_GPE_InteractibleBridge_C")) {
                mb.add(strings::bridge);
                mb.add(engine::bool_prop(a, "IsBridgeEnabled").value_or(false) ? strings::bridge_on : strings::bridge_off);
                break;
            }
            if (engine::is_a(a, "BP_jRPG_SavePointDialog_C")) {
                mb.add(places::flag_label(a));
                break;
            }
            if (engine::is_a(a, "BP_GPE_InteractibleMovingPlatform_C")) {
                mb.add(route::ride_name(a));
                break;
            }
            if (doors::is_door(a) || doors::is_switch(a)) {
                mb.add(doors::is_switch(a) ? doors::switch_name(a) : doors::door_name(a));
                break;
            }
            if (race::is_finish(a)) {
                mb.add(strings::finish_line);
                break;
            }
            if (engine::is_a(a, "BP_PaintCage_C")) {
                mb.add(strings::paint_cage);
                break;
            }
            if (rock_crystal(a)) {
                mb.add(core::world_target_word(engine::class_name(a)));
                break;
            }
            if (petank::is_base(a)) {
                mb.add(strings::petank_base);
                mb.add(petank::base_lit(a) ? petank::colour(a) : strings::base_dark);
                break;
            }
            if (engine::is_a(a, "BP_FreeAimTarget_Button_C")) {
                mb.add(engine::class_name(a).find("VersosDraft") != std::string::npos ? strings::cage_balloon : strings::cage_lock);
                break;
            }
            if (engine::is_a(a, "BP_DamageableLevelElement_Parent_C")) {
                mb.add(engine::class_name(a).find("VersosDraft") != std::string::npos ? strings::candy_jar : strings::painted_boulder);
                break;
            }
            // Every chest class is a "regular" one, some "worldmap": words for the designers.
            const bool chest = engine::class_name(a).starts_with("BP_Chest");
            mb.add(chest ? std::string(strings::chest) : engine::is_a(a, "BP_GPE_Manor_Gramophone_C") ? std::string(strings::gramophone) : actor_name(a));
            if (prompt) mb.add(engine::text_prop(a, "PromptText").value_or(""));
            mb.add_if(!engine::bool_prop(a, "InteractionEnabled").value_or(true), strings::unavailable);
            break;
        }
        case kPeople:
            mb.add(g_numbers.label(level_name(), hidden_id(a), person_name(a)));
            break;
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
    std::string note;  // said after the name in the list, not in "Walking to ..."
    std::string group;  // enemies: the group they fight in
    int rank = 1;       // 0: can be walked to, 1: not known, 2: behind something shut, 3: no way
    double order = 0;   // within a rank: how far, by the way there where it's known
    std::string place;  // a named place's id (places.cpp): where it is holds after its actor unloads
};

int g_category = kEverything;
std::vector<Item> g_items;
engine::Ref g_selected;
int g_selected_mark = -1;  // a mark is selected (g_selected is then empty)
std::string g_selected_place;  // a named place is selected (g_selected is its actor)

bool g_unexplored_anew = false;  // something else was looked through: the next unexplored spot is the nearest again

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

// ---- Hidden by the player ----
// Listed in their own category only, as flags are: where one was holds while its actor isn't loaded.

core::HiddenThings g_hidden;
std::filesystem::path g_hidden_path;
constexpr std::string_view kHiddenPlace = "hidden:";  // an Item::place that is one of these: this, then its id

const core::HiddenThing* hidden_place(std::string_view place) {
    return place.starts_with(kHiddenPlace) ? g_hidden.find(level_name(), place.substr(kHiddenPlace.size())) : nullptr;
}

bool save_hidden() {
    std::ofstream out{g_hidden_path, std::ios::binary | std::ios::trunc};
    out << g_hidden.text();
    out.flush();
    if (out) return true;
    log::error("hidden: could not write {}", g_hidden_path.string());
    speech::speak(strings::hidden_unsaved, speech::Kind::Answer);
    return false;
}
std::string g_selected_name;
int g_selected_category = -1;

double g_scan_range = 15000;  // cm: [navigation] scan_range
constexpr double kSmokeRange = 15000;  // an entrance's smoke is told this near
constexpr double kFinishRange = 25000;  // the race's finish is 188 m from the one who starts it
constexpr size_t kMaxItems = 50;

// ---- The map screen ----
// Its icons as scanner items, nearest first: the same entrances, so one picked here stays the target
// when the map closes. The prompts come last, as an item of their own. Directions are the compass's
// while it's open: the map has north at the top whichever way the camera looks.

std::string place_label(const world_map::Place& m, Obj a) {
    if (m.title.empty()) return std::string(strings::entrance_unknown);
    return core::far_end(arrives_at(a)) ? strings::exit_of(m.title) : strings::entrance_to(m.title);
}

Obj place_actor(const Player& p, const world_map::Place& m) {
    for (Obj a : engine::actors_of_class(p.pawn, "BP_jRPG_MapTeleportPoint_C")) {
        if (entrance_tag(a) == m.tag &&
            engine::name_field(engine::struct_prop(a, "LevelDestination"), "RowName").value_or("None") == m.level) {
            return a;
        }
    }
    return {};
}

std::optional<Item> place_item(const Player& p, const world_map::Place& m) {
    Obj a = place_actor(p, m);
    // The objective's icon stands for the way in, where that has none of its own.
    if (a && m.objective && !entrance_objective(a, p.pawn)) {
        for (const auto& r : objective_entrances(p.pawn)) {
            Obj in = engine::resolve(r);
            if (in && destination(in) == m.level) a = in;
        }
    }
    const auto tp = a ? find_target_point(a, p.pos) : std::nullopt;
    if (!tp) {
        log::write("nav", std::format("map place {} ({}) has no entrance", m.tag, m.level));
        return std::nullopt;
    }
    return Item{engine::ref(a), kExits, place_label(m, a), flat_distance(p.pos, tp->pos), -1,
                m.objective ? std::string(strings::entrance_objective) : std::string()};
}

void scan_map(const Player& p) {
    g_items.clear();
    for (const auto& m : world_map::places()) {
        if (auto it = place_item(p, m)) g_items.push_back(std::move(*it));
    }
    std::sort(g_items.begin(), g_items.end(), [](const Item& a, const Item& b) { return a.distance < b.distance; });
}

// A cage's lock is shot, not walked up to, and a crystal can be: whether it can be from here.
bool lock_in_sight(Obj a) { return a && (engine::is_a(a, "BP_FreeAimTarget_Button_C") || rock_crystal(a)) && cues::shot_clear(a); }

size_t g_reachable = 0;  // of g_items

// An unexplored spot as the selected place: this, then where it is.
constexpr std::string_view kUnexplored = "unexplored:";
std::string unexplored_id(const core::Explored::Spot& s) { return std::format("{}{:.0f} {:.0f} {:.0f}", kUnexplored, s.at.x, s.at.y, s.at.z); }

// What shuts the way at the spot, where that's loaded.
Obj spot_thing(const core::Explored::Spot& s, const Player& p) {
    if (s.thing.empty()) return {};
    for (Obj a : engine::actors_of_class(p.pawn, "BP_BoulderBreak_Lvl1_C")) {
        if (nav::lasting_id_of(a) == s.thing) return a;
    }
    return {};
}

std::string spot_name(const core::Explored::Spot& s, const Player& p) {
    if (s.thing.empty()) return std::string(strings::unexplored_spot);
    Obj a = spot_thing(s, p);
    return strings::unexplored_shut(a ? label_for(a, kObjects) : std::string(strings::painted_boulder));
}

// Gives people who share a name their numbers, the nearest first: everyone the scanner could list in any category and
// at any distance, the ones the player hid too.
void number_people(const Player& p, const std::vector<Obj>& actors) {
    std::vector<std::pair<double, core::NameNumbers::Person>> met;
    for (Obj a : actors) {
        if ((category_of(a) != kPeople && !spot_of(a)) || engine::bool_prop(a, "bHidden").value_or(false) || !talks(a)) continue;
        const auto tp = find_target_point(a, p.pos);
        if (tp) met.push_back({flat_distance(p.pos, tp->pos), {hidden_id(a), person_name(a)}});
    }
    std::stable_sort(met.begin(), met.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<core::NameNumbers::Person> people;
    for (auto& m : met) people.push_back(std::move(m.second));
    if (!g_numbers.meet(level_name(), people)) return;
    std::ofstream out{g_numbers_path, std::ios::binary | std::ios::trunc};
    out << g_numbers.text();
    out.flush();
    if (out) log::write("nav", std::format("numbers for shared names: {} kept", g_numbers.size()));
    else log::error("numbers: could not write {}", g_numbers_path.string());
}

void scan(const Player& p) {
    if (g_category == kMarks || g_category == kFlags) {
        g_items.clear();
        g_reachable = 0;
        if (g_category == kFlags) {  // the used ones, by their areas' names
            for (const auto& pl : places::known()) {
                if (!pl.flag) continue;
                Item it{pl.actor, kFlags, pl.name, flat_distance(p.pos, pl.at)};
                it.place = pl.id;
                g_items.push_back(std::move(it));
            }
        } else {
            for (size_t i : g_marks.in_level(level_name())) {
                const auto& mk = g_marks.all()[i];
                g_items.push_back({{}, kMarks, mk.name, flat_distance(p.pos, mark_pos(mk)), static_cast<int>(i)});
            }
        }
        std::sort(g_items.begin(), g_items.end(), [](const Item& a, const Item& b) { return a.distance < b.distance; });
        return;
    }
    Obj world = current_world();
    const std::vector<Obj> actors = world_actors(p, world, false);
    number_people(p, actors);
    if (g_category == kHidden) {
        g_items.clear();
        g_reachable = 0;
        const std::string level = level_name();
        for (const auto& s : unexplored::spots()) {
            if (!s.hidden) continue;
            Item it{{}, kHidden, spot_name(s, p), flat_distance(p.pos, {s.at.x, s.at.y, s.at.z})};
            it.place = unexplored_id(s);
            g_items.push_back(std::move(it));
        }
        std::unordered_map<std::string, Obj> loaded;
        for (Obj a : g_hidden.any_in(level) ? actors : std::vector<Obj>{}) {
            if (category_of(a) >= 0 && nav::hidden_by_player(a)) loaded.emplace(hidden_id(a), a);
        }
        for (const auto& h : g_hidden.all()) {
            if (h.level != level) continue;
            const auto at = loaded.find(h.id);
            Obj a = at != loaded.end() ? at->second : Obj{};
            const auto tp = a ? find_target_point(a, p.pos) : std::nullopt;
            Item it{engine::ref(a), a ? category_of(a) : kHidden, g_numbers.label(level, h.id, h.name), flat_distance(p.pos, tp ? tp->pos : Vec3{h.x, h.y, h.z})};
            it.place = std::string(kHiddenPlace) + h.id;
            g_items.push_back(std::move(it));
        }
        std::sort(g_items.begin(), g_items.end(), [](const Item& x, const Item& y) { return x.distance < y.distance; });
        return;
    }
    // Once per level, and again whenever the player has moved 40 m from the last census.
    if (engine::ref(world) != g_census_world || flat_distance(p.pos, g_census_pos) > 4000) {
        g_census_world = engine::ref(world);
        g_census_pos = p.pos;
        census(p, world, world_actors(p, world, true));
    }
    for (Obj a : engine::actors_with_interface(p.pawn, "BPI_Interaction_C")) learn_usable(a);
    std::set<std::string> loaded_exits;
    std::vector<nav::TargetShape> shut_cages;
    for (Obj a : actors) {
        if (category_of(a) != kObjects || !engine::is_a(a, "BP_PaintCage_C") || cage_locks_left(a) <= 0) continue;
        if (const auto s = nav::target_shape(a)) shut_cages.push_back(*s);
    }
    g_items.clear();
    g_reachable = 0;
    // Height counts for what isn't known yet, except in the air, where it's no obstacle, and over the world map's hills.
    std::optional<double> feet_z;
    if (const auto b = route::body(); b && !b->flying && !route::on_world_map(p.controller)) feet_z = b->feet.z;
    for (Obj a : actors) {
        const int cat = category_of(a);
        if (cat < 0) continue;
        if (g_category == kEverything ? cat == kTriggers : cat != g_category) continue;
        const std::string exit_id = cat == kExits ? hidden_id(a) : std::string();
        const auto tp = find_target_point(a, p.pos);
        if (!tp) continue;
        if (!exit_id.empty()) loaded_exits.insert(exit_id);
        const double d = flat_distance(p.pos, tp->pos);
        // Under Exits, those the player knows are listed at any distance: a level's, and on the world map the entrances
        // the game's map shows.
        const bool known_exit = g_category == kExits && !exit_id.empty() && places::knows(exit_id);
        const bool entrance = cat == kExits && world_entrance(a);
        const bool finish = cat == kObjects && race::is_finish(a);
        if (d > (finish ? kFinishRange : g_scan_range) && !known_exit && !(entrance && g_category == kExits && entrance_named(a, p.pawn))) continue;
        if (cat == kObjects && (breakable(a) || looted_chest(a) || waiting_chest(a) || spent_crystal(a))) continue;
        // Shot and crumbling: the game removes it some seconds later.
        if (cat == kObjects && engine::bool_prop(a, "IsDestroyed").value_or(false)) continue;
        if (cat == kObjects && engine::is_a(a, "BP_Holds_C") && !entry_hold(a)) continue;
        // An open cage fades, and the game removes it ten seconds later.
        const bool cage = cat == kObjects && engine::is_a(a, "BP_PaintCage_C");
        if (cage && cage_locks_left(a) <= 0) continue;
        const bool door = cat == kObjects && doors::is_door(a);
        if (door && !doors::listed(a)) continue;
        // Hidden: nobody sees it. A beaten group stays where it stood, hidden, until it respawns
        // (OnEnemyBattleStateLoaded); the camp holds every character and every later scene of theirs,
        // each hidden until its condition is met. (The hidden Maelles of the intro, once the reason to
        // list these, weren't the one that walks ahead: that's a companion.) Exits are areas rather
        // than things, so a hidden one is kept. Logged once each.
        if (engine::bool_prop(a, "bHidden").value_or(false)) {
            static std::set<std::string> logged_hidden;
            if (logged_hidden.insert(engine::name(a)).second) {
                log::write("nav", std::format("hidden, {}: {} [{}] at {:.0f} m", cat == kExits ? "listed" : "left out", engine::name(a), engine::class_name(a), d / 100));
            }
            if (cat != kExits) continue;
        }
        if (nav::hidden_by_player(a)) continue;
        // Nothing to say: of no use to the player, so left out (the user's call, 2026-12-25). Asked on every scan, so
        // someone the story gives a conversation is listed from then on. Logged once each.
        if ((cat == kPeople || spot_of(a)) && !talks(a)) {
            static std::set<std::string> logged_silent;
            if (logged_silent.insert(engine::name(a)).second) {
                log::write("nav", std::format("nothing to say, left out: {} [{}] at {:.0f} m", engine::name(a), engine::class_name(a), d / 100));
            }
            continue;
        }
        std::string label = label_for(a, cat);
        if (tp->end) label = core::MessageBuilder().add(label).add(tp->end == 1 ? strings::top_end : strings::bottom_end).build();
        std::string note;
        if (entrance) note = entrance_notes(a, p.pawn, d <= kSmokeRange);
        else if (cage) note = strings::locks_left(cage_locks_left(a));
        else if (door) note = doors::state_word(a);
        else if (cat == kEnemies && petank::is(a)) note = petank::running(a) ? strings::petank_running : petank::on_base(a) ? strings::petank_on_base : std::string_view();
        else if (cat == kObjects && doors::is_switch(a) && doors::switch_used(a)) note = strings::switch_used;
        else if (engine::is_a(a, "BP_GPE_Rope_C") && !nav::rope_state(a).down) note = strings::rope_rolled_up;
        else if (cat == kObjects) {
            for (const auto& s : shut_cages) {
                if (flat_distance(s.centre, tp->pos) < s.radius && std::fabs(tp->pos.z - s.centre.z) < s.half_height) note = strings::in_paint_cage;
            }
        }
        // What can be walked to first, nearest by the way there; then what isn't known yet; then what
        // can't, with why. Nothing is left out: the map can be wrong. A cage's lock is shot, not walked to.
        int rank = 1;
        double order = d;
        if (cat == kObjects && engine::is_a(a, "BP_FreeAimTarget_Button_C")) {
            if (lock_in_sight(a)) rank = 0;
        } else {
            const auto r = route::reach_of(a, tp->pos);
            std::string_view why;
            if (r.reach == route::Reach::Yes) {
                rank = 0;
                order = std::max(d, r.cost);
            } else if (r.reach == route::Reach::Shut) {
                rank = 2;
                Obj shut = engine::resolve(r.door);
                why = shut ? doors::behind(shut) : strings::no_way;
            } else if (r.reach == route::Reach::No) {
                rank = 3;
                why = r.past == core::Past::None ? strings::no_way : route::past_words(r.past);
            } else if (feet_z) {
                order = core::unsettled_order(d, tp->pos.z - *feet_z);
            }
            // No way up to it, but it can be shot from here.
            if (rank > 0 && rock_crystal(a) && lock_in_sight(a)) {
                rank = 0;
                order = d;
                why = {};
            }
            // The race puts the runner at its start: no way there on foot says nothing about it.
            if (finish && rank > 1) {
                rank = 1;
                why = {};
            }
            if (!why.empty()) note = core::MessageBuilder().add(note).add(why).build();
        }
        g_items.push_back({engine::ref(a), cat, std::move(label), d, -1, std::move(note),
                           cat == kEnemies ? engine::soft_path_prop(a, "EnemyGroupReference") : std::string(), rank, order});
    }
    // Known exits in a part of the level that isn't loaded.
    if (g_category == kExits) {
        for (const auto& pl : places::known()) {
            if (pl.flag || g_hidden.find(level_name(), pl.id)) continue;
            // The one selected has loaded or unloaded since: it stays selected.
            if (loaded_exits.contains(pl.id) || engine::resolve(pl.actor)) {
                if (g_selected_category == kExits && g_selected_place == pl.id && engine::resolve(pl.actor)) {
                    g_selected = pl.actor;
                    g_selected_place.clear();
                }
                continue;
            }
            if (g_selected_category == kExits && pl.actor.p && g_selected == pl.actor) g_selected_place = pl.id;
            Item it{pl.actor, kExits, pl.name, flat_distance(p.pos, pl.at)};
            it.place = pl.id;
            it.rank = 1;
            it.order = it.distance;
            g_items.push_back(std::move(it));
        }
    }
    std::sort(g_items.begin(), g_items.end(), [](const Item& a, const Item& b) { return std::tie(a.rank, a.order) < std::tie(b.rank, b.order); });
    // Enemies that stand together and fight together each carry the whole group's names: one entry,
    // the nearest of them, or the one already picked.
    for (size_t i = 0; i < g_items.size(); ++i) {
        if (g_items[i].group.empty()) continue;
        auto same = [&](const Item& o) { return o.group == g_items[i].group && o.name == g_items[i].name; };
        const auto picked = std::find_if(g_items.begin(), g_items.end(), [&](const Item& o) { return same(o) && o.ref == g_selected; });
        const engine::Ref keep = picked != g_items.end() ? picked->ref : g_items[i].ref;
        const std::string group = g_items[i].group, name = g_items[i].name;
        const bool here = g_items[i].ref == keep;
        std::erase_if(g_items, [&](const Item& o) { return o.group == group && o.name == name && !(o.ref == keep); });
        if (!here) --i;  // the next item has moved into this place
    }
    if (g_items.size() > kMaxItems) g_items.resize(kMaxItems);
    g_reachable = static_cast<size_t>(std::count_if(g_items.begin(), g_items.end(), [](const Item& i) { return i.rank == 0; }));
    // Listed under Exits is known from then on, stepped to or not.
    if (g_category != kExits) return;
    for (const Item& it : g_items) {
        Obj a = it.place.empty() ? engine::resolve(it.ref) : Obj{};
        const auto tp = a ? find_target_point(a, p.pos) : std::nullopt;
        if (tp) places::learn_exit(a, it.name, tp->pos);
    }
}

int selected_index() {
    for (size_t i = 0; i < g_items.size(); ++i) {
        const Item& it = g_items[i];
        if (it.mark >= 0 ? it.mark == g_selected_mark : !it.place.empty() ? it.place == g_selected_place : g_selected_mark < 0 && it.ref == g_selected) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

std::optional<Vec3> unexplored_pos(std::string_view id) {
    if (!id.starts_with(kUnexplored)) return std::nullopt;
    std::istringstream in{std::string(id.substr(kUnexplored.size()))};
    Vec3 at;
    return in >> at.x >> at.y >> at.z ? std::optional(at) : std::nullopt;
}

// The unexplored spot selected counts as explored since. (What shuts a way has an actor, and goes as any other thing.)
bool selected_explored() {
    const auto at = g_selected.p ? std::nullopt : unexplored_pos(g_selected_place);
    return at && unexplored::explored(*at);
}

// Where a named place is, its actor loaded or not.
std::optional<Vec3> place_pos(const std::string& id) {
    if (id.empty()) return std::nullopt;
    if (const auto at = unexplored_pos(id)) return at;
    if (const auto* h = hidden_place(id)) return Vec3{h->x, h->y, h->z};
    for (const auto& pl : places::known()) {
        if (pl.id == id) return pl.at;
    }
    return std::nullopt;
}

std::optional<Vec3> item_pos(const Player& p, const Item& it) {
    if (!it.place.empty() && !(it.place.starts_with(kHiddenPlace) && engine::resolve(it.ref))) return place_pos(it.place);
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
    mb.add(it.note);
    if (pos && it.category == kObjects && it.mark < 0) mb.add(doors::room_of(*pos, engine::resolve(it.ref)));
    if (pos) mb.add(offset_words(p, *pos));
    if (it.rank == 0 && it.order > it.distance * 2 && it.order - it.distance > 1000) {
        mb.add(strings::to_walk(static_cast<int>(std::lround(it.order / 100))));
    }
    if (it.category == kObjects) mb.add_if(lock_in_sight(engine::resolve(it.ref)), strings::in_sight);
    return mb.build();
}

// Hiding or unhiding took the selected item out of the list: where it was, so the next one follows on from there.
int g_gap = -1;

void pick(const Item& it) {
    g_gap = -1;
    g_selected = it.ref;
    g_selected_mark = it.mark;
    g_selected_place = it.place;
    g_selected_name = it.name;
    g_selected_category = it.category;
}

void select(const Player& p, int index, bool with_category) {
    std::string text;
    if (with_category) {
        text = strings::category(strings::categories[static_cast<size_t>(g_category)], g_items.size());
        if (g_category != kMarks && g_category != kFlags && g_category != kHidden && route::surveyed() && g_reachable < g_items.size()) {
            text = core::MessageBuilder().add(text).add(strings::within_reach(g_reachable)).build();
        }
    }
    if (index >= 0 && index < static_cast<int>(g_items.size())) {
        const Item& it = g_items[static_cast<size_t>(index)];
        pick(it);
        if (Obj a = it.category == kExits && it.place.empty() ? engine::resolve(it.ref) : Obj{}) {
            if (const auto at = item_pos(p, it)) places::learn_exit(a, it.name, *at);
        }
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
    if (route::camera_fixed()) {
        speech::speak(strings::fixed_camera, speech::Kind::Answer);
        return;
    }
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
    g_selected_place.clear();
    g_selected = {};
    g_items.clear();
    log::write("marks", std::format("deleted \"{}\"", name));
    if (save_marks()) speech::speak(strings::mark_deleted(name), speech::Kind::Answer);
}

// ---- Travel on the world map (the map_travel assist) ----
// The game loads its world map at a named arrival point, as it does for "back to the world map" at a flag
// (ChangeMapByAssetName). Every entrance has one of its own near it: within 40 m for most, 130 m at the biggest.

bool g_travel_on = false;
core::SeenEntrances g_seen;
std::filesystem::path g_seen_path;
engine::Ref g_travel_armed;  // pressed once
Clock::time_point g_travel_at{};
std::string g_travel_name;   // on the way there: said on arriving

struct ArrivalPoint {
    Obj actor;
    std::string tag;
    double d = 0;  // cm, level
};

std::optional<ArrivalPoint> nearest_arrival(Obj pawn, const Vec3& at) {
    std::optional<ArrivalPoint> best;
    for (Obj s : engine::actors_of_class(pawn, "BP_jRPG_MapSpawnPoint_C")) {
        engine::Call c(s, "K2_GetActorLocation");
        const auto pos = c && c.invoke() ? c.vec() : std::nullopt;
        if (!pos) continue;
        const double d = flat_distance(*pos, at);
        if (best && best->d <= d) continue;
        const std::string tag = engine::name_field(engine::struct_prop(s, "SpawnPointTag"), "TagName").value_or("");
        if (!tag.empty() && tag != "None") best = ArrivalPoint{s, tag, d};
    }
    return best;
}

std::optional<ArrivalPoint> arrival_of(Obj entrance, Obj pawn) {
    engine::Call c(entrance, "K2_GetActorLocation");
    const auto pos = c && c.invoke() ? c.vec() : std::nullopt;
    const auto s = pos ? nearest_arrival(pawn, *pos) : std::nullopt;
    return s && s->d < 15000 ? s : std::nullopt;
}

bool been_at(Obj entrance, Obj pawn) {
    const auto to = arrival_of(entrance, pawn);
    return to && g_seen.has(to->tag);
}

void seen_at(const std::string& tag) {
    if (!g_seen.add(tag)) return;
    log::write("travel", "been at " + tag);
    std::ofstream out{g_seen_path, std::ios::binary | std::ios::trunc};
    out << g_seen.text();
    out.close();
    if (!out) log::error("travel: could not write {}", g_seen_path.string());
}

// In a part of the map the player has discovered (what the map screen shows), by the game's own test.
// Empty: it couldn't be asked.
std::optional<bool> discovered(Obj entrance, Obj pawn) {
    const auto maps = engine::actors_of_class(pawn, "BP_MiniMapCapture_C");
    engine::Call at(entrance, "K2_GetActorLocation");
    const auto pos = at && at.invoke() ? at.vec() : std::nullopt;
    if (maps.empty() || !pos) return std::nullopt;
    engine::Call flat(maps.front(), "ConvertLocationToMapLocation");
    if (!flat || !flat.vec_arg("Location", *pos).invoke()) return std::nullopt;
    engine::Call c(maps.front(), "IsLocationInUnlockedSection");
    if (!c || !c.struct_arg("Location", flat.struct_out("2DPosition")).invoke()) return std::nullopt;
    return c.boolean("IsInUnlockedSection");
}

std::optional<core::TravelFacts> travel_facts(Obj entrance, Obj pawn, const std::string& tag) {
    core::TravelFacts f;
    engine::Call v(engine::obj_prop(current_world(), "OwningGameInstance"), "HasVisitedLevel");
    const bool asked = v && v.name_arg("LevelName", engine::struct_prop(entrance, "LevelDestination"), "RowName").invoke();
    const auto visited = asked ? v.boolean() : std::nullopt;
    const auto found = discovered(entrance, pawn);
    if (!visited || !found) {
        log::error("travel: the game couldn't be asked: visited {}, discovered {}", visited ? "read" : "unreadable", found ? "read" : "unreadable");
        return std::nullopt;
    }
    f.visited = *visited;
    f.discovered = *found;
    const std::string level = destination(entrance);
    int same = 0;
    for (Obj a : engine::actors_of_class(pawn, "BP_jRPG_MapTeleportPoint_Interactible_C")) same += destination(a) == level;
    f.only_one = same == 1;
    f.seen_there = g_seen.has(tag);
    return f;
}

void travel(const Player& p) {
    auto say = [](std::string_view s) { speech::speak(s, speech::Kind::Answer); };
    if (!g_travel_on) return say(strings::travel_off);
    if (!route::on_world_map(p.controller)) return say(strings::travel_map_only);
    const auto b = route::body();
    if (b && b->riding) return say(strings::travel_riding);
    const std::string held = b ? route::held_reason(*b) : "no body";
    if (!b || b->airborne || !held.empty()) {
        log::write("travel", "not now: " + (held.empty() ? std::string("in the air") : held));
        return say(strings::travel_not_now);
    }
    Obj a = engine::resolve(g_selected);
    if (!a || !world_entrance(a)) return say(strings::travel_pick);
    const std::string name = entrance_label(a, p.pawn);
    const auto to = arrival_of(a, p.pawn);
    const auto facts = travel_facts(a, p.pawn, to ? to->tag : std::string());
    if (!facts) return say(strings::travel_failed);
    const core::TravelFacts& f = *facts;
    log::write("travel", std::format("{} ({}): arrival {} {:.0f} m from it; visited {}, discovered {}, only entrance {}, seen there {}", name, destination(a),
                                     to ? to->tag : "none", to ? to->d / 100 : 0, f.visited, f.discovered, f.only_one, f.seen_there));
    switch (core::may_travel(f)) {
        case core::TravelAnswer::NotBeen: return say(strings::travel_not_been);
        case core::TravelAnswer::NotSeen: return say(strings::travel_not_seen);
        case core::TravelAnswer::Go: break;
    }
    if (!to) return say(strings::travel_failed);
    const auto now = Clock::now();
    if (!(g_travel_armed == engine::ref(a)) || now - g_travel_at > std::chrono::seconds(3)) {
        g_travel_armed = engine::ref(a);
        g_travel_at = now;
        return say(strings::travel_again(name));
    }
    g_travel_armed = {};
    if (route::active()) route::stop();
    engine::Call go = engine::Call::on_class("FL_jRPG_CustomFunctionLibrary_C", "ChangeMapByAssetName");
    const bool sent = go && go.name_arg("LevelAssetName", current_world()).struct_arg("SpawnPointTag", engine::struct_prop(to->actor, "SpawnPointTag")).obj_arg("__WorldContext", p.pawn).invoke();
    // The game marks the change at once, before its loading screen.
    const bool under_way = engine::bool_prop(engine::obj_prop(current_world(), "OwningGameInstance"), "IsChangingMap").value_or(false);
    log::write("travel", std::format("asked for {}: {}, map change {}", to->tag, sent ? "sent" : "call failed", under_way ? "under way" : "not begun"));
    if (!sent || !under_way) return say(strings::travel_failed);
    g_travel_name = name;
    say(strings::travelling(name));
}

// Coming out on the world map, the player stands at an entrance's arrival point: they've been there.
void arrival_frame() {
    static engine::Ref world;
    static Clock::time_point since{}, looked{};
    static bool done = false;
    const auto now = Clock::now();
    if (now - looked < std::chrono::milliseconds(500)) return;
    looked = now;
    if (const auto w = engine::ref(engine::world()); !(w == world)) {
        world = w;
        since = {};
        done = false;
    }
    if (done) return;
    const auto p = player();
    if (!p || !p->pawn) return;
    if (!route::on_world_map(p->controller)) {
        done = true;
        return;
    }
    const auto b = route::body();
    if (!b || !route::held_reason(*b).empty()) return;  // still loading in
    if (since == Clock::time_point{}) since = now;
    if (const auto s = b->riding ? std::nullopt : nearest_arrival(p->pawn, p->pos); s && s->d < 500) {
        seen_at(s->tag);
        done = true;
    } else if (now - since > std::chrono::seconds(3)) {
        done = true;  // a save made elsewhere on the map
    }
    if (done && !g_travel_name.empty()) {
        log::write("travel", std::format("arrived at {:.0f} {:.0f} {:.0f}", p->pos.x, p->pos.y, p->pos.z));
        speech::speak(strings::travelled(g_travel_name), speech::Kind::Event);
        g_travel_name.clear();
    }
}

// The selected person, object or exit: out of the lists, or back in them.
void hide_item(const Player& p) {
    if (const auto at = unexplored_pos(g_selected_place)) {
        if (const int i = selected_index(); i >= 0) g_gap = i;
        const auto hidden = unexplored::hide(*at);
        log::write("hidden", std::format("unexplored spot at {:.0f} {:.0f} {:.0f}: {}", at->x, at->y, at->z, !hidden ? "gone" : *hidden ? "hidden" : "unhidden"));
        speech::speak(!hidden ? std::string(strings::target_gone) : *hidden ? strings::now_hidden(g_selected_name) : strings::now_unhidden(g_selected_name),
                      speech::Kind::Answer);
        return;
    }
    Obj a = engine::resolve(g_selected);
    std::string id;
    if (g_selected_place.starts_with(kHiddenPlace)) id = g_selected_place.substr(kHiddenPlace.size());
    else if (g_selected_mark >= 0 || !g_selected_place.empty()) {
        speech::speak(strings::cant_hide(g_selected_name), speech::Kind::Answer);
        return;
    } else if (!a) {
        speech::speak(g_selected.p ? strings::target_gone : strings::nothing_selected, speech::Kind::Answer);
        return;
    } else id = hidden_id(a);
    const std::string level = level_name(), name = g_selected_name;
    const bool back = !id.empty() && g_hidden.find(level, id);
    if (back) {
        g_hidden.remove(level, id);
    } else {
        const auto tp = a ? find_target_point(a, p.pos) : std::nullopt;
        // Unhidden a moment ago with its actor not loaded: nothing to hide again.
        if (id.empty() || !tp || (g_selected_category != kPeople && g_selected_category != kObjects && g_selected_category != kExits)) {
            log::write("hidden", std::format("can't hide \"{}\": {}", name, a ? engine::name(a) : "not loaded"));
            speech::speak(strings::cant_hide(name), speech::Kind::Answer);
            return;
        }
        g_hidden.add({level, id, tp->pos.x, tp->pos.y, tp->pos.z, name});
    }
    if (const int i = selected_index(); i >= 0) g_gap = i;
    log::write("hidden", std::format("{} \"{}\" in {}: {}", back ? "unhid" : "hid", name, level, id));
    if (save_hidden()) speech::speak(back ? strings::now_unhidden(name) : strings::now_hidden(name), speech::Kind::Answer);
}

// The nearest place in the level the player hasn't walked to, selected as the target. Again within a few seconds: the
// next nearest, and after the last the first again. After looking at anything else in the scanner, the nearest again.
void next_unexplored(const Player& p) {
    static std::vector<std::string> given;  // by the presses in a row
    static std::chrono::steady_clock::time_point last;
    const auto now = std::chrono::steady_clock::now();
    if (std::exchange(g_unexplored_anew, false) || now - last > std::chrono::seconds(8)) given.clear();
    last = now;
    if (!unexplored::kept()) {
        speech::speak(strings::unexplored_not_here, speech::Kind::Answer);
        return;
    }
    struct One {
        const core::Explored::Spot* spot;
        int rank;
        double order;
        std::string id;
        std::string note;
    };
    std::vector<One> all;
    for (const auto& s : unexplored::spots()) {
        if (s.hidden) continue;
        const Vec3 at{s.at.x, s.at.y, s.at.z};
        const double d = std::hypot(flat_distance(p.pos, at), at.z - p.pos.z);
        One o{&s, 1, d, unexplored_id(s), {}};
        // What shuts the way itself is reached at its edge, which reach_of asks nothing of.
        const auto r = s.thing.empty() ? route::reach_of({}, at) : route::ReachInfo{};
        if (r.reach == route::Reach::Yes) {
            o.rank = 0;
            o.order = std::max(d, r.cost);
        } else if (r.reach == route::Reach::Shut) {
            Obj shut = engine::resolve(r.door);
            o.rank = 2;
            o.note = shut ? doors::behind(shut) : strings::no_way;
        } else if (r.reach == route::Reach::No) {
            o.rank = 3;
            o.note = strings::no_way;
        }
        all.push_back(std::move(o));
    }
    std::sort(all.begin(), all.end(), [](const One& a, const One& b) { return std::tie(a.rank, a.order) < std::tie(b.rank, b.order); });
    log::write("nav", std::format("unexplored: {} spots, {}", all.size(), route::surveyed() ? "looked all round" : "still looking"));
    for (size_t i = 0; i < std::min<size_t>(all.size(), 12); ++i) {
        log::write("nav", std::format("  {} rank {}, {:.0f} m {}{}", all[i].id, all[i].rank, all[i].order / 100, all[i].note, all[i].spot->thing));
    }
    core::MessageBuilder mb;
    if (all.empty()) {
        mb.add(strings::unexplored_none);
        mb.add_if(!route::surveyed(), strings::unexplored_looking);
        speech::speak(mb.build(), speech::Kind::Answer);
        return;
    }
    auto it = std::find_if(all.begin(), all.end(), [&](const One& o) { return std::find(given.begin(), given.end(), o.id) == given.end(); });
    if (it == all.end()) {
        given.clear();
        it = all.begin();
    }
    given.push_back(it->id);
    Obj thing = spot_thing(*it->spot, p);
    g_selected = thing ? engine::ref(thing) : engine::Ref{};
    g_selected_mark = -1;
    g_selected_place = it->id;
    g_selected_name = spot_name(*it->spot, p);
    g_selected_category = kObjects;
    mb.add(g_selected_name);
    mb.add(it->note);
    mb.add(offset_words(p, {it->spot->at.x, it->spot->at.y, it->spot->at.z}));
    speech::speak(mb.build(), speech::Kind::Answer);
}

// On the world map: the nearest entrance the game's map marks as the objective, selected as the
// target. False if none is marked (or this isn't the world map).
bool objective_entrance(const Player& p, const std::optional<std::string>& text) {
    Obj best;
    Vec3 best_pos;
    double best_d = 1e18;
    for (Obj a : engine::actors_of_class(p.pawn, "BP_jRPG_MapTeleportPoint_Interactible_C")) {
        if (!entrance_objective(a, p.pawn)) continue;
        const auto tp = find_target_point(a, p.pos);
        if (!tp) continue;
        const double d = flat_distance(p.pos, tp->pos);
        log::write("nav", std::format("objective entrance: {} at {:.0f} {:.0f} {:.0f}, {:.0f} m", entrance_tag(a), tp->pos.x, tp->pos.y, tp->pos.z, d / 100));
        if (d < best_d) {
            best_d = d;
            best = a;
            best_pos = tp->pos;
        }
    }
    if (!best) return false;
    g_selected = engine::ref(best);
    g_selected_mark = -1;
    g_selected_place.clear();
    g_selected_name = entrance_label(best, p.pawn);
    g_selected_category = kExits;
    core::MessageBuilder mb;
    mb.add(text ? *text : std::string(strings::objective_unknown));
    mb.add(g_selected_name);
    mb.add(offset_words(p, best_pos));
    speech::speak(mb.build(), speech::Kind::Answer);
    return true;
}

// Next and previous item on the map screen: its places, then its prompts.
void map_step(const Player& p, int step) {
    static bool on_controls = false;
    scan_map(p);
    const int n = static_cast<int>(g_items.size()) + 1;
    int i = on_controls ? n - 1 : selected_index();
    if (i < 0) i = step > 0 ? 0 : n - 1;
    else i = (i + step + n) % n;
    on_controls = i == n - 1;
    core::MessageBuilder mb;
    if (on_controls) {
        mb.add(world_map::controls());
    } else {
        const Item& it = g_items[static_cast<size_t>(i)];
        pick(it);
        mb.add(describe_item(p, it));
    }
    mb.add(strings::position(i, n));
    speech::speak(mb.build(), speech::Kind::Answer);
}

// The map is paused over the world: what would move the player or the camera waits until it's closed.
// False if the command works there as anywhere.
bool map_command(const Player& p, Command c) {
    switch (c) {
        case Command::NextItem: map_step(p, 1); return true;
        case Command::PreviousItem: map_step(p, -1); return true;
        case Command::NextCategory:
        case Command::PreviousCategory: nav::on_map_opened(); return true;  // one list only: what's on it
        case Command::Guide:
        case Command::AutoWalk:
            if (route::active()) return false;  // it can still be stopped
            [[fallthrough]];
        case Command::HideItem:
        case Command::Travel:
        case Command::SnapCamera:
        case Command::SnapCameraLeft:
        case Command::SnapCameraRight: speech::speak(strings::map_close_first, speech::Kind::Answer); return true;
        default: return false;
    }
}

void objective(const Player& p) {
    const auto text = objective_text(p);
    if (route::on_world_map(p.controller) && objective_entrance(p, text)) return;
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
        g_selected_place.clear();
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
    if (world_map::open() && map_command(*p, c)) return;
    if (c == Command::NextItem || c == Command::PreviousItem || c == Command::NextCategory || c == Command::PreviousCategory || c == Command::Objective) {
        g_unexplored_anew = true;
    }
    if ((c == Command::WhereIsItem || ((c == Command::Guide || c == Command::AutoWalk) && !route::active())) && selected_explored()) {
        speech::speak(strings::unexplored_done, speech::Kind::Answer);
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
            if (i < 0 && g_gap >= 0) i = c == Command::NextItem ? g_gap % n : (std::min(g_gap, n) + n - 1) % n;
            else if (i < 0) i = c == Command::NextItem ? 0 : n - 1;
            else i = (i + (c == Command::NextItem ? 1 : n - 1)) % n;
            select(*p, i, false);
            break;
        }
        case Command::NextCategory:
        case Command::PreviousCategory:
            g_gap = -1;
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
            const auto pos = tp ? std::optional<Vec3>(tp->pos) : place_pos(g_selected_place);
            if (!pos) {
                speech::speak(g_selected.p ? strings::target_gone : strings::nothing_selected, speech::Kind::Answer);
                break;
            }
            log::write("nav", std::format("where: player {:.0f} {:.0f} {:.0f}, target {} at {:.0f} {:.0f} {:.0f}, camera yaw {:.0f}",
                                          p->pos.x, p->pos.y, p->pos.z, a ? engine::name(a) : g_selected_place, pos->x, pos->y, pos->z, p->yaw));
            core::MessageBuilder mb;
            mb.add(g_selected_name);
            mb.add(offset_words(*p, *pos));
            mb.add_if(lock_in_sight(a), strings::in_sight);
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
            if (const auto at = target ? std::nullopt : place_pos(g_selected_place)) route::start_point(*at, g_selected_name, walk, std::nullopt, unexplored_pos(g_selected_place).has_value());
            else if (!target) speech::speak(g_selected.p ? strings::target_gone : strings::nothing_selected, speech::Kind::Answer);
            else route::start(g_selected, g_selected_name, walk);
            break;
        }
        case Command::LedgeGuard:
            route::toggle_ledge_guard();
            break;
        case Command::Objective:
            objective(*p);
            break;
        case Command::Unexplored:
            next_unexplored(*p);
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
        case Command::HideItem:
            hide_item(*p);
            break;
        case Command::Travel:
            travel(*p);
            break;
        case Command::Facing:
            speech::speak(strings::facing(strings::compass_points[static_cast<size_t>(core::compass_sector(p->yaw - route::north_yaw()))], route::camera_fixed()), speech::Kind::Answer);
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

namespace {
engine::Ref g_entered;  // an entrance something just walked into

// The name the game puts up as the player walks into a level entrance, with "Danger!" under it for
// a level well above the party's. On the route's way in, "Arrived at" says the name instead.
void entrance_frame() {
    Obj a = engine::resolve(g_entered);
    g_entered = {};
    Obj pawn = engine::player_pawn();
    if (!a || !pawn || !world_entrance(a) || !in_entrance(a, pawn)) return;  // an enemy, or an exit that's used at once
    if (const auto b = route::body(); b && !b->flying) {
        if (const auto s = arrival_of(a, pawn)) seen_at(s->tag);
    }
    const std::string level = entrance_level(a);
    const int difficulty = entrance_difficulty(a);
    core::MessageBuilder mb;
    const std::string label = entrance_label(a, pawn);
    if (g_selected == engine::ref(a)) g_selected_name = label;
    if (!route::rename_target(engine::ref(a), label)) mb.add(level);
    if (difficulty == 2) {
        Obj hud = engine::obj_prop(engine::player_controller(), "ExplorationHUDWidget");
        Obj shown = engine::obj_prop(engine::obj_prop(hud, "WBP_WorldMapLevelNameContainer"), "WBP_LevelNameWidget");
        const std::string danger = engine::text_prop(engine::obj_prop(shown, "Text_Danger"), "Text").value_or("");
        if (danger.empty()) log::warn("nav: the entrance's danger text couldn't be read");
        mb.add(danger);
    }
    const std::string said = mb.build();
    const auto shape = target_shape(a);
    log::write("nav", std::format("entrance: {} ({}), difficulty {}, box foot {:.0f}, half height {:.0f}", level, entrance_tag(a), difficulty,
                                  shape ? shape->centre.z - shape->half_height : 0, shape ? shape->half_height : 0));
    if (!said.empty() && !speech::said_recently(said, 10000)) speech::speak(said, speech::Kind::Event);
}
}  // namespace

// "Map, 5 places, Facing northeast", then the objective's place. The player's place is the map's
// middle as it opens.
void on_map_opened() {
    const auto p = player();
    if (!p) return;
    scan_map(*p);
    core::MessageBuilder mb;
    mb.add(strings::map_opened(g_items.size()));
    engine::Call rot(p->pawn, "K2_GetActorRotation");
    if (rot && rot.invoke()) {
        if (const auto yaw = engine::number_field(rot.struct_out("ReturnValue"), "Yaw")) {
            mb.add(strings::facing(strings::compass_points[static_cast<size_t>(core::compass_sector(*yaw - route::north_yaw()))]));
        }
    }
    for (const Item& it : g_items) {
        if (!it.note.empty()) mb.add(describe_item(*p, it));
    }
    speak_context(mb.build(), speech::Kind::Answer);
}

// Read like focus; moved there by the player, it's also the target, as if picked from the list.
void on_map_hover(const world_map::Place& place, bool opening) {
    const auto p = player();
    const auto it = p ? place_item(*p, place) : std::nullopt;
    if (!it) return;
    if (!opening) pick(*it);
    speech::speak(describe_item(*p, *it), opening ? speech::Kind::Event : speech::Kind::Answer);
}

// A cage layer's fade runs for a few seconds; the first frame of it tells what the cage has left.
void on_cage_layer(Obj layer) {
    static std::map<std::string, int> known;  // cage -> locks left, as last said
    static engine::Ref world;
    if (!engine::is_a(layer, "BP_PaintCageLayer_Master_C")) return;
    if (const auto w = engine::ref(engine::world()); !(w == world)) {
        world = w;
        known.clear();
    }
    Obj cage = engine::call_obj(layer, "GetParentActor");
    if (!cage || !engine::is_a(cage, "BP_PaintCage_C")) return;
    const int left = std::max(0, cage_locks_left(cage));
    const auto [it, fresh] = known.try_emplace(engine::name(cage), left);
    if (!fresh && it->second == left) return;
    it->second = left;
    // Locks broken before the level loaded strip their layers as it loads: nothing to say.
    const double age = engine::call_number(cage, "GetGameTimeSinceCreation", "ReturnValue").value_or(1e9);
    log::write("nav", std::format("paint cage {}: {} locks left, {:.1f} s after it loaded", engine::name(cage), left, age));
    if (left == 0) route::ground_changed(cage);
    if (age < 5) return;
    speech::speak(left == 0 ? std::string(strings::cage_open)
                            : core::MessageBuilder().add(strings::paint_cage).add(strings::locks_left(left)).build(),
                  speech::Kind::Event);
}

void on_entrance(Obj entrance) { g_entered = engine::ref(entrance); }

void frame() {
    if (g_entered.p) entrance_frame();
    arrival_frame();
    route::frame();
}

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

void set_config(const core::Config& config) {
    g_travel_on = config.assists.map_travel;
    g_scan_range = config.nav.scan_range * 100.0;
}

void set_travel_path(const std::filesystem::path& path) {
    g_seen_path = path;
    std::ifstream in{path, std::ios::binary};
    if (!in) return;
    std::stringstream ss;
    ss << in.rdbuf();
    g_seen = core::SeenEntrances::parse(ss.str());
    log::info("travel: {} entrances read from {}", g_seen.size(), path.string());
}

void set_hidden_path(const std::filesystem::path& path) {
    g_hidden_path = path;
    std::ifstream in{path, std::ios::binary};
    if (!in) return;
    std::stringstream ss;
    ss << in.rdbuf();
    int bad = 0;
    g_hidden = core::HiddenThings::parse(ss.str(), &bad);
    log::info("hidden: {} read from {}{}", g_hidden.all().size(), path.string(), bad ? std::format(", {} lines skipped", bad) : "");
}

void set_numbers_path(const std::filesystem::path& path) {
    g_numbers_path = path;
    std::ifstream in{path, std::ios::binary};
    if (!in) return;
    std::stringstream ss;
    ss << in.rdbuf();
    int bad = 0;
    g_numbers = core::NameNumbers::parse(ss.str(), &bad);
    log::info("numbers: {} read from {}{}", g_numbers.size(), path.string(), bad ? std::format(", {} lines skipped", bad) : "");
}

std::string lasting_id_of(Obj a) { return hidden_id(a); }

bool hidden_by_player(Obj a) {
    if (!a || g_hidden.all().empty()) return false;
    const std::string id = hidden_id(a);
    return !id.empty() && g_hidden.find(level_name(), id);
}

// Things explore mode pings: the scanner's people, objects, exits and enemies. Not companions walking with
// the player (they'd ping all the time), not the ways up and down (explore pings those from the
// route's traversal points), not climbing holds.
const std::vector<const char*>& pingable_classes() {
    static const std::vector<const char*> k{"BP_jRPG_InteractionObject_Base_C", "BP_InteractionObjectBase_C", "BP_jRPG_NPC_Base_C",
                                            "BP_Character_Camp_Maelle_C", "BP_jRPG_MapTeleportPoint_C", "BP_jRPG_SavePointDialog_C",
                                            "BP_jRPG_Enemy_World_Base_Seamless_C"};
    return k;
}

std::optional<Pingable> pingable(Obj a, const engine::Vec3& from, bool interactable) {
    if (interactable) learn_usable(a);
    int cat = category_of(a);
    if (cat < 0 && interactable && breakable(a)) cat = kObjects;  // its own quiet sound
    if (cat != kPeople && cat != kObjects && cat != kExits && cat != kEnemies) return std::nullopt;
    if (cat == kEnemies && petank::is(a)) return std::nullopt;  // its own sounds (explore.cpp, petanks_frame)
    if (engine::bool_prop(a, "bHidden").value_or(false)) return std::nullopt;  // parity: not seen
    if ((cat == kPeople || spot_of(a)) && !talks(a)) return std::nullopt;
    const std::string cls = engine::class_name(a);
    if (cat == kObjects) {
        if (engine::is_a(a, "BP_Holds_C")) return std::nullopt;
        for (const char* part : {"ShortJumper", "Ladder", "Climb", "Rope", "Grapple"}) {
            if (cls.find(part) != std::string::npos) return std::nullopt;
        }
        if (looted_chest(a) || waiting_chest(a) || spent_crystal(a)) return std::nullopt;
    }
    if (cat == kObjects && engine::bool_prop(a, "IsBridgeEnabled").value_or(false)) return std::nullopt;  // nothing left to use
    if (cat == kObjects && doors::is_door(a) && (!doors::listed(a) || doors::state(a) == doors::State::Open)) return std::nullopt;
    const auto tp = find_target_point(a, from);
    if (!tp) return std::nullopt;
    // The world map keeps all its 71 entrances loaded: far past any ping, so not looked into.
    // A level's enemies are all loaded too.
    if ((cat == kExits || cat == kEnemies) && flat_distance(from, tp->pos) > 10000) return std::nullopt;
    // Loot: chests. The level dumps (Lumière, Spring Meadows, Goblu) place no other pickup class;
    // the glowing items on the ground are chests too (BP_Chest_Regular). To revisit if a census shows more.
    const PingKind kind = breakable(a) ? PingKind::Breakable
                          : cat == kPeople ? PingKind::Person
                          : cat == kExits ? PingKind::Exit
                          : cat == kEnemies ? PingKind::Enemy
                          : cls.find("Chest") != std::string::npos ? PingKind::Loot
                                                                   : PingKind::Thing;
    return Pingable{kind, tp->pos, label_for(a, cat)};
}

std::string offset_to(const engine::Vec3& at) {
    const auto p = player();
    return p ? offset_words(*p, at) : std::string();
}

std::optional<engine::Vec3> target_point(Obj actor, const engine::Vec3& from) {
    const auto tp = find_target_point(actor, from);
    return tp ? std::optional<engine::Vec3>(tp->pos) : std::nullopt;
}

// A world free-aim target as a sighted player would call it: an enemy group or a talking character
// by the game's own name (the Jar, the Portier), anything else by what it is ("barrel", "lamp").
std::string aim_target_name(Obj a) {
    const int cat = category_of(a);
    if (cat == kEnemies || engine::is_a(a, "BP_FreeAimTarget_Button_C")) return label_for(a, cat);
    if (std::string shown = dialogue_name(a); !shown.empty()) return shown;
    return core::world_target_word(engine::class_name(a));
}

std::string usable_name(Obj a) {
    if (!a) return {};
    learn_usable(a);
    const int cat = category_of(a);
    return cat < 0 ? std::string() : label_for(a, cat, false);
}

}  // namespace nav

}  // namespace e33::ui
