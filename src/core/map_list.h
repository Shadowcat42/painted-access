#pragma once
// The published ready-made maps: their list, which of them a player needs, and what the mod remembers of the player's answer.
// Pure, for tests; the downloading is src/update/maps.cpp.

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace e33::core {

inline constexpr std::string_view kMapListName = "maps.txt";

// A line of the list: "<sha256>  <bytes>  <rules>  <file name>".
struct ListedMap {
    std::string sha256;  // lowercase hex
    uint64_t bytes = 0;
    uint32_t rules = 0;  // those it was made under (ReadyMap::rules)
    std::string file;    // "<level>.map" or "<level>.<state>.map"
    std::string level() const;
};
// Nothing if any line isn't one, or there's none: a list cut short would read as maps withdrawn. '#' starts a comment.
std::optional<std::vector<ListedMap>> parse_map_list(std::string_view text);
std::string map_list_text(const std::vector<ListedMap>& maps);
// A plain file name ending in ".map": it becomes a path on the player's disk.
bool map_file_name(std::string_view name);

struct MapPlan {
    std::vector<ListedMap> fetch;     // missing here, or another version
    std::vector<std::string> remove;  // here, but no longer published
    uint64_t bytes() const;
};
// `here`: the .map files in the folder, with their sums. A map this mod can't use isn't fetched, and one it has is kept.
struct LocalMap {
    std::string file, sha256;
};
MapPlan plan_maps(const std::vector<ListedMap>& listed, const std::vector<LocalMap>& here,
                  const std::function<bool(std::string_view level, uint32_t rules)>& usable);

// data\maps.txt in the mod's folder, which the installer also writes.
struct MapAnswer {
    std::optional<bool> wanted;  // the player's answer, once given
    std::string asked;           // the mod version it was given in
    bool before = false;         // the game waits for them, rather than downloading while it's played
    bool complete = false;       // all of them have been here once
};
MapAnswer parse_map_answer(std::string_view text);
std::string map_answer_text(const MapAnswer& a);
// Whether to ask at the start: never answered, or said no to an earlier version.
bool ask_for_maps(const MapAnswer& a, std::string_view version);
// Whether the game waits at the start for maps still missing. Only until they've all come once: later changes come meanwhile.
bool wait_for_maps(const MapAnswer& a);
// Whether to look for new and changed maps at the start. With the update check off, only until they've all come once.
bool fetch_maps(const MapAnswer& a, bool update_check);

}  // namespace e33::core
