// Non-speech sound cues for navigation and battle. Navigation's are as in The Last of Us Part II's traversal audio cues: an
// edge warning, a jump spot, a traversal point, a beacon towards the route, arrival.
//
// Each cue plays sounds\<cue id> from the mod's folder: .flac, .mp3, .m4a, .aac or .wma if there is
// one, else .wav (the kind the mod ships), else the mod's own generated tone (tones.h). Output through XAudio2 (part of Windows). Callable from any
// thread; play() never blocks.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string_view>

#include "core/sounds.h"

namespace e33::audio {

// Navigation: Edge .. Arrived, and ClimbHold (a way on from a climbing wall's handhold). Battle: the enemy's attack must be gradient
// countered (the game shows an effect on the enemy), the jump counter window, the QTE window
// opening (the game's ring reaching its target), and free aim's tone towards a target and its
// on-target pulse.
enum class Cue : uint8_t {
    Edge, Jump, Action, Beacon, Arrived, ClimbHold,
    Gradient, JumpCounter, QteWindow, QtePerfect, AimTone, AimOn,
    // Explore mode: the wall hum (a seamless loop, played through set_loop), and the pings for
    // loot, other things to use, people and exits.
    Wall, Loot, Thing, Person, Exit, Breakable,
    // Explore: a Pétank, and the glowing base it has to be driven onto.
    Petank, PetankBase,
    // Assists: an enemy within strike reach; dodge or parry now; jump now.
    Strike, Defend, DefendJump,
    // Explore: a way on from a fork.
    Way,
    // Narrow ground: the side the player has drifted to (a loop). A moving platform within a jump, and leaving.
    Balance, PlatformNear, PlatformAway,
    // A climb with falling boulders: one coming down (a loop), and gone past.
    Boulder, BoulderPast,
    // Beach volleyball: a ball sent, a fireball, its beats as it comes, and those where the player stands in its way.
    Ball, FireBall, BallBeat, BallHere,
    // Explore on the world map: rough ground and water beside the player, in place of the wall hum (loops).
    WallRough, WallWater,
    // A cutscene takes the controls, and the player has them back.
    ControlLost, ControlBack,
    // Guide: a turn or a move of the route done.
    Waypoint,
    Count
};
inline constexpr size_t kCueCount = static_cast<size_t>(Cue::Count);
std::string_view cue_id(Cue c);  // the sound file's name, without the extension

// Reads the sounds folder in the mod's folder, and sets the volume (0..1). The audio device opens at the first cue, so a
// player who never uses the cues never has it opened; if it can't open, play() does nothing.
void init(const std::filesystem::path& mod_dir, double volume);
void set_volume(double volume);  // 0..1, from the next cue on
void set_volumes(const core::SoundVolumes& percent);  // each sound's own, on top of that

// pan -1 (left) .. 1 (right); pitch is a frequency ratio (0.5 = an octave down, 0.25 two octaves);
// gain 0..1 on top of the cue volume (pings quieter with distance).
void play(Cue c, float pan = 0, float pitch = 1, float gain = 1);

// Looping sounds (explore mode's wall hum in slots 0-3, the balance tone in 4, falling boulders in 5-7): slot 0..kLoopSlots-1 plays cue c over and over, at
// gain (0 = silent), pan and pitch, until changed. Call again whenever any of them changes; the
// voice starts on the first call with gain above 0. stop_loops silences every slot.
inline constexpr size_t kLoopSlots = 8;
void set_loop(size_t slot, Cue c, float gain, float pan, float pitch);
void stop_loops();

void shutdown();

}  // namespace e33::audio
