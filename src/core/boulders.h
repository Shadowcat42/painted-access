// Boulders falling down a climbing wall (Gestral Beach's climb, docs/minigames.md). Each one runs along a
// fixed path (BP_GPE_Spline_FallingBoulder), as far along it as a curve in BP_GPE_FallingBoulder says for
// its time, at a rate of its own (1.2 to 1.7). So when one gets to the climber is known from the start.
#pragma once

#include <optional>
#include <vector>

#include "core/navgrid.h"

namespace e33::core {

constexpr double kBoulderEnd = 5.0;       // seconds of its time, at rate 1, to the end of its path
constexpr double kBoulderRadius = 51.2;   // its trigger: a 32 cm sphere, scaled 1.6
constexpr double kBoulderMeanRate = 1.45;

// How much of its path (0..1) a boulder has covered at `time` seconds of its own, and the other way round.
double boulder_covered(double time);
double boulder_time(double covered);

// A path, as points the same distance apart, first to last. It rolls out over the edge, then drops.
struct BoulderPath {
    std::vector<P3> points;
};
// How much of the path is covered at the point of it nearest to p. For a boulder whose own time can't be read.
double covered_at(const BoulderPath& path, const P3& p);

// Seconds from now until a boulder's trigger meets a body standing from `bottom` to `top`, by height alone, and
// until it's clear of it (negative: past). `at` is where its path passes the body's middle. Nothing if its
// path never comes down to the body.
struct BoulderPass {
    double reaches = 0, clear = 0;
    P3 at;
};
std::optional<BoulderPass> boulder_pass(const BoulderPath& path, double bottom, double top, double time, double rate);

// Its sound. `across`: how far to the climber's right its path is, in cm. Neighbouring lanes of the wall are
// about 295 cm apart; one further off than those next to the climber's makes none.
struct BoulderTone {
    float gain = 0, pan = 0, pitch = 1;
};
BoulderTone boulder_tone(double reaches, double across);
bool in_my_lane(double across);

}  // namespace e33::core
