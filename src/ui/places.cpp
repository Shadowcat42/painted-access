// Named places, for a sense of where one is in a level (docs/navigation.md, "Places").
//
// The game names a level's areas only through its expedition flags: each flag has a tag, and the level
// table (DT_LevelData) a name for each tag, shown in the flag's menu and its travel list. So a flag gets
// its area's name here once the player has used it, and those flags are the level's landmarks. Which are
// used is the game's own list (UnlockedSpawnPoints), so it holds for earlier sessions too. The flag's
// "Activated" is something else: whether its pole is shown.
//
// Exits count as places once they've been in sight, used, or listed by the scanner. Where they are is kept in
// data\places.txt: the game loads a level in parts, so a used flag far off isn't there to ask, and after
// every reload they were missing from the list until the player came near again (2026-12-30).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "core/marks.h"
#include "core/message.h"
#include "core/nav_math.h"
#include "core/places.h"
#include "core/strings.h"
#include "core/ways.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"

namespace e33::ui::places {

namespace {

using engine::Vec3;

constexpr const char* kFlag = "BP_jRPG_SavePointDialog_C";
constexpr const char* kExit = "BP_jRPG_MapTeleportPoint_C";
constexpr uint64_t kTickMs = 250;
constexpr uint64_t kGatherMs = 2000;
constexpr double kExitRange = 5000;       // cm: how far off an exit is looked for
constexpr uint64_t kArrivingMs = 5000;    // from the player's first moment in a level: the exit beside them is the one they came by
constexpr double kLinkRange = 2000;       // ropes, ladders and doors, as explore's pings
constexpr double kGrappleRange = 3000;
constexpr double kWaysHold = 300;         // cm from where the ways on were worked out
constexpr uint64_t kWaysWaitMs = 5000;    // asked for, and not known yet

uint64_t now_ms() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

engine::Ref g_world;
std::vector<Place> g_places;
bool g_say_flags = true;    // [speech] say_flags
core::HiddenThings g_kept;  // of every level
std::filesystem::path g_kept_path;
uint64_t g_restored = 0;
uint64_t g_arrived = 0;  // when the player was first in this level
core::NearestPlace g_nearest;
uint64_t g_gathered = 0;
uint64_t g_ways_asked = 0;  // "where am I" was answered without the ways on: they follow

// ---- Names ----

struct Level {
    std::string asset;                         // the level's file name, as the game's lists have it
    std::string name;                          // as shown on arrival
    std::map<std::string, std::string> areas;  // flag tag -> name
};
Level g_level;
bool g_level_read = false;
uint64_t g_level_tried = 0;

// The level's row, found as the game does (FindLevelDataByLevelFile): by the level's file name.
const Level& level(Obj pawn) {
    if (g_level_read || (g_level_tried && now_ms() - g_level_tried < 10000)) return g_level;
    g_level_tried = now_ms();
    Obj w = engine::world();
    if (!w) return g_level;
    g_level.asset = engine::name(w);
    engine::Call c = engine::Call::on_class("FL_jRPG_CustomFunctionLibrary_C", "GetLevelDataDT");
    if (!c || !c.obj_arg("__WorldContext", pawn).invoke()) {
        log::warn("places: the level table can't be asked for");
        return g_level;
    }
    const auto rows = engine::data_table_rows(c.obj());
    for (const auto& row : rows) {
        if (engine::name_field(row, "LevelAssetName").value_or("") != g_level.asset) continue;
        g_level.name = engine::text_field(row, "DisplayName").value_or("");
        for (auto& [tag, name] : engine::tag_text_map_field(row, "SubAreas")) g_level.areas[tag] = name;
        g_level_read = true;
        break;
    }
    log::write("places", g_level_read ? std::format("{}: \"{}\", {} named areas", g_level.asset, g_level.name, g_level.areas.size())
                                      : std::format("{} isn't among the level table's {} rows", g_level.asset, rows.size()));
    return g_level;
}

std::string tag_of(Obj flag) { return engine::name_field(engine::struct_prop(flag, "SpawnPointTag"), "TagName").value_or("None"); }

// The tags of the flags used in this level. Read at most once a second.
const std::set<std::string>& used_tags(Obj pawn) {
    static std::set<std::string> tags;
    static uint64_t at = 0;
    static engine::Ref world;
    const auto w = engine::ref(engine::world());
    if (at && now_ms() - at < 1000 && w == world) return tags;
    at = now_ms();
    world = w;
    std::set<std::string> now;
    Obj gi = engine::obj_prop(engine::world(), "OwningGameInstance");
    const auto here = engine::name_struct_map_find(gi, "UnlockedSpawnPoints", level(pawn).asset);
    for (const auto& t : engine::struct_array_field(here, "SpawnPointTags")) now.insert(engine::name_field(t, "TagName").value_or("None"));
    if (now != tags) {
        std::string line;
        for (const auto& t : now) line += " " + t;
        log::write("places", "flags used here:" + (line.empty() ? std::string(" none") : line));
        tags = std::move(now);
    }
    return tags;
}

// ---- What's known ----

// Writes down where a place is, if that's new.
void remember(const Place& p) {
    const std::string world = engine::name(engine::world());
    if (world.empty() || p.id.empty()) return;
    if (const auto* k = g_kept.find(world, p.id); k && std::hypot(k->x - p.at.x, k->y - p.at.y, k->z - p.at.z) < 100 && k->name == p.name) return;
    g_kept.add({world, p.id, p.at.x, p.at.y, p.at.z, p.name});
    std::ofstream out{g_kept_path, std::ios::binary | std::ios::trunc};
    out << g_kept.text("known places");
    out.flush();
    if (!out) log::error("places: could not write {}", g_kept_path.string());
}

void keep(Place p) {
    remember(p);
    const auto it = std::find_if(g_places.begin(), g_places.end(), [&](const Place& o) { return o.id == p.id; });
    if (it != g_places.end()) {
        *it = std::move(p);
        return;
    }
    log::write("places", std::format("new place: {} ({}) at {:.0f} {:.0f} {:.0f}", p.name, p.id, p.at.x, p.at.y, p.at.z));
    g_places.push_back(std::move(p));
}

// Places of this level known from before whose actors aren't loaded. A flag only if it's used in the save being played.
void restore(Obj pawn) {
    const Level& l = level(pawn);
    if (!g_level_read) return;
    const auto& used = used_tags(pawn);
    for (const auto& k : g_kept.all()) {
        if (k.level != l.asset || knows(k.id)) continue;
        const auto area = l.areas.find(k.id);
        const bool flag = area != l.areas.end();
        if (flag && (!used.contains(k.id) || area->second.empty())) continue;
        log::write("places", std::format("known from before: {} ({}) at {:.0f} {:.0f} {:.0f}", flag ? area->second : k.name, k.id, k.x, k.y, k.z));
        g_places.push_back({k.id, flag ? area->second : k.name, {k.x, k.y, k.z}, {}, flag});
    }
}

std::string exit_id(Obj a) {
    const std::string id = nav::lasting_id_of(a);
    return id.empty() ? engine::name(a) : id;
}

void gather(const route::Body& b) {
    const auto& used = used_tags(b.pawn);
    for (Obj a : engine::actors_of_class(b.pawn, kFlag)) {
        const std::string tag = tag_of(a);
        if (!used.contains(tag)) continue;
        const auto& areas = level(b.pawn).areas;
        const auto name = areas.find(tag);
        const auto at = nav::target_point(a, b.feet);
        if (name == areas.end() || name->second.empty() || !at) continue;
        keep({tag, name->second, *at, engine::ref(a), true});
    }
    for (Obj a : engine::actors_of_class(b.pawn, kExit)) {
        const std::string id = exit_id(a);
        if (const auto it = std::find_if(g_places.begin(), g_places.end(), [&](const Place& p) { return p.id == id; }); it != g_places.end()) {
            it->actor = engine::ref(a);  // it may have loaded since
            if (const auto p = nav::pingable(a, b.feet); p && p->name != it->name) {  // kept under an older name
                it->name = p->name;
                remember(*it);
            }
            continue;
        }
        const auto p = nav::pingable(a, b.feet);
        if (!p || std::hypot(p->at.x - b.feet.x, p->at.y - b.feet.y) > kExitRange || !route::exit_in_sight(b, p->at, a)) continue;
        keep({id, p->name, p->at, engine::ref(a), false});
    }
}

// Going through an exit is finding it, whatever the sight check says of it. Looked for even while the controls are
// held, as they are on arrival and on leaving.
void used_exits(const route::Body& b) {
    const uint64_t now = now_ms();
    if (!g_arrived) g_arrived = now;
    struct Unknown {
        engine::Ref actor;
        Vec3 foot;
        double radius, half_height;
    };
    static std::vector<Unknown> unknown;
    static uint64_t looked = 0;
    static engine::Ref world;
    if (!(world == g_world) || now - looked > kGatherMs) {
        world = g_world;
        looked = now;
        unknown.clear();
        for (Obj a : engine::actors_of_class(b.pawn, kExit)) {
            if (knows(exit_id(a))) continue;
            const auto at = nav::target_point(a, b.feet);
            const auto shape = nav::target_shape(a);
            if (at && shape) unknown.push_back({engine::ref(a), *at, shape->radius, shape->half_height});
        }
    }
    const bool arriving = now - g_arrived < kArrivingMs;
    std::erase_if(unknown, [&](const Unknown& u) {
        if (!core::exit_used(std::hypot(u.foot.x - b.feet.x, u.foot.y - b.feet.y), u.foot.z - b.feet.z, u.radius, u.half_height, arriving)) return false;
        Obj a = engine::resolve(u.actor);
        if (!a) return true;
        log::write("places", std::format("exit {}: {}", arriving ? "beside the arrival" : "being used", engine::name(a)));
        if (const std::string id = exit_id(a); !knows(id)) keep({id, nav::usable_name(a), u.foot, u.actor, false});
        return true;
    });
}

double distance(const route::Body& b, const Vec3& at) { return std::hypot(at.x - b.feet.x, at.y - b.feet.y, at.z - b.feet.z); }

// ---- Ways on ----

std::string_view direction_word(const route::Body& b, const Vec3& at) {
    const double dx = at.x - b.feet.x, dy = at.y - b.feet.y;
    if (route::compass_mode()) return strings::compass_points[static_cast<size_t>(core::compass_sector(core::relative_bearing(dx, dy, route::north_yaw())))];
    return strings::directions[static_cast<size_t>(core::direction_sector(core::relative_bearing(dx, dy, b.yaw)))];
}

std::string_view move_word(core::Move m) {
    switch (m) {
        case core::Move::Ladder: return strings::ladder;
        case core::Move::Rope: return strings::rope;
        case core::Move::Climb: return strings::climbing_wall;
        default: return {};
    }
}

// What leads on besides the ground: ladders, ropes, grapples, climbing walls, jump spots, and doors that
// aren't open. Only those in sight.
std::vector<std::string> other_ways(const route::Body& b) {
    struct One {
        double distance;
        std::string words;
    };
    std::vector<One> found;
    for (const auto& t : route::traversal_points(b)) {
        const double across = std::hypot(t.at.x - b.feet.x, t.at.y - b.feet.y);
        if (across > (t.grapple ? std::max(kGrappleRange, t.reach + 200) : kLinkRange) || std::fabs(t.at.z - b.feet.z) > 1500) continue;
        if (!route::in_sight(b, t.at, engine::resolve(t.actor), nullptr, t.grapple ? 300 : 75)) continue;
        const std::string what = t.grapple ? std::string(strings::grapple_point)
                                 : t.jump  ? std::string(strings::way_jump)
                                           : strings::leads(move_word(t.move), t.up);
        found.push_back({across, core::MessageBuilder().add(across < 100 ? strings::here : direction_word(b, t.at)).add(what).build()});
    }
    for (Obj d : doors::all(b.pawn)) {
        if (!doors::listed(d) || doors::state(d) == doors::State::Open) continue;
        const auto at = nav::target_point(d, b.feet);
        if (!at) continue;
        const double across = std::hypot(at->x - b.feet.x, at->y - b.feet.y);
        if (across > kLinkRange || std::fabs(at->z - b.feet.z) > 500 || !route::in_sight(b, {at->x, at->y, at->z + 70}, d)) continue;
        found.push_back({across, core::MessageBuilder().add(across < 100 ? strings::here : direction_word(b, *at)).add(doors::door_name(d)).add(doors::state_word(d)).build()});
    }
    std::sort(found.begin(), found.end(), [](const One& x, const One& y) { return x.distance < y.distance; });
    std::vector<std::string> out;
    for (auto& f : found) {
        if (std::find(out.begin(), out.end(), f.words) == out.end()) out.push_back(std::move(f.words));
    }
    return out;
}

// The ways on, if they've been worked out from about here.
std::optional<std::string> ways_words(const route::Body& b) {
    const route::WaysOn* w = route::ways_on();
    if (!w || distance(b, w->from) > kWaysHold) return std::nullopt;
    std::vector<std::pair<double, std::string>> ground;
    for (const auto& o : w->ways) {
        const Vec3 at{o.way.mouth.x, o.way.mouth.y, o.way.mouth.z};
        // From left to right, and the way back last.
        const double turn = o.came_from ? 360 : core::relative_bearing(at.x - b.feet.x, at.y - b.feet.y, b.yaw);
        ground.push_back({turn, core::describe_way(o.way, {direction_word(b, at), o.low, o.walked, o.came_from})});
    }
    std::sort(ground.begin(), ground.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    std::vector<std::string> all;
    for (auto& g : ground) all.push_back(std::move(g.second));
    for (auto& o : other_ways(b)) all.push_back(std::move(o));
    return strings::ways_on(all);
}

}  // namespace

void set_config(const core::Config& c) { g_say_flags = c.say_flags; }

const std::vector<Place>& known() { return g_places; }

bool knows(const std::string& id) {
    return std::any_of(g_places.begin(), g_places.end(), [&](const Place& p) { return p.id == id; });
}

void learn_exit(Obj exit, const std::string& name, const Vec3& at) {
    const auto b = route::body();
    if (!b || route::on_world_map(b->controller) || !(engine::ref(engine::world()) == g_world)) return;
    if (const std::string id = exit_id(exit); !knows(id)) keep({id, name, at, engine::ref(exit), false});
}

void set_known_path(const std::filesystem::path& path) {
    g_kept_path = path;
    std::ifstream in{path, std::ios::binary};
    if (!in) return;
    std::stringstream ss;
    ss << in.rdbuf();
    int bad = 0;
    g_kept = core::HiddenThings::parse(ss.str(), &bad);
    log::info("places: {} read from {}{}", g_kept.all().size(), path.string(), bad ? std::format(", {} lines skipped", bad) : "");
}

std::string flag_label(Obj flag) {
    Obj pawn = engine::player_pawn();
    if (!pawn) return std::string(strings::expedition_flag);
    const std::string tag = tag_of(flag);
    if (!used_tags(pawn).contains(tag)) return core::MessageBuilder().add(strings::expedition_flag).add(strings::flag_unused).build();
    const auto& areas = level(pawn).areas;
    const auto it = areas.find(tag);
    return it == areas.end() || it->second.empty() ? std::string(strings::expedition_flag) : strings::named_flag(it->second);
}

void where_am_i() {
    const auto b = route::body();
    if (!b) {
        speech::speak(strings::not_in_world, speech::Kind::Answer);
        return;
    }
    const bool world_map = route::on_world_map(b->controller);
    std::vector<std::string> parts;
    if (const std::string time = race::time_words(); !time.empty()) parts.push_back(time);  // on screen all through a race
    parts.push_back(level(b->pawn).name);
    if (b->flying) parts.push_back(route::height_words(*b));
    if (!world_map) {
        gather(*b);
        const Place* near = nullptr;
        for (const Place& p : g_places) {
            if (p.flag && (!near || distance(*b, p.at) < distance(*b, near->at))) near = &p;
        }
        parts.push_back(near ? core::MessageBuilder().add(near->name).add(nav::offset_to(near->at)).build() : std::string(strings::place_unknown));
        route::want_ways();
        const auto ways = ways_words(*b);
        if (ways) parts.push_back(*ways);
        g_ways_asked = ways ? 0 : now_ms();
    }
    speech::speak(strings::sentences(parts), speech::Kind::Answer);
}

void frame() {
    static uint64_t last = 0;
    const uint64_t now = now_ms();
    if (now - last < kTickMs) return;
    last = now;
    if (const auto w = engine::ref(engine::world()); !(w == g_world)) {
        g_world = w;
        g_places.clear();
        g_nearest.reset();
        g_level = {};
        g_level_read = false;
        g_level_tried = g_gathered = g_ways_asked = g_restored = g_arrived = 0;
    }
    if (battle::active()) return;
    const auto b = route::body();
    if (!b || route::on_world_map(b->controller)) return;
    if (now - g_restored > 1000) {
        g_restored = now;
        restore(b->pawn);
    }
    if (g_level_read) used_exits(*b);
    if (g_ways_asked) {
        route::want_ways();
        if (const auto ways = ways_words(*b)) {
            g_ways_asked = 0;
            if (!ways->empty()) speech::speak(*ways, speech::Kind::Event);
        } else if (now - g_ways_asked > kWaysWaitMs) {
            g_ways_asked = 0;
            log::write("places", "no ways on worked out in time");
        }
    }
    if (now - g_gathered < kGatherMs || !route::quiet_reason(*b).empty()) return;
    g_gathered = now;
    gather(*b);
    std::vector<std::pair<std::string, double>> flags;
    for (const Place& p : g_places) {
        if (p.flag) flags.push_back({p.name, distance(*b, p.at)});
    }
    if (const std::string name = g_nearest.update(flags); !name.empty()) {
        if (g_say_flags) speech::speak(strings::near_place(name), speech::Kind::Event);
        else log::write("places", std::format("not said, turned off: {}", strings::near_place(name)));
    }
}

}  // namespace e33::ui::places
