#include <doctest/doctest.h>

#include "core/key_rows.h"

using namespace e33::core;

TEST_CASE("key rows: a rebound key is found by the key it came with") {
    const std::vector<KeyRow> jump = {{"SpaceBar", "SpaceBar"}, {"Gamepad_FaceButton_Bottom", "Gamepad_LeftShoulder"}};
    CHECK(bound_key(jump, "Gamepad_FaceButton_Bottom") == "Gamepad_LeftShoulder");
    CHECK(bound_key(jump, "SpaceBar") == "SpaceBar");
    CHECK(bound_key(jump, "Gamepad_LeftY") == "Gamepad_LeftY");  // not in the row: can't be changed
    CHECK(bound_key({}, "E") == "E");
    CHECK(device_key(jump, true) == "Gamepad_LeftShoulder");
    CHECK(device_key(jump, false) == "SpaceBar");
}

TEST_CASE("key rows: one taken away has no key") {
    const std::vector<KeyRow> row = {{"E", "None"}, {"Gamepad_FaceButton_Left", ""}};
    CHECK(bound_key(row, "E").empty());
    CHECK(bound_key(row, "Gamepad_FaceButton_Left").empty());
    CHECK(device_key(row, true).empty());
}

TEST_CASE("key rows: what a conflict took the key from, also between rows of one name") {
    const KeyList before = {{"Jump", "A"}, {"Shoot", "B"}, {"Shoot", "C"}, {"Run", "None"}};
    CHECK(lost_keys(before, {{"Jump", "C"}, {"Shoot", "B"}, {"Shoot", "None"}, {"Run", "None"}}) == std::vector<size_t>{2});
    CHECK(lost_keys(before, before).empty());
    CHECK(lost_keys(before, {}).empty());
}

TEST_CASE("key rows: the key behind Unreal's name") {
    CHECK(named_key("W")->vk == 'W');
    CHECK(named_key("One")->vk == '1');
    CHECK(named_key("NumPadEight")->vk == 0x68);
    CHECK(named_key("F12")->vk == 0x7B);
    CHECK(named_key("F")->vk == 'F');
    CHECK(named_key("LeftShift")->vk == 0xA0);
    CHECK(named_key("Tilde")->types == '`');
    CHECK(named_key("Tilde")->vk == 0);
    CHECK_FALSE(named_key("LeftMouseButton"));
    CHECK_FALSE(named_key("Gamepad_LeftY"));
    CHECK_FALSE(named_key("None"));
}
