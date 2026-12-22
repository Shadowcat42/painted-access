// Entry point. DllMain does only the version.dll forwarding and starts a thread; everything else
// runs on that thread once the loader lock is released.
#include <windows.h>

#include <filesystem>
#include <fstream>
#include <sstream>

#include "audio/audio.h"
#include "core/game_versions.h"
#include "core/strings.h"
#include "core/config.h"
#include "engine/engine.h"
#include "input/input.h"
#include "loader/version_proxy.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/ui.h"
#include "update/update.h"

namespace {

HMODULE g_self = nullptr;
// The game imports version.dll statically, so DllMain runs on the process's main thread, which is
// Unreal's game thread. (The first window to appear is the splash screen, drawn by its own thread.)
DWORD g_main_thread = 0;

std::filesystem::path module_dir(HMODULE m) {
    wchar_t buf[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(m, buf, static_cast<DWORD>(std::size(buf)));
    return std::filesystem::path(std::wstring(buf, n)).parent_path();
}

struct ExeId {
    uint32_t timestamp = 0;
    uint32_t size_of_image = 0;
};

ExeId read_exe_id() {
    const auto base = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
    const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    return {nt->FileHeader.TimeDateStamp, nt->OptionalHeader.SizeOfImage};
}

bool is_game_process() {
    wchar_t buf[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    const auto name = std::filesystem::path(std::wstring(buf, n)).filename().wstring();
    return _wcsicmp(name.c_str(), L"SandFall-Win64-Shipping.exe") == 0;
}

// Speaking before the game has a window failed with NVDA ("Internal backend error"). Wait, up
// to a minute, for any visible top-level window owned by this process. Returns the id of the
// thread that owns it, or 0 if none appeared.
DWORD wait_for_game_window() {
    for (int i = 0; i < 600; ++i) {
        DWORD thread = 0;
        EnumWindows(
            [](HWND hwnd, LPARAM param) -> BOOL {
                DWORD owner = 0;
                const DWORD tid = GetWindowThreadProcessId(hwnd, &owner);
                if (owner == GetCurrentProcessId() && IsWindowVisible(hwnd)) {
                    *reinterpret_cast<DWORD*>(param) = tid;
                    return FALSE;
                }
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&thread));
        if (thread) return thread;
        Sleep(100);
    }
    e33::log::warn("no game window after 60 s");
    return 0;
}

// The launcher starts the game in the background, and Windows' foreground lock then keeps the
// game window from taking focus: keyboard and controller do nothing until a mouse click. Bring the
// main window (class UnrealWindow) to the front once it is visible, borrowing the foreground
// thread's input state so SetForegroundWindow is allowed.
void bring_game_to_front() {
    HWND game = nullptr;
    for (int i = 0; i < 1200 && !game; ++i) {
        EnumWindows(
            [](HWND hwnd, LPARAM param) -> BOOL {
                DWORD owner = 0;
                GetWindowThreadProcessId(hwnd, &owner);
                wchar_t cls[64] = {};
                GetClassNameW(hwnd, cls, 64);
                if (owner == GetCurrentProcessId() && IsWindowVisible(hwnd) && wcscmp(cls, L"UnrealWindow") == 0) {
                    *reinterpret_cast<HWND*>(param) = hwnd;
                    return FALSE;
                }
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&game));
        if (!game) Sleep(100);
    }
    if (!game) {
        e33::log::warn("focus: no UnrealWindow after 2 minutes");
        return;
    }
    const HWND fg = GetForegroundWindow();
    DWORD fg_pid = 0;
    const DWORD fg_thread = fg ? GetWindowThreadProcessId(fg, &fg_pid) : 0;
    if (fg_pid == GetCurrentProcessId()) {
        e33::log::info("focus: game window already in front");
        return;
    }
    const DWORD me = GetCurrentThreadId();
    const bool attached = fg_thread && AttachThreadInput(me, fg_thread, TRUE);
    SetForegroundWindow(game);
    BringWindowToTop(game);
    if (attached) AttachThreadInput(me, fg_thread, FALSE);
    e33::log::info("focus: brought game window to front: {}", GetForegroundWindow() == game ? "yes" : "no");
}

// Diagnostic (startup click problem): log every foreground-window change for the first 3 minutes.
DWORD WINAPI watch_foreground(LPVOID) {
    HWND last = reinterpret_cast<HWND>(-1);
    for (int i = 0; i < 180 * 4; ++i) {
        const HWND fg = GetForegroundWindow();
        if (fg != last) {
            last = fg;
            DWORD pid = 0;
            if (fg) GetWindowThreadProcessId(fg, &pid);
            wchar_t cls[64] = {};
            if (fg) GetClassNameW(fg, cls, 64);
            char cls8[128] = {};
            WideCharToMultiByte(CP_UTF8, 0, cls, -1, cls8, sizeof cls8, nullptr, nullptr);
            e33::log::info("foreground: {} window, class {}", pid == GetCurrentProcessId() ? "game" : "other", cls8);
        }
        Sleep(250);
    }
    return 0;
}

// The player's files from when they lay beside version.dll, among the game's own.
// Only test builds before the first release put them there: remove this before that release.
void move_old_files(const std::filesystem::path& dir) {
    for (const wchar_t* name : {L"paintedaccess.ini", L"paintedaccess_marks.txt", L"paintedaccess_spots.txt"}) {
        const auto from = dir.parent_path() / name, to = dir / name;
        std::error_code ec;
        if (!std::filesystem::exists(from, ec) || std::filesystem::exists(to, ec)) continue;
        std::filesystem::rename(from, to, ec);
        if (ec) e33::log::error("files: could not move {} into the mod's folder: {}", from.string(), ec.message());
        else e33::log::info("files: moved {} into the mod's folder", from.string());
    }
}

// paintedaccess.ini in the mod's folder. A missing file is written with the defaults, so players can
// find and edit it; a broken line is skipped and logged, never fatal.
e33::core::Config load_config(const std::filesystem::path& dir) {
    const auto path = dir / L"paintedaccess.ini";
    std::string text;
    if (std::ifstream in{path, std::ios::binary}) {
        std::stringstream ss;
        ss << in.rdbuf();
        text = ss.str();
    } else {
        text = e33::core::default_config_text();
        std::ofstream out{path, std::ios::binary};
        out << text;
        e33::log::info("settings: wrote defaults to {}", path.string());
    }
    auto config = e33::core::parse_config(text);
    for (const auto& p : config.problems) e33::log::warn("settings: {}", p);
    return config;
}

// Developer tools: if Dumper-7.dll sits in the mod's folder, load it so it can generate the SDK for
// this game build (see tools/dumper7/README.md). Players never have this file.
void load_dev_tools(const std::filesystem::path& dir) {
    const auto dumper = dir / L"Dumper-7.dll";
    if (!std::filesystem::exists(dumper)) return;
    // Dumping while the main menu is still being built crashed Dumper-7 (2026-12-07). Its own
    // SleepTimeout lives in a Dumper-7.ini it looks for in the process's current folder, which
    // we can't rely on, so delay here: by 60 s after the window appears the menu has settled.
    e33::log::info("dev: Dumper-7 found; loading it in 60 s");
    Sleep(60'000);
    e33::log::info("dev: loading {}", dumper.string());
    if (!LoadLibraryW(dumper.c_str())) e33::log::error("dev: Dumper-7 failed to load (error {})", GetLastError());
}

DWORD WINAPI main_thread(LPVOID) {
    using namespace e33;
    // Only version.dll lies among the game's files; everything else of the mod's is in this folder.
    const auto dir = module_dir(g_self) / L"paintedaccess";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);  // someone may have copied only the DLL
    log::init(dir / L"paintedaccess.log");
    log::info("Painted Access starting; mod folder {}", dir.string());
    move_old_files(dir);
    const core::Config config = load_config(dir);
    // Before anything else: an update is offered before the game opens its window, and also on a
    // game build the mod doesn't know (that's when a mod update matters most).
    update::start(dir, config.update_check);

    const ExeId id = read_exe_id();
    log::info("game exe: timestamp 0x{:08X}, image size 0x{:X}", id.timestamp, id.size_of_image);

    speech::init(dir);
    audio::init(dir, config.nav.cue_volume / 100.0);

    // The update dialog is a window of this process: without this it passed for the game's window,
    // and the mod tried to attach before the engine had started (2026-12-21).
    update::wait_until_done();

    const auto build = core::find_build(id.timestamp, id.size_of_image);
    if (!build) {
        log::error("unknown game build; no hooks installed");
        speech::speak(strings::unsupported_build, speech::Kind::Urgent);
        if (const auto m = update::startup_message(); !m.empty()) speech::speak(m, speech::Kind::Event);
        // A new build is exactly when Dumper-7 is needed, so it still loads (once the game is up).
        wait_for_game_window();
        load_dev_tools(dir);
        return 0;
    }
    log::info("recognised {}", build->label);
    const DWORD window_thread = wait_for_game_window();
    log::info("main thread {}, first window's thread {}", g_main_thread, window_thread);
    speech::speak(strings::mod_loaded, speech::Kind::Event);
    if (const auto m = update::startup_message(); !m.empty()) speech::speak(m, speech::Kind::Event);

    // Attach once the engine has loaded its classes: retry every half second for up to 3 minutes.
    input::install(config);
    ui::register_with_engine(config, dir / L"paintedaccess.ini");
    const engine::Addresses addresses{build->gobjects, build->append_string, build->process_event, build->gworld};
    auto result = engine::InstallResult::NotReady;
    for (int i = 0; i < 360 && result == engine::InstallResult::NotReady; ++i) {
        result = engine::install(addresses, g_main_thread);
        if (result == engine::InstallResult::NotReady) Sleep(500);
    }
    if (result != engine::InstallResult::Ok) {
        if (result == engine::InstallResult::NotReady) log::error("engine: still not ready after 3 minutes");
        speech::speak(strings::engine_failed, speech::Kind::Urgent);
    }

    if (HANDLE t = CreateThread(nullptr, 0, watch_foreground, nullptr, 0, nullptr)) CloseHandle(t);
    bring_game_to_front();

    load_dev_tools(dir);
    return 0;
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = instance;
        g_main_thread = GetCurrentThreadId();
        DisableThreadLibraryCalls(instance);
        if (!e33::loader::load_real_version_dll()) return FALSE;
        // The launcher stub (Expedition33_Steam.exe) also loads version.dll; only the real game gets the mod.
        if (is_game_process()) {
            if (HANDLE t = CreateThread(nullptr, 0, main_thread, nullptr, 0, nullptr)) CloseHandle(t);
        }
    }
    return TRUE;
}
