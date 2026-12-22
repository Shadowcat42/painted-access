// The mod's own sound for each cue, generated. tools/write_sounds.cpp writes them out as the WAV
// files that ship in the sounds folder; the mod generates one itself when its file is missing or
// can't be read. No Windows here, so the tool and the mod make the same sounds.
#pragma once

#include "audio/audio.h"
#include "core/wav.h"

namespace e33::audio {

core::Pcm tone_for(Cue c);

}  // namespace e33::audio
