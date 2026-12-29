#include "speech/speech.h"

#include <windows.h>

#include <condition_variable>
#include <deque>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>

#include "log.h"

namespace e33::speech {

namespace {

// Minimal declarations of the Prism C API we use (see prism.h in the Prism SDK).
// PrismError is an int-sized enum with PRISM_OK == 0. We pass a null config to prism_init,
// which the Prism README shows as valid, so we never depend on PrismConfig's layout.
using PrismContext = void;
using PrismBackend = void;
using prism_init_fn = PrismContext* (*)(void* cfg);
using prism_shutdown_fn = void (*)(PrismContext*);
using prism_registry_create_best_fn = PrismBackend* (*)(PrismContext*);
using prism_backend_initialize_fn = int (*)(PrismBackend*);
using prism_backend_speak_fn = int (*)(PrismBackend*, const char*, bool);
using prism_backend_braille_fn = int (*)(PrismBackend*, const char*);
using prism_backend_get_features_fn = uint64_t (*)(PrismBackend*);
using prism_backend_stop_fn = int (*)(PrismBackend*);
using prism_backend_free_fn = void (*)(PrismBackend*);
using prism_backend_name_fn = const char* (*)(PrismBackend*);
using prism_error_string_fn = const char* (*)(int);

constexpr int kPrismOk = 0;
constexpr uint64_t kPrismSupportsBraille = 1ull << 4;  // PRISM_BACKEND_SUPPORTS_BRAILLE

// Logging: PrismLogLevel is TRACE=0 .. ERROR=4, NONE=5. The handler is a two-pointer struct
// passed and returned by value.
using prism_log_callback = void (*)(void* userdata, int level, const char* source, const char* message);
struct PrismLogHandler {
    prism_log_callback fn;
    void* userdata;
};
using prism_set_log_handler_fn = PrismLogHandler (*)(PrismLogHandler);
using prism_set_log_level_fn = int (*)(int);
constexpr int kPrismLogDebug = 1;

void on_prism_log(void*, int level, const char* source, const char* message) {
    static constexpr const char* names[] = {"trace", "debug", "info", "warn", "error"};
    const char* lv = (level >= 0 && level < 5) ? names[level] : "?";
    log::write("prism", std::format("{} {}: {}", lv, source ? source : "", message ? message : ""));
}

struct Api {
    prism_init_fn init = nullptr;
    prism_shutdown_fn shutdown = nullptr;
    prism_registry_create_best_fn create_best = nullptr;
    prism_backend_initialize_fn initialize = nullptr;
    prism_backend_speak_fn speak = nullptr;
    prism_backend_braille_fn braille = nullptr;
    prism_backend_get_features_fn features = nullptr;
    prism_backend_stop_fn stop = nullptr;
    prism_backend_free_fn free = nullptr;
    prism_backend_name_fn name = nullptr;
    prism_error_string_fn error_string = nullptr;
};

std::mutex g_mutex;
HMODULE g_dll = nullptr;
Api g_api;
PrismContext* g_ctx = nullptr;
PrismBackend* g_backend = nullptr;
bool g_braille = false;         // the backend has braille
bool g_braille_failed = false;  // logged already

template <class Fn>
bool resolve(Fn& out, const char* name) {
    out = reinterpret_cast<Fn>(GetProcAddress(g_dll, name));
    if (!out) log::error("prism.dll is missing export {}", name);
    return out != nullptr;
}

std::string describe(int err) {
    const char* s = g_api.error_string ? g_api.error_string(err) : nullptr;
    return s ? std::string(s) : std::to_string(err);
}

// Caller holds g_mutex.
bool open_backend() {
    g_ctx = g_api.init(nullptr);
    if (!g_ctx) {
        log::error("prism_init failed");
        return false;
    }
    g_backend = g_api.create_best(g_ctx);
    if (!g_backend) {
        log::error("prism found no speech backend");
        return false;
    }
    const int err = g_api.initialize(g_backend);
    // Already-initialized is fine; any other error is not. Its numeric value is not stable across
    // versions, so accept OK and log anything else without failing.
    if (err != kPrismOk) log::warn("prism_backend_initialize returned {}", describe(err));
    const char* name = g_api.name ? g_api.name(g_backend) : nullptr;
    g_braille = g_api.braille && g_api.features && (g_api.features(g_backend) & kPrismSupportsBraille);
    log::info("speech backend: {}, braille {}", name ? name : "(unnamed)", g_braille ? "on" : "not available");
    return true;
}

// Caller holds g_mutex.
void close_backend() {
    if (g_backend) g_api.free(g_backend);
    g_backend = nullptr;
    if (g_ctx) g_api.shutdown(g_ctx);
    g_ctx = nullptr;
}

// ---- Worker queue: speak() never blocks its caller (often the game thread) on the screen reader ----
struct Item {
    std::string text;
    bool interrupt;
};
std::mutex g_queue_mutex;
std::condition_variable g_queue_cv;
std::deque<Item> g_queue;
bool g_worker_started = false;

// Caller holds g_mutex. Apart from speech (not prism_backend_output, which does both under one result), so that braille
// failing never has the line spoken again.
void braille_now(const Item& item) {
    if (!g_braille) return;
    const int err = g_api.braille(g_backend, item.text.c_str());
    if (err != kPrismOk && !g_braille_failed) log::warn("prism braille failed: {} (logged once)", describe(err));
    g_braille_failed = err != kPrismOk;
}

void speak_now(const Item& item) {
    std::lock_guard lock(g_mutex);
    if (!g_backend) return;
    int err = g_api.speak(g_backend, item.text.c_str(), item.interrupt);
    if (err == kPrismOk) return braille_now(item);
    // Seen in game: NVDA's backend fails once early in startup and then works from a fresh backend.
    // Reopen it and try once more before giving up on this line.
    log::warn("prism speak failed: {}; reopening backend", describe(err));
    close_backend();
    if (!open_backend()) return;
    err = g_api.speak(g_backend, item.text.c_str(), item.interrupt);
    if (err != kPrismOk) return log::warn("prism speak failed again: {}", describe(err));
    braille_now(item);
}

void worker() {
    for (;;) {
        Item item;
        {
            std::unique_lock lock(g_queue_mutex);
            g_queue_cv.wait(lock, [] { return !g_queue.empty(); });
            item = std::move(g_queue.front());
            g_queue.pop_front();
        }
        speak_now(item);
    }
}

}  // namespace

bool init(const std::filesystem::path& mod_dir) {
    std::lock_guard lock(g_mutex);
    if (g_backend) return true;
    const auto path = mod_dir / L"prism.dll";
    g_dll = LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!g_dll) {
        log::error("could not load {} (error {})", path.string(), GetLastError());
        return false;
    }
    // Forward Prism's own diagnostics into our log before anything else, so backend failures explain themselves.
    if (auto set_handler = reinterpret_cast<prism_set_log_handler_fn>(GetProcAddress(g_dll, "prism_set_log_handler"))) {
        set_handler(PrismLogHandler{on_prism_log, nullptr});
    }
    if (auto set_level = reinterpret_cast<prism_set_log_level_fn>(GetProcAddress(g_dll, "prism_set_log_level"))) {
        set_level(kPrismLogDebug);
    }
    const bool ok = resolve(g_api.init, "prism_init") && resolve(g_api.shutdown, "prism_shutdown") &&
                    resolve(g_api.create_best, "prism_registry_create_best") &&
                    resolve(g_api.initialize, "prism_backend_initialize") &&
                    resolve(g_api.speak, "prism_backend_speak") && resolve(g_api.stop, "prism_backend_stop") &&
                    resolve(g_api.free, "prism_backend_free");
    // Optional: without them there's speech but no braille.
    g_api.braille = reinterpret_cast<prism_backend_braille_fn>(GetProcAddress(g_dll, "prism_backend_braille"));
    g_api.features = reinterpret_cast<prism_backend_get_features_fn>(GetProcAddress(g_dll, "prism_backend_get_features"));
    // Optional, only used for nicer log lines.
    g_api.name = reinterpret_cast<prism_backend_name_fn>(GetProcAddress(g_dll, "prism_backend_name"));
    g_api.error_string = reinterpret_cast<prism_error_string_fn>(GetProcAddress(g_dll, "prism_error_string"));
    if (!ok) return false;
    return open_backend();
}

// An Answer interrupts only this long after the player's last input. Battle menus show a selection
// up to 280 ms after the press (log, 2026-12-16); a second leaves room while still letting a focus
// move the game makes by itself, with nothing pressed, queue.
constexpr uint64_t kAnswerWindowMs = 1000;
std::atomic<uint64_t> g_input_at{0};
std::atomic<uint64_t> g_presses{0};

void note_input(bool new_press) {
    g_input_at.store(GetTickCount64());
    if (new_press) ++g_presses;
}

uint64_t press_count() { return g_presses.load(); }

namespace {
struct Line {
    uint64_t at;
    std::string text;
    bool spoken;  // false: only remembered (speech::remember)
};
std::mutex g_history_mutex;
std::deque<Line> g_history;  // newest last

void add_history(std::string text, bool spoken) {
    std::lock_guard lock(g_history_mutex);
    g_history.push_back({GetTickCount64(), std::move(text), spoken});
    if (g_history.size() > 16) g_history.pop_front();
}
}  // namespace

std::string last_line() {
    std::lock_guard lock(g_history_mutex);
    return g_history.empty() ? std::string() : g_history.back().text;
}

bool said_recently(std::string_view utf8, uint64_t ms) {
    const uint64_t now = GetTickCount64();
    std::lock_guard lock(g_history_mutex);
    for (const auto& l : g_history) {
        if (l.spoken && now - l.at <= ms && l.text == utf8) return true;
    }
    return false;
}

void remember(std::string_view utf8) {
    if (utf8.empty()) return;
    log::write("remember", std::string(utf8));
    add_history(std::string(utf8), false);
}

void speak(std::string_view utf8, Kind kind) {
    if (utf8.empty()) return;
    std::string text(utf8);
    add_history(text, true);
    bool interrupt = kind == Kind::Urgent;
    if (kind == Kind::Answer) {
        const uint64_t input = g_input_at.load();
        interrupt = input && GetTickCount64() - input <= kAnswerWindowMs;
    }
    log::write(interrupt ? "speak!" : "speak", text);
    std::lock_guard lock(g_queue_mutex);
    if (!g_worker_started) {
        g_worker_started = true;
        std::thread(worker).detach();
    }
    // An interrupting line makes everything still waiting obsolete.
    if (interrupt) g_queue.clear();
    g_queue.push_back({std::move(text), interrupt});
    g_queue_cv.notify_one();
}

void stop() {
    {
        std::lock_guard qlock(g_queue_mutex);
        g_queue.clear();
    }
    std::lock_guard lock(g_mutex);
    if (g_backend) g_api.stop(g_backend);
}

bool reset() {
    std::lock_guard lock(g_mutex);
    if (!g_dll) return false;
    close_backend();
    return open_backend();
}

void shutdown() {
    std::lock_guard lock(g_mutex);
    close_backend();
}

}  // namespace e33::speech
