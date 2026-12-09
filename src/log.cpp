#include "log.h"

#include <chrono>
#include <cstdio>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <share.h>

namespace e33::log {

namespace {

std::mutex g_mutex;
std::condition_variable g_wake;
std::FILE* g_file = nullptr;
std::string g_pending;  // lines waiting for the writer thread
const auto g_start = std::chrono::steady_clock::now();

// Disk writes happen on this thread, not in the game's frame. It writes whatever has queued up and
// flushes, so the file is at most a moment behind (a crash can lose only those last lines).
void writer() {
    std::string batch;
    for (;;) {
        {
            std::unique_lock lock(g_mutex);
            g_wake.wait(lock, [] { return !g_pending.empty(); });
            batch.swap(g_pending);
        }
        std::fwrite(batch.data(), 1, batch.size(), g_file);
        std::fflush(g_file);
        batch.clear();
    }
}

}  // namespace

void init(const std::filesystem::path& path) {
    std::lock_guard lock(g_mutex);
    if (g_file) return;
    // Shared read access so the log can be opened in an editor while the game runs.
    g_file = _wfsopen(path.c_str(), L"wb", _SH_DENYWR);
    if (g_file) {
        static constexpr unsigned char bom[] = {0xEF, 0xBB, 0xBF};  // UTF-8, so Notepad and screen readers agree
        std::fwrite(bom, 1, sizeof bom, g_file);
        std::fflush(g_file);
        std::thread(writer).detach();
    }
}

void write(std::string_view level, std::string_view message) {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - g_start)
                        .count();
    const std::string line = std::format("{:>9}.{:03} [{}] {}\r\n", ms / 1000, ms % 1000, level, message);
    {
        std::lock_guard lock(g_mutex);
        if (!g_file) return;
        g_pending += line;
    }
    g_wake.notify_one();
}

}  // namespace e33::log
