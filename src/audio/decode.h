// Sound files in formats Windows can decode itself (MP3, FLAC, M4A and the like), through Media
// Foundation. It's loaded only when such a file is there: Windows N editions may not have it, and
// the game must still start without it.
#pragma once

#include <filesystem>
#include <optional>

#include "core/wav.h"

namespace e33::audio {

std::optional<core::Pcm> decode_file(const std::filesystem::path& path);

}  // namespace e33::audio
