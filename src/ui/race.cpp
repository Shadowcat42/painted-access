// The race on Gestral Beach: its countdown, the clock against the medals' times, and its end. Read from the game's scripts
// (docs/minigames.md, Race). Nothing in the game has been tried.
//
// BP_GPE_GestralRaceManager_C puts its timer on screen (RaceWidget) as the countdown begins and takes it away at the end:
// over the line (HasFinishedRace), or in the water, which calls the race off and puts the player back by the starter. The
// starter then says the time and the medal, which the dialogue reading has; so nothing is said here at the finish.
#include <algorithm>
#include <array>
#include <chrono>
#include <format>
#include <string>
#include <vector>

#include "core/race.h"
#include "core/strings.h"
#include "log.h"
#include "ui/modules.h"

namespace e33::ui::race {

namespace {

constexpr std::string_view kManager = "BP_GPE_GestralRaceManager_C";
constexpr std::string_view kTimer = "WBP_GestralRace_Timer_C";  // volleyball's too
constexpr std::string_view kFinish = "BP_GPE_GestralRace_FinishLine_C";
constexpr uint64_t kFindMs = 5000;  // the manager, while none is known
constexpr uint64_t kIdleMs = 1000;  // whether a race is on, should the timer's Construct have been missed
constexpr uint64_t kReadMs = 30;    // during one
constexpr uint64_t kEndedMs = 8000;

core::RaceWatch g_watch;
engine::Ref g_manager;
std::optional<Course> g_course;
uint64_t g_found = 0, g_read = 0, g_ended = 0;

uint64_t now_ms() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::optional<engine::Vec3> location(Obj a) {
    engine::Call c(a, "K2_GetActorLocation");
    if (c && c.invoke()) return c.vec();
    return std::nullopt;
}

// The medals' times, best first, from the table the game ranks by.
std::array<double, 3> medal_times(Obj manager) {
    std::vector<double> t;
    for (const auto& row : engine::data_table_rows(engine::obj_prop(manager, "RaceTimeRewards"))) {
        const auto s = engine::int_field(row, "Seconds");
        if (s && *s > 0) t.push_back(*s);
    }
    std::sort(t.begin(), t.end());
    if (t.size() != 3) {
        log::write("race", std::format("{} medal times in the table, not 3: none will be said", t.size()));
        return {};
    }
    log::write("race", std::format("medals within {} {} {} seconds", t[0], t[1], t[2]));
    return {t[0], t[1], t[2]};
}

// The manager, the start and the finish load together, with the race's part of the level.
void find_manager() {
    // Only there.
    if (engine::name(engine::world()).find("GestralBeach") == std::string::npos) return;
    Obj pawn = engine::player_pawn();
    if (!pawn) return;
    const auto found = engine::actors_of_class(pawn, kManager);
    if (found.empty()) return;
    g_manager = engine::ref(found.front());
    g_watch = {};
    g_watch.set_times(medal_times(found.front()));
    g_course.reset();
    const auto lines = engine::actors_of_class(pawn, kFinish);
    for (Obj s : engine::actors_of_class(pawn, "BP_jRPG_MapSpawnPoint_C")) {
        const std::string tag = engine::name_field(engine::struct_prop(s, "SpawnPointTag"), "TagName").value_or("");
        if (!tag.ends_with(".GestralBeach.RaceStart") || lines.empty()) continue;
        if (const auto at = location(s)) g_course = Course{*at, engine::ref(lines.front())};
    }
    log::write("race", g_course ? std::format("the race is here: from {:.0f} {:.0f} {:.0f}", g_course->start.x, g_course->start.y, g_course->start.z)
                                : std::format("the race is here, but not its start ({} finish lines)", lines.size()));
}

core::RaceSeen look(Obj manager) {
    core::RaceSeen s;
    Obj timer = engine::obj_prop(manager, "RaceWidget");
    s.up = static_cast<bool>(timer);
    s.count = engine::int_prop(timer, "CurrentCountdownValue").value_or(-1);
    s.timing = s.up && engine::bool_prop(manager, "IsTimerStarted").value_or(false);
    s.elapsed = engine::number_prop(manager, "TimerElapsedTime").value_or(0);
    s.finished = engine::bool_prop(manager, "HasFinishedRace").value_or(false);
    return s;
}

}  // namespace

bool is_finish(Obj actor) { return engine::is_a(actor, kFinish); }
// Not on the word of a reading that stopped: this holds guide and autowalk.
static bool fresh() { return now_ms() - g_read < 2000; }
bool counting() { return g_watch.phase() == core::RacePhase::Countdown && fresh(); }
bool running() { return g_watch.phase() == core::RacePhase::Running && fresh(); }
bool just_ended() { return g_ended && now_ms() - g_ended < kEndedMs; }
const std::optional<Course>& course() { return g_course; }

std::string time_words() { return running() ? strings::race_time(static_cast<int>(g_watch.elapsed())) : std::string(); }

void on_construct(Obj widget) {
    if (!engine::is_a(widget, kTimer)) return;
    g_found = g_read = 0;  // look now
}

void frame() {
    const uint64_t now = now_ms();
    const bool on = g_watch.phase() != core::RacePhase::None;
    if (now - g_read < (on ? kReadMs : kIdleMs)) return;
    g_read = now;
    Obj manager = engine::resolve(g_manager);
    if (!manager) {
        if (on) log::write("race", "gone with its level");
        g_watch = {};
        g_course.reset();
        if (now - g_found < kFindMs) return;
        g_found = now;
        find_manager();
        if (manager = engine::resolve(g_manager); !manager) return;
    }
    const auto seen = look(manager);
    const auto news = g_watch.update(seen);
    if (news.began) {
        g_ended = 0;
        log::write("race", "countdown");
        route::race_began();
    }
    if (news.count) {
        const std::string text = text_of_prop(engine::obj_prop(manager, "RaceWidget"), "CountdownText");
        if (!text.empty()) speech::speak(text, speech::Kind::Urgent);  // the player starts on it
    }
    if (news.started) log::write("race", "the clock runs");
    if (news.past) {
        const auto at = location(engine::player_pawn());
        log::write("race", std::format("{:.2f} s at {:.0f} {:.0f} {:.0f}", seen.elapsed, at ? at->x : 0, at ? at->y : 0, at ? at->z : 0));
        speech::speak(strings::race_past(*news.past), speech::Kind::Event);
    }
    if (news.finished || news.cancelled) {
        g_ended = now;
        log::write("race", std::format("{} at {:.2f} s, medal {}", news.finished ? "finished" : "called off", seen.elapsed,
                                       engine::byte_prop(manager, "RaceMedal").value_or(0)));
        route::stop();
        if (news.cancelled) speech::speak(strings::race_cancelled, speech::Kind::Event);
    }
}

}  // namespace e33::ui::race
