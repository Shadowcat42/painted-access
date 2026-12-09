// Navigation in the explorable world: a scanner that lists nearby people, objects, exits and
// enemies by distance and direction, guided walking along the navmesh path to the chosen one, and
// optional auto-walk there. Directions are relative to the camera, because the left stick moves
// the character relative to the camera.
//
// Categories come from the game's base classes (SDK, build 2025-12-01). Level-specific Blueprints
// weren't loaded when the SDK was dumped, so the first scan in each level logs a census of the
// Blueprint actor classes near the player ([census] lines) to refine the categories from.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <map>
#include <numbers>
#include <string>
#include <unordered_map>
#include <vector>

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

std::optional<TargetPoint> target_point(Obj a, const Vec3& from) {
    Obj top = engine::obj_prop(a, "TopInteractionPromptLocation");
    Obj bottom = engine::obj_prop(a, "BottomInteractionPromptLocation");
    if (top && bottom) {
        const auto t = component_location(top), b = component_location(bottom);
        if (t && b) {
            return std::fabs(t->z - from.z) <= std::fabs(b->z - from.z) ? TargetPoint{*t, 1} : TargetPoint{*b, 2};
        }
    }
    if (Obj prompt = engine::obj_prop(a, "InteractionPromptLocation")) {
        if (auto v = component_location(prompt)) return TargetPoint{*v, 0};
    }
    if (auto v = location_of(a)) return TargetPoint{*v, 0};
    return std::nullopt;
}

struct Player {
    Obj controller;
    Obj pawn;
    Vec3 pos;
    double yaw = 0;  // camera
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
    p.yaw = engine::number_field(engine::struct_prop(p.controller, "ControlRotation"), "Yaw").value_or(0);
    return p;
}

double flat_distance(const Vec3& a, const Vec3& b) { return std::hypot(b.x - a.x, b.y - a.y); }

std::string offset_words(const Player& p, const Vec3& to) {
    return core::describe_offset(to.x - p.pos.x, to.y - p.pos.y, to.z - p.pos.z, p.yaw);
}

// ---- Categories ----

enum Category { kEverything = 0, kPeople, kObjects, kExits, kEnemies, kCategoryCount };
static_assert(kCategoryCount == strings::categories.size());

std::unordered_map<void*, int> g_class_category;  // UClass* -> category, or -1

int category_of(Obj o) {
    Obj cls = engine::class_of(o);
    if (auto it = g_class_category.find(cls.p); it != g_class_category.end()) return it->second;
    int cat = -1;
    if (engine::is_a(o, "BP_jRPG_Enemy_World_Base_Seamless_C")) cat = kEnemies;
    else if (engine::is_a(o, "BP_jRPG_NPC_Base_C") || engine::is_a(o, "BP_Pawn_AICompanion_C") ||
             engine::is_a(o, "BP_Character_Camp_Maelle_C")) cat = kPeople;  // AI companions walk with or lead the player
    else if (engine::is_a(o, "BP_jRPG_MapTeleportPoint_C")) cat = kExits;
    else if (engine::is_a(o, "BP_jRPG_InteractionObject_Base_C") || engine::is_a(o, "BP_InteractionObjectBase_C") ||
             engine::is_a(o, "BP_GameActionTriggerZone_C")) cat = kObjects;  // trigger zones: "get close" story beats
    if (cat < 0 && engine::is_a(o, "Actor")) {
        // Ways up and down: short jumps (interact to hop a ledge), ladders, climbs, ropes.
        const std::string cn = engine::class_name(o);
        for (const char* part : {"ShortJumper", "Ladder", "Climb", "Rope", "Grapple", "Jump"}) {
            if (cn.find(part) != std::string::npos && cn.ends_with("_C")) cat = kObjects;
        }
    }
    g_class_category.emplace(cls.p, cat);
    return cat;
}

// Placed actors are usually auto-named after their base class ("BP_NPC_Dialogue_Empty_C_UAID_..."),
// while the class itself is specific ("BP_NPC_Dialogue_Empty_Gardens_GustaveFlower_C"). Use the
// class name then; a designer-chosen instance name otherwise.
std::string actor_name(Obj a) {
    const std::string n = engine::name(a);
    return core::readable_name(n.find("_C_") != std::string::npos ? engine::class_name(a) : n);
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
            mb.add(row && *row != "None" ? core::readable_name(*row) : actor_name(a));
            mb.add_if(engine::bool_prop(a, "Boss_").value_or(false), strings::boss);
            break;
        }
        case kObjects: {
            mb.add(actor_name(a));
            const std::string prompt = engine::text_prop(a, "PromptText").value_or("");
            mb.add(prompt);
            mb.add_if(!engine::bool_prop(a, "InteractionEnabled").value_or(true), strings::unavailable);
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

struct CensusCtx {
    Obj world;
    Vec3 pos;
    std::map<std::string, std::pair<int, Obj>> classes;  // class -> count, a sample
};

void census(const Player& p, Obj world) {
    CensusCtx ctx{world, p.pos, {}};
    engine::for_each_object(
        [](Obj o, void* vctx) {
            auto& c = *static_cast<CensusCtx*>(vctx);
            const std::string cls = engine::class_name(o);
            if (!cls.ends_with("_C") || engine::name(o).starts_with("Default__")) return true;
            if (!engine::is_a(o, "Actor") || !in_world(o, c.world)) return true;
            const auto pos = location_of(o);
            if (!pos || flat_distance(c.pos, *pos) > 6000) return true;
            auto& e = c.classes[cls];
            if (e.first++ == 0) e.second = o;
            return true;
        },
        &ctx);
    log::write("census", std::format("{} Blueprint actor classes within 60 m in {}; player at {:.0f} {:.0f} {:.0f}",
                                     ctx.classes.size(), engine::name(world), p.pos.x, p.pos.y, p.pos.z));
    Obj navsys = engine::obj_prop(world, "NavigationSystem");
    log::write("census", std::format("navigation system {} [{}], navmesh objects {}, nav data in it {}", engine::name(navsys),
                                     engine::class_name(navsys), engine::find_objects_of_class("RecastNavMesh").size(),
                                     engine::obj_array_prop(navsys, "NavDataSet").size()));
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
};

int g_category = kEverything;
std::vector<Item> g_items;
engine::Ref g_selected;
std::string g_selected_name;
int g_selected_category = -1;

constexpr double kScanRange = 15000;  // 150 m
constexpr size_t kMaxItems = 50;

struct ScanCtx {
    Obj world;
    std::vector<Obj> found;
};

void scan(const Player& p) {
    Obj world = current_world();
    // Once per level, and again whenever the player has moved 40 m from the last census.
    if (engine::ref(world) != g_census_world || flat_distance(p.pos, g_census_pos) > 4000) {
        g_census_world = engine::ref(world);
        g_census_pos = p.pos;
        census(p, world);
    }
    ScanCtx ctx{world, {}};
    engine::for_each_object(
        [](Obj o, void* vctx) {
            auto& c = *static_cast<ScanCtx*>(vctx);
            if (category_of(o) < 0 || engine::name(o).starts_with("Default__")) return true;
            if (in_world(o, c.world)) c.found.push_back(o);
            return true;
        },
        &ctx);

    g_items.clear();
    for (Obj a : ctx.found) {
        const int cat = category_of(a);
        if (g_category != kEverything && cat != g_category) continue;
        const auto tp = target_point(a, p.pos);
        if (!tp) continue;
        const double d = flat_distance(p.pos, tp->pos);
        if (d > kScanRange) continue;
        // Hidden actors are kept: the intro's Maelle is flagged hidden yet is the one to walk to.
        // Logged, to learn which hidden ones are clutter.
        if (engine::bool_prop(a, "bHidden").value_or(false)) {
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
        if (g_items[i].ref == g_selected) return static_cast<int>(i);
    }
    return -1;
}

std::string describe_item(const Player& p, const Item& it) {
    Obj a = engine::resolve(it.ref);
    const auto tp = a ? target_point(a, p.pos) : std::nullopt;
    core::MessageBuilder mb;
    mb.add(it.name);
    if (tp) mb.add(offset_words(p, tp->pos));
    return mb.build();
}

void select(const Player& p, int index, bool with_category) {
    std::string text;
    if (with_category) text = strings::category(strings::categories[static_cast<size_t>(g_category)], g_items.size());
    if (index >= 0 && index < static_cast<int>(g_items.size())) {
        const Item& it = g_items[static_cast<size_t>(index)];
        g_selected = it.ref;
        g_selected_name = it.name;
        g_selected_category = it.category;
        core::MessageBuilder mb;
        mb.add(text);
        mb.add(describe_item(p, it));
        mb.add(strings::position(index, static_cast<int>(g_items.size())));
        text = mb.build();
    }
    speech::speak(text, true);
}

// ---- Guided walking and auto-walk ----

struct Guide {
    bool active = false;
    bool walking = false;  // auto-walk: the game moves the character
    engine::Ref target;
    std::string name;
    std::vector<Vec3> path;
    size_t next = 0;
    bool said_no_path = false;
    bool logged_path = false;
    bool usable = false;  // something to interact with on arrival
    bool partial = false;  // the last route found stopped short of the target (logged once)
    core::DirectionGate gate;
    Clock::time_point last_path{}, last_progress{};
    double best_distance = 0;
} g_guide;

// "yes", "no" or "?" from a bool-returning function, for the log.
std::string flag(Obj o, std::string_view fn) {
    engine::Call c(o, fn);
    if (!c.invoke()) return "?";
    const auto v = c.boolean();
    return v ? (*v ? "yes" : "no") : "?";
}

// The nearest point on the navmesh within a box of the given half-size around v.
std::optional<Vec3> on_navmesh(const Player& p, const Vec3& v, const Vec3& extent) {
    engine::Call c = engine::Call::on_class("NavigationSystemV1", "K2_ProjectPointToNavigation");
    c.obj_arg("WorldContextObject", p.pawn).vec_arg("Point", v).vec_arg("QueryExtent", extent);
    if (!c.invoke() || !c.boolean().value_or(false)) return std::nullopt;
    return c.vec("ProjectedLocation");
}

// Tight box first, so we land on the floor we mean rather than a walkway or ledge above it; then a
// wide one for points that aren't near any floor at all.
std::optional<Vec3> on_navmesh(const Player& p, const Vec3& v, const Vec3& tight, const Vec3& wide) {
    if (auto r = on_navmesh(p, v, tight)) return r;
    return on_navmesh(p, v, wide);
}

// A route ending further than this from the target falls short of it (navmesh doesn't join up:
// a jump, climb, rope or ladder, or the target is off the walkable area).
constexpr double kPartialCm = 300;

std::vector<Vec3> find_path(const Player& p, const Vec3& to_raw, bool* partial) {
    // Query between points on the navmesh itself: the player's position is the capsule's centre,
    // about a metre above the floor, and an object's position can be inside a wall or prop.
    // The player's floor is searched from the feet, only a little up: projecting from the capsule
    // with a tall box snapped onto a walkway 2.5 m overhead.
    const Vec3 feet{p.pos.x, p.pos.y, p.pos.z - 90};
    const Vec3 from = on_navmesh(p, feet, Vec3{100, 100, 100}, Vec3{200, 200, 500}).value_or(p.pos);
    const Vec3 to = on_navmesh(p, to_raw, Vec3{150, 150, 200}, Vec3{200, 200, 500}).value_or(to_raw);
    engine::Call c = engine::Call::on_class("NavigationSystemV1", "FindPathToLocationSynchronously");
    c.obj_arg("WorldContextObject", p.pawn).vec_arg("PathStart", from).vec_arg("PathEnd", to).obj_arg("PathfindingContext", p.pawn);
    if (!c.invoke()) {
        log::warn("nav: FindPathToLocationSynchronously could not be called");
        return {};
    }
    Obj path = c.obj();
    std::vector<Vec3> pts;
    for (const auto& s : engine::struct_array_prop(path, "PathPoints")) {
        if (auto v = engine::vector_field(s)) pts.push_back(*v);
    }
    if (pts.size() < 2) {
        log::write("nav", std::format("path from {:.0f} {:.0f} {:.0f} to {:.0f} {:.0f} {:.0f}: {}, {} points, valid {}, partial {}, length {}",
                                      from.x, from.y, from.z, to.x, to.y, to.z, path ? "path object" : "no path object", pts.size(),
                                      flag(path, "IsValid"), flag(path, "IsPartial"),
                                      engine::call_number(path, "GetPathLength", "ReturnValue").value_or(-1)));
        // Why: are the ends on the navmesh at all, and does the query work without the player as context?
        static int diagnosed = 0;
        if (diagnosed++ < 3) {
            auto project = [&](const Vec3& v) {
                engine::Call pc = engine::Call::on_class("NavigationSystemV1", "K2_ProjectPointToNavigation");
                pc.obj_arg("WorldContextObject", p.pawn).vec_arg("Point", v).vec_arg("QueryExtent", Vec3{200, 200, 500});
                if (!pc.invoke()) return std::string("call failed");
                const auto r = pc.vec("ProjectedLocation");
                return pc.boolean().value_or(false) && r ? std::format("on navmesh at {:.0f} {:.0f} {:.0f}", r->x, r->y, r->z)
                                                         : std::string("not on navmesh");
            };
            engine::Call c2 = engine::Call::on_class("NavigationSystemV1", "FindPathToLocationSynchronously");
            c2.obj_arg("WorldContextObject", p.pawn).vec_arg("PathStart", p.pos).vec_arg("PathEnd", to);
            const size_t n2 = c2.invoke() ? engine::struct_array_prop(c2.obj(), "PathPoints").size() : 0;
            log::write("nav", std::format("  start {}; end {}; without player context {} points", project(p.pos), project(to), n2));
        }
        return {};
    }
    const Vec3& last = pts.back();
    *partial = flat_distance(last, to_raw) > kPartialCm || std::fabs(last.z - to_raw.z) > kPartialCm;
    return pts;
}


// Auto-walk pushes the left stick for the player (input layer), towards the next path point
// relative to the camera, exactly as a player would. The engine's own "move to" (SimpleMoveToLocation)
// did nothing for the player character.
void stop_guide(const Player*, std::string_view say) {
    if (g_guide.walking) input::set_walk_stick(false);
    g_guide = Guide{};
    if (!say.empty()) speech::speak(say, true);
}

void start_guide(const Player& p, bool walking) {
    Obj target = engine::resolve(g_selected);
    if (!target) {
        speech::speak(g_selected.p ? strings::target_gone : strings::nothing_selected, true);
        return;
    }
    (void)p;
    if (g_guide.walking) input::set_walk_stick(false);
    g_guide = Guide{};
    g_guide.active = true;
    g_guide.walking = walking;
    g_guide.target = g_selected;
    g_guide.name = g_selected_name;
    // Trigger zones sit in Objects but only need walking into; there is nothing to press.
    g_guide.usable = (g_selected_category == kObjects || g_selected_category == kPeople) &&
                     !engine::is_a(target, "BP_GameActionTriggerZone_C");
    g_guide.last_progress = Clock::now();
    g_guide.best_distance = 1e18;
    log::write("nav", std::format("{} to {}", walking ? "auto-walk" : "guide", g_guide.name));
    speech::speak(walking ? strings::walking_to(g_guide.name) : strings::guiding_to(g_guide.name), true);
}

void guide_tick(const Player& p) {
    Obj target = engine::resolve(g_guide.target);
    const auto tp = target ? target_point(target, p.pos) : std::nullopt;
    const auto tpos = tp ? std::optional<Vec3>(tp->pos) : std::nullopt;
    if (!tpos) {
        stop_guide(&p, strings::target_gone);
        return;
    }
    const auto now = Clock::now();
    const double d = flat_distance(p.pos, *tpos);
    if (d < 200 && std::fabs(tpos->z - p.pos.z) < 300) {
        // No "Square to interact" of our own: the game's interaction prompt is read when it
        // appears, with its button, which said the same thing twice.
        const std::string name = g_guide.name;
        log::write("nav", std::format("arrived at {}", name));
        stop_guide(&p, strings::arrived(name));
        return;
    }

    if (g_guide.walking) {
        if (input::take_stick_override()) {
            log::write("nav", "auto-walk cancelled: the player moved the stick");
            stop_guide(&p, strings::stopped);
            return;
        }
        if (g_guide.best_distance - d > 50) {
            g_guide.best_distance = d;
            g_guide.last_progress = now;
        }
        if (now - g_guide.last_progress > std::chrono::seconds(4)) {
            log::write("nav", std::format("auto-walk made no progress; {:.0f} cm left", d));
            stop_guide(&p, strings::walk_stuck);
            return;
        }
    }

    if (g_guide.path.empty() || now - g_guide.last_path > std::chrono::seconds(3)) {
        g_guide.last_path = now;
        bool partial = false;
        g_guide.path = find_path(p, *tpos, &partial);
        g_guide.next = 1;
        if (!g_guide.path.empty() && (!g_guide.logged_path || partial != g_guide.partial)) {
            g_guide.logged_path = true;
            std::string pts;
            for (const auto& v : g_guide.path) pts += std::format(" ({:.0f} {:.0f} {:.0f})", v.x, v.y, v.z);
            log::write("nav", std::format("{} path from {:.0f} {:.0f} {:.0f} to {:.0f} {:.0f} {:.0f}:{}", partial ? "partial" : "full",
                                          p.pos.x, p.pos.y, p.pos.z, tpos->x, tpos->y, tpos->z, pts));
        }
        // A route that stops short is no use: the navmesh here only covers patches (it's built for
        // the AI, not the player), and a stub of a route led the player into a dead end where
        // pointing straight had always worked. Use a route only when it reaches the target.
        g_guide.partial = partial;
        if (partial) g_guide.path.clear();
        if (g_guide.path.empty()) {
            g_guide.path = {p.pos, *tpos};
            if (!g_guide.said_no_path) {
                g_guide.said_no_path = true;
                log::write("nav", "no navmesh path; pointing straight");
                speech::speak(strings::no_path, false);
            }
        }
    }
    // Aim at the first route point at least 2.5 m away, so the direction doesn't swing round as we
    // pass a point. Past the route's end, aim at the target itself rather than circling the last point.
    const auto& path = g_guide.path;
    while (g_guide.next < path.size() && flat_distance(p.pos, path[g_guide.next]) < 250) ++g_guide.next;
    Vec3 aim = *tpos;
    double remaining = d;
    if (g_guide.next < path.size()) {
        aim = path[g_guide.next];
        remaining = flat_distance(p.pos, aim);
        for (size_t i = g_guide.next; i + 1 < path.size(); ++i) remaining += flat_distance(path[i], path[i + 1]);
    }
    const double bearing = core::relative_bearing(aim.x - p.pos.x, aim.y - p.pos.y, p.yaw);
    if (g_guide.walking) {
        // Stick up is the camera's forward; right is positive bearing.
        const double rad = bearing * std::numbers::pi / 180.0;
        input::set_walk_stick(true, static_cast<float>(std::sin(rad)), static_cast<float>(std::cos(rad)));
        return;
    }
    const auto ms = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
    const int sector = g_guide.gate.update(ms, bearing);
    if (sector >= 0) {
        // Distance along the route, not as the crow flies.
        speech::speak(std::format("{}, {}", strings::directions[static_cast<size_t>(sector)],
                                  strings::metres(static_cast<int>(std::lround(remaining / 100)))),
                      true);
    }
}

}  // namespace

namespace nav {

void on_command(Command c) {
    const auto p = player();
    if (!p) {
        speech::speak(strings::not_in_world, true);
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
            Obj a = engine::resolve(g_selected);
            const auto tp = a ? target_point(a, p->pos) : std::nullopt;
            const auto pos = tp ? std::optional<Vec3>(tp->pos) : std::nullopt;
            if (!pos) {
                speech::speak(g_selected.p ? strings::target_gone : strings::nothing_selected, true);
                break;
            }
            log::write("nav", std::format("where: player {:.0f} {:.0f} {:.0f}, target {} at {:.0f} {:.0f} {:.0f}, camera yaw {:.0f}",
                                          p->pos.x, p->pos.y, p->pos.z, engine::name(a), pos->x, pos->y, pos->z, p->yaw));
            core::MessageBuilder mb;
            mb.add(g_selected_name);
            mb.add(offset_words(*p, *pos));
            speech::speak(mb.build(), true);
            break;
        }
        case Command::Guide:
            if (g_guide.active && !g_guide.walking) stop_guide(&*p, strings::stopped);
            else start_guide(*p, false);
            break;
        case Command::AutoWalk:
            if (g_guide.active && g_guide.walking) stop_guide(&*p, strings::stopped);
            else start_guide(*p, true);
            break;
        case Command::Stop:
            stop_guide(&*p, strings::stopped);
            break;
        case Command::Facing:
            speech::speak(strings::facing(strings::compass_points[static_cast<size_t>(core::compass_sector(p->yaw))]), true);
            break;
        default:
            break;
    }
}

void on_screen_activated(Obj screen) {
    if (!g_guide.walking) return;
    // Pop-ups that leave the player walking.
    for (const char* cls : {"WBP_HUD_LevelNameAnnounce_C", "WBP_ExplorationPrompt_C", "WBP_TutorialHint_C", "WBP_Loot_Base_C"}) {
        if (engine::is_a(screen, cls)) return;
    }
    log::write("nav", std::format("auto-walk stopped: {} opened", engine::class_name(screen)));
    stop_guide(nullptr, {});
}

void tick() {
    if (!g_guide.active) return;
    const auto p = player();
    if (!p) {
        stop_guide(nullptr, {});
        return;
    }
    guide_tick(*p);
}

}  // namespace nav

}  // namespace e33::ui
