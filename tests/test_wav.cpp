#include <doctest/doctest.h>

#include <cstring>

#include "core/wav.h"

using namespace e33::core;

namespace {
// A WAV with the given format and data bytes; extensible puts the tag in the sub-format.
std::vector<uint8_t> wav(uint16_t tag, uint16_t channels, uint16_t bits, std::vector<uint8_t> data, bool extensible = false) {
    std::vector<uint8_t> b;
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i))); };
    auto u16 = [&](uint16_t v) { for (int i = 0; i < 2; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i))); };
    auto id = [&](const char* s) { b.insert(b.end(), s, s + 4); };
    id("RIFF"); u32(0); id("WAVE");
    id("LIST"); u32(3); b.insert(b.end(), {1, 2, 3, 0});  // an odd-sized chunk, padded
    id("fmt "); u32(extensible ? 40 : 16);
    u16(extensible ? 0xFFFE : tag); u16(channels); u32(48000); u32(0); u16(0); u16(bits);
    if (extensible) { u16(22); u16(bits); u32(0); u16(tag); b.insert(b.end(), 14, 0); }
    id("data"); u32(static_cast<uint32_t>(data.size()));
    b.insert(b.end(), data.begin(), data.end());
    return b;
}
}  // namespace

TEST_CASE("wav: what the mod writes reads back the same") {
    const Pcm p{2, 22050, {0, 1, -32768, 32767}};
    const auto r = read_wav(write_wav(p));
    REQUIRE(r);
    CHECK(r->channels == 2);
    CHECK(r->rate == 22050);
    CHECK(r->samples == p.samples);
}

TEST_CASE("wav: the depths audio editors write") {
    CHECK(read_wav(wav(1, 1, 8, {128, 0, 255}))->samples == std::vector<int16_t>{0, -32768, 32512});
    CHECK(read_wav(wav(1, 1, 24, {9, 0x34, 0x12, 0, 0, 0x80}))->samples == std::vector<int16_t>{0x1234, -32768});
    CHECK(read_wav(wav(1, 1, 24, {9, 0x34, 0x12}, true))->samples == std::vector<int16_t>{0x1234});
    CHECK(read_wav(wav(1, 1, 32, {9, 9, 0x34, 0x12}))->samples == std::vector<int16_t>{0x1234});
    const float f[] = {0.0f, 1.0f, -1.0f, 7.0f};
    std::vector<uint8_t> bytes(sizeof f);
    std::memcpy(bytes.data(), f, sizeof f);
    CHECK(read_wav(wav(3, 1, 32, bytes))->samples == std::vector<int16_t>{0, 32767, -32768, 32767});
}

TEST_CASE("wav: a size left unset by a streaming program means the rest of the file") {
    auto b = wav(1, 1, 16, {1, 0, 2, 0});
    std::memset(b.data() + b.size() - 8, 0xFF, 4);
    CHECK(read_wav(b)->samples == std::vector<int16_t>{1, 2});
}

TEST_CASE("wav: long sounds are cut, unusable ones refused") {
    Pcm p{1, 8000, std::vector<int16_t>(8000 * 11, 5)};
    CHECK(read_wav(write_wav(p))->samples.size() == 8000 * kMaxCueSeconds);
    CHECK_FALSE(read_wav({}));
    CHECK_FALSE(read_wav(wav(1, 6, 16, std::vector<uint8_t>(24))));  // surround
    CHECK_FALSE(read_wav(wav(2, 1, 4, {1, 2, 3, 4})));               // compressed
    CHECK_FALSE(read_wav(wav(1, 1, 16, {})));                        // empty
    auto cut = wav(1, 1, 16, {1, 0, 2, 0});
    for (size_t n = 0; n < cut.size(); ++n) read_wav({cut.data(), n});  // a file cut short anywhere
}
