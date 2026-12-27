#include <doctest/doctest.h>

#include "core/aim.h"

using namespace e33::core;

TEST_CASE("aim_offset: straight ahead, right, above, behind") {
    auto o = aim_offset(0, 0, 0, 0, 0, 1000, 0, 0);
    CHECK(o.yaw == doctest::Approx(0));
    CHECK(o.pitch == doctest::Approx(0));
    o = aim_offset(0, 0, 0, 0, 0, 1000, 1000, 0);  // +Y is right of +X in Unreal
    CHECK(o.yaw == doctest::Approx(45));
    o = aim_offset(0, 0, 0, 0, 0, 1000, 0, 1000);
    CHECK(o.pitch == doctest::Approx(45));
    o = aim_offset(0, 0, 0, 90, 0, 0, 1000, 0);  // camera turned right, target there
    CHECK(o.yaw == doctest::Approx(0));
    o = aim_offset(0, 0, 0, 170, 0, -1000, -100, 0);  // wraps across 180
    CHECK(o.yaw == doctest::Approx(15.7).epsilon(0.01));
}

TEST_CASE("aim_offset: camera pitched down") {
    const auto o = aim_offset(0, 0, 0, 0, -10, 1000, 0, 0);
    CHECK(o.pitch == doctest::Approx(10));
}

TEST_CASE("aim cues: pan, pitch, interval") {
    CHECK(aim_pan({45, 0}, 45) == doctest::Approx(1));
    CHECK(aim_pan({-90, 0}, 45) == doctest::Approx(-1));
    CHECK(aim_pan({0, 0}, 45) == doctest::Approx(0));
    CHECK(aim_pitch({0, 0}, 30) == doctest::Approx(1));
    CHECK(aim_pitch({0, 30}, 30) == doctest::Approx(2));
    CHECK(aim_pitch({0, -60}, 30) == doctest::Approx(0.5));
    CHECK(aim_interval_ms({0, 0}) == 120);
    CHECK(aim_interval_ms({90, 0}) == 600);
    CHECK(aim_interval_ms({20, 0}) == 360);
}

TEST_CASE("angular radius and on_point") {
    CHECK(angular_radius(100, 100) == doctest::Approx(45));
    CHECK(angular_radius(10, 1000) == doctest::Approx(0.573).epsilon(0.01));
    CHECK(on_point({1, 1}, 2));
    CHECK_FALSE(on_point({3, 0}, 2));
    CHECK(on_point({1.2, 0}, 0.2));  // the minimum
}

TEST_CASE("placement on the enemy") {
    const AimOffset c{10, 0};
    CHECK(placement({10, 5}, c).row == 0);       // above
    CHECK(placement({10, 5}, c).column == 1);
    CHECK(placement({12, 5}, c).column == 1);    // a little sideways stays middle
    CHECK(placement({6, -4}, c).row == 2);       // lower left
    CHECK(placement({6, -4}, c).column == 0);
    CHECK(placement({10.2, 0.1}, c).row == 1);   // the centre itself
    CHECK(placement({10.2, 0.1}, c).column == 1);
}

TEST_CASE("part names from components and bones") {
    CHECK(part_name("BP_FreeAimTargetPart_helmet", "head") == "helmet");
    CHECK(part_name("BP_FreeAimTargetPart", "upperarm_l") == "left upper arm");
    CHECK(part_name("TargetPart_Shoulder_L", "upperarm_l") == "left shoulder");
    CHECK(part_name("BP_FreeAimTargetPart_armR", "lowerarm_r_Middle") == "right arm");
    CHECK(part_name("BP_FreeAimTargetPart_CalfR", "calf_r") == "right lower leg");
    CHECK(part_name("BP_FreeAimTarget_LampL1", "LampMaster_Lam") == "left lamp");
    // The four of the Lamp Trial: a pair a side, which the list then numbers.
    CHECK(part_name("BP_FreeAimTarget_LampL2", "LampMaster_Lamp_05") == "left lamp");
    CHECK(part_name("BP_FreeAimTarget_LampR1", "None") == "right lamp");
    CHECK(part_name("BP_FreeAimTarget_LampR2", "None") == "right lamp");
    CHECK(part_name("BP_FreeAimTargetPart_Right", "licorne_eye_pupil_R") == "right eye");
    CHECK(part_name("BP_FreeAimTargetPart_WeakPoint", "spine_02") == "body");  // never "weak point"
    CHECK(part_name("BP_FreeAimTargetPartGloveLeft", "Licornapied_L_Hand") == "left glove");
    CHECK(part_name("BP_FreeAimLampmaster_External_C", "") == "lamp");
    CHECK(part_name("BP_CrulerFreeAimWeakSpot_C", "") == "");
    CHECK(part_name("BP_FreeAimTargetPart1", "") == "");
    CHECK(part_name("BP_FreeAimTargetPart_Body", "pelvis") == "body");
}

TEST_CASE("world free-aim targets are named by what they are") {
    CHECK(world_target_word("BP_EnviroDestructible_Barrel_A_C") == "barrel");
    CHECK(world_target_word("BP_EnviroDestructible_Pottery_B_Var2_C") == "pot");
    CHECK(world_target_word("BP_EnviroDestructible_Toy_Block_Pile_D_C") == "toy blocks");
    CHECK(world_target_word("BP_BreakableLamp_Child_B_C") == "lamp");
    CHECK(world_target_word("BP_MantaRay_Spline_C") == "manta ray");
    CHECK(world_target_word("BP_MovingEyeContorsionnist_C") == "eye");
    CHECK(world_target_word("BP_FreeAimTarget_Button_C") == "target");
    CHECK(world_target_word("BP_GPE_AttackTrigger_C") == "target");
}

TEST_CASE("a stretched hit shape is sized as the game sizes it") {
    // The Ultimate Sakapatate's shoulder: a ball stretched on z stays a ball.
    CHECK(ball_radius(50, 1, 1, 14) == doctest::Approx(50));
    CHECK(ball_radius(50, 2, 2, 2) == doctest::Approx(100));
    CHECK(ball_radius(50, -1, 1, 1) == doctest::Approx(50));
    CHECK(capsule_radius(40, 1, 1.5) == doctest::Approx(60));
    CHECK(box_radius(30, 30, 30, 1, 1, 4) == doctest::Approx(60));
}
