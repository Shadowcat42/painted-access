#include "update/update.h"

#include <windows.h>

#include <MinHook.h>

#include <atomic>
#include <format>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

#include "core/saved_file.h"
#include "core/strings.h"
#include "core/update.h"
#include "log.h"
#include "update/dialog.h"
#include "update/maps.h"
#include "update/net.h"
#include "version.h"

namespace e33::update {

namespace {

namespace cu = core::update;

// How long the game's first window may wait for the check when there's nothing to ask.
constexpr ULONGLONG kHoldMs = 5000;
constexpr int kCheckTimeoutMs = 3000;
// When the player asked for the check, a slow connection gets longer.
constexpr ULONGLONG kRequestedHoldMs = 30000;
constexpr int kRequestedTimeoutMs = 10000;
constexpr int kDownloadTimeoutMs = 30000;

enum State : int { Checking, Dialog, Done, GaveUp };
std::atomic<int> g_state{Done};
std::atomic<DWORD> g_mod_thread{0};
std::atomic<DWORD> g_check_thread{0};
ULONGLONG g_deadline = 0;
HANDLE g_done = nullptr;
std::atomic<bool> g_held_logged{false};

std::filesystem::path g_dir;  // the mod's folder
cu::Version g_current;
cu::State g_saved;
std::mutex g_state_mutex;  // g_saved and its file
std::string g_message;
std::atomic<bool> g_checking_now{false};
bool g_check_enabled = false;  // the player's setting
bool g_check_updates = false;  // this start looks for a new version
bool g_long_hold = false;      // the player is waiting for what it does

using CreateWindowExWFn = HWND(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
CreateWindowExWFn g_real_create = nullptr;
void* g_create_target = nullptr;

std::string utf8(std::wstring_view w) {
    if (w.empty()) return {};
    std::string s(WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), static_cast<int>(s.size()), nullptr, nullptr);
    return s;
}
std::wstring widen(std::string_view s) {
    if (s.empty()) return {};
    std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), static_cast<int>(w.size()));
    return w;
}

std::string read_file(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::filesystem::path g_state_path;  // data\update.txt

std::filesystem::path state_path() { return g_state_path; }

void save_state() {  // with g_state_mutex held
    std::ofstream out(state_path(), std::ios::binary | std::ios::trunc);
    out << cu::state_text(g_saved);
    if (!out) log::warn("updates: could not write {}", state_path().string());
}

// Waits, on a game thread about to make its first window, until the check is done.
void hold() {
    if (!g_held_logged.exchange(true)) log::info("updates: holding the game's first window for the update check");
    for (;;) {
        int s = g_state.load();
        if (s == Done || s == GaveUp) return;
        if (s == Checking && GetTickCount64() >= g_deadline) {
            if (g_state.compare_exchange_strong(s, GaveUp)) {
                log::info("updates: the check is taking too long; the game goes on");
                return;
            }
            continue;
        }
        WaitForSingleObject(g_done, 50);
    }
}

HWND WINAPI create_window_detour(DWORD ex_style, LPCWSTR cls, LPCWSTR name, DWORD style, int x, int y, int w, int h,
                                 HWND parent, HMENU menu, HINSTANCE instance, LPVOID param) {
    const int s = g_state.load();
    if ((s == Checking || s == Dialog) && !(style & WS_CHILD) && parent != HWND_MESSAGE) {
        const DWORD me = GetCurrentThreadId();
        if (me != g_mod_thread.load() && me != g_check_thread.load()) hold();
    }
    return g_real_create(ex_style, cls, name, style, x, y, w, h, parent, menu, instance, param);
}

bool install_hook() {
    if (const MH_STATUS st = MH_Initialize(); st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) return false;
    if (MH_CreateHookApiEx(L"user32", "CreateWindowExW", reinterpret_cast<LPVOID>(&create_window_detour),
                           reinterpret_cast<LPVOID*>(&g_real_create), &g_create_target) != MH_OK) {
        return false;
    }
    return MH_EnableHook(g_create_target) == MH_OK;
}

// Where to start the game again: through Steam when Steam started it, otherwise the same exe.
void relaunch_target(cu::HelperPlan& plan) {
    wchar_t app[32] = {};
    if (GetEnvironmentVariableW(L"SteamAppId", app, static_cast<DWORD>(std::size(app))) && app[0]) {
        plan.relaunch = "steam://rungameid/" + utf8(app);
        return;
    }
    wchar_t exe[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    plan.relaunch = utf8(exe);
    // The command line after the exe's own name.
    std::wstring_view cmd = GetCommandLineW();
    if (!cmd.empty() && cmd[0] == L'"') {
        const size_t close = cmd.find(L'"', 1);
        cmd = close == std::wstring_view::npos ? std::wstring_view{} : cmd.substr(close + 1);
    } else {
        const size_t space = cmd.find(L' ');
        cmd = space == std::wstring_view::npos ? std::wstring_view{} : cmd.substr(space);
    }
    while (!cmd.empty() && cmd[0] == L' ') cmd.remove_prefix(1);
    plan.relaunch_args = utf8(cmd);
}

// Starts the hidden PowerShell helper that installs once the game has closed.
bool start_helper(const cu::HelperPlan& plan) {
    const std::wstring script = widen(cu::helper_script(plan));
    const std::string encoded =
        cu::base64(std::string_view(reinterpret_cast<const char*>(script.data()), script.size() * sizeof(wchar_t)));
    wchar_t system[MAX_PATH] = {};
    GetSystemDirectoryW(system, MAX_PATH);
    const std::wstring ps = std::wstring(system) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    std::wstring cmd = L"\"" + ps + L"\" -NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -EncodedCommand " +
                       widen(encoded);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    // Out of the game's job object if it has one, so closing the game doesn't close the helper.
    BOOL ok = CreateProcessW(ps.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_BREAKAWAY_FROM_JOB,
                             nullptr, nullptr, &si, &pi);
    if (!ok) {
        log::info("updates: helper without job breakaway (error {})", GetLastError());
        ok = CreateProcessW(ps.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    }
    if (!ok) {
        log::error("updates: could not start the helper (error {})", GetLastError());
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    log::info("updates: helper started (process {})", pi.dwProcessId);
    return true;
}

// Runs on the dialog's worker thread after Update: download, verify, remember, start the helper.
std::string install(const cu::Release& release, const std::string& url, const std::string& sha256) {
    wchar_t temp[MAX_PATH + 1] = {};
    GetTempPathW(MAX_PATH + 1, temp);
    const auto path = std::filesystem::path(temp) / cu::installer_name(release.version);
    log::info("updates: downloading {} to {}", url, path.string());
    std::string got;
    const auto r = net::download(url, path, got, kDownloadTimeoutMs);
    if (!r.ok) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
        return r.error;
    }
    if (got != sha256) {
        log::error("updates: checksum {} expected {}", got, sha256);
        std::error_code ec;
        std::filesystem::remove(path, ec);
        return std::string(strings::update_bad_checksum);
    }
    log::info("updates: installer checksum matches");
    {
        std::lock_guard lock(g_state_mutex);
        g_saved.installing = release.version;
        save_state();
    }
    cu::HelperPlan plan;
    plan.pid = GetCurrentProcessId();
    plan.installer = utf8(path.wstring());
    // The mod's folder is <game>\Sandfall\Binaries\Win64\paintedaccess.
    plan.game_root = utf8(g_dir.parent_path().parent_path().parent_path().parent_path().wstring());
    plan.install_log = utf8((g_dir / L"paintedaccess-install.log").wstring());
    relaunch_target(plan);
    log::info("updates: will install into {} and start {} {}", plan.game_root, plan.relaunch, plan.relaunch_args);
    if (!start_helper(plan)) {
        std::lock_guard lock(g_state_mutex);
        g_saved.installing.reset();
        save_state();
        return std::string(strings::update_no_helper);
    }
    return {};
}

// For testing: what paintedaccess-update-source.txt in the mod's folder says (developers only;
// players never have the file). A releases URL, or "april" to have April 1st now.
std::string test_source() {
    std::string text = read_file(g_dir / L"paintedaccess-update-source.txt");
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) text.pop_back();
    return text;
}

// The releases address: GitHub, or the test source.
std::string releases_url() {
    if (const std::string text = test_source(); !text.empty() && text != "april") {
        log::info("updates: test source {}", text);
        return text;
    }
    return std::format("https://api.github.com/repos/{}/releases?per_page=20", kRepository);
}

// A newer version, with all that's needed to install it.
struct Found {
    cu::Offer offer;
    std::string installer_url;
    std::string sha256;
};
enum class Look { UpToDate, Available, Failed };

// Asks for the releases and picks the one to offer. Why a look failed goes to the log.
Look look(const std::optional<cu::Version>& skipped, int timeout_ms, Found& found) {
    std::string body;
    const auto r = net::get(releases_url(), body, timeout_ms);
    if (!r.ok) {
        if (r.status == 404) log::info("updates: no releases visible (404; the repository may still be private)");
        else log::warn("updates: check failed: {}", r.error);
        return Look::Failed;
    }
    std::string error;
    const auto releases = cu::parse_releases(body, &error);
    if (!releases) {
        log::warn("updates: could not read the releases list: {}", error);
        return Look::Failed;
    }
    auto offer = cu::choose(*releases, g_current, skipped);
    if (!offer) {
        log::info("updates: up to date ({} releases listed{})", releases->size(),
                  skipped ? ", skipped " + skipped->str() : std::string());
        return Look::UpToDate;
    }
    const auto& rel = offer->release;
    const std::string name = cu::installer_name(rel.version);
    const auto* installer = rel.asset(name);
    const auto* sums_asset = rel.asset(cu::kSumsName);
    if (!installer || !sums_asset) {
        log::warn("updates: {} is out but lacks {} or {}", rel.version.str(), name, cu::kSumsName);
        return Look::Failed;
    }
    std::string sums;
    if (const auto sr = net::get(sums_asset->url, sums, timeout_ms); !sr.ok) {
        log::warn("updates: could not fetch the checksums: {}", sr.error);
        return Look::Failed;
    }
    const auto sha = cu::sha256_for(sums, name);
    if (!sha) {
        log::warn("updates: no checksum listed for {}", name);
        return Look::Failed;
    }
    log::info("updates: {} is available", rel.version.str());
    found.installer_url = installer->url;
    found.sha256 = *sha;
    found.offer = std::move(*offer);
    return Look::Available;
}

// April 1st: the update window with made-up notes, once a year. Whatever is chosen, nothing is
// downloaded or changed, and a message says it was a joke.
void april_fools() {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    {
        std::lock_guard lock(g_state_mutex);
        if (test_source() != "april" && !cu::april_fools(now.wYear, now.wMonth, now.wDay, g_saved)) return;
    }
    int expected = Checking;
    if (!g_state.compare_exchange_strong(expected, Dialog)) return;  // the game's window is already up
    log::info("updates: April Fools");
    {
        std::lock_guard lock(g_state_mutex);
        g_saved.april = now.wYear;
        save_state();
    }
    const auto notes = std::string(strings::update_version_heading(strings::april_version)) + "\r\n" + cu::plain_notes(strings::april_notes);
    dialog::show(strings::update_available(strings::april_version, g_current.str()), notes, nullptr);
    dialog::tell(std::string(strings::april_reveal));
}

// Offers a newer version if there is one. False if there's nothing to offer.
bool check() {
    std::optional<cu::Version> skipped;
    bool requested = false;
    {
        std::lock_guard lock(g_state_mutex);
        skipped = g_saved.skipped;
        requested = g_saved.requested.has_value();
    }
    Found found;
    if (look(skipped, requested ? kRequestedTimeoutMs : kCheckTimeoutMs, found) != Look::Available) return false;
    const auto& rel = found.offer.release;

    int expected = Checking;
    if (!g_state.compare_exchange_strong(expected, Dialog)) {
        log::info("updates: the game window is already up; asking at the next start");
        return true;
    }
    if (requested) {  // asked now, so the request is spent
        std::lock_guard lock(g_state_mutex);
        g_saved.requested.reset();
        save_state();
    }
    const auto choice = dialog::show(strings::update_available(rel.version.str(), g_current.str()), found.offer.changelog,
                                     [&] { return install(rel, found.installer_url, found.sha256); });
    switch (choice) {
        case dialog::Choice::Install:
            log::info("updates: closing the game so the installer can run");
            TerminateProcess(GetCurrentProcess(), 0);
            break;
        case dialog::Choice::Skip: {
            log::info("updates: skipping {}", rel.version.str());
            std::lock_guard lock(g_state_mutex);
            g_saved.skipped = rel.version;
            save_state();
            break;
        }
        case dialog::Choice::Later: log::info("updates: not now"); break;
    }
    return true;
}

DWORD WINAPI check_thread(LPVOID) {
    g_check_thread = GetCurrentThreadId();
    // A real update comes before the joke. A player who turned the check off gets neither.
    bool offered = g_check_updates && check();
    if (!offered) {
        offered = maps::ask(g_check_enabled, g_long_hold ? kRequestedTimeoutMs : kCheckTimeoutMs, [] {
            int expected = Checking;
            return g_state.compare_exchange_strong(expected, Dialog);
        });
    }
    if (!offered && g_check_enabled) april_fools();
    int s = g_state.load();
    while ((s == Checking || s == Dialog) && !g_state.compare_exchange_weak(s, Done)) {
    }
    SetEvent(g_done);
    if (g_create_target) MH_DisableHook(g_create_target);
    return 0;
}

}  // namespace

void start(const std::filesystem::path& mod_dir, bool check_enabled) {
    g_dir = mod_dir;
    g_check_enabled = check_enabled;
    std::string told;
    g_state_path = core::saved_file(mod_dir, "update.txt", "paintedaccess-update.txt", told);
    if (!told.empty()) log::info("saved files: {}", told);
    g_current = cu::parse_version(kVersion).value_or(cu::Version{0, 0, 0, "dev"});
    log::info("Painted Access version {}", g_current.str());
    bool requested = false;
    {
        std::lock_guard lock(g_state_mutex);
        g_saved = cu::parse_state(read_file(state_path()));
        if (g_saved.installing) {
            if (cu::compare(g_current, *g_saved.installing) >= 0) {
                log::info("updates: {} installed", g_current.str());
            } else {
                log::warn("updates: the update to {} didn't install; see paintedaccess-install.log", g_saved.installing->str());
                g_message = strings::update_install_failed(g_saved.installing->str(), g_current.str());
            }
            g_saved.installing.reset();
            save_state();
        }
        if (g_saved.requested && cu::compare(g_current, *g_saved.requested) >= 0) {  // installed since
            g_saved.requested.reset();
            save_state();
        }
        requested = g_saved.requested.has_value();
    }
    if (requested) log::info("updates: the player asked for this check");
    const bool maps_window = maps::has_window(check_enabled);
    g_check_updates = !g_current.dev() && (check_enabled || requested);
    g_long_hold = requested || maps::has_window(false);
    if (!check_enabled && !requested && !maps_window) {
        log::info("updates: checking is off");
        return;
    }
    if (g_current.dev()) {
        log::info("updates: dev build; not checking");
        SYSTEMTIME now{};
        GetLocalTime(&now);
        if (!cu::april_fools(now.wYear, now.wMonth, now.wDay, g_saved) && test_source() != "april" && !maps_window) return;
    }
    g_done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_mod_thread = GetCurrentThreadId();
    g_deadline = GetTickCount64() + (g_long_hold ? kRequestedHoldMs : kHoldMs);
    g_state = Checking;
    if (!g_done || !install_hook()) {
        // Without the hook the dialog would come up over the starting game, so don't ask at all.
        log::error("updates: could not hold the game window; not checking");
        g_state = Done;
        return;
    }
    if (HANDLE t = CreateThread(nullptr, 0, check_thread, nullptr, 0, nullptr)) {
        CloseHandle(t);
    } else {
        g_state = Done;
        SetEvent(g_done);
        MH_DisableHook(g_create_target);
    }
}

bool check_now(std::function<void(const std::string&)> say) {
    if (g_checking_now.exchange(true)) return false;
    std::thread([say = std::move(say)] {
        std::string answer;
        if (g_current.dev()) {
            answer = strings::update_dev_build;
        } else {
            log::info("updates: checking now, from the menu");
            Found found;
            switch (look(std::nullopt, kRequestedTimeoutMs, found)) {
                case Look::Available: {
                    const auto& version = found.offer.release.version;
                    std::lock_guard lock(g_state_mutex);
                    g_saved.skipped.reset();
                    g_saved.requested = version;
                    save_state();
                    answer = strings::update_found(version.str());
                    break;
                }
                case Look::UpToDate: answer = strings::update_none(g_current.str()); break;
                case Look::Failed: answer = strings::update_check_failed; break;
            }
        }
        g_checking_now = false;
        say(answer);
    }).detach();
    return true;
}

void wait_until_done() {
    // GaveUp: the game went on without the check, which then never opens the dialog. The check
    // itself always ends: each of its network steps has a timeout.
    for (int s = g_state.load(); s == Checking || s == Dialog; s = g_state.load()) WaitForSingleObject(g_done, 50);
}

std::string startup_message() { return g_message; }

}  // namespace e33::update
