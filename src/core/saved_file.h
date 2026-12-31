#pragma once
// Where the mod's saved text files are: paintedaccess\data. Up to 0.2.0 they lay in the mod's folder itself, under longer names.

#include <filesystem>
#include <string>
#include <string_view>

namespace e33::core {

// The file to use, moving the old one there if it's the only one. One already in data is never overwritten; an old one that
// can't be moved is used where it is. `told`: what was done, for the log; empty when there was nothing to do.
std::filesystem::path saved_file(const std::filesystem::path& mod_dir, std::string_view name, std::string_view old_name, std::string& told);

}  // namespace e33::core
