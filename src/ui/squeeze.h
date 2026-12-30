#pragma once
// Windows' own strongest compression (LZMS), for the ready-made maps. Also used by the tool that makes them.
#include <optional>
#include <string>
#include <string_view>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <compressapi.h>
#pragma comment(lib, "cabinet.lib")

namespace e33::ui {

inline std::optional<std::string> squeeze(std::string_view s) {
    COMPRESSOR_HANDLE h = nullptr;
    if (!CreateCompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &h)) return std::nullopt;
    std::string out(s.size() + s.size() / 8 + 65536, '\0');
    SIZE_T n = 0;
    const bool ok = Compress(h, s.data(), s.size(), out.data(), out.size(), &n);
    CloseCompressor(h);
    if (!ok) return std::nullopt;
    out.resize(n);
    return out;
}

inline std::optional<std::string> unsqueeze(std::string_view s) {
    DECOMPRESSOR_HANDLE h = nullptr;
    if (!CreateDecompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &h)) return std::nullopt;
    SIZE_T n = 0;
    Decompress(h, s.data(), s.size(), nullptr, 0, &n);  // fails, and says how much it takes
    std::string out(n < (1ull << 30) ? n : 0, '\0');
    const bool ok = !out.empty() && Decompress(h, s.data(), s.size(), out.data(), out.size(), &n);
    CloseDecompressor(h);
    if (!ok) return std::nullopt;
    return out;
}

}  // namespace e33::ui
