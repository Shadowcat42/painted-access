#include "audio/audio.h"

#include <windows.h>

#include <xaudio2.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iterator>
#include <mutex>
#include <numbers>
#include <optional>
#include <vector>

#include "audio/decode.h"
#include "audio/tones.h"
#include "core/wav.h"
#include "log.h"

#pragma comment(lib, "xaudio2.lib")

namespace e33::audio {

namespace {

constexpr size_t kVoicesPerCue = 8;  // the same cue can overlap itself (explore's pings, repeated warnings)

struct Sound {
    WAVEFORMATEX format{};
    std::vector<int16_t> data;
    UINT32 bytes() const { return static_cast<UINT32>(data.size() * sizeof(int16_t)); }
};

struct CueVoices {
    Sound sound;
    std::array<IXAudio2SourceVoice*, kVoicesPerCue> voices{};
    size_t next = 0;
};

std::mutex g_mutex;
bool g_tried = false;  // the device is opened on the first cue, once
IXAudio2* g_xa = nullptr;
IXAudio2MasteringVoice* g_master = nullptr;
UINT32 g_out_channels = 2;
float g_volume = 0.8f;
core::SoundVolumes g_volumes = core::default_sound_volumes();
std::array<CueVoices, kCueCount> g_cues;

// Looping slots: their own voices, each started once and then only changed.
struct LoopVoice {
    IXAudio2SourceVoice* voice = nullptr;
    Cue cue = Cue::Count;
    bool playing = false;
};
std::array<LoopVoice, kLoopSlots> g_loops;

// ---- Sound files ----

// The formats Windows decodes come first: the mod ships WAVs, so a file of another kind is one the
// player added, and it wins without the shipped one having to go.
constexpr std::array<const char*, 6> kExtensions = {".flac", ".mp3", ".m4a", ".aac", ".wma", ".wav"};

std::optional<core::Pcm> load_file(const std::filesystem::path& path) {
    if (path.extension() == ".wav") {
        std::ifstream f(path, std::ios::binary);
        const std::vector<char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        return core::read_wav({reinterpret_cast<const uint8_t*>(b.data()), b.size()});
    }
    return decode_file(path);
}

// The player's or the shipped file for a cue, or the generated tone. True if it came from a file.
bool load_sound(const std::filesystem::path& dir, Cue c, Sound& out) {
    std::optional<core::Pcm> p;
    for (const char* ext : kExtensions) {
        const auto path = dir / (std::string(cue_id(c)) + ext);
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec)) continue;
        p = load_file(path);
        if (p) {
            if (path.extension() != ".wav") log::info("audio: using {}", path.filename().string());
            break;
        }
        log::warn("audio: {} can't be used: it has to be an uncompressed WAV, or a FLAC, MP3, M4A, AAC or WMA file, mono or stereo", path.filename().string());
    }
    const bool from_file = p.has_value();
    if (!p) p = tone_for(c);
    out.format.wFormatTag = WAVE_FORMAT_PCM;
    out.format.nChannels = static_cast<WORD>(p->channels);
    out.format.nSamplesPerSec = static_cast<DWORD>(p->rate);
    out.format.wBitsPerSample = 16;
    out.format.nBlockAlign = static_cast<WORD>(p->channels * 2);
    out.format.nAvgBytesPerSec = out.format.nSamplesPerSec * out.format.nBlockAlign;
    out.data = std::move(p->samples);
    return from_file;
}

// How loud to play a sound: the volume for all, its own, and the gain asked for.
float level(Cue c, float gain) {
    return g_volume * static_cast<float>(g_volumes[static_cast<size_t>(c)]) / 100.0f * std::clamp(gain, 0.0f, 1.0f);
}

void set_pan(IXAudio2SourceVoice* v, UINT32 in_channels, float pan) {
    // Equal-power pan onto the front left and right speakers; any others stay silent.
    const float a = (std::clamp(pan, -1.0f, 1.0f) + 1) * static_cast<float>(std::numbers::pi) / 4;
    const float l = std::cos(a), r = std::sin(a);
    std::vector<float> m(static_cast<size_t>(in_channels) * g_out_channels, 0.0f);
    if (g_out_channels < 2) {
        for (UINT32 i = 0; i < in_channels; ++i) m[i] = 1;
    } else if (in_channels == 1) {
        m[0] = l;
        m[1] = r;
    } else {  // stereo source: matrix is [out][in]
        m[0 * in_channels + 0] = l * 1.41421356f;
        m[1 * in_channels + 1] = r * 1.41421356f;
    }
    v->SetOutputMatrix(nullptr, in_channels, g_out_channels, m.data());
}

}  // namespace

void init(const std::filesystem::path& mod_dir, double volume) {
    std::lock_guard lock(g_mutex);
    g_volume = static_cast<float>(std::clamp(volume, 0.0, 1.0));
    // Read here, on the loader's thread, so the first cue in play doesn't wait for files.
    int files = 0;
    for (size_t i = 0; i < kCueCount; ++i) files += load_sound(mod_dir / "sounds", static_cast<Cue>(i), g_cues[i].sound);
    log::info("audio: {} of {} cue sounds from files, the rest generated", files, kCueCount);
}

void set_volume(double volume) {
    std::lock_guard lock(g_mutex);
    g_volume = static_cast<float>(std::clamp(volume, 0.0, 1.0));
}

void set_volumes(const core::SoundVolumes& percent) {
    std::lock_guard lock(g_mutex);
    g_volumes = percent;
}

namespace {
bool open_locked() {
    if (g_tried) return g_xa != nullptr;
    g_tried = true;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);  // XAudio2 2.9 doesn't need it, but it's harmless
    if (FAILED(XAudio2Create(&g_xa, 0, XAUDIO2_DEFAULT_PROCESSOR)) || !g_xa) {
        log::error("audio: XAudio2 could not start; no sound cues");
        g_xa = nullptr;
        return false;
    }
    if (FAILED(g_xa->CreateMasteringVoice(&g_master))) {
        log::error("audio: no audio output device; no sound cues");
        g_xa->Release();
        g_xa = nullptr;
        return false;
    }
    XAUDIO2_VOICE_DETAILS d{};
    g_master->GetVoiceDetails(&d);
    g_out_channels = d.InputChannels;
    for (CueVoices& cv : g_cues) {
        for (auto& v : cv.voices) {
            if (cv.sound.data.empty() || FAILED(g_xa->CreateSourceVoice(&v, &cv.sound.format, 0, 4.0f))) v = nullptr;
        }
    }
    log::info("audio: {} output channels", g_out_channels);
    return true;
}
}  // namespace

void play(Cue c, float pan, float pitch, float gain) {
    std::lock_guard lock(g_mutex);
    if (c >= Cue::Count || !open_locked()) return;
    CueVoices& cv = g_cues[static_cast<size_t>(c)];
    IXAudio2SourceVoice* v = cv.voices[cv.next];
    cv.next = (cv.next + 1) % kVoicesPerCue;
    if (!v || cv.sound.data.empty()) return;
    v->Stop();
    v->FlushSourceBuffers();
    XAUDIO2_BUFFER buf{};
    buf.AudioBytes = cv.sound.bytes();
    buf.pAudioData = reinterpret_cast<const BYTE*>(cv.sound.data.data());
    buf.Flags = XAUDIO2_END_OF_STREAM;
    v->SetFrequencyRatio(std::clamp(pitch, 0.1f, 4.0f));
    v->SetVolume(level(c, gain));
    set_pan(v, cv.sound.format.nChannels, pan);
    if (SUCCEEDED(v->SubmitSourceBuffer(&buf))) v->Start();
}

namespace {
void stop_loop_locked(LoopVoice& l) {
    if (!l.voice || !l.playing) return;
    l.voice->Stop();
    l.voice->FlushSourceBuffers();
    l.playing = false;
}
}  // namespace

void set_loop(size_t slot, Cue c, float gain, float pan, float pitch) {
    std::lock_guard lock(g_mutex);
    if (slot >= kLoopSlots || c >= Cue::Count) return;
    LoopVoice& l = g_loops[slot];
    gain = level(c, gain);
    if (gain <= 0) {
        // Kept running silent once started: stopping and restarting a voice every time a wall
        // comes and goes would click.
        if (l.voice && l.playing) l.voice->SetVolume(0);
        return;
    }
    if (!open_locked()) return;
    const Sound& snd = g_cues[static_cast<size_t>(c)].sound;
    if (snd.data.empty()) return;
    if (l.voice && l.cue != c) {
        l.voice->DestroyVoice();
        l.voice = nullptr;
        l.playing = false;
    }
    if (!l.voice) {
        if (FAILED(g_xa->CreateSourceVoice(&l.voice, &snd.format, 0, 4.0f))) {
            l.voice = nullptr;
            return;
        }
        l.cue = c;
    }
    l.voice->SetFrequencyRatio(std::clamp(pitch, 0.1f, 4.0f));
    l.voice->SetVolume(gain);
    set_pan(l.voice, snd.format.nChannels, pan);
    if (!l.playing) {
        XAUDIO2_BUFFER buf{};
        buf.AudioBytes = snd.bytes();
        buf.pAudioData = reinterpret_cast<const BYTE*>(snd.data.data());
        buf.LoopCount = XAUDIO2_LOOP_INFINITE;
        if (SUCCEEDED(l.voice->SubmitSourceBuffer(&buf)) && SUCCEEDED(l.voice->Start())) l.playing = true;
    }
}

void stop_loops() {
    std::lock_guard lock(g_mutex);
    for (auto& l : g_loops) stop_loop_locked(l);
}

void shutdown() {
    std::lock_guard lock(g_mutex);
    if (!g_xa) return;
    for (auto& l : g_loops) {
        if (l.voice) l.voice->DestroyVoice();
        l = {};
    }
    for (auto& cv : g_cues) {
        for (auto& v : cv.voices) {
            if (v) v->DestroyVoice();
            v = nullptr;
        }
    }
    if (g_master) g_master->DestroyVoice();
    g_master = nullptr;
    g_xa->Release();
    g_xa = nullptr;
}

}  // namespace e33::audio
