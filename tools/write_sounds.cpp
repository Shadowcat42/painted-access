// Writes the mod's generated sounds as the WAV files that ship in the sounds folder, with the
// readme players read beside them. Run by the build (CMakeLists.txt).
// Usage: write_sounds <readme> <output folder>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "audio/tones.h"

int main(int argc, char** argv) {
    if (argc != 3) return std::fputs("usage: write_sounds <readme> <output folder>\n", stderr), 2;
    std::ifstream in(argv[1], std::ios::binary);
    const std::string readme((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const std::filesystem::path dir = argv[2];
    std::filesystem::create_directories(dir);
    // A sound that's been renamed or dropped mustn't be left behind and shipped.
    for (const auto& e : std::filesystem::directory_iterator(dir)) std::filesystem::remove(e.path());

    using e33::audio::Cue;
    for (size_t i = 0; i < e33::audio::kCueCount; ++i) {
        const Cue c = static_cast<Cue>(i);
        const std::string file = std::string(e33::audio::cue_id(c)) + ".wav";
        if (readme.find("\n" + file + ": ") == std::string::npos) {
            return std::fprintf(stderr, "%s doesn't describe %s\n", argv[1], file.c_str()), 1;
        }
        const auto bytes = e33::core::write_wav(e33::audio::tone_for(c));
        std::ofstream out(dir / file, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!out) return std::fprintf(stderr, "can't write %s\n", file.c_str()), 1;
    }
    std::ofstream(dir / "readme.txt", std::ios::binary) << readme;
    return 0;
}
