cmake_minimum_required(VERSION 3.22)
project(paintedaccess LANGUAGES C CXX ASM_MASM)

if(NOT MSVC)
    message(FATAL_ERROR "Painted Access builds with MSVC only (Visual Studio 2022 Build Tools).")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT: players need no Visual C++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# /EHa (not /EHsc): the engine layer's SEH guard catches access violations, and /EHa makes those
# unwind C++ destructors (locks, strings) on the way out.
string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/W4;/permissive-;/utf-8;/EHa>")
add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
# Debug information in release builds too, so a fault's log names the function and line (the
# engine layer reads version.pdb in the mod's folder). /Z7 keeps it in each object file, which suits
# Ninja's parallel compiles; the linker gathers it into the PDB.
add_compile_options("$<$<AND:$<CONFIG:Release>,$<COMPILE_LANGUAGE:C,CXX>>:/Z7>")

# ---- Version: from the release tag (tools/build.ps1 -Version); local builds are dev builds, which
# never update themselves. See docs/releasing.md.
set(PA_VERSION "0.0.0-dev" CACHE STRING "Painted Access version, MAJOR.MINOR.PATCH[-suffix]")
if(NOT PA_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)(-[0-9A-Za-z.-]+)?$")
    message(FATAL_ERROR "PA_VERSION must look like 1.2.3 or 1.2.3-beta.1, not '${PA_VERSION}'.")
endif()
set(PA_VERSION_MAJOR ${CMAKE_MATCH_1})
set(PA_VERSION_MINOR ${CMAKE_MATCH_2})
set(PA_VERSION_PATCH ${CMAKE_MATCH_3})
set(PA_GENERATED ${CMAKE_BINARY_DIR}/generated)
configure_file(src/version.h.in ${PA_GENERATED}/version.h @ONLY)
configure_file(src/loader/version.rc.in ${PA_GENERATED}/version.rc @ONLY)
message(STATUS "Painted Access version ${PA_VERSION}")

# ---- Pure core: no Windows, no engine. Unit-tested. ----
add_library(e33core STATIC
    src/core/text.cpp
    src/core/message.cpp
    src/core/announce_gate.cpp
    src/core/config.cpp
    src/core/pad_filter.cpp
    src/core/sony_pad.cpp
    src/core/nav_math.cpp
    src/core/level_north.cpp
    src/core/traversal.cpp
    src/core/navgrid.cpp
    src/core/ready_map.cpp
    src/core/scout.cpp
    src/core/moving.cpp
    src/core/tile_grid.cpp
    src/core/volley.cpp
    src/core/race.cpp
    src/core/ascent.cpp
    src/core/ways.cpp
    src/core/places.cpp
    src/core/explored.cpp
    src/core/climb.cpp
    src/core/boulders.cpp
    src/core/herd.cpp
    src/core/ledge_guard.cpp
    src/core/aim.cpp
    src/core/attack_cue.cpp
    src/core/settings_menu.cpp
    src/core/explore.cpp
    src/core/marks.cpp
    src/core/text_entry.cpp
    src/core/json.cpp
    src/core/update.cpp
    src/core/map_list.cpp
    src/core/saved_file.cpp
    src/core/wav.cpp
    src/core/weapon_looks.cpp
    src/core/wardrobe_looks.cpp
    src/core/skill_looks.cpp
)
target_include_directories(e33core PUBLIC src)

# ---- Unit tests (doctest, vendored single header) ----
add_executable(e33core_tests
    tests/test_main.cpp
    tests/test_text.cpp
    tests/test_settled_flag.cpp
    tests/test_riding.cpp
    tests/test_travel.cpp
    tests/test_scout.cpp
    tests/test_play_state.cpp
    tests/test_announce_gate.cpp
    tests/test_input.cpp
    tests/test_tap.cpp
    tests/test_sony_pad.cpp
    tests/test_nav.cpp
    tests/test_ready.cpp
    tests/test_ascent.cpp
    tests/test_class_index.cpp
    tests/test_key_rows.cpp
    tests/test_key_presses.cpp
    tests/test_climb.cpp
    tests/test_boulders.cpp
    tests/test_herd.cpp
    tests/test_aim.cpp
    tests/test_attack_cue.cpp
    tests/test_settings_menu.cpp
    tests/test_explore.cpp
    tests/test_moving.cpp
    tests/test_tile_grid.cpp
    tests/test_volley.cpp
    tests/test_race.cpp
    tests/test_ways.cpp
    tests/test_explored.cpp
    tests/test_update.cpp
    tests/test_map_list.cpp
    tests/test_saved_file.cpp
    tests/test_wav.cpp
    tests/test_weapon_looks.cpp
    tests/test_wardrobe_looks.cpp
    tests/test_skill_looks.cpp
)
target_include_directories(e33core_tests PRIVATE third_party/doctest)
target_link_libraries(e33core_tests PRIVATE e33core)
add_custom_target(check COMMAND e33core_tests DEPENDS e33core_tests USES_TERMINAL)

# ---- MinHook (vendored, BSD-2) ----
add_library(minhook STATIC
    third_party/minhook/src/buffer.c
    third_party/minhook/src/hook.c
    third_party/minhook/src/trampoline.c
    third_party/minhook/src/hde/hde64.c
)
target_include_directories(minhook PUBLIC third_party/minhook/include)
target_compile_options(minhook PRIVATE /W3 /utf-8)

# ---- The mod: built as version.dll so the game loads it ----
add_library(paintedaccess SHARED
    src/loader/dllmain.cpp
    src/loader/version_proxy.cpp
    src/loader/version_proxy.asm
    src/loader/version.def
    src/log.cpp
    src/speech/speech.cpp
    src/engine/engine.cpp
    src/ui/ui.cpp
    src/ui/widgets.cpp
    src/ui/focus.cpp
    src/ui/screens.cpp
    src/ui/battle.cpp
    src/ui/results.cpp
    src/ui/sheet.cpp
    src/ui/review.cpp
    src/ui/looks.cpp
    src/ui/rest_point.cpp
    src/ui/merchant.cpp
    src/ui/curator.cpp
    src/ui/prompts.cpp
    src/ui/world_map.cpp
    src/ui/lumina.cpp
    src/ui/loadout.cpp
    src/ui/party.cpp
    src/ui/keybinds.cpp
    src/ui/drive.cpp
    src/ui/tile_lists.cpp
    src/ui/combat_cues.cpp
    src/ui/nav.cpp
    src/ui/doors.cpp
    src/ui/petank.cpp
    src/ui/boulders.cpp
    src/ui/volley.cpp
    src/ui/cutscenes.cpp
    src/ui/switching.cpp
    src/ui/race.cpp
    src/ui/nav_route.cpp
    src/ui/ready_file.cpp
    src/ui/explore.cpp
    src/ui/places.cpp
    src/ui/unexplored.cpp
    src/ui/assists.cpp
    src/ui/press_cue.cpp
    src/audio/audio.cpp
    src/audio/decode.cpp
    src/audio/tones.cpp
    src/ui/bindings.cpp
    src/input/input.cpp
    src/update/update.cpp
    src/update/net.cpp
    src/update/dialog.cpp
    src/update/maps.cpp
    ${PA_GENERATED}/version.rc
)
set_target_properties(paintedaccess PROPERTIES OUTPUT_NAME version)
target_include_directories(paintedaccess PRIVATE ${PA_GENERATED})
target_link_libraries(paintedaccess PRIVATE e33core minhook winhttp bcrypt)
# /DEBUG writes version.pdb; it would also turn off these two optimizations, so they're named again.
target_link_options(paintedaccess PRIVATE "$<$<CONFIG:Release>:/DEBUG;/OPT:REF;/OPT:ICF>")

# ---- Dev tool: speech without the game ----
add_executable(speech_test tools/speech_test.cpp src/log.cpp src/speech/speech.cpp)
target_include_directories(speech_test PRIVATE src)

# ---- Dev tool: the published maps' list, and fetching them without the game ----
add_executable(maps_tool tools/maps_tool.cpp src/log.cpp src/update/maps.cpp src/update/net.cpp src/update/dialog.cpp)
target_include_directories(maps_tool PRIVATE ${PA_GENERATED})
target_link_libraries(maps_tool PRIVATE e33core winhttp bcrypt)

# ---- The shipped sounds: the mod's own tones as WAV files in <build>/sounds, with their readme.
# It stops the build if the readme doesn't name every sound. ----
add_executable(write_sounds tools/write_sounds.cpp src/audio/tones.cpp)
target_link_libraries(write_sounds PRIVATE e33core)
set(PA_SOUNDS_README ${CMAKE_SOURCE_DIR}/installer/sounds-readme.txt)
add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/sounds/readme.txt
    COMMAND write_sounds ${PA_SOUNDS_README} ${CMAKE_BINARY_DIR}/sounds
    DEPENDS write_sounds ${PA_SOUNDS_README})
add_custom_target(sounds ALL DEPENDS ${CMAKE_BINARY_DIR}/sounds/readme.txt)
