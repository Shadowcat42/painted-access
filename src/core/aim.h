// Free aim: where a target sits relative to the crosshair, as angles, and how the aiming tone
// renders that (pan, pitch, pulse rate). The crosshair is the camera's centre: the game's own hover
// test (AC_jRPG_BattleManager.UpdateFreeAimHover -> ComputeFreeAim3rdPersonTargetLocation) traces
// from the camera.
#pragma once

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

}  // namespace e33::core
