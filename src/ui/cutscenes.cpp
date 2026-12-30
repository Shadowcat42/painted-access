// Two beeps down when a cutscene takes the controls, two up once the player has them back.
//
// The signal is the game's own cutscene system (BP_CinematicSystem on the player controller): TriggerCinematic
// sets IsPlayingCinematic, and CleanUpAfterCinematic clears it, after the closing transition and its input lock.
// Conversations, flags, shops and menus never touch it, so they make no sound. Pausing a cutscene leaves it set.
#include <chrono>

#include "audio/audio.h"
#include "core/play_state.h"
#include "input/input.h"
#include "log.h"
#include "ui/modules.h"

namespace e33::ui::cutscenes {

namespace {

bool g_on = true;  // [verbosity] cutscene_sounds
core::ControlCue g_cue(300);

uint64_t now_ms() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// Walking about, or in the battle a cutscene led into (not its opening transition).
bool has_control() {
    if (battle::active()) return true;
    const auto b = route::body();
    return b && route::held_reason(*b).empty();
}

}  // namespace

void set_config(const core::Config& c) { g_on = c.cutscene_sounds; }

void on_title() { g_cue.reset(); }

void frame() {
    // No controller, or one without the system: a level loading, or photo mode. Nothing is known, so nothing changes.
    Obj system = engine::obj_prop(engine::player_controller(), "BP_CinematicSystem");
    if (!system) return;
    const auto playing = engine::bool_prop(system, "IsPlayingCinematic");
    if (!playing) return;
    const auto change = g_cue.update(now_ms(), *playing, g_cue.lost() && !*playing && has_control());
    if (change == core::ControlCue::Change::None) return;
    const bool lost = change == core::ControlCue::Change::Lost;
    log::write("cutscene", lost ? "started" : "over, controls back");
    if (g_on && input::game_in_front()) audio::play(lost ? audio::Cue::ControlLost : audio::Cue::ControlBack);
}

}  // namespace e33::ui::cutscenes
