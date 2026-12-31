#include "core/saved_file.h"

#include <format>
#include <system_error>

namespace e33::core {

std::filesystem::path saved_file(const std::filesystem::path& mod_dir, std::string_view name, std::string_view old_name, std::string& told) {
    told.clear();
    const auto old = mod_dir / old_name;
    const auto now = mod_dir / "data" / name;
    std::error_code ec;
    std::filesystem::create_directories(now.parent_path(), ec);
    if (old_name.empty() || !std::filesystem::exists(old, ec)) return now;
    if (std::filesystem::exists(now, ec)) {
        told = std::format("{} is there, and data\\{} too: the one in data is used", old_name, name);
        return now;
    }
    if (!ec) std::filesystem::rename(old, now, ec);
    if (ec) {
        told = std::format("{} couldn't be moved into data ({}): used where it is", old_name, ec.message());
        return old;
    }
    told = std::format("{} moved to data\\{}", old_name, name);
    return now;
}

}  // namespace e33::core
