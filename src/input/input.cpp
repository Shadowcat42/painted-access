#include "input/input.h"

#include <windows.h>

#include <Xinput.h>
#include <MinHook.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <atomic>
#include <memory>
#include <mutex>

#include "core/hold_or_tap.h"
#include "core/ledge_guard.h"
#include "core/pad_arbiter.h"
#include "core/pad_filter.h"
#include "core/sony_pad.h"
#include "core/strings.h"
#include "log.h"
#include "speech/speech.h"

namespace e33::input {

bool game_in_front() {
    const HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

namespace {

using core::Button;

core::Config g_config;  // under g_pad_mutex
std::mutex g_queue_mutex;
std::vector<core::Command> g_queue;

std::atomic<bool> g_menu_on{false};
std::mutex g_menu_mutex;
std::vector<MenuEvent> g_menu_events;

void push_menu(const MenuEvent& e) {
    std::lock_guard lock(g_menu_mutex);
    if (g_menu_events.size() < 64) g_menu_events.push_back(e);
}

// The keyboard thread's copy of the key bindings.
std::mutex g_keys_mutex;
std::array<int, core::kCommandCount> g_keys{};

void push(core::Command c) {
    std::lock_guard lock(g_queue_mutex);
    if (g_queue.size() < 32) g_queue.push_back(c);
}

// ---- Controller (XInput, and PlayStation pads the game reads itself) ----

struct Mapping {
    WORD xinput;
    Button button;
};
constexpr Mapping kMap[] = {
    {XINPUT_GAMEPAD_A, Button::Cross},          {XINPUT_GAMEPAD_B, Button::Circle},
    {XINPUT_GAMEPAD_X, Button::Square},         {XINPUT_GAMEPAD_Y, Button::Triangle},
    {XINPUT_GAMEPAD_LEFT_SHOULDER, Button::L1}, {XINPUT_GAMEPAD_RIGHT_SHOULDER, Button::R1},
    {XINPUT_GAMEPAD_LEFT_THUMB, Button::L3},    {XINPUT_GAMEPAD_RIGHT_THUMB, Button::R3},
    {XINPUT_GAMEPAD_BACK, Button::Share},       {XINPUT_GAMEPAD_START, Button::Options},
    {XINPUT_GAMEPAD_DPAD_UP, Button::DpadUp},   {XINPUT_GAMEPAD_DPAD_DOWN, Button::DpadDown},
    {XINPUT_GAMEPAD_DPAD_LEFT, Button::DpadLeft}, {XINPUT_GAMEPAD_DPAD_RIGHT, Button::DpadRight},
};

// The right stick as four directions, for mod chords. One direction at a time (the stronger
// axis), with hysteresis so a flick counts once: on past 60% of the way, off below 30%.
constexpr int kStickOn = 20000, kStickOff = 10000;
uint32_t stick_bits(const XINPUT_GAMEPAD& g, uint32_t previous) {
    const int x = g.sThumbRX, y = g.sThumbRY;  // y up is positive
    const uint32_t all = core::bit(Button::RStickUp) | core::bit(Button::RStickDown) |
                         core::bit(Button::RStickLeft) | core::bit(Button::RStickRight);
    if (std::max(std::abs(x), std::abs(y)) < kStickOff) return 0;
    if (previous & all) return previous & all;  // still pushed: keep the direction it started as
    if (std::max(std::abs(x), std::abs(y)) < kStickOn) return 0;
    if (std::abs(x) >= std::abs(y)) return core::bit(x > 0 ? Button::RStickRight : Button::RStickLeft);
    return core::bit(y > 0 ? Button::RStickUp : Button::RStickDown);
}

// Everything the player can press, for speech (see speech::note_input): buttons, triggers, and
// each stick's direction past halfway (menus move with the left stick).
uint32_t press_bits(const XINPUT_GAMEPAD& g) {
    const auto dir = [](int x, int y, int shift) -> uint32_t {
        if (std::max(std::abs(x), std::abs(y)) < 16000) return 0;
        if (std::abs(x) >= std::abs(y)) return 1u << (shift + (x > 0 ? 1 : 0));
        return 1u << (shift + 2 + (y > 0 ? 1 : 0));
    };
    uint32_t m = g.wButtons;
    if (g.bLeftTrigger > 128) m |= 1u << 16;
    if (g.bRightTrigger > 128) m |= 1u << 17;
    return m | dir(g.sThumbLX, g.sThumbLY, 18) | dir(g.sThumbRX, g.sThumbRY, 22);
}

uint32_t to_mask(const XINPUT_GAMEPAD& g) {
    uint32_t m = 0;
    for (const auto& e : kMap) {
        if (g.wButtons & e.xinput) m |= core::bit(e.button);
    }
    if (g.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) m |= core::bit(Button::L2);
    if (g.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) m |= core::bit(Button::R2);
    return m;
}

void apply(XINPUT_GAMEPAD& g, uint32_t suppress, uint32_t inject) {
    for (const auto& e : kMap) {
        if (suppress & core::bit(e.button)) g.wButtons &= static_cast<WORD>(~e.xinput);
        if (inject & core::bit(e.button)) g.wButtons |= e.xinput;
    }
    const uint32_t stick = core::bit(Button::RStickUp) | core::bit(Button::RStickDown) |
                           core::bit(Button::RStickLeft) | core::bit(Button::RStickRight);
    if (suppress & stick) g.sThumbRX = g.sThumbRY = 0;
    if (suppress & core::bit(Button::L2)) g.bLeftTrigger = 0;
    if (suppress & core::bit(Button::R2)) g.bRightTrigger = 0;
    if (inject & core::bit(Button::L2)) g.bLeftTrigger = 255;
    if (inject & core::bit(Button::R2)) g.bRightTrigger = 255;
}

struct Pad {
    std::unique_ptr<core::PadFilter> filter;
    XINPUT_GAMEPAD last_out{};
    DWORD packet_bias = 0;  // XInput: bumped when our changes alter what the game sees, so it re-reads
    bool seen = false;      // logged as there
    uint32_t stick = 0;     // right stick direction bits, for hysteresis
    uint32_t pressed = 0;   // press_bits last poll, to see new presses
    bool in_menu = false;
    uint32_t menu_prev = 0;   // held last poll in menu mode, to see new presses
    uint32_t menu_latch = 0;  // held as the menu closed: hidden from the game and the mod until released
    uint32_t logged = 0;      // buttons down at the last poll, for the press log
};

std::atomic<bool> g_walk_on{false};
std::atomic<float> g_walk_x{0}, g_walk_y{0};
std::atomic<bool> g_walk_override{false};
std::atomic<bool> g_walk_leaning{false};  // the push the walk began with isn't the player taking over
constexpr int kPlayerStickDeadzone = 9000;  // beyond this the player is steering: give control back

void apply_walk(XINPUT_GAMEPAD& g) {
    if (!g_walk_on.load()) return;
    if (std::abs(g.sThumbLX) > kPlayerStickDeadzone || std::abs(g.sThumbLY) > kPlayerStickDeadzone) {
        if (!g_walk_leaning.load()) {
            g_walk_on = false;
            g_walk_override = true;
            return;
        }
    } else {
        g_walk_leaning = false;
    }
    g.sThumbLX = static_cast<SHORT>(std::clamp(g_walk_x.load(), -1.0f, 1.0f) * 32767);
    g.sThumbLY = static_cast<SHORT>(std::clamp(g_walk_y.load(), -1.0f, 1.0f) * 32767);
}

// Camera look input from the player: the right stick past its dead zone, or the mouse moving.
std::atomic<uint64_t> g_look_at{0};
std::atomic<uint32_t> g_square_presses{0};
bool g_square_down = false;  // under g_pad_mutex
constexpr int kRightStickDeadzone = 8689;  // XInput's right-stick dead zone

// The player's own stick, for the ledge guard, and its block.
std::atomic<float> g_player_x{0}, g_player_y{0};
std::atomic<uint64_t> g_player_read{0};
std::atomic<bool> g_block_on{false};
std::atomic<float> g_block_nx{0}, g_block_ny{0};

void apply_block(XINPUT_GAMEPAD& g) {
    if (!g_block_on.load() || g_walk_on.load()) return;
    float x = g.sThumbLX / 32767.0f, y = g.sThumbLY / 32767.0f;
    core::remove_stick_component(x, y, g_block_nx.load(), g_block_ny.load());
    g.sThumbLX = static_cast<SHORT>(std::clamp(x, -1.0f, 1.0f) * 32767);
    g.sThumbLY = static_cast<SHORT>(std::clamp(y, -1.0f, 1.0f) * 32767);
}

// Buttons pressed for the player (auto-moves): a deadline per button; UINT64_MAX while held.
std::mutex g_inject_mutex;
std::array<uint64_t, core::kButtonCount> g_inject_until{};

void apply_injected(XINPUT_GAMEPAD& g) {
    const uint64_t now = GetTickCount64();
    uint32_t mask = 0;
    {
        std::lock_guard lock(g_inject_mutex);
        for (size_t i = 0; i < core::kButtonCount; ++i) {
            if (g_inject_until[i] > now) mask |= core::bit(static_cast<Button>(i));
        }
    }
    if (mask) apply(g, 0, mask);
}

// The jump assist's X.
std::atomic<bool> g_jump_armed{false};
std::atomic<uint64_t> g_jump_held_at{0};
core::HoldOrTap g_jump_button;  // under g_pad_mutex

void apply_jump_hold(XINPUT_GAMEPAD& g) {
    const auto out = g_jump_button.update(GetTickCount64(), g_jump_armed.load(), g.wButtons & XINPUT_GAMEPAD_A);
    if (out.held) g_jump_held_at = GetTickCount64();
    if (out.hide) g.wButtons &= static_cast<WORD>(~XINPUT_GAMEPAD_A);
    if (out.press) g.wButtons |= XINPUT_GAMEPAD_A;
}

std::atomic<uint32_t> g_holdable{0};

using GetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
GetStateFn g_real_get_state = nullptr;
std::mutex g_pad_mutex;
// The XInput pads, then the PlayStation ones the game reads directly.
constexpr size_t kSonyPads = 4;
constexpr size_t kPads = XUSER_MAX_COUNT + kSonyPads;
std::array<Pad, kPads> g_pads;
core::PadArbiter<kPads> g_arbiter;  // under g_pad_mutex

// One snapshot of a pad: takes the mod's commands from it and changes it to what the game should see.
// Caller holds g_pad_mutex.
void process(size_t source, XINPUT_GAMEPAD& g) {
    Pad& pad = g_pads[source];
    if (!pad.seen) {
        pad.seen = true;
        if (source < XUSER_MAX_COUNT) log::write("pad", std::format("XInput controller {} is there", source));
        else log::write("pad", "PlayStation controller, read directly by the game, is there");
    }
    if (!pad.filter) {
        pad.filter = std::make_unique<core::PadFilter>(g_config.mod_button, static_cast<uint32_t>(g_config.hold_ms));
    }
    // Read before the mod's own injected input (auto-walk's stick), so only the player's counts.
    const uint32_t pb = press_bits(g);
    const bool steering = std::abs(g.sThumbLX) > kPlayerStickDeadzone || std::abs(g.sThumbLY) > kPlayerStickDeadzone;
    const bool active = g_arbiter.update(GetTickCount64(), source, pb || steering);
    if (!active) {
        // Not the player's now: the game sees it at rest. What it holds is no new press if it takes over.
        pad.pressed = pb;
        pad.stick = stick_bits(g, pad.stick);
        pad.logged = to_mask(g);
        pad.menu_prev = pad.logged | pad.stick;
        g = {};
        return;
    }
    if (pb) speech::note_input((pb & ~pad.pressed) != 0);  // held too: a held D-pad repeats a slider
    pad.pressed = pb;
    pad.stick = stick_bits(g, pad.stick);
    const uint32_t raw = to_mask(g);
    const uint32_t held = raw | pad.stick;
    // Every button press, by name, so a log shows what the player pressed when a screen did
    // something unexpected (the skill tree's assign prompt fired by itself, 2026-12-15).
    if (const uint32_t down = raw & ~pad.logged; down) {
        std::string names;
        for (size_t i = 0; i < core::kButtonCount; ++i)
            if (down & core::bit(static_cast<Button>(i))) names += (names.empty() ? "" : "+") + std::string(g_config.button_name(static_cast<Button>(i)));
        log::write("pad", std::format("pressed {}", names));
    }
    pad.logged = raw;
    if (g_menu_on.load()) {
        // The menu has the controller: new presses go to it, the game sees a pad at rest.
        if (!pad.in_menu) pad.menu_prev = held;  // what opened the menu isn't a menu press
        pad.in_menu = true;
        for (size_t i = 0; i < core::kButtonCount; ++i) {
            const Button b = static_cast<Button>(i);
            if ((held & ~pad.menu_prev) & core::bit(b)) push_menu({true, b, 0});
            if ((pad.menu_prev & ~held) & core::bit(b)) push_menu({.pad = true, .button = b, .up = true});
        }
        pad.menu_prev = held;
        pad.menu_latch = held;
        g = {};
        return;
    }
    if (pad.in_menu) {
        pad.in_menu = false;
        pad.filter = std::make_unique<core::PadFilter>(g_config.mod_button, static_cast<uint32_t>(g_config.hold_ms));
    }
    pad.menu_latch &= held;
    const auto out = pad.filter->update(GetTickCount64(), held & ~pad.menu_latch, g_holdable.load());
    apply(g, out.suppress | pad.menu_latch, out.inject);
    // While the mod button is held the right stick belongs to the mod: the game must not see the
    // smaller movements either (camera in free aim, text scrolling).
    if (raw & core::bit(g_config.mod_button)) g.sThumbRX = g.sThumbRY = 0;
    if (std::abs(g.sThumbRX) > kRightStickDeadzone || std::abs(g.sThumbRY) > kRightStickDeadzone) g_look_at = GetTickCount64();
    g_player_x = g.sThumbLX / 32767.0f;
    g_player_y = g.sThumbLY / 32767.0f;
    g_player_read = GetTickCount64();
    apply_jump_hold(g);
    apply_walk(g);
    apply_block(g);
    apply_injected(g);
    const bool square = to_mask(g) & core::bit(Button::Square);
    if (square && !g_square_down) ++g_square_presses;
    g_square_down = square;

    if (out.entered_by_hold && g_config.announce_mod_layer) speech::speak(strings::mod_layer, speech::Kind::Answer);
    // Every command on the button; the game thread keeps the one for the current context.
    const auto run = [](core::Chord chord) {
        const auto cmds = g_config.commands_for_button(chord);
        for (core::Command c : cmds) push(c);
        if (cmds.empty()) log::write("input", std::format("unbound chord {}", core::chord_id(chord)));
    };
    for (Button b : out.chords) run(b);
    for (Button b : out.holds) run({b, true});
}

DWORD WINAPI get_state_detour(DWORD user, XINPUT_STATE* state) {
    const DWORD r = g_real_get_state(user, state);
    if (!state || user >= XUSER_MAX_COUNT) return r;
    std::lock_guard lock(g_pad_mutex);
    if (r != ERROR_SUCCESS) {
        g_arbiter.gone(user);
        return r;
    }
    Pad& pad = g_pads[user];
    process(user, state->Gamepad);
    if (std::memcmp(&state->Gamepad, &pad.last_out, sizeof pad.last_out) != 0) {
        pad.last_out = state->Gamepad;
        ++pad.packet_bias;
    }
    state->dwPacketNumber += pad.packet_bias;
    return r;
}

// ---- PlayStation pads (Sony's library, built into the exe: core/sony_pad.h) ----

core::PadSnapshot to_snapshot(const XINPUT_GAMEPAD& g) {
    core::PadSnapshot s{.lx = g.sThumbLX, .ly = g.sThumbLY, .rx = g.sThumbRX, .ry = g.sThumbRY, .l2 = g.bLeftTrigger, .r2 = g.bRightTrigger};
    for (const auto& e : kMap)
        if (g.wButtons & e.xinput) s.buttons |= core::bit(e.button);
    return s;
}

XINPUT_GAMEPAD to_xinput(const core::PadSnapshot& s) {
    XINPUT_GAMEPAD g{.bLeftTrigger = s.l2, .bRightTrigger = s.r2, .sThumbLX = s.lx, .sThumbLY = s.ly, .sThumbRX = s.rx, .sThumbRY = s.ry};
    for (const auto& e : kMap)
        if (s.buttons & core::bit(e.button)) g.wButtons |= e.xinput;
    return g;
}

std::array<int, kSonyPads> g_sony_handles{-1, -1, -1, -1};  // -1: free; under g_pad_mutex

void process_sony(int handle, core::SonyPadData* d) {
    std::lock_guard lock(g_pad_mutex);
    auto slot = std::find(g_sony_handles.begin(), g_sony_handles.end(), handle);
    if (!d || !d->connected) {  // the game asks for all four, there or not
        if (slot != g_sony_handles.end()) g_arbiter.gone(XUSER_MAX_COUNT + (slot - g_sony_handles.begin()));
        return;
    }
    if (d->buttons & core::kSonyIntercepted) return;
    if (slot == g_sony_handles.end()) {
        slot = std::find(g_sony_handles.begin(), g_sony_handles.end(), -1);
        if (slot == g_sony_handles.end()) return;
        *slot = handle;
    }
    const core::PadSnapshot before = core::read_sony(*d);
    XINPUT_GAMEPAD g = to_xinput(before);
    process(XUSER_MAX_COUNT + (slot - g_sony_handles.begin()), g);
    core::write_sony(*d, before, to_snapshot(g));
}

// scePadRead: up to `count` snapshots since the last call, oldest first; how many, or an error below 0. The game takes
// buttons and sticks from the last, and asks scePadReadState when there's none.
using SonyReadFn = int (*)(int handle, core::SonyPadData* data, int count);
using SonyReadStateFn = int (*)(int handle, core::SonyPadData* data);
SonyReadFn g_real_sony_read = nullptr;
SonyReadStateFn g_real_sony_read_state = nullptr;

int sony_read_detour(int handle, core::SonyPadData* data, int count) {
    const int n = g_real_sony_read(handle, data, count);
    if (n != 0) process_sony(handle, n > 0 && data ? data + n - 1 : nullptr);
    return n;
}

int sony_read_state_detour(int handle, core::SonyPadData* data) {
    const int r = g_real_sony_read_state(handle, data);
    process_sony(handle, r == 0 ? data : nullptr);
    return r;
}

bool hook_sony(uint32_t read, uint32_t read_state) {
    if (!read || !read_state) {
        log::warn("input: where this build reads PlayStation controllers isn't known; they need Steam Input");
        return false;
    }
    auto* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    // How the two functions start, so a wrong address in the table is never patched.
    constexpr uint8_t kRead[] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x80, 0x3D};
    constexpr uint8_t kState[] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x80, 0x3D};
    if (std::memcmp(base + read, kRead, sizeof kRead) != 0 || std::memcmp(base + read_state, kState, sizeof kState) != 0) {
        log::error("input: the PlayStation controller functions aren't where they should be");
        return false;
    }
    if (MH_CreateHook(base + read, reinterpret_cast<void*>(&sony_read_detour), reinterpret_cast<void**>(&g_real_sony_read)) != MH_OK ||
        MH_CreateHook(base + read_state, reinterpret_cast<void*>(&sony_read_state_detour), reinterpret_cast<void**>(&g_real_sony_read_state)) != MH_OK ||
        MH_EnableHook(base + read) != MH_OK || MH_EnableHook(base + read_state) != MH_OK) {
        log::error("input: could not hook the PlayStation controller functions");
        return false;
    }
    return true;
}

bool hook_xinput() {
    // The game delay-loads XINPUT1_4.dll; loading it now gives the same module, so hooking the
    // export catches the game's calls whenever they start.
    HMODULE xi = LoadLibraryW(L"xinput1_4.dll");
    void* target = xi ? reinterpret_cast<void*>(GetProcAddress(xi, "XInputGetState")) : nullptr;
    if (!target) {
        log::error("input: XInputGetState not found");
        return false;
    }
    const MH_STATUS init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
        log::error("input: MinHook failed to initialise");
        return false;
    }
    if (MH_CreateHook(target, reinterpret_cast<void*>(&get_state_detour), reinterpret_cast<void**>(&g_real_get_state)) != MH_OK ||
        MH_EnableHook(target) != MH_OK) {
        log::error("input: could not hook XInputGetState");
        return false;
    }
    return true;
}

// ---- Keyboard ----


// Keys while the menu is open: each key-down goes to the menu, and the game never sees the key
// (its key-up included, even if the menu has closed by then). Alt combinations and the Windows
// keys pass, so Alt+Tab still works. Held down, a key repeats its key-down: the arrows keep
// moving, as in any menu, but other keys count once, so Enter held doesn't flip a switch over
// and over.
std::array<std::atomic<bool>, 256> g_key_blocked{};

// Shift as the hook sees it: while the menu takes the keys, Windows' own key state never hears of
// them, so the hook keeps its own.
bool g_shift_l = false, g_shift_r = false;

// The character a key types (for the mod's text prompt), with the keyboard layout of the game's
// window. Flag 4: don't change the keyboard state, so a dead key doesn't spoil the next key.
std::string typed_char(const KBDLLHOOKSTRUCT* k) {
    BYTE state[256]{};
    if (g_shift_l || g_shift_r) state[VK_SHIFT] = state[VK_LSHIFT] = 0x80;
    if (GetKeyState(VK_CAPITAL) & 1) state[VK_CAPITAL] = 1;
    wchar_t buf[8]{};
    const HKL layout = GetKeyboardLayout(GetWindowThreadProcessId(GetForegroundWindow(), nullptr));
    const int n = ToUnicodeEx(k->vkCode, k->scanCode, state, buf, 8, 4, layout);
    if (n <= 0) return {};
    char out[32]{};
    const int len = WideCharToMultiByte(CP_UTF8, 0, buf, n, out, sizeof(out), nullptr, nullptr);
    return len > 0 ? std::string(out, static_cast<size_t>(len)) : std::string();
}

LRESULT CALLBACK keyboard_hook(int code, WPARAM wparam, LPARAM lparam) {
    if (code == HC_ACTION) {
        const auto* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lparam);
        const DWORD vk = k->vkCode & 0xFF;
        const bool down = wparam == WM_KEYDOWN || wparam == WM_SYSKEYDOWN;
        if (vk == VK_LSHIFT) g_shift_l = down;
        if (vk == VK_RSHIFT) g_shift_r = down;
        const bool passes = (k->flags & LLKHF_INJECTED) || (k->flags & LLKHF_ALTDOWN) || vk == VK_LWIN || vk == VK_RWIN ||
                            vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU;
        if (g_key_blocked[vk].load()) {
            if (!down) g_key_blocked[vk] = false;
            else if (g_menu_on.load() && vk >= VK_LEFT && vk <= VK_DOWN) push_menu({false, Button{}, static_cast<int>(vk)});
            return 1;
        }
        if (down && !passes && g_menu_on.load() && game_in_front()) {
            g_key_blocked[vk] = true;
            speech::note_input(true);
            push_menu({false, Button{}, static_cast<int>(vk), false, typed_char(k)});
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, wparam, lparam);
}

LRESULT CALLBACK mouse_hook(int code, WPARAM wparam, LPARAM lparam) {
    if (code == HC_ACTION && wparam == WM_MOUSEMOVE) g_look_at = GetTickCount64();
    return CallNextHookEx(nullptr, code, wparam, lparam);
}

DWORD WINAPI keyboard_hook_thread(LPVOID) {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&keyboard_hook), &self);
    HHOOK hook = SetWindowsHookExW(WH_KEYBOARD_LL, keyboard_hook, self, 0);
    if (!hook) {
        log::error("input: keyboard hook failed (error {}); the settings menu can't take keys", GetLastError());
        return 0;
    }
    // Only notes the time: the game's own mouse input is untouched.
    HHOOK mouse = SetWindowsHookExW(WH_MOUSE_LL, mouse_hook, self, 0);
    if (!mouse) log::error("input: mouse hook failed (error {}); camera turns by mouse may be announced", GetLastError());
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    }
    if (mouse) UnhookWindowsHookEx(mouse);
    UnhookWindowsHookEx(hook);
    return 0;
}

DWORD WINAPI keyboard_thread(LPVOID) {
    std::array<bool, 256> down{};
    std::array<bool, 256> any_down{};
    for (;;) {
        Sleep(15);
        std::array<int, core::kCommandCount> keys;
        {
            std::lock_guard lock(g_keys_mutex);
            keys = g_keys;
        }
        // In the menu, keys are the menu's: still track them, so one held as it closes isn't
        // taken as a new press.
        const bool menu = g_menu_on.load();
        const bool front = game_in_front();
        // Any key down (not mouse buttons) counts as input for speech, held keys too.
        for (int vk = 8; vk < 255; ++vk) {
            const bool now = front && (GetAsyncKeyState(vk) & 0x8000) != 0;
            if (now) speech::note_input(!any_down[static_cast<size_t>(vk)]);
            any_down[static_cast<size_t>(vk)] = now;
        }
        for (size_t i = 0; i < core::kCommandCount; ++i) {
            const int vk = keys[i];
            if (vk <= 0 || vk > 255) continue;
            const bool now = front && ((GetAsyncKeyState(vk) & 0x8000) != 0 || g_key_blocked[static_cast<size_t>(vk)].load());
            if (now && !down[static_cast<size_t>(vk)] && !menu) push(static_cast<core::Command>(i));  // each command sharing the key gets its own entry
            down[static_cast<size_t>(vk)] = now;
        }
    }
}

}  // namespace

bool install(const core::Config& config, uint32_t sony_read, uint32_t sony_read_state) {
    g_config = config;
    g_keys = config.keys;
    const bool pad = hook_xinput();
    const bool sony = hook_sony(sony_read, sony_read_state);
    if (HANDLE t = CreateThread(nullptr, 0, keyboard_thread, nullptr, 0, nullptr)) CloseHandle(t);
    if (HANDLE t = CreateThread(nullptr, 0, keyboard_hook_thread, nullptr, 0, nullptr)) CloseHandle(t);
    log::info("input: controller hook {}, PlayStation controller hook {}, mod button {} (hold {} ms), keyboard polling on",
              pad ? "on" : "OFF", sony ? "on" : "OFF", core::button_id(config.mod_button), config.hold_ms);
    return pad;
}

void set_walk_stick(bool on, float x, float y) {
    g_walk_x = x;
    g_walk_y = y;
    if (on && !g_walk_on.load()) g_walk_override = false;
    if (!on) g_walk_leaning = false;
    g_walk_on = on;
}

bool take_stick_override() { return g_walk_override.exchange(false); }

void set_walk_stick_from_push() {
    g_walk_leaning = true;
    set_walk_stick(true, 0, 0);
}

void arm_jump_hold(bool on) { g_jump_armed = on; }
bool take_jump_hold() {
    const uint64_t at = g_jump_held_at.exchange(0);
    return at && GetTickCount64() - at < 500;  // not one left over from another route
}

uint32_t square_presses() { return g_square_presses.load(); }

uint64_t look_input_age_ms() {
    const uint64_t at = g_look_at.load();
    return at ? GetTickCount64() - at : UINT64_MAX;
}

void press_button(core::Button b, unsigned ms) {
    std::lock_guard lock(g_inject_mutex);
    g_inject_until[static_cast<size_t>(b)] = GetTickCount64() + ms;
}

void hold_button(core::Button b, bool down) {
    std::lock_guard lock(g_inject_mutex);
    g_inject_until[static_cast<size_t>(b)] = down ? UINT64_MAX : 0;
}

void release_all_buttons() {
    std::lock_guard lock(g_inject_mutex);
    g_inject_until.fill(0);
}

Stick player_stick() {
    const uint64_t read = g_player_read.load();
    Stick s{g_player_x.load(), g_player_y.load(), UINT64_MAX};
    if (read) s.age_ms = GetTickCount64() - read;
    return s;
}

void set_stick_block(bool on, float nx, float ny) {
    g_block_nx = nx;
    g_block_ny = ny;
    g_block_on = on;
}

void set_holdable(uint32_t buttons) { g_holdable = buttons; }

void apply_config(const core::Config& config) {
    {
        std::lock_guard lock(g_pad_mutex);
        const bool rebuild = config.mod_button != g_config.mod_button || config.hold_ms != g_config.hold_ms;
        g_config = config;
        if (rebuild) {
            for (Pad& p : g_pads) p.filter.reset();
        }
    }
    std::lock_guard lock(g_keys_mutex);
    g_keys = config.keys;
}

void set_menu_mode(bool on) {
    g_menu_on = on;
    if (!on) {
        std::lock_guard lock(g_menu_mutex);
        g_menu_events.clear();
    }
}

std::vector<MenuEvent> take_menu_events() {
    std::lock_guard lock(g_menu_mutex);
    std::vector<MenuEvent> out;
    out.swap(g_menu_events);
    return out;
}

std::vector<core::Command> take_commands() {
    std::lock_guard lock(g_queue_mutex);
    std::vector<core::Command> out;
    out.swap(g_queue);
    return out;
}

}  // namespace e33::input
