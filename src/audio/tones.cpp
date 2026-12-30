#include "audio/tones.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <numbers>
#include <utility>
#include <vector>

namespace e33::audio {

namespace {

constexpr int kRate = 44100;

struct Note {
    double hz_start, hz_end, ms, gap_ms;
};

core::Pcm tones(std::initializer_list<Note> notes, double amplitude = 0.5) {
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
    return {1, kRate, std::move(pcm)};
}

// A seamless loop: whole cycles of each harmonic in exactly one second, constant level, so the
// end joins the start without a click.
core::Pcm hum() {
    std::vector<int16_t> pcm(kRate);
    for (int i = 0; i < kRate; ++i) {
        const double t = static_cast<double>(i) / kRate;
        const double v = std::sin(2 * std::numbers::pi * 160 * t) + 0.45 * std::sin(2 * std::numbers::pi * 320 * t) +
                         0.2 * std::sin(2 * std::numbers::pi * 480 * t);
        pcm[static_cast<size_t>(i)] = static_cast<int16_t>(v / 1.65 * 0.4 * 32767);
    }
    return {1, kRate, std::move(pcm)};
}

// Rough ground: the wall hum broken up, thirteen short bursts a second, like dragging over stones. A seamless loop.
core::Pcm rough() {
    std::vector<int16_t> pcm(kRate);
    for (int i = 0; i < kRate; ++i) {
        const double t = static_cast<double>(i) / kRate, w = 2 * std::numbers::pi * t;
        const double v = std::sin(w * 160) + 0.6 * std::sin(w * 320) + 0.5 * std::sin(w * 480) + 0.3 * std::sin(w * 800);
        const double burst = std::pow(0.5 - 0.5 * std::cos(w * 13), 2);
        pcm[static_cast<size_t>(i)] = static_cast<int16_t>(v / 2.4 * burst * 0.6 * 32767);
    }
    return {1, kRate, std::move(pcm)};
}

// Water: a soft hiss that swells and falls once a second. Made of whole-cycle partials at scattered phases, so it
// loops without a seam.
core::Pcm water() {
    std::vector<double> sum(kRate, 0.0);
    double phase = 0;
    int partials = 0;
    for (int f = 350; f <= 1400; f += 7, ++partials) {
        phase = std::fmod(phase * 1.7 + 2.399963 * f, 2 * std::numbers::pi);
        const double step = 2 * std::numbers::pi * f / kRate, level = 350.0 / f;
        for (int i = 0; i < kRate; ++i) sum[static_cast<size_t>(i)] += level * std::sin(step * i + phase);
    }
    double peak = 1e-9;
    for (int i = 0; i < kRate; ++i) {
        double& v = sum[static_cast<size_t>(i)];
        v *= 0.65 - 0.35 * std::cos(2 * std::numbers::pi * i / kRate);
        peak = std::max(peak, std::fabs(v));
    }
    std::vector<int16_t> pcm(kRate);
    for (int i = 0; i < kRate; ++i) pcm[static_cast<size_t>(i)] = static_cast<int16_t>(sum[static_cast<size_t>(i)] / peak * 0.6 * 32767);
    return {1, kRate, std::move(pcm)};
}

// The balance tone: a soft reedy note, swelling five times a second so it isn't taken for the wall hum. A
// seamless loop, like it.
core::Pcm balance() {
    std::vector<int16_t> pcm(kRate);
    for (int i = 0; i < kRate; ++i) {
        const double t = static_cast<double>(i) / kRate, w = 2 * std::numbers::pi * t;
        const double v = (std::sin(w * 440) + 0.3 * std::sin(w * 880)) * (0.8 - 0.2 * std::cos(w * 5));
        pcm[static_cast<size_t>(i)] = static_cast<int16_t>(v / 1.3 * 0.35 * 32767);
    }
    return {1, kRate, std::move(pcm)};
}

// A boulder coming down: a hollow note, unlike the hum and the balance tone (odd harmonics only).
// A seamless loop. Played up to two octaves higher, falling to this as the boulder arrives.
core::Pcm boulder() {
    std::vector<int16_t> pcm(kRate);
    for (int i = 0; i < kRate; ++i) {
        const double w = 2 * std::numbers::pi * i / kRate;
        const double v = std::sin(w * 200) + 0.4 * std::sin(w * 600) + 0.2 * std::sin(w * 1000);
        pcm[static_cast<size_t>(i)] = static_cast<int16_t>(v / 1.6 * 0.4 * 32767);
    }
    return {1, kRate, std::move(pcm)};
}

}  // namespace

core::Pcm tone_for(Cue c) {
    switch (c) {
        case Cue::Edge: return tones({{660, 660, 90, 50}, {660, 660, 90, 0}});            // two firm beeps
        case Cue::Jump: return tones({{500, 1000, 160, 0}});                               // a rising sweep
        case Cue::Action: return tones({{523, 523, 90, 20}, {784, 784, 120, 0}});          // up a fifth
        case Cue::Beacon: return tones({{880, 880, 45, 0}}, 0.35);                          // a soft tick
        case Cue::Arrived: return tones({{523, 523, 80, 10}, {659, 659, 80, 10}, {784, 784, 160, 0}});
        case Cue::ClimbHold: return tones({{700, 700, 70, 0}}, 0.6);                        // a short knock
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
        case Cue::Petank: return tones({{700, 1050, 45, 10}, {1050, 750, 55, 0}}, 0.45);     // a bouncy chirp
        case Cue::PetankBase: return tones({{392, 392, 200, 0}}, 0.45);                      // a low soft bell
        case Cue::Strike: return tones({{440, 440, 40, 10}, {880, 880, 60, 0}}, 0.5);      // a quick up-octave tap
        case Cue::Defend: return tones({{1000, 1000, 45, 0}});                              // one firm click
        case Cue::DefendJump: return tones({{500, 1100, 90, 0}});                           // a quick rise
        case Cue::Way: return tones({{260, 520, 120, 0}, {520, 520, 110, 0}}, 0.45);         // a soft swell, up an octave
        case Cue::Balance: return balance();
        case Cue::WallRough: return rough();
        case Cue::WallWater: return water();
        case Cue::PlatformNear: return tones({{392, 392, 70, 10}, {587, 587, 70, 10}, {784, 784, 130, 0}});  // three steps up
        case Cue::PlatformAway: return tones({{587, 587, 70, 10}, {392, 392, 130, 0}}, 0.4);                 // two steps down
        case Cue::Boulder: return boulder();
        case Cue::BoulderPast: return tones({{260, 90, 110, 0}}, 0.6);                      // a low thump
        case Cue::Ball: return tones({{180, 360, 110, 0}}, 0.7);                              // a hollow pop
        case Cue::FireBall: return tones({{900, 250, 70, 0}, {900, 250, 70, 0}, {900, 250, 90, 0}}, 0.6);  // a crackle
        case Cue::BallBeat: return tones({{330, 330, 60, 0}}, 0.7);                           // a woody knock
        case Cue::BallHere: return tones({{330, 330, 35, 0}, {990, 990, 60, 0}}, 0.7);        // the knock, with a ring
        case Cue::ControlLost: return tones({{1047, 1047, 90, 30}, {523, 523, 120, 0}}, 0.45);   // two beeps, down an octave
        case Cue::ControlBack: return tones({{523, 523, 90, 30}, {1047, 1047, 120, 0}}, 0.45);   // and up
        default: return {};
    }
}

std::string_view cue_id(Cue c) {
    switch (c) {
        case Cue::Edge: return "edge";
        case Cue::Jump: return "jump";
        case Cue::Action: return "action";
        case Cue::Beacon: return "beacon";
        case Cue::Arrived: return "arrived";
        case Cue::ClimbHold: return "climb_hold";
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
        case Cue::Petank: return "petank";
        case Cue::PetankBase: return "petank_base";
        case Cue::Strike: return "strike";
        case Cue::Defend: return "defend";
        case Cue::DefendJump: return "defend_jump";
        case Cue::Way: return "way";
        case Cue::Balance: return "balance";
        case Cue::WallRough: return "wall_rough";
        case Cue::WallWater: return "wall_water";
        case Cue::PlatformNear: return "platform_near";
        case Cue::PlatformAway: return "platform_away";
        case Cue::Boulder: return "boulder";
        case Cue::BoulderPast: return "boulder_past";
        case Cue::Ball: return "ball";
        case Cue::FireBall: return "fireball";
        case Cue::BallBeat: return "ball_beat";
        case Cue::BallHere: return "ball_here";
        case Cue::ControlLost: return "control_lost";
        case Cue::ControlBack: return "control_back";
        default: return "?";
    }
}

}  // namespace e33::audio
