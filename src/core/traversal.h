// What the player's character can do, in numbers: how high a step it walks up, how far a jump
// carries it, which drops send it back to a checkpoint. The values come from the character's own movement component at
// run time (see docs/navigation.md); the defaults here are Unreal's and ALS's stock values, and the
// fall detector's own defaults (read from its Blueprint), used only until the game's are read. Pure: no engine, unit-tested.
#pragma once

#include <cstdint>
#include <optional>

namespace e33::core {

struct MoveLimits {
    bool can_jump = true;              // Character.JumpMaxCount above 0; without it, no jumps and no climbing onto ledges
    double step_height = 45;          // CharacterMovement.MaxStepHeight
    double walkable_floor_z = 0.71;   // CharacterMovement.WalkableFloorZ: the lowest normal Z still walkable
    double jump_z_velocity = 420;     // CharacterMovement.JumpZVelocity
    // Holding jump keeps the character rising at JumpZVelocity for up to JumpMaxHoldTime when the
    // movement component doesn't apply gravity while jumping (this game: 0.2 s, gravity off; stock
    // Unreal: 0 s, gravity on).
    double jump_hold_time = 0;        // Character.JumpMaxHoldTime, seconds
    bool gravity_while_jumping = true;  // CharacterMovement.bApplyGravityWhileJumping
    double gravity = 980;             // |world gravity| * CharacterMovement.GravityScale, cm/s^2
    double run_speed = 375;           // top speed with the stick fully over (this game: 350, less in walking sections)
    double sprint_speed = 600;        // with sprint (this game: 720)
    // Speeding up (or braking) in the air, cm/s^2: CharacterMovement.MaxAcceleration * AirControl
    // (this game: 600 * 1.0; stock Unreal about 2048 * 0.05). The air speed tops out at run_speed.
    double air_accel = 0;
    double mantle_min = 50;           // ALS MantleComponent.GroundedTraceSettings.MinLedgeHeight
    double mantle_max = 250;          // ... MaxLedgeHeight
    double air_mantle_min = 0, air_mantle_max = 0;  // FallingTraceSettings: mantling in the air, above where the feet are then
    double capsule_radius = 35;
    double capsule_half_height = 90;
    // BP_FallDetectorComponent: a fall resets the player to a checkpoint (fade to black, teleport)
    // once the straight-line distance from where it began reaches KillDistance, or after KillTime.
    double kill_fall = 1800;          // KillDistance, cm; 0 = not known
    double kill_time = 5;             // KillTime, seconds
};

// How high a jump with the button held long enough rises, in cm.
double jump_apex(const MoveLimits& m);

// Horizontal distance a jump at `speed` covers before it comes down to a floor `dz` above the
// take-off floor (negative: below). nullopt if a floor that high can't be reached. A safety margin
// is taken off, because the run-up is never perfect.
std::optional<double> jump_reach(const MoveLimits& m, double speed, double dz);

// Seconds from take-off until a jump comes down to a floor `dz` above the take-off floor; nullopt
// if it can't reach that height. Button held the whole hold time.
std::optional<double> jump_time(const MoveLimits& m, double dz);
// Height above the take-off floor `t` seconds into a jump.
double jump_height_at(const MoveLimits& m, double t);

// The highest ledge a climb reaches, above the floor: the grounded mantle's MaxLedgeHeight, or a
// jump's apex plus the in-air mantle's (ALS checks for a ledge every tick in the air while there's
// movement input), whichever is higher. Only climbable ledges; see WorldOracle::climbable.
double climb_max(const MoveLimits& m);

// Horizontal distance covered in `t` seconds of flight, starting at `v0` and pushing forward all the
// way: air control speeds the character up at air_accel until `vmax`.
double jump_carry(const MoveLimits& m, double v0, double vmax, double t);
// A jump from standing still at the edge, stick pushed towards the landing as it leaves the ground:
// how far it safely reaches (margin applied), and how far it can carry at most. nullopt if it can't
// reach a floor `dz` up.
std::optional<double> stand_jump_reach(const MoveLimits& m, double dz);
std::optional<double> stand_jump_carry(const MoveLimits& m, double dz);

// How bad stepping off an edge is. None: a step or small hop down; Ledge: worth a warning; Reset:
// the fall detector would send the player back to a checkpoint (or no floor found below at all).
// Not death: the game has no fall damage, only that reset (BP_jRPG_Character_World's
// ResetLocationToCheckPoint).
enum class Drop : uint8_t { None, Ledge, Reset };
// drop_cm < 0 means no floor was found below.
Drop classify_drop(const MoveLimits& m, double drop_cm, double min_ledge_cm);

}  // namespace e33::core
