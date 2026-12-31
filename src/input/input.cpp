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

#include "core/tap.h"
#include "core/hold_or_tap.h"
#include "core/key_presses.h"
#include "core/moving.h"
#include "core/key_rows.h"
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
std::atomic<uint32_t> g_interact_presses{0};
std::atomic<uint32_t> g_jump_mask{core::bit(Button::Cross)}, g_interact_mask{core::bit(Button::Square)};
bool g_interact_down = false;  // under g_pad_mutex

// The watched button (watch_button).
std::atomic<uint32_t> g_watch_mask{0};
std::mutex g_watch_mutex;
std::vector<int> g_watch_keys;  // under g_watch_mutex
std::atomic<uint64_t> g_watch_tap{0};
std::atomic<bool> g_watch_pad_down{false}, g_watch_key_down{false};
void watch_state(core::TapWatch& watch, std::atomic<bool>& held, bool down) {
    held = down;
    if (const uint64_t began = watch.update(down, GetTickCount64())) g_watch_tap = began;
}
std::atomic<uint64_t> g_pad_read_at{0};
constexpr int kRightStickDeadzone = 8689;  // XInput's right-stick dead zone

// The player's own stick, for the ledge guard, and its block.
std::atomic<float> g_player_x{0}, g_player_y{0};
std::atomic<uint64_t> g_player_read{0};
std::atomic<bool> g_block_on{false};
std::atomic<float> g_block_nx{0}, g_block_ny{0};
std::atomic<double> g_stick_dead{0.2};

void apply_block(XINPUT_GAMEPAD& g) {
    if (!g_block_on.load() || g_walk_on.load()) return;
    // As the game will have it, and back: a small push aside, taken out of the stick itself, fell within the dead zone,
    // and the player went on off the beam as if nothing had been done (2026-12-29).
    const double dead = g_stick_dead.load();
    const auto had = core::after_dead_zone(g.sThumbLX / 32767.0, g.sThumbLY / 32767.0, dead);
    float x = static_cast<float>(had.x), y = static_cast<float>(had.y);
    core::remove_stick_component(x, y, g_block_nx.load(), g_block_ny.load());
    const auto put = core::before_dead_zone(x, y, dead);
    x = static_cast<float>(put.x);
    y = static_cast<float>(put.y);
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

// The jump assist's button (X unless the player moved jump).
std::atomic<bool> g_jump_armed{false};
std::atomic<uint64_t> g_jump_held_at{0};
core::HoldOrTap g_jump_button;  // under g_pad_mutex

void apply_jump_hold(XINPUT_GAMEPAD& g) {
    const uint32_t jump = g_jump_mask.load();
    const auto out = g_jump_button.update(GetTickCount64(), g_jump_armed.load(), to_mask(g) & jump);
    if (out.held) g_jump_held_at = GetTickCount64();
    apply(g, out.hide ? jump : 0, out.press ? jump : 0);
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
    g_pad_read_at = GetTickCount64();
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
    const bool interact = to_mask(g) & g_interact_mask.load();
    if (interact && !g_interact_down) ++g_interact_presses;
    g_interact_down = interact;
    static core::TapWatch watched;  // under g_pad_mutex
    watch_state(watched, g_watch_pad_down, to_mask(g) & g_watch_mask.load());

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

// Keys the player holds (as the hook sees them, not those the mod sends), and those of them the game was
// told are let go: the guard's and autowalk's (hold_back_keys).
std::array<std::atomic<bool>, 256> g_key_held{}, g_key_back{};
// The jump assist's key: when a press the game doesn't get began (0: none waiting), and one that turned out a tap.
std::atomic<int> g_jump_key{0};
std::atomic<uint64_t> g_jump_down_at{0};
std::atomic<bool> g_jump_tapped{false};

std::atomic<bool> g_key_capture{false};

// Ctrl, Alt and Shift held now, also while the menu keeps them from Windows.
int held_mods() {
    auto held = [](int either, int left, int right) {
        return (GetAsyncKeyState(either) & 0x8000) || g_key_blocked[static_cast<size_t>(left)].load() || g_key_blocked[static_cast<size_t>(right)].load();
    };
    return (held(VK_CONTROL, VK_LCONTROL, VK_RCONTROL) ? core::kKeyCtrl : 0) | (held(VK_MENU, VK_LMENU, VK_RMENU) ? core::kKeyAlt : 0) |
           (held(VK_SHIFT, VK_LSHIFT, VK_RSHIFT) ? core::kKeyShift : 0);
}

// Alt with these is Windows' or the game window's, whatever the menu waits for.
bool alt_is_windows(DWORD vk) { return vk == VK_TAB || vk == VK_F4 || vk == VK_ESCAPE || vk == VK_SPACE || vk == VK_RETURN; }

// A combination bound to a command: the game doesn't get the key, so Ctrl+Up doesn't move its menus.
bool bound_combination(DWORD vk) {
    const int mods = held_mods();
    if (!mods) return false;
    std::lock_guard lock(g_keys_mutex);
    return core::KeyPresses::is_bound(g_keys, static_cast<int>(vk) | mods);
}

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

core::ReaderKeys g_reader_keys;  // the hook thread's

LRESULT CALLBACK keyboard_hook(int code, WPARAM wparam, LPARAM lparam) {
    if (code == HC_ACTION) {
        const auto* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lparam);
        const DWORD vk = k->vkCode & 0xFF;
        const bool down = wparam == WM_KEYDOWN || wparam == WM_SYSKEYDOWN;
        if (vk == VK_LSHIFT) g_shift_l = down;
        if (vk == VK_RSHIFT) g_shift_r = down;
        const bool alt = (k->flags & LLKHF_ALTDOWN) && !(g_key_capture.load() && !alt_is_windows(vk));
        const bool passes = (k->flags & LLKHF_INJECTED) || alt || vk == VK_LWIN || vk == VK_RWIN ||
                            vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU;
        const bool injected = k->flags & LLKHF_INJECTED;
        const bool reader = !injected && g_reader_keys.pass(static_cast<int>(vk), down, g_key_capture.load());
        // NVDA+Ctrl+Up is NVDA's, whatever Ctrl+Up is bound to. A modifier alone can still be a command's key.
        const bool with_reader = reader && !core::ReaderKeys::is_modifier(static_cast<int>(vk));
        // Let go before it counted as a hold: the player's own jump.
        if (!down && !injected && g_key_blocked[vk].load() && static_cast<int>(vk) == g_jump_key.load() && g_jump_down_at.exchange(0)) g_jump_tapped = true;
        if (g_key_blocked[vk].load()) {
            if (!down) g_key_blocked[vk] = false;
            else if (g_menu_on.load() && vk >= VK_LEFT && vk <= VK_DOWN) push_menu({false, Button{}, static_cast<int>(vk)});
            return 1;
        }
        if (down && !passes && !reader && g_menu_on.load() && game_in_front() &&
            !core::menu_lets_through(static_cast<int>(vk), held_mods(), bound_combination(vk), g_key_capture.load())) {
            g_key_blocked[vk] = true;
            speech::note_input(true);
            push_menu({false, Button{}, static_cast<int>(vk), false, typed_char(k), held_mods()});
            return 1;
        }
        // Only as it goes down: one already held when Ctrl joins it is the game's, which must hear it let go.
        if (down && !injected && !with_reader && !g_menu_on.load() && !(GetAsyncKeyState(static_cast<int>(vk)) & 0x8000) &&
            bound_combination(vk) && game_in_front()) {
            g_key_blocked[vk] = true;
            speech::note_input(true);
            return 1;
        }
        if (down && !passes && !with_reader && g_jump_armed.load() && static_cast<int>(vk) == g_jump_key.load() && !(GetAsyncKeyState(static_cast<int>(vk)) & 0x8000) && game_in_front()) {
            g_key_blocked[vk] = true;
            g_jump_down_at = GetTickCount64();
            speech::note_input(true);
            return 1;
        }
        if (!injected) {
            g_key_held[vk] = down;
            if (g_key_back[vk].load()) return 1;  // the game already has it as let go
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

// The game's own keys, for the keyboard thread (see set_game_keys).
std::atomic<int> g_interact_key{0};
std::vector<core::MoveKey> g_move_keys;    // under g_keys_mutex
std::atomic<bool> g_move_pressed{false};
// A key the mod presses for the player.
std::atomic<int> g_tap_vk{0};
std::atomic<uint64_t> g_tap_until{0};

void send_key(int vk, bool down) {
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = static_cast<WORD>(vk);
    const UINT scan = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC_EX);
    in.ki.wScan = static_cast<WORD>(scan & 0xFF);
    const bool nav = vk >= VK_PRIOR && vk <= VK_DOWN;
    in.ki.dwFlags = (down ? 0 : KEYEVENTF_KEYUP) | ((scan & 0xFF00) || nav || vk == VK_INSERT || vk == VK_DELETE ? KEYEVENTF_EXTENDEDKEY : 0);
    SendInput(1, &in, sizeof in);
}

// Lets go, in the game, of the movement keys that push over the edge the guard holds at, and of all of them while
// autowalk has the stick (a key would pull it off its way); presses them again after, if they're still held.
void hold_back_keys(const std::vector<core::MoveKey>& moves, bool front) {
    const bool walking = g_walk_on.load(), guard = g_block_on.load();
    const float nx = g_block_nx.load(), ny = g_block_ny.load();
    for (size_t i = 0; i < g_key_held.size(); ++i) {
        const int vk = static_cast<int>(i);
        // Another window in front, or a key let go where the hook couldn't see it (the lock screen). Not at the first
        // look: the hook hears of a key before Windows' own state does.
        static std::array<int, 256> up{};
        up[i] = g_key_held[i].load() && !g_key_back[i].load() && !(GetAsyncKeyState(vk) & 0x8000) ? up[i] + 1 : 0;
        if (!front || up[i] >= 4) {
            g_key_held[i] = false;
            g_key_back[i] = false;
            continue;
        }
        const bool back = g_key_held[i].load() && std::any_of(moves.begin(), moves.end(), [&](const core::MoveKey& k) {
                              return k.vk == vk && (walking || (guard && core::pushes_along(k, nx, ny)));
                          });
        if (back == g_key_back[i].load()) continue;
        if (back) {
            g_key_back[i] = true;
            send_key(vk, false);
        } else if (g_key_held[i].load()) {
            send_key(vk, true);
            g_key_back[i] = false;
            if (!g_key_held[i].load()) send_key(vk, false);  // let go just now, and the hook kept that from the game
        } else {
            g_key_back[i] = false;
        }
    }
}

// The jump key held back by the hook: a hold once it's been down long enough, or the game's after all.
void jump_key_frame(bool front) {
    uint64_t at = g_jump_down_at.load();
    if (at && !front) g_jump_down_at = 0;
    else if (at && GetTickCount64() - at >= core::HoldOrTap::kHoldMs && g_jump_down_at.compare_exchange_strong(at, 0)) g_jump_held_at = GetTickCount64();
    if (g_jump_tapped.exchange(false)) tap_key(g_jump_key.load(), core::HoldOrTap::kTapMs);
}

DWORD WINAPI keyboard_thread(LPVOID) {
    std::array<bool, 256> game_down{};  // the game's keys, held at the last look
    core::KeyPresses presses;
    std::array<bool, 256> any_down{};
    for (;;) {
        Sleep(15);
        std::array<int, core::kCommandCount> keys;
        std::vector<core::MoveKey> moves;
        {
            std::lock_guard lock(g_keys_mutex);
            keys = g_keys;
            moves = g_move_keys;
        }
        // Let go also with another window in front: the game must not keep it.
        if (const int tap = g_tap_vk.load(); tap && GetTickCount64() >= g_tap_until.load()) {
            send_key(tap, false);
            g_tap_vk = 0;
        }
        // In the menu, keys are the menu's: still track them, so one held as it closes isn't
        // taken as a new press.
        const bool menu = g_menu_on.load();
        const bool front = game_in_front();
        hold_back_keys(moves, front);
        jump_key_frame(front);
        // Any key down (not mouse buttons) counts as input for speech, held keys too.
        for (int vk = 8; vk < 255; ++vk) {
            const bool now = front && ((GetAsyncKeyState(vk) & 0x8000) != 0 || g_key_back[static_cast<size_t>(vk)].load());
            if (now && vk != g_tap_vk.load()) speech::note_input(!any_down[static_cast<size_t>(vk)]);
            any_down[static_cast<size_t>(vk)] = now;
        }
        // A fresh press only: a key held as autowalk starts doesn't call it off.
        std::array<bool, 256> game_now{};
        const auto game_press = [&](int vk) {
            if (vk <= 0 || vk > 255) return false;
            const auto k = static_cast<size_t>(vk);
            game_now[k] = front && any_down[k];
            return game_now[k] && !game_down[k];
        };
        if (game_press(g_interact_key.load())) ++g_interact_presses;
        {
            static core::TapWatch watched;
            std::lock_guard lock(g_watch_mutex);
            watch_state(watched, g_watch_key_down, !menu && std::any_of(g_watch_keys.begin(), g_watch_keys.end(), [&](int vk) {
                return vk > 0 && vk < 255 && any_down[static_cast<size_t>(vk)];
            }));
        }
        for (const core::MoveKey& k : moves)
            if (game_press(k.vk) && !menu) g_move_pressed = true;
        game_down = game_now;
        const auto pressed = presses.update(keys, front ? held_mods() : 0, [&](int vk) {
            return front && ((GetAsyncKeyState(vk) & 0x8000) != 0 || g_key_blocked[static_cast<size_t>(vk)].load());
        });
        if (!menu)
            for (const core::Command c : pressed) push(c);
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

bool take_stick_override() {
    const bool key = g_move_pressed.exchange(false);
    return g_walk_override.exchange(false) || key;
}

std::optional<Stick> walk_stick() {
    if (!g_walk_on.load()) return std::nullopt;
    return Stick{std::clamp(g_walk_x.load(), -1.0f, 1.0f), std::clamp(g_walk_y.load(), -1.0f, 1.0f), 0};
}

bool pad_live() {
    const uint64_t at = g_pad_read_at.load();
    return at && GetTickCount64() - at < 1000;
}

void set_game_keys(int interact, int jump, std::vector<core::MoveKey> movement) {
    g_interact_key = interact;
    g_jump_key = jump;
    std::lock_guard lock(g_keys_mutex);
    g_move_keys = std::move(movement);
}

int key_from_engine(std::string_view name) {
    const auto k = core::named_key(name);
    if (!k) return 0;
    if (k->vk) return k->vk;
    const HKL layout = GetKeyboardLayout(GetWindowThreadProcessId(GetForegroundWindow(), nullptr));
    const SHORT vk = VkKeyScanExW(static_cast<wchar_t>(k->types), layout);
    return vk == -1 ? 0 : vk & 0xFF;
}

void tap_key(int vk, unsigned ms) {
    if (vk <= 0 || g_tap_vk.load() || !game_in_front()) return;
    g_tap_until = GetTickCount64() + ms;
    send_key(vk, true);
    g_tap_vk = vk;
}

void set_walk_stick_from_push() {
    g_walk_leaning = true;
    set_walk_stick(true, 0, 0);
}

void arm_jump_hold(bool on) { g_jump_armed = on; }
bool take_jump_hold() {
    const uint64_t at = g_jump_held_at.exchange(0);
    return at && GetTickCount64() - at < 500;  // not one left over from another route
}

uint32_t interact_presses() { return g_interact_presses.load(); }

void watch_button(uint32_t buttons, std::vector<int> keys) {
    g_watch_mask = buttons;
    std::lock_guard lock(g_watch_mutex);
    g_watch_keys = std::move(keys);
}
uint64_t take_watched_tap() { return g_watch_tap.exchange(0); }
bool watched_held() { return !g_menu_on.load() && (g_watch_pad_down.load() || g_watch_key_down.load()); }

void set_game_buttons(std::optional<Button> jump, std::optional<Button> interact) {
    g_jump_mask = jump ? core::bit(*jump) : 0;
    g_interact_mask = interact ? core::bit(*interact) : 0;
}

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

void set_stick_dead(double dead) { g_stick_dead = dead; }

Stick player_keys() {
    Stick s;
    std::lock_guard lock(g_keys_mutex);
    for (const core::MoveKey& k : g_move_keys) {
        if (k.vk <= 0 || k.vk > 255 || !g_key_held[static_cast<size_t>(k.vk)].load()) continue;
        s.x += k.x;
        s.y += k.y;
        s.age_ms = 0;
    }
    const float len = std::hypot(s.x, s.y);
    if (len > 0) s.x /= len, s.y /= len;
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

void set_key_capture(bool on) { g_key_capture = on; }

void set_menu_mode(bool on) {
    if (!on) g_key_capture = false;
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
