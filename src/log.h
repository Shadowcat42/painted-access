// Line-oriented log file in the mod's folder (never AppData). Thread-safe; each line is flushed
// immediately so the log survives a game crash.
#pragma once

#include <filesystem>
#include <format>
#include <string>
#include <string_view>

namespace e33::log {

// Opens (truncating) `path`. Safe to call once; later calls are ignored.
void init(const std::filesystem::path& path);

void write(std::string_view level, std::string_view message);

template <class... Args>
void info(std::format_string<Args...> fmt, Args&&... args) {
    write("info", std::format(fmt, std::forward<Args>(args)...));
}

template <class... Args>
void warn(std::format_string<Args...> fmt, Args&&... args) {
    write("warn", std::format(fmt, std::forward<Args>(args)...));
}

template <class... Args>
void error(std::format_string<Args...> fmt, Args&&... args) {
    write("error", std::format(fmt, std::forward<Args>(args)...));
}

}  // namespace e33::log
