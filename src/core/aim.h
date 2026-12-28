// Free aim: where a target sits relative to the crosshair, as angles, and how the aiming tone
// renders that (pan, pitch, pulse rate). The crosshair is the camera's centre: the game's own hover
// test (AC_jRPG_BattleManager.UpdateFreeAimHover -> ComputeFreeAim3rdPersonTargetLocation) traces
// from the camera.
#pragma once

#include <array>
#include <string>
#include <string_view>

namespace e33::core {

struct AimOffset {
    double yaw = 0;    // degrees, positive = target is right of the crosshair
    double pitch = 0;  // degrees, positive = target is above it
};

// Camera at (cx, cy, cz) looking along cam_yaw / cam_pitch (Unreal degrees: yaw about Z from +X,
// pitch up positive); target at (tx, ty, tz). Yaw is wrapped to -180..180.
AimOffset aim_offset(double cx, double cy, double cz, double cam_yaw, double cam_pitch, double tx, double ty, double tz);

// -1 (left) .. 1 (right): full pan at the edge of the view (half the horizontal field of view).
float aim_pan(const AimOffset& o, double half_fov);
// A frequency ratio: an octave up when the target is half_vfov or more above, an octave down below.
float aim_pitch(const AimOffset& o, double half_vfov);
// Time between pulses: quicker as the crosshair gets closer (120 ms on target, 600 ms at 40 degrees or more).
int aim_interval_ms(const AimOffset& o);

// A hit shape's radius in the world, from its own size and its x, y, z scale, as Unreal sizes it: a
// ball by its smallest scale, a capsule by the larger of x and y, a box each side by its own (the
// mean of its half-sides stands for it).
double ball_radius(double radius, double sx, double sy, double sz);
double capsule_radius(double radius, double sx, double sy);
double box_radius(double ex, double ey, double ez, double sx, double sy, double sz);

// Half the angle a sphere of `radius` subtends at `distance` (same units), in degrees.
double angular_radius(double radius, double distance);
// The crosshair is on a point: within its angular radius, and never stricter than min_deg (a tiny
// point would otherwise be impossible to hold).
bool on_point(const AimOffset& o, double angular_radius_deg, double min_deg = 1.5);

// Points spread over a target as the camera sees it, to test which of it something hides (a shield,
// an arm): the middle, then three rings out to 0.9 of its radius. x is right, y is up, in radii.
struct DiscPoint {
    double x = 0, y = 0;
};
inline constexpr size_t kDiscPoints = 31;
const std::array<DiscPoint, kDiscPoints>& disc_points();
// The point to lead the player to, of those that show: the middle when it and what's around it do,
// else the one with the most showing around it, so there's room to be a little off. `before` (the last
// answer, or -1) is kept while it's nearly as good, so the tone doesn't hop about. -1: nothing shows.
int best_showing(const std::array<bool, kDiscPoints>& shows, int before);

// Where a part sits on its enemy as the camera sees it: the part's offset minus the centre's.
// Rows and columns: 0 upper/left, 1 middle, 2 lower/right. An axis counts as middle when it is
// under half the larger offset (and under half a degree), so "upper" isn't "upper right"
// just because of a sliver of sideways offset.
struct Placement {
    int row = 1;
    int column = 1;
};
Placement placement(const AimOffset& part, const AimOffset& centre);

// A free-aim part's name from its component name ("BP_FreeAimTargetPart_helmet") and the bone it
// is attached to ("upperarm_l"), or a separate target's class name: "helmet", "left upper arm",
// "lamp". Empty when neither holds a known word (strings::part_words).
std::string part_name(std::string_view component, std::string_view bone);
// A world free-aim target's word from its class ("BP_EnviroDestructible_Barrel_A_C" -> "barrel"),
// or "target" (strings::world_target_words).
std::string world_target_word(std::string_view class_name);

}  // namespace e33::core
