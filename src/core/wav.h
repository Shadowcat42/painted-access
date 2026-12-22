// Sounds as 16-bit PCM, and WAV files: reading what audio editors write, and writing the mod's own.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace e33::core {

struct Pcm {
    int channels = 1;  // 1 or 2 (interleaved)
    int rate = 44100;
    std::vector<int16_t> samples;
};

// A cue is short: anything longer than this is cut off.
inline constexpr int kMaxCueSeconds = 10;

// A usable cue: something to play, mono or stereo, at a rate XAudio2 takes.
bool playable(const Pcm& p);

// Uncompressed WAV: 8, 16, 24 or 32-bit integers or 32-bit floats, mono or stereo. nullopt for
// anything else (compressed WAVs, more channels, not a WAV).
std::optional<Pcm> read_wav(std::span<const uint8_t> file);

// The bytes of a 16-bit WAV file.
std::vector<uint8_t> write_wav(const Pcm& p);

}  // namespace e33::core
