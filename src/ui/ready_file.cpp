#include "ui/ready_file.h"

#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <mutex>
#include <thread>

#include "log.h"
#include "ui/squeeze.h"

namespace e33::ui {

namespace {
std::mutex g_lock;
unsigned g_asked = 0;  // which reading is the current one
std::unique_ptr<core::ReadyMap> g_read;
}  // namespace

void read_ready_file(const std::string& level, std::string_view state) {
    unsigned mine = 0;
    {
        const std::lock_guard lock(g_lock);
        mine = ++g_asked;
        g_read.reset();
    }
    if (level.empty()) return;
    wchar_t exe[1024]{};
    GetModuleFileNameW(nullptr, exe, 1023);
    const auto path = std::filesystem::path(exe).parent_path() / "paintedaccess" / "maps" / (level + (state.empty() ? "" : "." + std::string(state)) + ".map");
    std::error_code none;
    if (!std::filesystem::exists(path, none)) return;
    std::thread([path, level, mine] {
        try {
            const auto t0 = std::chrono::steady_clock::now();
            std::string bytes;
            {
                std::ifstream f(path, std::ios::binary);
                bytes.assign(std::istreambuf_iterator<char>(f), {});
            }
            const auto whole = unsqueeze(bytes);
            auto m = whole ? core::ReadyMap::read(*whole) : std::nullopt;
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
            if (!m || m->level != level) {
                log::write("nav", std::format("the ready-made map of {} can't be used: damaged, in another format, or of another level", level));
                return;
            }
            if (!core::map_rules_fit(level, m->rules)) {
                log::write("nav", std::format("the ready-made map of {} isn't used, it's out of date: made under rules {}, this mod has {}", level, m->rules, core::kMapRules));
                return;
            }
            log::write("nav", std::format("ready-made map of {} read in {} ms: {} squares, {} steps, {} other checks, {} things", level, ms, m->column_count(),
                                          m->edge_count(), m->fact_count(), m->things.size()));
            const std::lock_guard lock(g_lock);
            if (mine == g_asked) g_read = std::make_unique<core::ReadyMap>(std::move(*m));
        } catch (const std::exception& e) {
            log::write("nav", std::format("the ready-made map of {} couldn't be read: {}", level, e.what()));
        }
    }).detach();
}

std::unique_ptr<core::ReadyMap> take_ready_file() {
    const std::lock_guard lock(g_lock);
    return std::move(g_read);
}

}  // namespace e33::ui
