// Doors, gates and the switches that work them: what each is called and whether it's open, for the
// scanner, explore mode and the routes. Read from the game's scripts (docs/navigation.md, Doors).

#include <algorithm>
#include <cmath>
#include <format>
#include <set>

#include "core/message.h"
#include "core/strings.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"

namespace e33::ui::doors {

namespace {
using engine::Vec3;

// Walked up to and opened by hand, from one side only. The wardrobes' doors are the same class.
constexpr std::string_view kHandDoor = "BP_GPE_ManorInsideDoor_C";
// Moved by a switch, a fight or the story: something activates them, and activated is open.
constexpr std::string_view kDoubleDoor = "BP_GPE_DoubleDoors_Base_C";
constexpr std::string_view kGate = "BP_GPE_Portcullis_C";
constexpr std::string_view kBarrier = "BP_GPE_ChromaDoor_C";
// The siege towers' doors (Forgotten Battlefield, the Monolith): swing a quarter turn on a side hinge.
constexpr std::string_view kSiege = "BP_GPE_SiegeDoor_C";

// Doors whose locked side the player has tried: nothing shows it before that.
std::set<std::string> g_tried;
// The manor's rooms the player has been in (strings::manor_rooms).
std::set<size_t> g_rooms;

std::optional<Vec3> location(Obj o, std::string_view fn) {
    engine::Call c(o, fn);
    if (!c || !c.invoke()) return std::nullopt;
    return c.vec();
}

double flat(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }

std::string mesh_name(Obj a, std::string_view component) {
    Obj mesh = engine::obj_prop(engine::obj_prop(a, component), "StaticMesh");
    return mesh ? engine::name(mesh) : std::string();
}

// The game uses its gate for anything a switch moves, a hidden passage included. Only what looks
// like a gate is named as one: the manor's metal grilles.
bool looks_like_gate(Obj a) { return mesh_name(a, "DoorMesh").starts_with("SM_Grid_"); }

bool activated(Obj a) {
    engine::Call c(engine::obj_prop(a, "BP_GPE_InternalActivationComponent"), "IsActivated");
    return c && c.invoke() && c.boolean().value_or(false);
}

bool hand_door_open(Obj a) {
    engine::Call c(a, "GetObjectInteractionState");
    return c && c.invoke() && c.boolean("InteractionState").value_or(false);
}

// A gate can be several grilles in one place, each with its own switch: all of them.
std::vector<Obj> grilles(Obj gate) {
    std::vector<Obj> all;
    const auto at = location(gate, "K2_GetActorLocation");
    if (!at) return all;
    for (Obj o : engine::actors_of_class(gate, kGate)) {
        const auto there = location(o, "K2_GetActorLocation");
        if (there && flat(*at, *there) < 100 && std::fabs(at->z - there->z) < 100 && looks_like_gate(o)) all.push_back(o);
    }
    return all;
}

// Whether the player stands on the side a hand door doesn't open from: the side its own box is on.
bool on_locked_side(Obj door) {
    const auto b = route::body();
    const auto at = location(door, "K2_GetActorLocation");
    Obj box = engine::obj_prop(door, "Box_Overlapping");
    const auto side = box ? location(box, "K2_GetComponentLocation") : std::nullopt;
    if (!b || !at || !side) return false;
    return (b->feet.x - at->x) * (side->x - at->x) + (b->feet.y - at->y) * (side->y - at->y) > 0;
}
}  // namespace

bool is_door(Obj a) {
    for (auto cls : {kHandDoor, kDoubleDoor, kGate, kBarrier, kSiege}) {
        if (engine::is_a(a, cls)) return true;
    }
    return false;
}

bool is_switch(Obj a) { return engine::is_a(a, "BP_InteractionObject_Lever_C"); }

// Many switches are household objects: called what they look like, as the player would have to find
// out that they do anything.
std::string_view switch_name(Obj a) {
    const std::string mesh = mesh_name(a, "Lever");
    for (const auto& [part, word] : strings::switch_meshes) {
        if (mesh.find(part) != std::string::npos) return word;
    }
    return strings::switch_unknown;
}

bool switch_used(Obj a) { return engine::bool_prop(a, "HasActivatedGPEs").value_or(false); }

bool listed(Obj a) {
    if (engine::is_a(a, kSiege)) {
        // The Forgotten Battlefield's pair, hinged 9.4 m apart, are the two leaves of one door.
        const auto at = location(a, "K2_GetActorLocation");
        const std::string own = engine::name(a);
        for (Obj o : engine::actors_of_class(a, kSiege)) {
            const auto there = location(o, "K2_GetActorLocation");
            if (at && there && flat(*at, *there) < 1200 && std::fabs(at->z - there->z) < 200 && engine::name(o) < own) return false;
        }
        return true;
    }
    if (!engine::is_a(a, kGate)) return true;
    if (!looks_like_gate(a)) return false;
    // One entry for a gate of several grilles: the first by name.
    const std::string own = engine::name(a);
    for (Obj o : grilles(a)) {
        if (engine::name(o) < own) return false;
    }
    return true;
}

std::string_view door_name(Obj a) {
    if (engine::is_a(a, kGate)) return strings::gate;
    if (engine::is_a(a, kBarrier)) return strings::barrier;
    if (engine::is_a(a, kHandDoor) && mesh_name(a, "SM_Door_Left").find("Wardrobe") != std::string::npos) return strings::wardrobe;
    if (engine::is_a(a, kHandDoor)) {
        for (size_t i : g_rooms) {
            const auto& r = strings::manor_rooms[i];
            if (!r.door.empty() && engine::name(a).ends_with(r.door)) return r.door_name;
        }
    }
    return strings::door;
}

State state(Obj a) {
    if (engine::is_a(a, kHandDoor)) {
        if (hand_door_open(a)) return State::Open;
        return g_tried.contains(engine::name(a)) && on_locked_side(a) ? State::Locked : State::Closed;
    }
    if (engine::is_a(a, kGate)) {
        const auto all = grilles(a);
        const auto open = std::count_if(all.begin(), all.end(), activated);
        if (open > 0 && open < static_cast<std::ptrdiff_t>(all.size())) return State::Partly;
    }
    return activated(a) ? State::Open : State::Closed;
}

std::string_view state_word(Obj a) {
    switch (state(a)) {
        case State::Open: return strings::door_open;
        case State::Partly: return strings::gate_partly_open;
        case State::Locked: return strings::door_locked;
        case State::Closed: break;
    }
    return strings::door_closed;
}

// The door's own test (OnInteractionRequested): pressed from inside its box, it only rattles.
void on_interact(Obj active, Obj pawn) {
    if (!active || !engine::is_a(active, kHandDoor) || hand_door_open(active)) return;
    engine::Call in(engine::obj_prop(active, "Box_Overlapping"), "IsOverlappingActor");
    if (!in) return;
    in.obj_arg("Other", pawn);
    if (!in.invoke() || !in.boolean().value_or(false)) return;
    g_tried.insert(engine::name(active));
    log::write("nav", std::format("{} tried from its locked side", engine::name(active)));
    speech::speak(strings::door_locked, speech::Kind::Answer);
}

// The end of an opening or closing movement, the first moment the way is clear (or shut).
void on_moved(Obj a) {
    if (!is_door(a)) return;
    const auto b = route::body();
    const auto at = location(a, "K2_GetActorLocation");
    if (at && state(a) != State::Open) route::shut_at(*at);
    route::ground_changed(a);
    if (!b || !at) return;
    if (engine::is_a(a, kSiege) && !listed(a)) return;  // the other leaf says it
    const double d = flat(b->feet, *at);
    const bool known = !engine::is_a(a, kGate) || looks_like_gate(a);
    const std::string_view word = known ? state_word(a) : std::string_view();
    log::write("nav", std::format("moved: {} [{}], {} {}, {:.0f} m away", engine::name(a), engine::class_name(a), known ? door_name(a) : "not a gate by its looks",
                                  word, d / 100));
    // Something else a switch moved (a bookcase) is only said when it's right there to see.
    if (d > (known ? 3000 : 1000)) return;
    core::MessageBuilder mb;
    if (known) mb.add(door_name(a)).add(word);
    else mb.add(strings::something_moved);
    if (d > 300) mb.add(nav::offset_to(*at));
    speech::speak(mb.build(), speech::Kind::Event);
}

std::vector<Obj> all(Obj pawn) {
    std::vector<Obj> out;
    for (auto cls : {kHandDoor, kDoubleDoor, kGate, kBarrier, kSiege}) {
        for (Obj a : engine::actors_of_class(pawn, cls)) {
            if (!engine::bool_prop(a, "bHidden").value_or(false) && listed(a)) out.push_back(a);
        }
    }
    return out;
}

std::vector<Way> ways(Obj a) {
    // A siege door's bounds take in its gears and the tower's walls: no telling its two sides from them.
    if (state(a) == State::Open || engine::is_a(a, kSiege)) return {};
    const auto at = location(a, "K2_GetActorLocation");
    if (!at) return {};
    auto beside = [](const Vec3& c, double ux, double uy, double d) { return Vec3{c.x + ux * d, c.y + uy * d, c.z}; };
    if (engine::is_a(a, kHandDoor)) {
        if (door_name(a) == strings::wardrobe) return {};
        Obj box = engine::obj_prop(a, "Box_Overlapping");
        const auto side = box ? location(box, "K2_GetComponentLocation") : std::nullopt;
        if (!side) return {};
        // The box covers the side it doesn't open from. A box over the doorway itself (one of the
        // manor's twenty) covers both: nobody opens that one by hand.
        const double dx = side->x - at->x, dy = side->y - at->y, d = std::hypot(dx, dy);
        if (d < 100) return {};
        const Vec3 locked = beside(*at, dx / d, dy / d, 130), opening = beside(*at, -dx / d, -dy / d, 130);
        return {{opening, locked, false}, {locked, opening, true}};
    }
    engine::Call b(a, "GetActorBounds");
    if (b) b.bool_arg("bOnlyCollidingComponents", true);
    if (!b || !b.invoke()) return {};
    const auto mid = b.vec("Origin"), e = b.vec("BoxExtent");
    // Across its thin side. One that stands at an angle to the axes has none: not guessed at.
    if (!mid || !e || std::max(e->x, e->y) < 40 || std::min(e->x, e->y) > 0.6 * std::max(e->x, e->y)) return {};
    const bool thin_x = e->x < e->y;
    const double d = std::min(e->x, e->y) + 90;
    const Vec3 foot{mid->x, mid->y, mid->z - e->z};
    const Vec3 p = beside(foot, thin_x, !thin_x, d), q = beside(foot, -(thin_x ? 1.0 : 0.0), -(thin_x ? 0.0 : 1.0), d);
    return {{p, q, true}, {q, p, true}};
}

std::string_view behind(Obj a) {
    if (engine::is_a(a, kGate)) return strings::behind_gate;
    if (engine::is_a(a, kBarrier)) return strings::behind_barrier;
    return strings::behind_door;
}

// The manor's rooms by what they are. The level names no areas; these are where its own arrival points
// stand (Level.SpawnPoint.Manor.*, 2026-12-20). Those tags carry names that give the story away, so
// only the kind of room is said, and only to a player who is in it.
void rooms_frame(const Vec3& feet) {
    static engine::Ref world;
    static bool manor = false;
    if (const auto w = engine::ref(engine::world()); !(w == world)) {
        world = w;
        manor = engine::name(engine::world()) == "Manor_Main_WP";
    }
    if (!manor) return;
    auto near = [&](size_t i, double across, double up) {
        const auto& r = strings::manor_rooms[i];
        return std::hypot(feet.x - r.x, feet.y - r.y) < across && std::fabs(feet.z - r.z) < up;
    };
    static int inside = -1;
    if (inside >= 0 && near(static_cast<size_t>(inside), 700, 200)) return;
    inside = -1;
    for (size_t i = 0; i < strings::manor_rooms.size(); ++i) {
        if (!near(i, 450, 150)) continue;
        const auto& r = strings::manor_rooms[i];
        // The kitchen's spot is 1.7 m behind its door: near isn't in.
        const auto b = route::body();
        if (!b || !route::in_sight(*b, {r.x, r.y, r.z + 100}, {})) continue;
        inside = static_cast<int>(i);
        g_rooms.insert(i);
        log::write("nav", std::format("in a room: {}", r.name));
        speech::speak(r.name, speech::Kind::Event);
        return;
    }
}

// The room a thing is in, if the player has been there: near the room's spot and in plain view of it.
std::string_view room_of(const Vec3& at, Obj thing) {
    if (g_rooms.empty() || engine::name(engine::world()) != "Manor_Main_WP") return {};
    auto b = route::body();
    for (size_t i : g_rooms) {
        const auto& r = strings::manor_rooms[i];
        if (!b || std::hypot(at.x - r.x, at.y - r.y) > 800 || std::fabs(at.z - r.z) > 200) continue;
        b->feet = {r.x, r.y, r.z};
        if (route::in_sight(*b, at, thing)) return r.name;
    }
    return {};
}

// A shut door within reach of where a route gives out: worth naming, whether or not it's the cause.
std::optional<Near> shut_near(const Vec3& feet, Obj pawn) {
    std::optional<Near> best;
    double best_d = 400;
    for (auto cls : {kHandDoor, kDoubleDoor, kGate, kBarrier, kSiege}) {
        for (Obj a : engine::actors_of_class(pawn, cls)) {
            const auto at = location(a, "K2_GetActorLocation");
            if (!at || std::fabs(at->z - feet.z) > 250) continue;
            const double d = flat(feet, *at);
            if (d >= best_d || engine::bool_prop(a, "bHidden").value_or(false) || !listed(a) || state(a) == State::Open) continue;
            best_d = d;
            best = Near{engine::ref(a), core::MessageBuilder().add(door_name(a)).add(state_word(a)).add(nav::offset_to(*at)).build()};
        }
    }
    return best;
}

std::optional<nav::TargetShape> shape(Obj a) {
    if (engine::is_a(a, kHandDoor)) return std::nullopt;  // its prompt's place does
    engine::Call b(a, "GetActorBounds");
    if (b) b.bool_arg("bOnlyCollidingComponents", true);
    if (!b || !b.invoke()) return std::nullopt;
    const auto at = b.vec("Origin"), e = b.vec("BoxExtent");
    if (!at || !e || e->x + e->y < 25) return std::nullopt;
    // Solid while shut: arriving is standing at it. An open gate has slid its own height away.
    return nav::TargetShape{*at, std::max(e->x, e->y) + 100, 3 * e->z + 100};
}

}  // namespace e33::ui::doors
