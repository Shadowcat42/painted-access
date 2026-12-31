#include "update/maps.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <fstream>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

#include "core/map_list.h"
#include "core/ready_map.h"
#include "core/strings.h"
#include "core/update.h"
#include "log.h"
#include "update/dialog.h"
#include "update/net.h"
#include "update/update.h"
#include "version.h"

namespace e33::update::maps {

namespace {

constexpr int kTimeoutMs = 30000;

std::filesystem::path g_dir;  // the mod's folder
std::function<void()> g_changed;
std::mutex g_mutex;  // g_answer and its file
core::MapAnswer g_answer;
std::atomic<bool> g_busy{false};
std::atomic<bool> g_began{false};  // a download was begun before the game's window
std::mutex g_say_mutex;            // the two below
Say g_say;                         // null until speech works
std::string g_unsaid;              // the last thing to say from before that
std::atomic<size_t> g_here{0};  // of the download going on
std::atomic<uint64_t> g_bytes{0}, g_all_bytes{0};

std::string read_file(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    if (in) ss << in.rdbuf();
    return ss.str();
}

std::filesystem::path answer_path() { return g_dir / L"data" / L"maps.txt"; }

void save() {  // with g_mutex held
    std::ofstream out(answer_path(), std::ios::binary | std::ios::trunc);
    out << core::map_answer_text(g_answer);
    if (!out) log::warn("maps: could not write {}", answer_path().string());
}

void say(const std::string& s) {
    const std::lock_guard lock(g_say_mutex);
    if (g_say) g_say(s);
    else g_unsaid = s;
}

void can_say(Say to) {
    const std::lock_guard lock(g_say_mutex);
    g_say = std::move(to);
    if (!g_unsaid.empty()) g_say(std::exchange(g_unsaid, {}));
}

void answer(bool wanted, bool before) {
    const std::lock_guard lock(g_mutex);
    g_answer.wanted = wanted;
    g_answer.before = before;
    g_answer.asked = kVersion;
    save();
}

// For testing: another place to fetch from, in paintedaccess-maps-source.txt (players never have it).
std::string test_source() {
    std::string s = read_file(g_dir / L"paintedaccess-maps-source.txt");
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '/')) s.pop_back();
    return s;
}

std::string base_url() {
    if (auto s = test_source(); !s.empty()) return s;
    return std::format("https://github.com/{}/releases/download/maps", kRepository);
}

// A build made here gets its maps with the build: fetching would put older ones over them.
bool local_build() {
    const auto v = core::update::parse_version(kVersion);
    return (!v || v->pre == "dev") && test_source().empty();
}

// What there is to do, or nothing if the list couldn't be had.
std::optional<core::MapPlan> look(int timeout_ms) {
    std::string text;
    if (const auto r = net::get(base_url() + "/" + std::string(core::kMapListName), text, timeout_ms); !r.ok) {
        log::warn("maps: could not get the list: {}", r.error);
        return std::nullopt;
    }
    const auto listed = core::parse_map_list(text);
    if (!listed) {
        log::warn("maps: the list can't be read");
        return std::nullopt;
    }
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<core::LocalMap> here;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(g_dir / L"maps", ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() == L".map") here.push_back({it->path().filename().string(), net::sha256_of(it->path())});
    }
    auto plan = core::plan_maps(*listed, here, [](std::string_view level, uint32_t rules) { return core::map_rules_fit(level, rules); });
    log::info("maps: {} listed, {} here ({} ms to check), {} to fetch ({} bytes), {} to remove", listed->size(), here.size(),
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count(), plan.fetch.size(), plan.bytes(),
              plan.remove.size());
    return plan;
}

// A virus scanner may hold a file open for a moment once it's written, and then it can't be renamed (error 32, one map of 68 in the
// first real download, 2026-12-30). So it's tried for a while. 0 once it's in place, or the error.
DWORD put_in_place(const std::filesystem::path& part, const std::filesystem::path& to) {
    for (const auto t0 = GetTickCount64();; Sleep(100)) {
        if (MoveFileExW(part.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) return 0;
        const DWORD error = GetLastError();
        const bool held = error == ERROR_SHARING_VIOLATION || error == ERROR_ACCESS_DENIED || error == ERROR_LOCK_VIOLATION;
        if (!held || GetTickCount64() - t0 > 5000) return error;
    }
}

bool fetch(const core::ListedMap& m) {
    const auto to = g_dir / L"maps" / m.file;
    auto part = to;
    part += L".part";
    std::string got;
    std::string why;
    std::error_code ec;
    if (std::filesystem::exists(part, ec)) got = net::sha256_of(part);  // whole, but it couldn't be put in place before
    if (got != m.sha256) {
        if (const auto r = net::download(base_url() + "/" + m.file, part, got, kTimeoutMs, [](size_t n) { g_bytes += n; }); !r.ok) why = r.error;
        else if (got != m.sha256) why = "it didn't match its checksum";
    }
    if (why.empty()) {
        const DWORD error = put_in_place(part, to);
        if (!error) return true;
        log::warn("maps: {} is here but could not be put in place (error {})", m.file, error);
        return false;  // the part stays, for the next try
    }
    log::warn("maps: {}: {}", m.file, why);
    std::filesystem::remove(part, ec);
    return false;
}

// `asked`: the player is waiting for an answer, so there's one whatever comes of it.
void run(bool asked) {
    const auto plan = look(kTimeoutMs);
    if (!plan) {
        if (asked) say(std::string(strings::maps_no_list));
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(g_dir / L"maps", ec);
    for (const auto& f : plan->remove) {
        log::info("maps: {} is no longer published, removed", f);
        std::filesystem::remove(g_dir / L"maps" / f, ec);
    }
    g_here = 0;
    g_bytes = 0;
    g_all_bytes = plan->bytes();
    uint64_t passed = 0;
    if (!plan->fetch.empty()) say(strings::maps_downloading(plan->fetch.size(), plan->bytes()));
    size_t in_a_row = 0;
    std::vector<core::ListedMap> again;
    for (const auto& m : plan->fetch) {
        g_bytes = passed;  // whatever came of the one before
        passed += m.bytes;
        if (in_a_row == 3) {  // the connection is gone: no use waiting for each
            again.push_back(m);
            continue;
        }
        if (fetch(m)) {
            ++g_here;
            in_a_row = 0;
            if (g_changed) g_changed();
        } else {
            again.push_back(m);
            ++in_a_row;
        }
    }
    g_bytes = passed;
    // Those that failed once more, unless there's no connection.
    size_t failed = 0;
    for (const auto& m : again) {
        if (in_a_row < 3 && fetch(m)) {
            ++g_here;
            if (g_changed) g_changed();
        } else {
            ++failed;
        }
    }
    log::info("maps: {} fetched, {} failed", g_here.load(), failed);
    {
        const std::lock_guard lock(g_mutex);
        if (g_answer.complete != (failed == 0)) {  // not complete: the next start fetches the rest, whatever the update check says
            g_answer.complete = failed == 0;
            save();
        }
    }
    if (failed) say(strings::maps_failed(failed));
    else if (!plan->fetch.empty()) say(std::string(strings::maps_done));
    else if (asked) say(std::string(strings::maps_up_to_date));
}

void run_apart(bool asked) {  // with g_busy taken
    std::thread([asked] {
        try {
            run(asked);
        } catch (const std::exception& e) {
            log::error("maps: {}", e.what());
            if (asked) say(std::string(strings::maps_no_list));
        }
        g_all_bytes = 0;
        g_busy = false;
    }).detach();
}

}  // namespace

void init(const std::filesystem::path& mod_dir, std::function<void()> changed) {
    const std::lock_guard lock(g_mutex);
    g_dir = mod_dir;
    g_changed = std::move(changed);
    std::error_code ec;
    std::filesystem::create_directories(answer_path().parent_path(), ec);
    g_answer = core::parse_map_answer(read_file(answer_path()));
}

bool has_window(bool may_ask) {
    if (local_build()) return false;
    const std::lock_guard lock(g_mutex);
    return core::wait_for_maps(g_answer) || (may_ask && core::ask_for_maps(g_answer, kVersion));
}

bool ask(bool may_ask, int timeout_ms, const std::function<bool()>& claim) {
    if (!has_window(may_ask)) return false;
    const auto plan = look(timeout_ms);
    if (!plan || plan->fetch.empty() || !claim()) return false;
    bool chosen = false;
    {
        const std::lock_guard lock(g_mutex);
        chosen = core::wait_for_maps(g_answer);
    }
    const auto begin = [](bool before) {
        answer(true, before);
        g_began = true;
        if (!g_busy.exchange(true)) run_apart(true);
    };
    dialog::MapDownload d;
    d.begin = [&] { begin(true); };
    d.busy = [] { return g_busy.load(); };
    d.percent = [] { return progress().value_or(0); };
    d.status = [] {
        const auto p = progress();
        return p ? strings::maps_progress(*p, g_bytes, g_all_bytes) : std::string(strings::maps_checking);
    };
    switch (dialog::maps(strings::maps_question(plan->bytes()), chosen, d)) {
        case dialog::MapChoice::Waited: log::info("maps: waited for"); break;
        case dialog::MapChoice::WhilePlaying:
            log::info("maps: downloading while the game runs");
            if (g_began) answer(true, false);
            else begin(false);
            break;
        case dialog::MapChoice::No:
            log::info("maps: not now");
            answer(false, false);
            break;
    }
    return true;
}

void start(bool update_check, Say to) {
    can_say(std::move(to));
    if (g_began) return;
    {
        const std::lock_guard lock(g_mutex);
        if (local_build() || !core::fetch_maps(g_answer, update_check)) return;
    }
    if (!g_busy.exchange(true)) run_apart(false);
}

std::string fetch_now(Say to) {
    can_say(std::move(to));
    if (local_build()) return std::string(strings::maps_dev_build);
    if (g_busy.exchange(true)) {
        const auto p = progress();
        return p ? strings::maps_progress(*p, g_bytes, g_all_bytes) : std::string(strings::maps_checking);
    }
    answer(true, false);
    run_apart(true);
    return std::string(strings::maps_checking);
}

std::optional<int> progress() {
    const uint64_t all = g_all_bytes, came = g_bytes;
    if (!all) return std::nullopt;
    return static_cast<int>(came >= all ? 100 : came * 100 / all);
}

}  // namespace e33::update::maps
