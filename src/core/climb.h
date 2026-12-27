// Climbing walls (the game's BP_Holds): chains of handholds, each hold linked to the ones next to it.
// The game moves the climber to the linked hold that best matches the stick on screen
// (BP_Holds CheckMoveToNextClimbingElement), gets them off at a top hold when they push up
// (CheckCanExitToTop) and at a bottom hold when they push down (CheckCanExitToBottom). Climbing
// starts by interacting near an entry hold (a top or bottom one).
//
// Of the game's 55 walls (tools/assetdump/climb_survey.py), 52 are a single chain from one entry
// hold to another: autowalk climbs those. The rest fork (Frozen Heart, Gestral Beach's climbing
// challenges) and are left to the player, with each hold's ways onward spoken.
#pragma once

#include <utility>
#include <vector>

#include "core/navgrid.h"

namespace e33::core {

struct Hold {
    P3 pos;              // the hold (its actor)
    P3 exit;             // an entry hold's EnterExitLocation: where the climber stands to get on and is put on getting off
    bool top = false;    // IsTopHold: pushing up here gets off
    bool bottom = false; // IsBottomHold: pushing down here gets off
    std::vector<int> links;  // LinkedHolds, as indices
};

// One way across a wall: from an entry hold to another, through `holds` (first and last are the ends).
struct ClimbPath {
    std::vector<int> holds;
};

// Every wall with a single way through, both ways: a chain of holds, none linked to more than two,
// whose two ends are its only entry holds. One got on in the middle, at a bottom hold with both ways on going
// up, is two: an arm each.
std::vector<ClimbPath> single_path_climbs(const std::vector<Hold>& holds);

// Which way pushing the stick gets off at this end: up at a top hold, else down.
bool exits_up(const Hold& end);

// Directions on a wall, as the climber sees them from behind (the camera facing the wall).
enum class WallDir : uint8_t { Up, UpRight, Right, DownRight, Down, DownLeft, Left, UpLeft };
// `to` seen from `from` with the camera at `camera_yaw` degrees: across along the camera's right,
// up in height.
WallDir wall_dir(const P3& from, const P3& to, double camera_yaw);
// The stick (x right, y up), full length, towards `to`.
std::pair<double, double> climb_stick(const P3& from, const P3& to, double camera_yaw);

}  // namespace e33::core
