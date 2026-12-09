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

#include "core/pad_filter.h"
#include "core/strings.h"
#include "log.h"
#include "speech/speech.h"

namespace e33::input {

namespace {

using core::Button;

core::Config g_config;
std::mutex g_queue_mutex;
std::vector<core::Command> g_queue;

void push(core::Command c) {
    std::lock_guard lock(g_queue_mutex);
    if (g_queue.size() < 32) g_queue.push_back(c);
}

// ---- Controller (XInput) ----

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
    DWORD packet_bias = 0;  // bumped when our changes alter what the game sees, so it re-reads
    uint32_t stick = 0;     // right stick direction bits, for hysteresis
};

std::atomic<bool> g_walk_on{false};
std::atomic<float> g_walk_x{0}, g_walk_y{0};
std::atomic<bool> g_walk_override{false};
constexpr int kPlayerStickDeadzone = 9000;  // beyond this the player is steering: give control back

void apply_walk(XINPUT_GAMEPAD& g) {
    if (!g_walk_on.load()) return;
    if (std::abs(g.sThumbLX) > kPlayerStickDeadzone || std::abs(g.sThumbLY) > kPlayerStickDeadzone) {
        g_walk_on = false;
        g_walk_override = true;
        return;
    }
    g.sThumbLX = static_cast<SHORT>(std::clamp(g_walk_x.load(), -1.0f, 1.0f) * 32767);
    g.sThumbLY = static_cast<SHORT>(std::clamp(g_walk_y.load(), -1.0f, 1.0f) * 32767);
}

using GetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
GetStateFn g_real_get_state = nullptr;
std::mutex g_pad_mutex;
std::array<Pad, XUSER_MAX_COUNT> g_pads;

DWORD WINAPI get_state_detour(DWORD user, XINPUT_STATE* state) {
    const DWORD r = g_real_get_state(user, state);
    if (r != ERROR_SUCCESS || !state || user >= XUSER_MAX_COUNT) return r;
    std::lock_guard lock(g_pad_mutex);
    Pad& pad = g_pads[user];
    if (!pad.filter) {
        pad.filter = std::make_unique<core::PadFilter>(g_config.mod_button, static_cast<uint32_t>(g_config.hold_ms));
    }
    pad.stick = stick_bits(state->Gamepad, pad.stick);
    const uint32_t raw = to_mask(state->Gamepad);
    const auto out = pad.filter->update(GetTickCount64(), raw | pad.stick);
    apply(state->Gamepad, out.suppress, out.inject);
    // While the mod button is held the right stick belongs to the mod: the game must not see the
    // smaller movements either (camera in free aim, text scrolling).
    if (raw & core::bit(g_config.mod_button)) state->Gamepad.sThumbRX = state->Gamepad.sThumbRY = 0;
    if (user == 0) apply_walk(state->Gamepad);
    if (std::memcmp(&state->Gamepad, &pad.last_out, sizeof pad.last_out) != 0) {
        pad.last_out = state->Gamepad;
        ++pad.packet_bias;
    }
    state->dwPacketNumber += pad.packet_bias;

    if (out.entered_by_hold && g_config.announce_mod_layer) speech::speak(strings::mod_layer, true);
    for (Button b : out.chords) {
        // Every command on the button; the game thread keeps the one for the current context.
        const auto cmds = g_config.commands_for_button(b);
        for (core::Command c : cmds) push(c);
        if (cmds.empty()) log::write("input", std::format("unbound chord {}", core::button_id(b)));
    }
    return r;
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

bool game_in_front() {
    const HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

DWORD WINAPI keyboard_thread(LPVOID) {
    std::array<bool, 256> down{};
    for (;;) {
        Sleep(15);
        const bool front = game_in_front();
        for (size_t i = 0; i < core::kCommandCount; ++i) {
            const int vk = g_config.keys[i];
            if (vk <= 0 || vk > 255) continue;
            const bool now = front && (GetAsyncKeyState(vk) & 0x8000) != 0;
            if (now && !down[static_cast<size_t>(vk)]) push(static_cast<core::Command>(i));  // each command sharing the key gets its own entry
            down[static_cast<size_t>(vk)] = now;
        }
    }
}

}  // namespace

bool install(const core::Config& config) {
    g_config = config;
    const bool pad = hook_xinput();
    if (HANDLE t = CreateThread(nullptr, 0, keyboard_thread, nullptr, 0, nullptr)) CloseHandle(t);
    log::info("input: controller hook {}, mod button {} (hold {} ms), keyboard polling on",
              pad ? "on" : "OFF", core::button_id(config.mod_button), config.hold_ms);
    return pad;
}

void set_walk_stick(bool on, float x, float y) {
    g_walk_x = x;
    g_walk_y = y;
    if (on && !g_walk_on.load()) g_walk_override = false;
    g_walk_on = on;
}

bool take_stick_override() { return g_walk_override.exchange(false); }

std::vector<core::Command> take_commands() {
    std::lock_guard lock(g_queue_mutex);
    std::vector<core::Command> out;
    out.swap(g_queue);
    return out;
}

}  // namespace e33::input
