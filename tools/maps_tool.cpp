// The published maps, outside the game (docs/releasing.md):
//   maps_tool list <folder>           checks every .map in it as the mod reads them, and writes <folder>\maps.txt
//   maps_tool ask <address> <folder> [wait|cut|play|no]  the start's window; with a button named, out of sight, pressing it
//   maps_tool get <address> <folder>  fetches from there into <folder>\maps, with the mod's own code
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>

#include "core/map_list.h"
#include "core/ready_map.h"
#include "log.h"
#include "ui/squeeze.h"
#include "update/maps.h"
#include "update/net.h"

namespace fs = std::filesystem;
using namespace e33;

static int list(const fs::path& dir) {
    std::vector<core::ListedMap> out;
    int bad = 0;
    for (const auto& e : fs::directory_iterator(dir)) {
        if (e.path().extension() != ".map") continue;
        std::ifstream f(e.path(), std::ios::binary);
        const std::string bytes(std::istreambuf_iterator<char>(f), {});
        const auto whole = ui::unsqueeze(bytes);
        const auto m = whole ? core::ReadyMap::read(*whole) : std::nullopt;
        core::ListedMap l{update::net::sha256_of(e.path()), bytes.size(), m ? m->rules : 0, e.path().filename().string()};
        const char* why = !m                                          ? "can't be read"
                          : m->level != l.level()                     ? "is of another level"
                          : !core::map_file_name(l.file)              ? "has a name the mod won't take"
                          : !core::map_rules_fit(m->level, m->rules)  ? "is out of date"
                          : core::map_by_state(m->level) != (std::count(l.file.begin(), l.file.end(), '.') == 2) ? "should have its state in its name, or shouldn't"
                                                                      : nullptr;
        if (why) {
            std::printf("%s %s\n", l.file.c_str(), why);
            ++bad;
        }
        out.push_back(std::move(l));
    }
    if (bad || out.empty()) return 1;
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.file < b.file; });
    std::ofstream(dir / core::kMapListName, std::ios::binary) << core::map_list_text(out);
    std::printf("%zu maps listed\n", out.size());
    return 0;
}

// Prints what the window shows, and presses its buttons: 1 is OK, 104 "while I play", 2 Cancel (dialog.cpp).
static void press(const std::string& how) {
    HWND w = nullptr;
    const auto text = [](HWND h) {
        char s[1024] = {};
        GetWindowTextA(h, s, 1023);
        return std::string(s);
    };
    const auto print = [&] {
        std::printf("[%s]\n", text(w).c_str());
        for (HWND c = GetWindow(w, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
            char cls[64] = {};
            GetClassNameA(c, cls, 63);
            if (GetWindowLongW(c, GWL_STYLE) & WS_VISIBLE) std::printf("  %s: %s (at %lld)\n", cls, text(c).c_str(), std::string(cls) == "msctls_progress32" ? SendMessageA(c, WM_USER + 8, 0, 0) : 0LL);
        }
    };
    for (int i = 0; i < 500 && !w; ++i, Sleep(10)) w = FindWindowA("#32770", nullptr);
    if (!w) return;
    Sleep(300);
    print();
    if (how == "no") PostMessageA(w, WM_COMMAND, 2, 0);
    if (how == "play") PostMessageA(w, WM_COMMAND, 104, 0);
    if (how == "wait" || how == "cut") PostMessageA(w, WM_COMMAND, 1, 0);
    Sleep(1500);
    if (how == "wait" || how == "cut" || how == "chosen") print();
    if (how == "cut") PostMessageA(w, WM_COMMAND, 1, 0);
}

static int ask(const fs::path& dir, const char* url, const std::string& how) {
    fs::create_directories(dir);
    log::init(dir / "ask.log");
    std::ofstream(dir / "paintedaccess-maps-source.txt") << url;
    if (how == "chosen") fs::create_directories(dir / "data"), std::ofstream(dir / "data" / "maps.txt") << "wanted = yes\nwhen = before\n";
    update::maps::init(dir, [] {});
    const auto window = [&] {
        const HDESK away = how.empty() ? nullptr : CreateDesktopW(L"maps_tool", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        if (away) SetThreadDesktop(away);
        std::thread presser([&] {
            if (!away) return;
            SetThreadDesktop(away);
            press(how);
        });
        const auto t0 = GetTickCount64();
        const bool asked = update::maps::ask(true, 5000, [] { return true; });
        std::printf("asked %d, window open %llu ms\n", asked, GetTickCount64() - t0);
        presser.join();
    };
    std::thread(window).join();
    std::printf("then, once speech works:\n");
    update::maps::start(true, [](const std::string& s) { std::printf("  said: %s\n", s.c_str()); });
    while (update::maps::progress()) Sleep(50);
    Sleep(300);
    return 0;
}

int main(int argc, char** argv) {
    const std::string what = argc > 1 ? argv[1] : "";
    if (what == "list" && argc == 3) return list(argv[2]);
    if (what == "ask" && argc >= 4) return ask(argv[3], argv[2], argc > 4 ? argv[4] : "");
    if (what == "get" && argc == 4) {
        const fs::path dir = argv[3];
        fs::create_directories(dir);
        log::init(dir / "get.log");
        std::ofstream(dir / "paintedaccess-maps-source.txt") << argv[2];
        std::atomic<bool> over{false};
        std::atomic<int> came{0};
        update::maps::init(dir, [&] { ++came; });
        std::printf("%s\n", update::maps::fetch_now([&](const std::string& s) {
                        std::printf("%s\n", s.c_str());
                        over = !s.starts_with("Downloading");
                    }).c_str());
        for (int last = -1; !over; Sleep(20)) {
            if (const auto p = update::maps::progress(); p && *p / 10 != last) {
                last = *p / 10;
                std::printf("%d%%\n", *p);
            }
        }
        std::printf("%d came\n", came.load());
        return 0;
    }
    std::printf("maps_tool list <folder> | get <address> <folder> | ask <address> <folder> [wait|cut|play|no|chosen]\n");
    return 2;
}
