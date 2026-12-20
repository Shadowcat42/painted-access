#include "audio/audio.h"

#include <windows.h>

#include <xaudio2.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <mutex>
#include <numbers>
#include <vector>

#include "log.h"

#pragma comment(lib, "xaudio2.lib")

namespace e33::audio {

namespace {

constexpr int kRate = 44100;
constexpr size_t kVoicesPerCue = 4;  // the same cue can overlap itself (beacon, repeated warnings)

struct Sound {
    WAVEFORMATEX format{};
    std::vector<uint8_t> data;
};

struct CueVoices {
    Sound sound;
    std::array<IXAudio2SourceVoice*, kVoicesPerCue> voices{};
    size_t next = 0;
};

std::mutex g_mutex;
std::filesystem::path g_dir;
bool g_tried = false;  // the device is opened on the first cue, once
IXAudio2* g_xa = nullptr;
IXAudio2MasteringVoice* g_master = nullptr;
UINT32 g_out_channels = 2;
float g_volume = 0.8f;
std::array<CueVoices, kCueCount> g_cues;

// Looping slots: their own voices, each started once and then only changed.
struct LoopVoice {
    IXAudio2SourceVoice* voice = nullptr;
    Cue cue = Cue::Count;
    bool playing = false;
};
std::array<LoopVoice, kLoopSlots> g_loops;

// ---- Placeholder tones ----

struct Note {
    double hz_start, hz_end, ms, gap_ms;
};

Sound tones(std::initializer_list<Note> notes, double amplitude = 0.5) {
    Sound s;
    s.format.wFormatTag = WAVE_FORMAT_PCM;
    s.format.nChannels = 1;
    s.format.nSamplesPerSec = kRate;
    s.format.wBitsPerSample = 16;
    s.format.nBlockAlign = 2;
    s.format.nAvgBytesPerSec = kRate * 2;
    std::vector<int16_t> pcm;
    for (const Note& n : notes) {
        const int count = static_cast<int>(n.ms * kRate / 1000);
        double phase = 0;
        for (int i = 0; i < count; ++i) {
            const double t = static_cast<double>(i) / count;
            const double hz = n.hz_start + (n.hz_end - n.hz_start) * t;
            phase += 2 * std::numbers::pi * hz / kRate;
            // 5 ms attack, exponential-ish release: no clicks.
            const double attack = std::min(1.0, i / (0.005 * kRate));
            const double env = attack * (1.0 - t) * (1.0 - t * 0.5);
            pcm.push_back(static_cast<int16_t>(std::sin(phase) * env * amplitude * 32767));
        }
        pcm.insert(pcm.end(), static_cast<size_t>(n.gap_ms * kRate / 1000), 0);
    }
    s.data.resize(pcm.size() * 2);
    std::memcpy(s.data.data(), pcm.data(), s.data.size());
    return s;
}

// A seamless loop: whole cycles of each harmonic in exactly one second, constant level, so the
// end joins the start without a click.
Sound hum() {
    Sound s;
    s.format.wFormatTag = WAVE_FORMAT_PCM;
    s.format.nChannels = 1;
    s.format.nSamplesPerSec = kRate;
    s.format.wBitsPerSample = 16;
    s.format.nBlockAlign = 2;
    s.format.nAvgBytesPerSec = kRate * 2;
    std::vector<int16_t> pcm(kRate);
    for (int i = 0; i < kRate; ++i) {
        const double t = static_cast<double>(i) / kRate;
        const double v = std::sin(2 * std::numbers::pi * 160 * t) + 0.45 * std::sin(2 * std::numbers::pi * 320 * t) +
                         0.2 * std::sin(2 * std::numbers::pi * 480 * t);
        pcm[static_cast<size_t>(i)] = static_cast<int16_t>(v / 1.65 * 0.4 * 32767);
    }
    s.data.resize(pcm.size() * 2);
    std::memcpy(s.data.data(), pcm.data(), s.data.size());
    return s;
}

Sound placeholder(Cue c) {
    switch (c) {
        case Cue::Edge: return tones({{660, 660, 90, 50}, {660, 660, 90, 0}});            // two firm beeps
        case Cue::Jump: return tones({{500, 1000, 160, 0}});                               // a rising sweep
        case Cue::Action: return tones({{523, 523, 90, 20}, {784, 784, 120, 0}});          // up a fifth
        case Cue::Beacon: return tones({{880, 880, 45, 0}}, 0.35);                          // a soft tick
        case Cue::Arrived: return tones({{523, 523, 80, 10}, {659, 659, 80, 10}, {784, 784, 160, 0}});
        case Cue::ClimbHold: return tones({{700, 700, 70, 0}}, 0.6);                        // a short knock
        case Cue::ParryOnly: return tones({{1400, 1400, 35, 35}, {1400, 1400, 35, 0}});    // two sharp clicks
        case Cue::DodgeOnly: return tones({{1200, 500, 140, 0}});                           // a falling whoosh
        case Cue::Gradient: return tones({{300, 900, 280, 0}});                             // a slow rise
        case Cue::JumpCounter: return tones({{600, 600, 50, 5}, {900, 900, 50, 5}, {1200, 1200, 70, 0}});
        case Cue::QteWindow: return tones({{1320, 1320, 60, 0}});                           // a bright tick
        case Cue::QtePerfect: return tones({{1760, 1760, 45, 15}, {1760, 1760, 45, 0}});   // two higher ticks
        case Cue::AimTone: return tones({{660, 660, 40, 0}}, 0.3);                          // a soft blip
        case Cue::AimOn: return tones({{990, 990, 70, 0}}, 0.4);                            // on target
        case Cue::Wall: return hum();                                                        // a low hum, looped
        case Cue::Loot: return tones({{1568, 1568, 50, 10}, {2093, 2093, 80, 0}}, 0.4);     // a sparkle
        case Cue::Thing: return tones({{1047, 1047, 60, 0}}, 0.45);                         // a pluck
        case Cue::Person: return tones({{523, 523, 70, 15}, {659, 659, 90, 0}}, 0.45);      // two soft notes
        case Cue::Exit: return tones({{784, 392, 220, 0}}, 0.45);                           // a falling sweep
        case Cue::Breakable: return tones({{330, 300, 50, 0}}, 0.4);                        // a dull low knock
        case Cue::Strike: return tones({{440, 440, 40, 10}, {880, 880, 60, 0}}, 0.5);      // a quick up-octave tap
        case Cue::Defend: return tones({{1000, 1000, 45, 0}});                              // one firm click
        case Cue::DefendJump: return tones({{500, 1100, 90, 0}});                           // a quick rise
        default: return {};
    }
}

// ---- WAV files ----

bool load_wav(const std::filesystem::path& path, Sound& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    auto u32 = [&](size_t o) { uint32_t v; std::memcpy(&v, b.data() + o, 4); return v; };
    auto u16 = [&](size_t o) { uint16_t v; std::memcpy(&v, b.data() + o, 2); return v; };
    if (b.size() < 12 || std::memcmp(b.data(), "RIFF", 4) || std::memcmp(b.data() + 8, "WAVE", 4)) return false;
    bool have_fmt = false;
    for (size_t o = 12; o + 8 <= b.size();) {
        const uint32_t size = u32(o + 4);
        const size_t body = o + 8;
        if (body + size > b.size()) break;
        if (!std::memcmp(b.data() + o, "fmt ", 4) && size >= 16) {
            out.format.wFormatTag = u16(body);
            out.format.nChannels = u16(body + 2);
            out.format.nSamplesPerSec = u32(body + 4);
            out.format.nAvgBytesPerSec = u32(body + 8);
            out.format.nBlockAlign = u16(body + 12);
            out.format.wBitsPerSample = u16(body + 14);
            have_fmt = true;
        } else if (!std::memcmp(b.data() + o, "data", 4)) {
            out.data.assign(b.begin() + static_cast<ptrdiff_t>(body), b.begin() + static_cast<ptrdiff_t>(body + size));
        }
        o = body + size + (size & 1);
    }
    const auto& fm = out.format;
    if (!have_fmt || out.data.empty() || fm.wFormatTag != WAVE_FORMAT_PCM || fm.wBitsPerSample != 16 ||
        (fm.nChannels != 1 && fm.nChannels != 2)) {
        log::warn("audio: {} is not 16-bit PCM mono or stereo; using the placeholder", path.string());
        out = {};
        return false;
    }
    return true;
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

std::string_view cue_id(Cue c) {
    switch (c) {
        case Cue::Edge: return "edge";
        case Cue::Jump: return "jump";
        case Cue::Action: return "action";
        case Cue::Beacon: return "beacon";
        case Cue::Arrived: return "arrived";
        case Cue::ClimbHold: return "climb_hold";
        case Cue::ParryOnly: return "parry_only";
        case Cue::DodgeOnly: return "dodge_only";
        case Cue::Gradient: return "gradient";
        case Cue::JumpCounter: return "jump_counter";
        case Cue::QteWindow: return "qte_window";
        case Cue::QtePerfect: return "qte_perfect";
        case Cue::AimTone: return "aim_tone";
        case Cue::AimOn: return "aim_on";
        case Cue::Wall: return "wall";
        case Cue::Loot: return "loot";
        case Cue::Thing: return "thing";
        case Cue::Person: return "person";
        case Cue::Exit: return "exit";
        case Cue::Breakable: return "breakable";
        case Cue::Strike: return "strike";
        case Cue::Defend: return "defend";
        case Cue::DefendJump: return "defend_jump";
        default: return "?";
    }
}

void init(const std::filesystem::path& dll_dir, double volume) {
    std::lock_guard lock(g_mutex);
    g_dir = dll_dir;
    g_volume = static_cast<float>(std::clamp(volume, 0.0, 1.0));
}

void set_volume(double volume) {
    std::lock_guard lock(g_mutex);
    g_volume = static_cast<float>(std::clamp(volume, 0.0, 1.0));
}

namespace {
bool open_locked() {
    if (g_tried) return g_xa != nullptr;
    g_tried = true;
    const auto& dll_dir = g_dir;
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
    int files = 0;
    for (size_t i = 0; i < kCueCount; ++i) {
        const Cue c = static_cast<Cue>(i);
        CueVoices& cv = g_cues[i];
        const auto path = dll_dir / "sounds" / (std::string(cue_id(c)) + ".wav");
        if (load_wav(path, cv.sound)) ++files;
        else cv.sound = placeholder(c);
        for (auto& v : cv.voices) {
            if (FAILED(g_xa->CreateSourceVoice(&v, &cv.sound.format, 0, 4.0f))) v = nullptr;
        }
    }
    log::info("audio: {} output channels; {} cue sounds from files, the rest placeholder tones", g_out_channels, files);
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
    buf.AudioBytes = static_cast<UINT32>(cv.sound.data.size());
    buf.pAudioData = cv.sound.data.data();
    buf.Flags = XAUDIO2_END_OF_STREAM;
    v->SetFrequencyRatio(std::clamp(pitch, 0.1f, 4.0f));
    v->SetVolume(g_volume * std::clamp(gain, 0.0f, 1.0f));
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
    gain = std::clamp(gain, 0.0f, 1.0f) * g_volume;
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
        buf.AudioBytes = static_cast<UINT32>(snd.data.size());
        buf.pAudioData = snd.data.data();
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
