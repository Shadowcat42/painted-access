// The mod's sounds by name, in the order of audio::Cue: their files, and their volumes in the settings.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace e33::core {

inline constexpr std::array<std::string_view, 38> sound_ids = {
    "edge", "jump", "action", "beacon", "arrived", "climb_hold",
    "gradient", "jump_counter", "qte_window", "qte_perfect", "aim_tone", "aim_on",
    "wall", "loot", "thing", "person", "exit", "breakable",
    "petank", "petank_base",
    "strike", "defend", "defend_jump",
    "way",
    "balance", "platform_near", "platform_away",
    "boulder", "boulder_past",
    "ball", "fireball", "ball_beat", "ball_here",
    "wall_rough", "wall_water",
    "control_lost", "control_back",
    "waypoint"};
inline constexpr size_t kSoundCount = sound_ids.size();

// Percent of the sound as it is. A few can distort near the top.
inline constexpr int kSoundVolumeMax = 200;
using SoundVolumes = std::array<int, kSoundCount>;
constexpr SoundVolumes default_sound_volumes() {
    SoundVolumes v{};
    v.fill(100);
    return v;
}

constexpr size_t sound_index(std::string_view id) {
    for (size_t i = 0; i < kSoundCount; ++i) {
        if (sound_ids[i] == id) return i;
    }
    return kSoundCount;
}

// The sound each glossary entry (strings::cue_names) plays. Some share one: the four walls, the two edge warnings.
inline constexpr std::array<std::string_view, 42> glossary_sounds = {
    "edge", "edge", "jump", "action", "beacon", "arrived", "climb_hold",
    "gradient", "jump_counter", "qte_window", "qte_perfect", "aim_tone", "aim_on",
    "wall", "wall", "wall", "wall",
    "loot", "thing", "person", "exit", "breakable", "petank", "petank_base",
    "strike", "defend", "defend_jump", "way", "balance", "platform_near", "platform_away",
    "boulder", "boulder_past", "ball", "fireball", "ball_beat", "ball_here",
    "wall_rough", "wall_water", "control_lost", "control_back", "waypoint"};

}  // namespace e33::core
