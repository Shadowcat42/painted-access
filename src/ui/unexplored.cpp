// Where the player hasn't been yet in a level (core/explored.h; docs/navigation.md, "Not explored yet"): keeps the record of
// it while they walk, and has the spots ready for the command (nav.cpp).
//
// The record is a file for each level, in a folder for each of the game's save slots: paintedaccess\explored\slot 1\. The
// slot is the save manager's SelectedSlot. A new game in a slot, or a new game plus, begins it again; what was there is
// kept as "slot 1 before", one of them only.
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <thread>

#include "core/explored.h"
#include "log.h"
#include "ui/modules.h"

namespace e33::ui::unexplored {
namespace {

using engine::Vec3;
namespace fs = std::filesystem;

constexpr uint64_t kTickMs = 250;
constexpr uint64_t kSaveMs = 15000;
constexpr double kCheckRange = 8000;  // cm: spots nearer than this are looked at again from where they are; further off the level may not be loaded
constexpr double kBoulderRange = 2000;  // cm: how near a boulder has to be to be noticed

uint64_t now_ms() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

fs::path g_folder;
int g_slot = -1;
std::string g_level;  // the record is this level's; empty: none is kept now
core::Explored g_record;
bool g_unwritten = false;
bool g_readable = true;  // false: the file is some other version's, and is left alone
uint64_t g_saved = 0, g_slot_saved = 0;
core::Playthrough g_play;

// Looking, on a thread of its own: 10-280 ms offline (2026-12-30).
struct Job {
    core::Explored record;
    core::Explored::Look look;
    std::atomic<bool> done{false};
    bool failed = false;
};
std::shared_ptr<Job> g_job;

fs::path slot_folder() { return g_folder / std::format("slot {}", g_slot + 1); }

std::optional<std::string> read(const fs::path& p) {
    std::ifstream in{p, std::ios::binary};
    if (!in) return std::nullopt;
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Whole or not at all: written beside it, then put in its place.
bool write(const fs::path& p, const std::string& text) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    fs::path fresh = p;
    fresh += ".new";
    {
        std::ofstream out{fresh, std::ios::binary | std::ios::trunc};
        out << text;
        out.flush();
        if (!out) {
            log::error("explored: could not write {}", fresh.string());
            return false;
        }
    }
    fs::rename(fresh, p, ec);
    if (ec) log::error("explored: could not replace {}: {}", p.string(), ec.message());
    return !ec;
}

fs::path level_file() { return slot_folder() / (g_level + ".txt"); }

void save() {
    if (!g_unwritten || g_level.empty()) return;
    g_saved = now_ms();
    if (g_readable && write(level_file(), g_record.text())) g_unwritten = false;
}

void close() {
    save();
    g_job.reset();
    g_level.clear();
    g_record = {};
    g_unwritten = false;
}

// The save being played: the slot, and how far it is.
struct Save {
    int slot = -1;
    core::Playthrough play;
};
std::optional<Save> save_played() {
    Obj gi = engine::obj_prop(engine::world(), "OwningGameInstance");
    Obj manager = engine::obj_prop(gi, "SaveManager");
    const auto slot = engine::int_prop(manager, "SelectedSlot");
    const auto played = engine::number_prop(gi, "TimePlayed");
    const auto finished = engine::int_prop(gi, "FinishedGameCount");
    if (!slot || *slot < 0 || *slot > 99 || !played || !finished) {
        static bool told = false;
        if (!told) log::warn("explored: the save slot can't be read, so nothing is kept");
        told = true;
        return std::nullopt;
    }
    return Save{*slot, {*played, *finished}};
}

void begin_slot(const Save& s) {
    g_slot = s.slot;
    g_play = s.play;
    const auto text = read(slot_folder() / "playthrough.txt");
    const auto was = text ? core::Playthrough::parse(*text) : std::nullopt;
    log::write("explored", std::format("slot {}: played {:.0f} s, {} games finished; the record {}", g_slot + 1, s.play.played, s.play.finished,
                                       was ? std::format("is from {:.0f} s, {} finished", was->played, was->finished) : std::string("is new")));
}

// A new game has begun in this slot since the record was made: it starts again.
void begin_again(const core::Playthrough& was, const core::Playthrough& now) {
    log::write("explored", std::format("slot {}: a new game ({:.0f} s after {:.0f}, {} finished after {}): the record starts again", g_slot + 1, now.played,
                                       was.played, now.finished, was.finished));
    g_unwritten = false;
    close();
    std::error_code ec;
    const fs::path before = g_folder / std::format("slot {} before", g_slot + 1);
    fs::remove_all(before, ec);
    fs::rename(slot_folder(), before, ec);
    if (ec) log::error("explored: could not set the old record aside: {}", ec.message());
}

void open(const std::string& level) {
    g_level = level;
    g_record = {};
    g_readable = true;
    g_unwritten = false;
    g_saved = now_ms();
    if (const auto text = read(level_file())) {
        if (auto r = core::Explored::parse(*text)) g_record = std::move(*r);
        else {
            g_readable = false;
            log::warn("explored: {} isn't of this version: left as it is, and nothing is kept", level_file().string());
        }
    }
    log::write("explored", std::format("{} in slot {}: {} points walked, {} spots", level, g_slot + 1, g_record.walked().size(), g_record.spots().size()));
}

void look_frame() {
    if (g_job && g_job->done) {
        const auto job = std::exchange(g_job, nullptr);
        if (job->failed) log::error("explored: looking for the spots failed");
        else if (g_record.take(job->record)) {
            g_unwritten = true;
            std::string line = std::format("{} spots after a look at {} places", g_record.spots().size(), job->look.ground.size());
            for (const auto& s : g_record.spots()) {
                line += std::format("; {:.0f} {:.0f} {:.0f}{}{}", s.at.x, s.at.y, s.at.z, s.hidden ? " hidden" : "", s.thing.empty() ? "" : " shut");
            }
            log::write("explored", line);
        }
    }
    if (g_job) return;
    auto look = route::take_ground();
    if (!look) return;
    g_job = std::make_shared<Job>();
    g_job->record = g_record;
    g_job->look = std::move(*look);
    std::thread([job = g_job] {
        try {
            job->record.look(job->look);
        } catch (...) {
            job->failed = true;
        }
        job->done = true;
    }).detach();
}

// Painted boulders: solid, so the map never shows what's behind one.
void boulders_frame(const route::Body& b) {
    std::set<std::string> here;
    for (Obj a : engine::actors_of_class(b.pawn, "BP_BoulderBreak_Lvl1_C")) {
        const auto at = nav::target_point(a, b.feet);
        const std::string id = nav::lasting_id_of(a);
        if (!at || id.empty()) continue;
        if (engine::bool_prop(a, "IsDestroyed").value_or(false)) continue;
        here.insert(id);
        if (std::hypot(at->x - b.feet.x, at->y - b.feet.y) > kBoulderRange || std::fabs(at->z - b.feet.z) > 800 || !route::in_sight(b, *at, a, nullptr, 300)) continue;
        if (g_record.add_thing(id, {at->x, at->y, at->z})) {
            g_unwritten = true;
            log::write("explored", std::format("boulder: {} at {:.0f} {:.0f} {:.0f}", id, at->x, at->y, at->z));
        }
    }
    // Gone, not only part of the level that isn't loaded: the player stands near where it was.
    std::vector<std::string> gone;
    for (const auto& s : g_record.spots()) {
        if (!s.thing.empty() && !here.contains(s.thing) && std::hypot(s.at.x - b.feet.x, s.at.y - b.feet.y) < 1000 && std::fabs(s.at.z - b.feet.z) < 800) gone.push_back(s.thing);
    }
    for (const auto& id : gone) {
        g_record.remove_thing(id);
        g_unwritten = true;
        log::write("explored", "boulder gone: " + id);
    }
}

}  // namespace

void set_folder(const fs::path& folder) { g_folder = folder; }

bool kept() { return !g_level.empty(); }
const std::vector<core::Explored::Spot>& spots() { return g_record.spots(); }

bool explored(const Vec3& spot) { return kept() && !g_record.has({spot.x, spot.y, spot.z}); }

std::optional<bool> hide(const Vec3& at) {
    const auto hidden = g_record.hide({at.x, at.y, at.z});
    if (!hidden) return std::nullopt;
    g_unwritten = true;
    save();
    return hidden;
}

void walked(const Vec3& feet) {
    if (!g_level.empty() && g_record.walk({feet.x, feet.y, feet.z})) g_unwritten = true;
}

void frame() {
    static uint64_t last = 0;
    static engine::Ref world;
    static uint64_t boulders = 0;
    const uint64_t now = now_ms();
    if (now - last < kTickMs || g_folder.empty()) return;
    last = now;
    if (const auto w = engine::ref(engine::world()); !(w == world)) {
        world = w;
        close();
    }
    if (battle::active()) return;
    const auto b = route::body();
    // Not on the world map: too big and open. Nor in the camp.
    if (!b || b->riding || b->flying || route::on_world_map(b->controller) || !route::held_reason(*b).empty()) return;
    const std::string level = engine::name(engine::world());
    if (level.empty() || level.starts_with("Level_Camp") || level.starts_with("Level_WorldMap")) return;
    const auto s = save_played();
    if (!s) return;
    if (s->slot != g_slot) {
        close();
        begin_slot(*s);
        if (const auto text = read(slot_folder() / "playthrough.txt")) {
            if (const auto was = core::Playthrough::parse(*text)) g_play = *was;
        }
    }
    if (g_play.begun_again(s->play)) begin_again(g_play, s->play);
    g_play = s->play;
    if (g_level != level) {
        close();
        open(level);
        g_slot_saved = 0;
    }
    if (!g_slot_saved || now - g_slot_saved > 60000) {
        g_slot_saved = now;
        write(slot_folder() / "playthrough.txt", g_play.text());
    }
    route::want_ways();  // the short look round, wherever they walk
    look_frame();
    if (!g_job && route::look_from_free()) {
        if (const auto at = g_record.to_check({b->feet.x, b->feet.y, b->feet.z}, kCheckRange)) route::look_from({at->x, at->y, at->z});
    }
    if (now - boulders > 1000) {
        boulders = now;
        boulders_frame(*b);
    }
    if (now - g_saved > kSaveMs) save();
}

}  // namespace e33::ui::unexplored
