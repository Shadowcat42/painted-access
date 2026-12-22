#include "core/wav.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace e33::core {

namespace {
constexpr uint16_t kPcm = 1, kFloat = 3, kExtensible = 0xFFFE;

int16_t from_float(float f) {
    if (!(f > -1.0f)) return f == f ? -32768 : 0;  // not a number: silence
    return static_cast<int16_t>(std::lround(std::min(f, 1.0f) * 32767.0f));
}
}  // namespace

bool playable(const Pcm& p) {
    return !p.samples.empty() && (p.channels == 1 || p.channels == 2) && p.rate >= 4000 && p.rate <= 192000;
}

std::optional<Pcm> read_wav(std::span<const uint8_t> b) {
    auto u32 = [&](size_t o) { uint32_t v; std::memcpy(&v, b.data() + o, 4); return v; };
    auto u16 = [&](size_t o) { uint16_t v; std::memcpy(&v, b.data() + o, 2); return v; };
    auto is = [&](size_t o, const char* id) { return !std::memcmp(b.data() + o, id, 4); };
    if (b.size() < 12 || !is(0, "RIFF") || !is(8, "WAVE")) return std::nullopt;

    uint16_t tag = 0, bits = 0;
    Pcm out;
    out.channels = 0;
    std::span<const uint8_t> data;
    for (size_t o = 12; o + 8 <= b.size();) {
        const size_t body = o + 8;
        // A program that streams its output can't fill in the sizes: then it's the rest of the file.
        const size_t size = std::min<size_t>(u32(o + 4), b.size() - body);
        if (is(o, "fmt ") && size >= 16) {
            tag = u16(body);
            out.channels = u16(body + 2);
            out.rate = static_cast<int>(std::min<uint32_t>(u32(body + 4), 1'000'000));
            bits = u16(body + 14);
            // Extensible (what many editors write for 24-bit): the real tag starts the sub-format.
            if (tag == kExtensible && size >= 26) tag = u16(body + 24);
        } else if (is(o, "data") && data.empty()) {
            data = b.subspan(body, size);
        }
        o = body + size + (size & 1);
    }

    const bool integer = tag == kPcm && (bits == 8 || bits == 16 || bits == 24 || bits == 32);
    if (!integer && !(tag == kFloat && bits == 32)) return std::nullopt;
    if (out.channels != 1 && out.channels != 2) return std::nullopt;

    const size_t width = bits / 8u;
    const size_t frames = std::min(data.size() / (width * static_cast<size_t>(out.channels)),
                                   static_cast<size_t>(out.rate) * kMaxCueSeconds);
    out.samples.resize(frames * static_cast<size_t>(out.channels));
    for (size_t i = 0; i < out.samples.size(); ++i) {
        const uint8_t* p = data.data() + i * width;
        int16_t& s = out.samples[i];
        if (tag == kFloat) {
            float f;
            std::memcpy(&f, p, 4);
            s = from_float(f);
        } else if (width == 1) {
            s = static_cast<int16_t>((p[0] - 128) * 256);  // 8-bit is unsigned
        } else {
            std::memcpy(&s, p + width - 2, 2);  // the top 16 bits
        }
    }
    if (!playable(out)) return std::nullopt;
    return out;
}

std::vector<uint8_t> write_wav(const Pcm& p) {
    std::vector<uint8_t> out;
    auto put = [&](const void* v, size_t n) {
        const auto* c = static_cast<const uint8_t*>(v);
        out.insert(out.end(), c, c + n);
    };
    auto u32 = [&](uint32_t v) { put(&v, 4); };
    auto u16 = [&](uint16_t v) { put(&v, 2); };
    const uint32_t bytes = static_cast<uint32_t>(p.samples.size() * 2);
    const uint16_t align = static_cast<uint16_t>(p.channels * 2);
    put("RIFF", 4);
    u32(36 + bytes);
    put("WAVEfmt ", 8);
    u32(16);
    u16(kPcm);
    u16(static_cast<uint16_t>(p.channels));
    u32(static_cast<uint32_t>(p.rate));
    u32(static_cast<uint32_t>(p.rate) * align);
    u16(align);
    u16(16);
    put("data", 4);
    u32(bytes);
    put(p.samples.data(), bytes);
    return out;
}

}  // namespace e33::core
