// Game builds the mod knows. The loader reads these two fields from the exe's PE header and
// refuses to install hooks on anything not listed, because SDK offsets change between builds.
//
// The exe's TimeDateStamp is a reproducible-build hash rather than a real date, but it still
// changes with every build, so it works as an identifier. SizeOfImage guards against collisions.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace e33::core {

struct GameBuild {
    uint32_t pe_timestamp;
    uint32_t size_of_image;
    std::string_view label;     // human description, logged at startup
    std::string_view sdk_dir;   // folder under sdk/ generated for this build
    // Engine addresses, as offsets from the exe's image base (from sdk/<sdk_dir>/CppSDK/SDK/Basic.hpp).
    // Everything else is found at run time through the engine's own reflection data.
    uint32_t gobjects;          // FUObjectArray::ObjObjects (TUObjectArray)
    uint32_t append_string;     // FName::AppendString(FString&) const
    uint32_t process_event;     // UObject::ProcessEvent(UFunction*, void*)
    uint32_t gworld;            // UWorld* GWorld
};

inline constexpr std::array<GameBuild, 1> known_builds{{
    // Exe file dated 2025-12-01. Game version number not yet confirmed (check the title screen).
    // SHA-256 F40868E5AB4AF52520C9AE93A79CAA8398826795E1893AEA16B8162FB0D5922E
    {0xC2CCDB0Bu, 0x09F02000u, "build 2025-12-01", "2025-12-01", 0x093574F0u, 0x011A3640u, 0x013930D0u, 0x094D7598u},
}};

constexpr std::optional<GameBuild> find_build(uint32_t pe_timestamp, uint32_t size_of_image) {
    for (const auto& b : known_builds) {
        if (b.pe_timestamp == pe_timestamp && b.size_of_image == size_of_image) return b;
    }
    return std::nullopt;
}

}  // namespace e33::core
