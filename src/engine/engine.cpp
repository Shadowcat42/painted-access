#include "engine/engine.h"

#include <windows.h>
// Types and constants only: dbghelp.dll is loaded at run time, and only to name a fault's code.
#include <dbghelp.h>

#include <MinHook.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <atomic>
#include <chrono>
#include <cstring>
#include <iterator>
#include <mutex>
#include <set>
#include <unordered_map>

#include "core/class_index.h"
#include "log.h"

namespace e33::engine {

namespace {

// ---- Memory layout (UE 5.4; checked against the Dumper-7 SDKs for 2025-12-01 and steam-23765773) ----
namespace L {
constexpr size_t obj_index = 0x0C;            // UObjectBase::InternalIndex
constexpr size_t obj_class = 0x10;            // UObjectBase::ClassPrivate
constexpr size_t obj_name = 0x18;             // UObjectBase::NamePrivate (FName, 8 bytes)
constexpr size_t obj_outer = 0x20;            // UObjectBase::OuterPrivate
constexpr size_t struct_super = 0x40;         // UStruct::SuperStruct
constexpr size_t struct_children = 0x48;      // UStruct::Children (UField*: functions)
constexpr size_t field_next = 0x28;           // UField::Next
constexpr size_t struct_child_props = 0x50;   // UStruct::ChildProperties (FField*)
constexpr size_t struct_size = 0x58;          // UStruct::PropertiesSize
constexpr size_t struct_script_refs = 0x90;   // UStruct::ScriptAndPropertyObjectReferences (from the engine's source, not a dump)
constexpr size_t ffield_class = 0x08;         // FField::ClassPrivate (FFieldClass*, whose Name is at 0)
constexpr size_t ffield_next = 0x18;          // FField::Next
constexpr size_t ffield_name = 0x20;          // FField::NamePrivate
constexpr size_t fprop_element_size = 0x34;   // FProperty::ElementSize
constexpr size_t fprop_offset = 0x44;         // FProperty::Offset_Internal
constexpr size_t fbool_byte_offset = 0x71;    // FBoolProperty::ByteOffset
constexpr size_t fbool_field_mask = 0x73;     // FBoolProperty::FieldMask
constexpr size_t farray_inner = 0x78;         // FArrayProperty::Inner
constexpr size_t item_size = 0x18;            // sizeof(FUObjectItem); Object is at 0
constexpr int32_t elements_per_chunk = 0x10000;
}  // namespace L

template <class T>
T rd(const void* base, size_t off) {
    T v;
    std::memcpy(&v, static_cast<const char*>(base) + off, sizeof v);
    return v;
}

struct ObjArray {
    uint8_t** chunks;
    uint8_t pad[8];
    int32_t max_elements;
    int32_t num_elements;
    int32_t max_chunks;
    int32_t num_chunks;
};

struct FString {
    wchar_t* data;
    int32_t num;  // includes the terminating null when non-empty
    int32_t max;
};

template <class T>
struct TArray {
    T* data;
    int32_t num;
    int32_t max;
};

using AppendStringFn = void (*)(const uint64_t* name, FString& out);
using ProcessEventFn = void (*)(void* self, void* fn, void* parms);

uintptr_t g_base = 0;
uint32_t g_gworld = 0;
ObjArray* g_objects = nullptr;
AppendStringFn g_append = nullptr;
ProcessEventFn g_real_pe = nullptr;
void* g_pe_target = nullptr;
DWORD g_game_thread = 0;

std::unordered_map<std::string, int> g_watch_names;
// UFunction* -> event id (or -1), with the function's name and owner when it was seen. The game
// frees functions (classes unload with levels and menus) and a new one can be made at the same
// address: in play, a water surface's ReceiveTick landed where a widget's BP_OnActivated had been,
// and every frame of it counted as "a screen opened", stopping auto-walk at once (2026-12-10).
struct FnEvent {
    uint64_t name;
    void* outer;
    int id;
};
std::unordered_map<void*, FnEvent> g_fn_events;
EventHandler g_event = nullptr;
TickHandler g_tick = nullptr;
unsigned g_tick_ms = 100;
ULONGLONG g_last_tick = 0;
void (*g_fault)() = nullptr;
std::atomic<bool> g_faulted{false};
thread_local bool t_busy = false;

std::string narrow(const wchar_t* s, int len) {
    if (!s || len <= 0) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, s, len, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, len, out.data(), n, nullptr, nullptr);
    return out;
}

int fstring_len(const FString& s) {
    if (!s.data || s.num <= 0) return 0;
    return static_cast<int>(wcsnlen(s.data, static_cast<size_t>(s.num)));
}

// ---- Names ----
std::mutex g_name_mutex;  // install() scans names from the mod thread
std::unordered_map<uint64_t, std::string> g_names;

const std::string& fname(uint64_t key) {
    {
        std::lock_guard lock(g_name_mutex);
        if (auto it = g_names.find(key); it != g_names.end()) return it->second;
    }
    // AppendString writes into our stack buffer as long as the name fits, which every name does.
    wchar_t buf[1024];
    FString s{buf, 0, 1024};
    g_append(&key, s);
    std::string str = narrow(buf, fstring_len(s));
    std::lock_guard lock(g_name_mutex);
    return g_names.emplace(key, std::move(str)).first->second;
}

const std::string& obj_name(const void* o) { return fname(rd<uint64_t>(o, L::obj_name)); }
void* class_of_raw(const void* o) { return rd<void*>(o, L::obj_class); }

uint8_t* item_for(int32_t index) {
    if (index < 0 || index >= g_objects->num_elements) return nullptr;
    const int32_t chunk = index / L::elements_per_chunk;
    if (chunk >= g_objects->num_chunks) return nullptr;
    uint8_t* c = g_objects->chunks[chunk];
    if (!c) return nullptr;
    return c + static_cast<size_t>(index % L::elements_per_chunk) * L::item_size;
}

// ---- Classes and properties (game thread only) ----
// Caches keyed by a class's address also keep its name and owner: classes unload with levels and
// menus, and a different class can be made at a freed one's address (see FnEvent).
struct Ident {
    uint64_t name = 0;
    void* outer = nullptr;
    bool operator==(const Ident&) const = default;
};
Ident ident_of(const void* o) { return {rd<uint64_t>(o, L::obj_name), rd<void*>(o, L::obj_outer)}; }

template <class T>
struct ByClass {
    Ident id;
    T value{};
};
// The entry for `key`, emptied first if another object now lives at that address.
template <class T>
T& by_class(std::unordered_map<void*, ByClass<T>>& m, void* key) {
    const Ident id = ident_of(key);
    auto [it, fresh] = m.try_emplace(key);
    if (fresh || !(it->second.id == id)) it->second = ByClass<T>{id, T{}};
    return it->second.value;
}

std::unordered_map<void*, ByClass<std::vector<std::string>>> g_class_chains;

const std::vector<std::string>& class_chain(void* cls) {
    auto& chain = by_class(g_class_chains, cls);
    if (chain.empty()) {
        for (void* s = cls; s; s = rd<void*>(s, L::struct_super)) chain.push_back(obj_name(s));
    }
    return chain;
}

struct Prop {
    void* field = nullptr;
    std::string type;  // FFieldClass name: "TextProperty", "ObjectProperty", ...
    int32_t offset = 0;
    int32_t element_size = 0;
};

Prop describe(void* field) {
    Prop p;
    p.field = field;
    p.type = fname(rd<uint64_t>(rd<void*>(field, L::ffield_class), 0));
    p.offset = rd<int32_t>(field, L::fprop_offset);
    p.element_size = rd<int32_t>(field, L::fprop_element_size);
    return p;
}

template <class Fn>
void for_each_field(void* strct, Fn&& fn) {
    for (void* s = strct; s; s = rd<void*>(s, L::struct_super)) {
        for (void* f = rd<void*>(s, L::struct_child_props); f; f = rd<void*>(f, L::ffield_next)) {
            if (!fn(f)) return;
        }
    }
}

std::unordered_map<void*, ByClass<std::unordered_map<std::string, Prop>>> g_props;

const Prop* find_prop(void* strct, std::string_view name) {
    auto& per_class = by_class(g_props, strct);
    std::string key(name);
    if (auto it = per_class.find(key); it != per_class.end()) return it->second.field ? &it->second : nullptr;
    Prop found;
    for_each_field(strct, [&](void* f) {
        if (fname(rd<uint64_t>(f, L::ffield_name)) != name) return true;
        found = describe(f);
        return false;
    });
    // Names in the engine are the same whatever their case, and are spelled as whichever came first: here
    // StaticMeshComponent.GetLocalBounds gives "min" and "max", not the source's Min and Max (2026-12-24).
    if (!found.field) {
        auto same = [](std::string_view a, std::string_view b) {
            return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
        };
        for_each_field(strct, [&](void* f) {
            if (!same(fname(rd<uint64_t>(f, L::ffield_name)), name)) return true;
            found = describe(f);
            return false;
        });
    }
    auto& slot = per_class.emplace(std::move(key), std::move(found)).first->second;
    return slot.field ? &slot : nullptr;
}

const Prop* typed_prop(Obj o, std::string_view name, std::initializer_list<std::string_view> types) {
    if (!o) return nullptr;
    const Prop* p = find_prop(class_of_raw(o.p), name);
    if (!p) return nullptr;
    for (auto t : types) {
        if (p->type == t) return p;
    }
    return nullptr;
}

const char* at(Obj o, const Prop* p) { return static_cast<const char*>(o.p) + p->offset; }

// ---- FText to string, through UKismetTextLibrary::Conv_TextToString ----
// The engine's FText internals change between versions; calling the library function is stable.
// The return FString lives in our parameter buffer and is move-assigned on each call, which frees
// the previous result, so at most one string is ever held.
struct TextConv {
    void* cdo = nullptr;
    void* fn = nullptr;
    int32_t in_off = -1;
    int32_t ret_off = -1;
    std::vector<uint8_t> parms;
} g_conv;

std::string text_to_string(const void* ftext) {
    if (!g_conv.fn || !rd<void*>(ftext, 0)) return {};
    uint8_t* parms = g_conv.parms.data();
    std::memcpy(parms + g_conv.in_off, ftext, 0x10);
    g_real_pe(g_conv.cdo, g_conv.fn, parms);
    std::memset(parms + g_conv.in_off, 0, 0x10);  // we never took a reference
    const auto& ret = *reinterpret_cast<const FString*>(parms + g_conv.ret_off);
    return narrow(ret.data, fstring_len(ret));
}

// ---- SEH guard: a fault in our code must never take the game down ----
// What a fault leaves for the log: the code, the faulting instruction, for an access violation the
// address it touched, and the call stack, walked in the exception filter while it's still intact.
// The fault line alone ("fault 0xC0000005 in ProcessEvent handler") couldn't say which pointer was
// bad (2026-12-16).
struct FaultInfo {
    DWORD code = 0;
    uintptr_t address = 0;
    bool access_violation = false;
    ULONG_PTR access = 0;  // 0 read, 1 write, 8 execute
    ULONG_PTR target = 0;  // the address it touched
    uintptr_t frames[24] = {};
    int frame_count = 0;
};

// Walks the stack from the fault's context. Its own guard: a garbage stack mustn't fault here.
void walk_stack(CONTEXT c, FaultInfo* f) {
    __try {
        while (f->frame_count < static_cast<int>(std::size(f->frames)) && c.Rip) {
            f->frames[f->frame_count++] = static_cast<uintptr_t>(c.Rip);
            DWORD64 base = 0;
            PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(c.Rip, &base, nullptr);
            if (fn) {
                PVOID handler_data = nullptr;
                DWORD64 frame = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, fn, &c, &handler_data, &frame, nullptr);
            } else {
                // A leaf function, or a jump to garbage: the return address is on top of the stack.
                c.Rip = *reinterpret_cast<DWORD64*>(c.Rsp);
                c.Rsp += 8;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

int capture_fault(EXCEPTION_POINTERS* ep, FaultInfo* f) {
    const EXCEPTION_RECORD* r = ep->ExceptionRecord;
    f->code = r->ExceptionCode;
    f->address = reinterpret_cast<uintptr_t>(r->ExceptionAddress);
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2) {
        f->access_violation = true;
        f->access = r->ExceptionInformation[0];
        f->target = r->ExceptionInformation[1];
    }
    walk_stack(*ep->ContextRecord, f);
    return EXCEPTION_EXECUTE_HANDLER;
}

using GuardedBody = void (*)(void*);
bool seh_call(GuardedBody body, void* ctx, FaultInfo* f) {
    __try {
        body(ctx);
        return true;
    } __except (capture_fault(GetExceptionInformation(), f)) {
        return false;
    }
}

// ---- Naming code addresses: module+offset, and function and line in the mod's own DLL ----
// DbgHelp is loaded only when a fault is logged, and given its own session handle (any unique
// value will do when nothing is read from process memory), so it never touches the engine's.
struct SymApi {
    using SetOptions = DWORD(WINAPI*)(DWORD);
    using Initialize = BOOL(WINAPI*)(HANDLE, PCWSTR, BOOL);
    using LoadModule = DWORD64(WINAPI*)(HANDLE, HANDLE, PCWSTR, PCWSTR, DWORD64, DWORD, void*, DWORD);
    using FromAddr = BOOL(WINAPI*)(HANDLE, DWORD64, DWORD64*, void*);
    using LineFromAddr = BOOL(WINAPI*)(HANDLE, DWORD64, DWORD*, void*);
    FromAddr from_addr = nullptr;
    LineFromAddr line_from_addr = nullptr;
    bool ready = false;
};
int g_sym_session_tag = 0;
HANDLE sym_session() { return reinterpret_cast<HANDLE>(&g_sym_session_tag); }

HMODULE module_of(uintptr_t addr) {
    HMODULE m = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(addr), &m);
    return m;
}

std::wstring module_path(HMODULE m) {
    wchar_t buf[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(m, buf, MAX_PATH);
    return std::wstring(buf, n);
}

HMODULE self_module() { return module_of(reinterpret_cast<uintptr_t>(&module_of)); }

const SymApi& sym_api() {
    static SymApi api;
    static bool tried = false;
    if (tried) return api;
    tried = true;
    HMODULE dbghelp = LoadLibraryW(L"dbghelp.dll");
    if (!dbghelp) return api;
    auto set_options = reinterpret_cast<SymApi::SetOptions>(GetProcAddress(dbghelp, "SymSetOptions"));
    auto init = reinterpret_cast<SymApi::Initialize>(GetProcAddress(dbghelp, "SymInitializeW"));
    auto load = reinterpret_cast<SymApi::LoadModule>(GetProcAddress(dbghelp, "SymLoadModuleExW"));
    api.from_addr = reinterpret_cast<SymApi::FromAddr>(GetProcAddress(dbghelp, "SymFromAddr"));
    api.line_from_addr = reinterpret_cast<SymApi::LineFromAddr>(GetProcAddress(dbghelp, "SymGetLineFromAddr64"));
    if (!set_options || !init || !load || !api.from_addr || !api.line_from_addr) return api;
    // The PDB is looked for in the mod's folder beside the DLL (deploy copies it there), then at its build path.
    const std::wstring dll = module_path(self_module());
    const std::wstring dir = dll.substr(0, dll.find_last_of(L"\\/")) + L"\\paintedaccess";
    set_options(SYMOPT_UNDNAME | SYMOPT_LOAD_LINES | SYMOPT_FAIL_CRITICAL_ERRORS);
    if (!init(sym_session(), dir.c_str(), FALSE)) return api;
    api.ready = load(sym_session(), nullptr, dll.c_str(), nullptr, reinterpret_cast<DWORD64>(self_module()), 0, nullptr, 0) != 0;
    return api;
}

// "version.dll+0x1A2B3 collect_crouch_zones (nav_route.cpp:415)", or for another module
// "SandFall-Win64-Shipping.exe+0x123456". `return_address`: a caller's frame, whose address is
// the instruction after the call, so the line is looked up one byte back.
std::string describe_address(uintptr_t addr, bool return_address) {
    HMODULE m = module_of(addr);
    if (!m) return std::format("0x{:X} (no module)", addr);
    std::wstring path = module_path(m);
    path = path.substr(path.find_last_of(L"\\/") + 1);
    std::string out = std::format("{}+0x{:X}", narrow(path.data(), static_cast<int>(path.size())), addr - reinterpret_cast<uintptr_t>(m));
    if (m != self_module()) return out;
    const SymApi& api = sym_api();
    if (!api.ready) return out;
    const DWORD64 look = addr - (return_address ? 1 : 0);
    alignas(SYMBOL_INFO) unsigned char sym_buf[sizeof(SYMBOL_INFO) + 256] = {};
    auto* sym = reinterpret_cast<SYMBOL_INFO*>(sym_buf);
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen = 256;
    DWORD64 displacement = 0;
    if (api.from_addr(sym_session(), look, &displacement, sym)) out += " " + std::string(sym->Name, std::min<ULONG>(sym->NameLen, 256));
    IMAGEHLP_LINE64 line{};
    line.SizeOfStruct = sizeof(line);
    DWORD line_disp = 0;
    if (api.line_from_addr(sym_session(), look, &line_disp, &line) && line.FileName) {
        std::string file(line.FileName);
        file = file.substr(file.find_last_of("\\/") + 1);
        out += std::format(" ({}:{})", file, line.LineNumber);
    }
    return out;
}

std::string describe_fault(const FaultInfo& f) {
    std::string what = std::format("fault 0x{:08X}", f.code);
    if (f.access_violation) {
        const char* verb = f.access == 1 ? "writing" : f.access == 8 ? "executing" : "reading";
        what = std::format("access violation {} 0x{:X}", verb, f.target);
    }
    return std::format("{} at {}", what, describe_address(f.address, false));
}

void log_fault_stack(const FaultInfo& f) {
    for (int i = 1; i < f.frame_count; ++i) log::write("fault", std::format("  called from {}", describe_address(f.frames[i], true)));
}

const char* t_stage = nullptr;              // set_stage: the game thread's current work
const std::string* t_event_fn = nullptr;    // the hooked function whose event is being handled

std::string stage_text() {
    if (t_stage) return t_stage;
    if (t_event_fn) return "event for " + *t_event_fn;
    return "no stage set";
}

void fault(const FaultInfo& f, const char* where) {
    if (g_faulted.exchange(true)) return;
    log::error("engine: {} in {} ({}); menu reading is off until the game restarts", describe_fault(f), where, stage_text());
    log_fault_stack(f);
    if (g_fault) g_fault();
}

// ---- The ProcessEvent hook ----
int classify(void* fn) {
    const uint64_t name_id = rd<uint64_t>(fn, L::obj_name);
    void* outer = rd<void*>(fn, L::obj_outer);
    if (auto it = g_fn_events.find(fn); it != g_fn_events.end()) {
        if (it->second.name == name_id && it->second.outer == outer) return it->second.id;
        g_fn_events.erase(it);  // another function at a freed one's address
    }
    const std::string& n = obj_name(fn);
    int id = -1;
    if (auto w = g_watch_names.find(n); w != g_watch_names.end()) id = w->second;
    else if (outer) {
        if (w = g_watch_names.find(obj_name(outer) + "." + n); w != g_watch_names.end()) id = w->second;
    }
    // Discovery aid: log the first call of every game-made (Blueprint) function, and of engine
    // functions about focus or navigation, so a play session maps what passes through the hook.
    void* owner = outer;
    const std::string& owner_name = owner ? obj_name(owner) : n;
    const bool game_made = owner_name.ends_with("_C");
    if (game_made || n.find("Focus") != std::string::npos || n.find("Navigat") != std::string::npos) {
        log::write("pe", std::format("first call {}.{}{}", owner_name, n, id >= 0 ? " (watched)" : ""));
    }
    g_fn_events.emplace(fn, FnEvent{name_id, outer, id});
    return id;
}

struct PeCall {
    void* self;
    void* fn;
    void* parms;
};
const PeCall* t_event_call = nullptr;  // the call whose event is being handled

// Our work runs inside the game's frame, so a slow handler stalls the game: a button pressed and
// released during the stall is never seen. Log any handler call over 4 ms (at most one line per
// second, with the worst since the last line).
double g_slow_worst_ms = 0;
const char* g_slow_worst_what = "";
ULONGLONG g_slow_last_log = 0;

double ms_since(const LARGE_INTEGER& t0) {
    LARGE_INTEGER t1, f;
    QueryPerformanceCounter(&t1);
    QueryPerformanceFrequency(&f);
    return static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
}

int g_slow_count = 0;

void note_duration(double ms, const char* what) {
    if (ms < 4.0) return;
    ++g_slow_count;
    if (ms > g_slow_worst_ms) {
        g_slow_worst_ms = ms;
        g_slow_worst_what = what;
    }
    const ULONGLONG now = GetTickCount64();
    if (now - g_slow_last_log >= 1000) {
        g_slow_last_log = now;
        log::write("perf", std::format("slow handler: {:.1f} ms in {} ({} slow calls since the last line)",
                                       g_slow_worst_ms, g_slow_worst_what, g_slow_count));
        g_slow_worst_ms = 0;
        g_slow_count = 0;
    }
}

void on_process_event(void* ctx) {
    const auto& c = *static_cast<PeCall*>(ctx);
    const int id = classify(c.fn);
    LARGE_INTEGER t0;
    if (id >= 0 && g_event) {
        QueryPerformanceCounter(&t0);
        t_event_fn = &obj_name(c.fn);
        t_event_call = &c;
        g_event(Obj{c.self}, id);
        t_event_call = nullptr;
        t_event_fn = nullptr;
        static const char* kNames[] = {"event", "focus event", "activation event", "deactivation event"};
        note_duration(ms_since(t0), id >= 0 && id < 4 ? kNames[id] : "event");
    }
    if (g_tick) {
        const ULONGLONG now = GetTickCount64();
        if (now - g_last_tick >= g_tick_ms) {
            g_last_tick = now;
            QueryPerformanceCounter(&t0);
            g_tick();
            note_duration(ms_since(t0), "tick");
        }
    }
}

void detour(void* self, void* fn, void* parms) {
    g_real_pe(self, fn, parms);
    if (t_busy || GetCurrentThreadId() != g_game_thread || g_faulted.load(std::memory_order_relaxed)) return;
    t_busy = true;
    PeCall c{self, fn, parms};
    FaultInfo f;
    if (!seh_call(on_process_event, &c, &f)) fault(f, "ProcessEvent handler");
    t_stage = nullptr;
    t_event_fn = nullptr;
    t_event_call = nullptr;
    t_busy = false;
}

// ---- install ----
struct ScanResult {
    void* conv_fn = nullptr;
    int32_t objects = 0;
};

void scan_objects(void* ctx) {
    auto& r = *static_cast<ScanResult*>(ctx);
    const int32_t n = g_objects->num_elements;
    for (int32_t i = 0; i < n && !r.conv_fn; ++i) {
        uint8_t* it = item_for(i);
        void* o = it ? rd<void*>(it, 0) : nullptr;
        if (!o) continue;
        ++r.objects;
        if (obj_name(o) != "Conv_TextToString") continue;
        void* owner = rd<void*>(o, L::obj_outer);
        if (owner && obj_name(owner) == "KismetTextLibrary") r.conv_fn = o;
    }
}

// 1 ready, 0 not yet (try again later), -1 failed.
int setup_text_conv(void* fn) {
    void* cls = rd<void*>(fn, L::obj_outer);
    g_conv.cdo = cls ? rd<void*>(cls, 0x110) : nullptr;  // UClass::ClassDefaultObject
    // The function can exist a moment before its class's default object does (seen once: the
    // mod then gave up on menus for the whole session). That's startup still running: retry.
    if (!g_conv.cdo) {
        static bool logged = false;
        if (!logged) log::info("engine: KismetTextLibrary has no default object yet; waiting");
        logged = true;
        return 0;
    }
    for_each_field(fn, [&](void* f) {
        const std::string& n = fname(rd<uint64_t>(f, L::ffield_name));
        if (n == "InText") g_conv.in_off = rd<int32_t>(f, L::fprop_offset);
        if (n == "ReturnValue") g_conv.ret_off = rd<int32_t>(f, L::fprop_offset);
        return true;
    });
    const int32_t size = rd<int32_t>(fn, L::struct_size);
    if (!g_conv.cdo || g_conv.in_off < 0 || g_conv.ret_off < 0 || size < 0x20 || size > 0x100) {
        log::error("engine: Conv_TextToString has an unexpected shape (cdo {}, in {}, ret {}, size {})",
                   g_conv.cdo != nullptr, g_conv.in_off, g_conv.ret_off, size);
        return -1;
    }
    g_conv.parms.assign(static_cast<size_t>(size), 0);
    g_conv.fn = fn;
    return 1;
}

}  // namespace

// ---- Public API ----

Ref ref(Obj o) { return o ? Ref{rd<int32_t>(o.p, L::obj_index), o.p} : Ref{}; }

Obj resolve(Ref r) {
    if (!r.p) return {};
    uint8_t* it = item_for(r.index);
    if (!it || rd<void*>(it, 0) != r.p) return {};
    if (rd<int32_t>(r.p, L::obj_index) != r.index) return {};
    return Obj{r.p};
}

std::string name(Obj o) { return o ? obj_name(o.p) : std::string(); }
std::string class_name(Obj o) { return o ? obj_name(class_of_raw(o.p)) : std::string(); }
Obj outer(Obj o) { return o ? Obj{rd<void*>(o.p, L::obj_outer)} : Obj{}; }

bool is_a(Obj o, std::string_view cls) {
    if (!o) return false;
    for (const auto& n : class_chain(class_of_raw(o.p))) {
        if (n == cls) return true;
    }
    return false;
}

Obj obj_prop(Obj o, std::string_view prop) {
    const Prop* p = typed_prop(o, prop, {"ObjectProperty"});
    return p ? Obj{rd<void*>(at(o, p), 0)} : Obj{};
}

// TScriptInterface: the object pointer first, then the interface pointer.
Obj interface_prop(Obj o, std::string_view prop) {
    const Prop* p = typed_prop(o, prop, {"InterfaceProperty"});
    return p ? Obj{rd<void*>(at(o, p), 0)} : Obj{};
}

std::optional<std::string> text_prop(Obj o, std::string_view prop) {
    const Prop* p = typed_prop(o, prop, {"TextProperty"});
    if (!p) return std::nullopt;
    return text_to_string(at(o, p));
}

std::optional<int32_t> int_prop(Obj o, std::string_view prop) {
    const Prop* p = typed_prop(o, prop, {"IntProperty"});
    if (!p) return std::nullopt;
    return rd<int32_t>(at(o, p), 0);
}

std::optional<int64_t> int64_prop(Obj o, std::string_view prop) {
    const Prop* p = typed_prop(o, prop, {"Int64Property"});
    if (!p) return std::nullopt;
    return rd<int64_t>(at(o, p), 0);
}

// A whole number read as a decimal gives nothing, and the caller's default hides it (the paint cage
// counted as open, 2026-12-19): said once in the log.
void warn_whole_number(Obj o, std::string_view prop) {
    if (!typed_prop(o, prop, {"IntProperty"})) return;
    static std::set<std::string> said;
    if (said.insert(std::string(prop)).second) log::warn("engine: {}.{} is a whole number: read it with int_prop", class_name(o), prop);
}

std::optional<double> number_prop(Obj o, std::string_view prop) {
    const Prop* p = typed_prop(o, prop, {"DoubleProperty", "FloatProperty"});
    if (!p) {
        warn_whole_number(o, prop);
        return std::nullopt;
    }
    if (p->type == "FloatProperty") return static_cast<double>(rd<float>(at(o, p), 0));
    return rd<double>(at(o, p), 0);
}

std::optional<bool> bool_prop(Obj o, std::string_view prop) {
    const Prop* p = typed_prop(o, prop, {"BoolProperty"});
    if (!p) return std::nullopt;
    const auto byte_off = rd<uint8_t>(p->field, L::fbool_byte_offset);
    const auto mask = rd<uint8_t>(p->field, L::fbool_field_mask);
    return (rd<uint8_t>(at(o, p), byte_off) & mask) != 0;
}

bool set_number_prop(Obj o, std::string_view prop, double v) {
    const Prop* p = typed_prop(o, prop, {"DoubleProperty", "FloatProperty"});
    if (!p) return false;
    char* where = const_cast<char*>(at(o, p));
    if (p->type == "FloatProperty") *reinterpret_cast<float*>(where) = static_cast<float>(v);
    else *reinterpret_cast<double*>(where) = v;
    return true;
}

bool set_bool_prop(Obj o, std::string_view prop, bool v) {
    const Prop* p = typed_prop(o, prop, {"BoolProperty"});
    if (!p) return false;
    auto* byte = reinterpret_cast<uint8_t*>(const_cast<char*>(at(o, p))) + rd<uint8_t>(p->field, L::fbool_byte_offset);
    const auto mask = rd<uint8_t>(p->field, L::fbool_field_mask);
    *byte = v ? static_cast<uint8_t>(*byte | mask) : static_cast<uint8_t>(*byte & ~mask);
    return true;
}

std::string soft_path_prop(Obj o, std::string_view prop) {
    const Prop* p = typed_prop(o, prop, {"SoftObjectProperty"});
    if (!p || p->element_size != 0x28) return {};
    // TSoftObjectPtr (Basic.hpp in the SDK): a weak pointer (8), then FSoftObjectPath: the asset's
    // package and name (16), then SubPathString.
    const auto& s = *reinterpret_cast<const FString*>(at(o, p) + 0x18);
    const int len = fstring_len(s);
    std::string out;
    for (int i = 0; i < len; ++i) out += s.data[i] < 0x80 ? static_cast<char>(s.data[i]) : '?';
    return out;
}

std::optional<uint8_t> byte_prop(Obj o, std::string_view prop) {
    const Prop* p = typed_prop(o, prop, {"ByteProperty", "EnumProperty"});
    if (!p || p->element_size != 1) return std::nullopt;
    return rd<uint8_t>(at(o, p), 0);
}

namespace {
template <class Fn>
void for_each_array_element(Obj o, std::string_view prop, std::string_view inner_type, Fn&& fn) {
    const Prop* p = typed_prop(o, prop, {"ArrayProperty"});
    if (!p) return;
    void* inner = rd<void*>(p->field, L::farray_inner);
    if (!inner) return;
    const Prop in = describe(inner);
    if (in.type != inner_type || in.element_size <= 0) return;
    const auto arr = rd<TArray<uint8_t>>(at(o, p), 0);
    if (!arr.data || arr.num <= 0 || arr.num > 4096) return;
    for (int32_t i = 0; i < arr.num; ++i) fn(arr.data + static_cast<size_t>(i) * in.element_size);
}
}  // namespace

std::vector<Obj> obj_array_prop(Obj o, std::string_view prop) {
    std::vector<Obj> out;
    for_each_array_element(o, prop, "ObjectProperty", [&](const uint8_t* e) { out.push_back(Obj{rd<void*>(e, 0)}); });
    return out;
}

std::vector<uint8_t> byte_array_prop(Obj o, std::string_view prop) {
    std::vector<uint8_t> out;
    for_each_array_element(o, prop, "ByteProperty", [&](const uint8_t* e) { out.push_back(*e); });
    return out;
}

std::vector<bool> bool_array_prop(Obj o, std::string_view prop) {
    std::vector<bool> out;
    for_each_array_element(o, prop, "BoolProperty", [&](const uint8_t* e) { out.push_back(*e != 0); });
    return out;
}

std::vector<std::string> text_array_prop(Obj o, std::string_view prop) {
    std::vector<std::string> out;
    for_each_array_element(o, prop, "TextProperty", [&](const uint8_t* e) { out.push_back(text_to_string(e)); });
    return out;
}

std::vector<std::string> name_array_prop(Obj o, std::string_view prop) {
    std::vector<std::string> out;
    for_each_array_element(o, prop, "NameProperty", [&](const uint8_t* e) { out.push_back(fname(rd<uint64_t>(e, 0))); });
    return out;
}

namespace {
std::unordered_map<void*, ByClass<std::unordered_map<std::string, void*>>> g_functions;

void* find_function(void* cls, std::string_view name) {
    auto& per_class = by_class(g_functions, cls);
    std::string key(name);
    if (auto it = per_class.find(key); it != per_class.end()) return it->second;
    void* found = nullptr;
    for (void* s = cls; s && !found; s = rd<void*>(s, L::struct_super)) {
        for (void* f = rd<void*>(s, L::struct_children); f; f = rd<void*>(f, L::field_next)) {
            if (obj_name(f) == name) {
                found = f;
                break;
            }
        }
    }
    per_class.emplace(std::move(key), found);
    return found;
}

constexpr uint64_t kCpfParm = 0x80;
constexpr uint64_t kCpfOutParm = 0x100;
constexpr uint64_t kCpfReturnParm = 0x400;
constexpr uint64_t kCpfReferenceParm = 0x8000000;  // an input passed by reference (const FText&)
constexpr size_t kPropFlags = 0x38;  // FProperty::PropertyFlags

// True if the function takes any input (a parameter that isn't an output or the return value).
// Blueprint functions also list their local variables as properties; those aren't parameters.
bool has_inputs(void* fn) {
    for (void* f = rd<void*>(fn, L::struct_child_props); f; f = rd<void*>(f, L::ffield_next)) {
        const auto flags = rd<uint64_t>(f, kPropFlags);
        if ((flags & kCpfParm) && !(flags & (kCpfOutParm | kCpfReturnParm))) return true;
    }
    return false;
}
}  // namespace

// The helpers below call functions whose parameters are all outputs, through Call.
namespace {
std::optional<Call> output_only_call(Obj o, std::string_view fn) {
    Call c(o, fn);
    if (!c || c.takes_inputs() || !c.invoke()) return std::nullopt;
    return c;
}
}  // namespace

bool call(Obj o, std::string_view fn) { return output_only_call(o, fn).has_value(); }

Obj call_obj(Obj o, std::string_view fn) {
    auto c = output_only_call(o, fn);
    return c ? c->obj() : Obj{};
}

std::optional<double> call_number(Obj o, std::string_view fn, std::string_view out_param) {
    auto c = output_only_call(o, fn);
    return c ? c->number(out_param) : std::nullopt;
}

namespace {
template <class Fn>
void for_each_object_of_class(std::string_view cls, Fn&& fn) {
    const Obj c = find_class(cls);
    if (!c) return;
    const int32_t n = g_objects->num_elements;
    for (int32_t i = 0; i < n; ++i) {
        uint8_t* it = item_for(i);
        void* o = it ? rd<void*>(it, 0) : nullptr;
        if (!o) continue;
        if (class_of_raw(o) != c.p) continue;
        if (obj_name(o).starts_with("Default__")) continue;
        if (!fn(Obj{o})) return;
    }
}
}  // namespace

Obj find_object_of_class(std::string_view cls) {
    Obj found;
    for_each_object_of_class(cls, [&](Obj o) {
        found = o;
        return false;
    });
    return found;
}

std::vector<Obj> find_objects_of_class(std::string_view cls) {
    std::vector<Obj> out;
    for_each_object_of_class(cls, [&](Obj o) {
        out.push_back(o);
        return true;
    });
    return out;
}

std::optional<std::string> name_prop(Obj o, std::string_view prop) {
    const Prop* p = typed_prop(o, prop, {"NameProperty"});
    if (!p) return std::nullopt;
    return fname(rd<uint64_t>(at(o, p), 0));
}

namespace {
constexpr size_t kStructPropStruct = 0x70;  // FStructProperty::Struct

const Prop* struct_member(StructRef s, std::string_view field, std::string_view type) {
    if (!s) return nullptr;
    const Prop* p = find_prop(s.type, field);
    if (!p) {
        // Blueprint (user-defined) structs suffix each field: "EnhancedInputAction_2_8E70...".
        std::string full;
        for_each_field(s.type, [&](void* f) {
            const std::string& n = fname(rd<uint64_t>(f, L::ffield_name));
            if (n.size() > field.size() && n.starts_with(field) && n[field.size()] == '_') {
                full = n;
                return false;
            }
            return true;
        });
        if (!full.empty()) p = find_prop(s.type, full);
    }
    return p && p->type == type ? p : nullptr;
}
}  // namespace

std::vector<StructRef> struct_array_prop(Obj o, std::string_view prop) {
    std::vector<StructRef> out;
    const Prop* p = typed_prop(o, prop, {"ArrayProperty"});
    if (!p) return out;
    void* inner = rd<void*>(p->field, L::farray_inner);
    if (!inner) return out;
    const Prop in = describe(inner);
    if (in.type != "StructProperty" || in.element_size <= 0) return out;
    void* type = rd<void*>(inner, kStructPropStruct);
    const auto arr = rd<TArray<uint8_t>>(at(o, p), 0);
    if (!arr.data || arr.num <= 0 || arr.num > 8192) return out;
    for (int32_t i = 0; i < arr.num; ++i) out.push_back({arr.data + static_cast<size_t>(i) * in.element_size, type});
    return out;
}

StructRef struct_prop(Obj o, std::string_view prop) {
    const Prop* p = typed_prop(o, prop, {"StructProperty"});
    if (!p) return {};
    return {at(o, p), rd<void*>(p->field, kStructPropStruct)};
}

std::optional<double> number_field(StructRef s, std::string_view field) {
    if (const Prop* p = struct_member(s, field, "DoubleProperty")) return rd<double>(static_cast<const char*>(s.data) + p->offset, 0);
    if (const Prop* p = struct_member(s, field, "FloatProperty"))
        return static_cast<double>(rd<float>(static_cast<const char*>(s.data) + p->offset, 0));
    return std::nullopt;
}

std::optional<int32_t> int_field(StructRef s, std::string_view field) {
    const Prop* p = struct_member(s, field, "IntProperty");
    if (!p) return std::nullopt;
    return rd<int32_t>(static_cast<const char*>(s.data) + p->offset, 0);
}

bool set_number_field(StructRef s, std::string_view field, double v) {
    char* base = static_cast<char*>(const_cast<void*>(s.data));
    if (const Prop* p = struct_member(s, field, "DoubleProperty")) {
        *reinterpret_cast<double*>(base + p->offset) = v;
        return true;
    }
    if (const Prop* p = struct_member(s, field, "FloatProperty")) {
        *reinterpret_cast<float*>(base + p->offset) = static_cast<float>(v);
        return true;
    }
    return false;
}

StructRef struct_field(StructRef s, std::string_view field) {
    const Prop* p = struct_member(s, field, "StructProperty");
    if (!p) return {};
    return {static_cast<const char*>(s.data) + p->offset, rd<void*>(p->field, kStructPropStruct)};
}

Obj obj_field(StructRef s, std::string_view field) {
    const Prop* p = struct_member(s, field, "ObjectProperty");
    return p ? Obj{rd<void*>(static_cast<const char*>(s.data) + p->offset, 0)} : Obj{};
}

std::vector<Obj> obj_array_field(StructRef s, std::string_view field) {
    std::vector<Obj> out;
    const Prop* p = struct_member(s, field, "ArrayProperty");
    if (!p) return out;
    void* inner = rd<void*>(p->field, L::farray_inner);
    if (!inner || describe(inner).type != "ObjectProperty") return out;
    const auto arr = rd<TArray<void*>>(static_cast<const char*>(s.data) + p->offset, 0);
    if (!arr.data || arr.num <= 0 || arr.num > 4096) return out;
    for (int32_t i = 0; i < arr.num; ++i) out.push_back(Obj{arr.data[i]});
    return out;
}

std::optional<std::string> name_field(StructRef s, std::string_view field) {
    const Prop* p = struct_member(s, field, "NameProperty");
    if (!p) return std::nullopt;
    return fname(rd<uint64_t>(static_cast<const char*>(s.data) + p->offset, 0));
}

std::optional<std::string> text_field(StructRef s, std::string_view field) {
    const Prop* p = struct_member(s, field, "TextProperty");
    if (!p) return std::nullopt;
    const char* at = static_cast<const char*>(s.data) + p->offset;
    if (!rd<void*>(at, 0)) return std::nullopt;  // no text data
    return text_to_string(at);
}

namespace {
// TMap / TSet memory (UnrealContainers.hpp in the Dumper-7 SDK; 0x50 bytes): the elements'
// TSparseArray (TArray at 0: data, num, max), its allocation bits (FBitArray at 0x10: 4 inline
// dwords, then the secondary pointer at 0x20, NumBits at 0x28), then the free list and the hash.
// Each element is the key/value pair followed by HashNextId and HashIndex (two int32).
constexpr size_t kMapNumBits = 0x28, kMapBitsSecondary = 0x20, kMapBitsInline = 0x10;
// FMapProperty: KeyProp and ValueProp right after FProperty's 0x70 bytes (FStructProperty::Struct
// is at 0x70 too), then its FScriptMapLayout: ValueOffset, then the set layout's HashNextIdOffset,
// HashIndexOffset and Size. 0x78/0x80 was wrong: it read the layout's {8, 24} as a pointer and
// faulted (2026-12-17). For TMap<int32, FDataTableRowHandle> the layout read {8, 24, 28, 32}.
constexpr size_t kMapKeyProp = 0x70, kMapValueProp = 0x78, kMapValueOffset = 0x80, kMapElementSize = 0x8C;
// FSetProperty: ElementProp, then its FScriptSetLayout: HashNextIdOffset, HashIndexOffset, Size.
constexpr size_t kSetElementProp = 0x70, kSetElementSize = 0x80;
constexpr size_t kDataTableRowStruct = 0x28, kDataTableRowMap = 0x30;  // UDataTable (Engine_classes.hpp)

template <class Fn>
void for_each_map_slot(const void* map, size_t stride, Fn&& fn) {
    const auto* data = rd<const uint8_t*>(map, 0);
    const int32_t num = rd<int32_t>(map, 8);
    const int32_t bits = rd<int32_t>(map, kMapNumBits);
    if (!data || num <= 0 || num > 200000 || bits < num) return;
    const auto* secondary = rd<const uint32_t*>(map, kMapBitsSecondary);
    const auto* flags = secondary ? secondary : reinterpret_cast<const uint32_t*>(static_cast<const char*>(map) + kMapBitsInline);
    for (int32_t i = 0; i < num; ++i) {
        if (flags[i / 32] & (1u << (i % 32))) {
            if (!fn(data + static_cast<size_t>(i) * stride)) return;
        }
    }
}

}  // namespace

std::vector<StructRef> struct_map_values(StructRef s, std::string_view field) {
    std::vector<StructRef> out;
    const Prop* p = struct_member(s, field, "MapProperty");
    if (!p) return out;
    void* key = rd<void*>(p->field, kMapKeyProp);
    void* value = rd<void*>(p->field, kMapValueProp);
    if (!key || !value) return out;
    const Prop k = describe(key), v = describe(value);
    if (v.type != "StructProperty" || k.element_size <= 0 || v.element_size <= 0) return out;
    // The element layout, from the property's own map layout; checked against the sizes so a wrong
    // read gives nothing rather than a fault.
    const auto value_off = static_cast<size_t>(rd<int32_t>(p->field, kMapValueOffset));
    const auto stride = static_cast<size_t>(rd<int32_t>(p->field, kMapElementSize));
    if (value_off < static_cast<size_t>(k.element_size) || stride < value_off + v.element_size + 8 || stride > 1024 || stride % 4) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            log::warn("engine: map layout looks wrong (value at {}, element {}, key {} bytes, value {}); not read", value_off, stride,
                      k.element_size, v.element_size);
        }
        return out;
    }
    void* type = rd<void*>(value, kStructPropStruct);
    for_each_map_slot(static_cast<const char*>(s.data) + p->offset, stride, [&](const uint8_t* e) {
        out.push_back({e + value_off, type});
        return true;
    });
    return out;
}

std::vector<std::pair<StructRef, Obj>> struct_object_map_prop(Obj o, std::string_view prop) {
    std::vector<std::pair<StructRef, Obj>> out;
    const Prop* p = typed_prop(o, prop, {"MapProperty"});
    if (!p) return out;
    void* key = rd<void*>(p->field, kMapKeyProp);
    void* value = rd<void*>(p->field, kMapValueProp);
    if (!key || !value) return out;
    const Prop k = describe(key), v = describe(value);
    if (k.type != "StructProperty" || v.type != "ObjectProperty" || k.element_size <= 0) return out;
    // Checked against the sizes, as in struct_map_values.
    const auto value_off = static_cast<size_t>(rd<int32_t>(p->field, kMapValueOffset));
    const auto stride = static_cast<size_t>(rd<int32_t>(p->field, kMapElementSize));
    if (value_off < static_cast<size_t>(k.element_size) || stride < value_off + sizeof(void*) + 8 || stride > 1024 || stride % 4) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            log::warn("engine: {} map layout looks wrong (value at {}, element {}, key {} bytes); not read", prop, value_off, stride, k.element_size);
        }
        return out;
    }
    void* type = rd<void*>(key, kStructPropStruct);
    for_each_map_slot(at(o, p), stride, [&](const uint8_t* e) {
        out.emplace_back(StructRef{e, type}, Obj{rd<void*>(e, value_off)});
        return true;
    });
    return out;
}

StructRef data_table_row(StructRef handle) {
    const Prop* row = struct_member(handle, "RowName", "NameProperty");
    Obj table = obj_field(handle, "DataTable");
    if (!row || !table) return {};
    const auto wanted = rd<uint64_t>(static_cast<const char*>(handle.data) + row->offset, 0);
    void* row_struct = rd<void*>(table.p, kDataTableRowStruct);
    if (!row_struct) return {};
    // RowMap is a TMap<FName, uint8*>: pairs of 16 bytes, elements of 24.
    StructRef found;
    for_each_map_slot(static_cast<const char*>(table.p) + kDataTableRowMap, 24, [&](const uint8_t* e) {
        if (rd<uint64_t>(e, 0) != wanted) return true;
        found = {rd<const void*>(e, 8), row_struct};
        return false;
    });
    return found.data ? found : StructRef{};
}

std::vector<StructRef> data_table_rows(Obj table) {
    std::vector<StructRef> out;
    void* row_struct = table ? rd<void*>(table.p, kDataTableRowStruct) : nullptr;
    if (!row_struct || !is_a(table, "DataTable")) return out;
    for_each_map_slot(static_cast<const char*>(table.p) + kDataTableRowMap, 24, [&](const uint8_t* e) {
        if (const void* row = rd<const void*>(e, 8)) out.push_back({row, row_struct});
        return true;
    });
    return out;
}

namespace {
// Where a map's values start in an element and how far apart elements are, checked against the key's and
// value's sizes as in struct_map_values; nothing if they don't fit.
struct MapLayout {
    Prop key, value;
    void *key_prop = nullptr, *value_prop = nullptr;
    size_t value_off = 0, stride = 0;
};
std::optional<MapLayout> map_layout(const Prop& p, std::string_view what) {
    MapLayout m;
    m.key_prop = rd<void*>(p.field, kMapKeyProp);
    m.value_prop = rd<void*>(p.field, kMapValueProp);
    if (!m.key_prop || !m.value_prop) return std::nullopt;
    m.key = describe(m.key_prop);
    m.value = describe(m.value_prop);
    m.value_off = static_cast<size_t>(rd<int32_t>(p.field, kMapValueOffset));
    m.stride = static_cast<size_t>(rd<int32_t>(p.field, kMapElementSize));
    if (m.key.element_size > 0 && m.value.element_size > 0 && m.value_off >= static_cast<size_t>(m.key.element_size) &&
        m.stride >= m.value_off + static_cast<size_t>(m.value.element_size) + 8 && m.stride <= 1024 && m.stride % 4 == 0) {
        return m;
    }
    static bool logged = false;
    if (!logged) {
        logged = true;
        log::warn("engine: {} map layout looks wrong (value at {}, element {}, key {} bytes, value {}); not read", what, m.value_off, m.stride,
                  m.key.element_size, m.value.element_size);
    }
    return std::nullopt;
}
}  // namespace

std::vector<std::pair<std::string, std::string>> tag_text_map_field(StructRef s, std::string_view field) {
    std::vector<std::pair<std::string, std::string>> out;
    const Prop* p = struct_member(s, field, "MapProperty");
    if (!p) return out;
    const auto m = map_layout(*p, field);
    if (!m || m->key.type != "StructProperty" || m->value.type != "TextProperty") return out;
    void* tag = rd<void*>(m->key_prop, kStructPropStruct);
    for_each_map_slot(static_cast<const char*>(s.data) + p->offset, m->stride, [&](const uint8_t* e) {
        const uint8_t* text = e + m->value_off;
        if (rd<void*>(text, 0)) out.emplace_back(name_field({e, tag}, "TagName").value_or(""), text_to_string(text));
        return true;
    });
    return out;
}

Obj int_object_map_find(Obj o, std::string_view prop, int32_t key) {
    const Prop* p = typed_prop(o, prop, {"MapProperty"});
    if (!p) return {};
    const auto m = map_layout(*p, prop);
    if (!m || m->key.type != "IntProperty" || m->value.type != "ObjectProperty") return {};
    Obj found;
    for_each_map_slot(at(o, p), m->stride, [&](const uint8_t* e) {
        if (rd<int32_t>(e, 0) != key) return true;
        found = Obj{rd<void*>(e, m->value_off)};
        return false;
    });
    return found;
}

StructRef name_struct_map_find(Obj o, std::string_view prop, std::string_view key) {
    const Prop* p = typed_prop(o, prop, {"MapProperty"});
    if (!p) return {};
    const auto m = map_layout(*p, prop);
    if (!m || m->key.type != "NameProperty" || m->value.type != "StructProperty") return {};
    void* type = rd<void*>(m->value_prop, kStructPropStruct);
    StructRef found;
    for_each_map_slot(at(o, p), m->stride, [&](const uint8_t* e) {
        if (fname(rd<uint64_t>(e, 0)) != key) return true;
        found = {e + m->value_off, type};
        return false;
    });
    return found;
}

std::optional<bool> name_bool_map_find(Obj o, std::string_view prop, std::string_view key) {
    const Prop* p = typed_prop(o, prop, {"MapProperty"});
    if (!p) return std::nullopt;
    const auto m = map_layout(*p, prop);
    if (!m || m->key.type != "NameProperty" || m->value.type != "BoolProperty") return std::nullopt;
    std::optional<bool> found;
    for_each_map_slot(at(o, p), m->stride, [&](const uint8_t* e) {
        if (fname(rd<uint64_t>(e, 0)) != key) return true;
        found = rd<uint8_t>(e, m->value_off) != 0;
        return false;
    });
    return found;
}

std::vector<StructRef> struct_set_field(StructRef s, std::string_view field) {
    std::vector<StructRef> out;
    const Prop* p = struct_member(s, field, "SetProperty");
    void* inner = p ? rd<void*>(p->field, kSetElementProp) : nullptr;
    if (!inner) return out;
    const Prop in = describe(inner);
    if (in.type != "StructProperty" || in.element_size <= 0) return out;
    // Checked against the element's size, as in struct_map_values.
    const auto stride = static_cast<size_t>(rd<int32_t>(p->field, kSetElementSize));
    if (stride < static_cast<size_t>(in.element_size) + 8 || stride > static_cast<size_t>(in.element_size) + 24 || stride % 4) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            log::warn("engine: {} set layout looks wrong (element {}, value {} bytes); not read", field, stride, in.element_size);
        }
        return out;
    }
    void* type = rd<void*>(inner, kStructPropStruct);
    for_each_map_slot(static_cast<const char*>(s.data) + p->offset, stride, [&](const uint8_t* e) {
        out.push_back({e, type});
        return true;
    });
    return out;
}

std::vector<StructRef> struct_array_field(StructRef s, std::string_view field) {
    std::vector<StructRef> out;
    const Prop* p = struct_member(s, field, "ArrayProperty");
    void* inner = p ? rd<void*>(p->field, L::farray_inner) : nullptr;
    if (!inner) return out;
    const Prop in = describe(inner);
    if (in.type != "StructProperty" || in.element_size <= 0) return out;
    void* type = rd<void*>(inner, kStructPropStruct);
    const auto arr = rd<TArray<uint8_t>>(static_cast<const char*>(s.data) + p->offset, 0);
    if (!arr.data || arr.num <= 0 || arr.num > 8192) return out;
    for (int32_t i = 0; i < arr.num; ++i) out.push_back({arr.data + static_cast<size_t>(i) * in.element_size, type});
    return out;
}

std::optional<bool> bool_field(StructRef s, std::string_view field) {
    const Prop* p = struct_member(s, field, "BoolProperty");
    if (!p) return std::nullopt;
    const auto* at = static_cast<const uint8_t*>(s.data) + p->offset;
    return (at[rd<uint8_t>(p->field, L::fbool_byte_offset)] & rd<uint8_t>(p->field, L::fbool_field_mask)) != 0;
}

namespace {
// A TWeakObjectPtr is the object's index and serial number in the object array.
constexpr size_t kItemSerial = 0x10;  // FUObjectItem::SerialNumber
Obj resolve_weak(const void* p) {
    const auto index = rd<int32_t>(p, 0), serial = rd<int32_t>(p, 4);
    if (index <= 0 && serial == 0) return {};
    uint8_t* it = item_for(index);
    if (!it || serial == 0 || rd<int32_t>(it, kItemSerial) != serial) return {};
    return Obj{rd<void*>(it, 0)};
}
}  // namespace

Obj weak_obj_field(StructRef s, std::string_view field) {
    const Prop* p = struct_member(s, field, "WeakObjectProperty");
    return p ? resolve_weak(static_cast<const char*>(s.data) + p->offset) : Obj{};
}

Obj class_prop(Obj o, std::string_view prop) {
    const Prop* p = typed_prop(o, prop, {"ClassProperty"});
    return p ? Obj{rd<void*>(at(o, p), 0)} : Obj{};
}

// The engine keeps what a function's script mentions in a list, for its garbage collector. Everything read there is
// checked: copied so that a bad address fails instead of crashing, and taken only if the object array has it.
std::vector<Obj> script_objects(Obj cls, std::string_view of) {
    std::vector<Obj> out;
    if (!cls) return out;
    const auto copy = [](const void* from, void* to, size_t n) {
        SIZE_T got = 0;
        return ReadProcessMemory(GetCurrentProcess(), from, to, n, &got) && got == n;
    };
    for (void* f = rd<void*>(cls.p, L::struct_children); f; f = rd<void*>(f, L::field_next)) {
        TArray<void*> refs{};
        if (!copy(static_cast<const char*>(f) + L::struct_script_refs, &refs, sizeof refs)) continue;
        if (!refs.data || refs.num <= 0 || refs.num > refs.max || refs.max > 4096) continue;
        std::vector<void*> list(static_cast<size_t>(refs.num));
        if (!copy(refs.data, list.data(), list.size() * sizeof(void*))) continue;
        for (void* p : list) {
            int32_t index = 0;
            if (!p || !copy(static_cast<const char*>(p) + L::obj_index, &index, sizeof index) || index < 0) continue;
            const Obj o = resolve(Ref{index, p});
            if (o && is_a(o, of) && std::none_of(out.begin(), out.end(), [&](Obj x) { return x.p == o.p; })) out.push_back(o);
        }
    }
    return out;
}

std::optional<std::string> prop_name_pointing_at(Obj owner, Obj target) {
    if (!owner || !target) return std::nullopt;
    std::optional<std::string> found;
    for_each_field(class_of_raw(owner.p), [&](void* f) {
        const Prop p = describe(f);
        if (p.type == "ObjectProperty" && rd<void*>(static_cast<const char*>(owner.p) + p.offset, 0) == target.p) {
            found = fname(rd<uint64_t>(f, L::ffield_name));
            return false;
        }
        return true;
    });
    return found;
}

// ---- World, classes, calls with arguments ----

Obj world() { return g_base && g_gworld ? Obj{*reinterpret_cast<void**>(g_base + g_gworld)} : Obj{}; }

Obj class_of(Obj o) { return o ? Obj{class_of_raw(o.p)} : Obj{}; }

void for_each_object(bool (*fn)(Obj o, void* ctx), void* ctx) {
    const int32_t n = g_objects->num_elements;
    for (int32_t i = 0; i < n; ++i) {
        uint8_t* it = item_for(i);
        void* o = it ? rd<void*>(it, 0) : nullptr;
        if (o && !fn(Obj{o}, ctx)) return;
    }
}

namespace {
// Kept by index and address, and resolved on each use: a level's Blueprint classes can unload
// with it and be freed, and a raw pointer kept forever would then point at freed memory.
core::ClassIndex<Ref> g_classes;
core::ClassWalk g_class_walk;
ULONGLONG g_walked_at = 0;  // the background walk's last turn

// What a class's own class is: Class, or one of the two kinds of Blueprint class. All three are native and
// never freed, so telling a class from any other object is comparing one pointer.
struct Metas {
    void* cls = nullptr;
    void* blueprint = nullptr;
    void* widget = nullptr;
    bool has(const void* c) const { return c && (c == cls || c == blueprint || c == widget); }
    bool all() const { return cls && blueprint && widget; }
} g_metas;

bool still_class(const Ref& r, uint64_t key) {
    const Obj o = resolve(r);
    return o && rd<uint64_t>(o.p, L::obj_name) == key && g_metas.has(class_of_raw(o.p));
}

void index_classes(int32_t first, int32_t end) {
    for (int32_t i = first; i < end; ++i) {
        uint8_t* it = item_for(i);
        void* o = it ? rd<void*>(it, 0) : nullptr;
        if (!o || !g_metas.has(class_of_raw(o))) continue;
        const auto key = rd<uint64_t>(o, L::obj_name);
        g_classes.add(key, ref(Obj{o}), [&] { return obj_name(o); }, [&](const Ref& r) { return still_class(r, key); });
        if (!g_metas.all() && class_of_raw(o) == g_metas.cls) {
            if (obj_name(o) == "BlueprintGeneratedClass") g_metas.blueprint = o;
            if (obj_name(o) == "WidgetBlueprintGeneratedClass") g_metas.widget = o;
        }
    }
}

double ms_since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}

// All of it at once.
void index_all(std::string_view why) {
    const auto t0 = std::chrono::steady_clock::now();
    if (!g_metas.cls && g_conv.fn) g_metas.cls = class_of_raw(rd<void*>(g_conv.fn, L::obj_outer));  // KismetTextLibrary's
    const bool all = g_metas.all();
    index_classes(0, g_objects->num_elements);
    if (!all) index_classes(0, g_objects->num_elements);  // Blueprint classes met before their own class was
    g_classes.walked(GetTickCount64());
    log::write("engine", std::format("looked for class {}: {} classes among {} objects, {:.1f} ms", why, g_classes.size(), g_objects->num_elements, ms_since(t0)));
}
}  // namespace

// Notices classes the game loads later: a stretch of the object array at a time, up to 1 ms in 10.
void classes_frame() {
    if (!g_metas.cls || !g_class_walk.turn(GetTickCount64())) return;
    g_walked_at = GetTickCount64();
    static double spent = 0, worst = 0;
    static int turns = 0;
    const auto t0 = std::chrono::steady_clock::now();
    bool last = false;
    while (!last && ms_since(t0) < 0.9) {
        const auto s = g_class_walk.next(g_objects->num_elements, GetTickCount64());
        index_classes(s.first, s.end);
        last = s.last;
    }
    spent += ms_since(t0);
    ++turns;
    if (!last) return;
    if (spent > worst * 1.5) {
        worst = spent;
        log::write("engine", std::format("the background look for new classes: {:.1f} ms in {} turns, {} classes among {} objects", spent, turns, g_classes.size(), g_objects->num_elements));
    }
    spent = 0;
    turns = 0;
}

// Not only this tick: the mapping may take its turn on the one after.
bool classes_walking() { return GetTickCount64() - g_walked_at < 2 * core::ClassWalk::kEveryMs; }

Obj find_class(std::string_view name) {
    const auto known = [&]() -> Obj {
        const auto r = g_classes.find(name);
        if (!r) return {};
        // Still the same object in the same slot, and still that class (a new object can be made
        // at a freed one's address).
        const Obj c = resolve(*r);
        return c && g_metas.has(class_of_raw(c.p)) && obj_name(c.p) == name ? c : Obj{};
    };
    if (const Obj c = known()) {
        g_classes.gone(name);  // should it unload, it's looked for at once
        return c;
    }
    if (!g_classes.walk_for(name, GetTickCount64())) return {};
    index_all(name);
    return known();
}

std::optional<Vec3> vector_field(StructRef s) {
    auto x = number_field(s, "X"), y = number_field(s, "Y"), z = number_field(s, "Z");
    if (!x || !y || !z) return std::nullopt;
    return Vec3{*x, *y, *z};
}

std::vector<std::pair<std::string, std::string>> text_props(Obj o) {
    std::vector<std::pair<std::string, std::string>> out;
    if (!o) return out;
    for_each_field(class_of_raw(o.p), [&](void* f) {
        const Prop p = describe(f);
        if (p.type == "TextProperty") {
            out.emplace_back(fname(rd<uint64_t>(f, L::ffield_name)), text_to_string(at(o, &p)));
        }
        return true;
    });
    return out;
}

namespace {
constexpr size_t kStructPropStructOff = 0x70;  // FStructProperty::Struct

std::string struct_name_of(void* field) {
    void* st = rd<void*>(field, kStructPropStructOff);
    return st ? obj_name(st) : std::string();
}

bool supported_param(void* field) {
    const Prop p = describe(field);
    if (p.type == "ObjectProperty" || p.type == "ClassProperty" || p.type == "DoubleProperty" ||
        p.type == "FloatProperty" || p.type == "IntProperty" || p.type == "BoolProperty" || p.type == "ByteProperty") {
        return true;
    }
    if (p.type == "EnumProperty") return p.element_size <= 8;
    // All zero is a valid empty array, the name None, and a valid value of these structs.
    if (p.type == "ArrayProperty" || p.type == "NameProperty") return true;
    // An all-zero FText isn't a valid input, but the function can assign an output to it: only as
    // a pure output. Its text data is never released (a small leak per call; call it rarely).
    if (p.type == "TextProperty") {
        const auto flags = rd<uint64_t>(field, kPropFlags);
        return (flags & kCpfOutParm) && !(flags & kCpfReferenceParm);
    }
    if (p.type == "StructProperty") {
        const std::string n = struct_name_of(field);
        return n == "Vector" || n == "Vector2D" || n == "GameplayTag" || n == "Rotator" || n == "LinearColor" || n == "HitResult" || n == "QualifiedFrameTime" ||
               n == "InputActionValue" || n == "TimerHandle";
    }
    return false;
}
}  // namespace

Call::Call(Obj target, std::string_view function_name) : target_(target) {
    if (target) fn_ = find_function(class_of_raw(target.p), function_name);
    prepare();
}

Call Call::on_interface(Obj target, std::string_view interface_name, std::string_view function_name) {
    Call c;
    Obj cls = target ? find_class(interface_name) : Obj{};
    if (cls) {
        c.target_ = target;
        c.fn_ = find_function(cls.p, function_name);  // the engine turns the target into its interface as it calls (UFunction::Invoke)
    }
    c.prepare();
    return c;
}

bool Call::takes_inputs() const { return fn_ && has_inputs(fn_); }

Call Call::on_class(std::string_view class_name, std::string_view function_name) {
    Call c;
    Obj cls = find_class(class_name);
    if (cls) {
        c.target_ = Obj{rd<void*>(cls.p, 0x110)};  // UClass::ClassDefaultObject
        if (c.target_) c.fn_ = find_function(cls.p, function_name);
    }
    c.prepare();
    return c;
}

void Call::prepare() {
    if (!fn_) return;
    const int32_t size = rd<int32_t>(fn_, L::struct_size);
    bool ok = size >= 0 && size <= 0x10000;  // includes a Blueprint function's locals
    for (void* f = rd<void*>(fn_, L::struct_child_props); ok && f; f = rd<void*>(f, L::ffield_next)) {
        if (!(rd<uint64_t>(f, kPropFlags) & kCpfParm)) continue;  // a Blueprint local variable: the engine sets it up
        if (!supported_param(f)) {
            log::warn("engine: {} has a parameter Call can't pass ({} {})", obj_name(fn_),
                      describe(f).type, fname(rd<uint64_t>(f, L::ffield_name)));
            ok = false;
        }
    }
    if (!ok) {
        fn_ = nullptr;
        return;
    }
    parms_.assign(static_cast<size_t>(size) + 16, 0);
}

void* Call::param(std::string_view name, std::initializer_list<std::string_view> types, void** field) const {
    if (!fn_) return nullptr;
    const Prop* p = find_prop(fn_, name);
    if (!p) return nullptr;
    bool match = false;
    for (auto t : types) match = match || p->type == t;
    if (!match) return nullptr;
    if (field) *field = p->field;
    return const_cast<uint8_t*>(parms_.data()) + p->offset;
}

Call& Call::obj_arg(std::string_view name, Obj v) {
    if (void* at = param(name, {"ObjectProperty", "ClassProperty"})) std::memcpy(at, &v.p, sizeof v.p);
    else bad_arg_ = true;
    return *this;
}

Call& Call::number_arg(std::string_view name, double v) {
    void* field = nullptr;
    void* at = param(name, {"DoubleProperty", "FloatProperty", "IntProperty", "ByteProperty", "EnumProperty"}, &field);
    if (!at || (describe(field).type == "EnumProperty" && describe(field).element_size != 1)) {
        bad_arg_ = true;
        return *this;
    }
    const std::string& t = describe(field).type;
    if (t == "DoubleProperty") std::memcpy(at, &v, sizeof v);
    else if (t == "FloatProperty") { const auto f = static_cast<float>(v); std::memcpy(at, &f, sizeof f); }
    else if (t == "IntProperty") { const auto i = static_cast<int32_t>(v); std::memcpy(at, &i, sizeof i); }
    else { const auto b = static_cast<uint8_t>(v); std::memcpy(at, &b, sizeof b); }
    return *this;
}

Call& Call::bool_arg(std::string_view name, bool v) {
    void* field = nullptr;
    auto* at = static_cast<uint8_t*>(param(name, {"BoolProperty"}, &field));
    if (!at) {
        bad_arg_ = true;
        return *this;
    }
    const auto off = rd<uint8_t>(field, L::fbool_byte_offset);
    const auto mask = rd<uint8_t>(field, L::fbool_field_mask);
    if (v) at[off] |= mask;
    else at[off] &= static_cast<uint8_t>(~mask);
    return *this;
}

Call& Call::vec_arg(std::string_view name, const Vec3& v) {
    void* field = nullptr;
    void* at = param(name, {"StructProperty"}, &field);
    if (!at || struct_name_of(field) != "Vector") {
        bad_arg_ = true;
        return *this;
    }
    const double d[3] = {v.x, v.y, v.z};
    std::memcpy(at, d, sizeof d);
    return *this;
}

Call& Call::rot_arg(std::string_view name, double pitch, double yaw, double roll) {
    void* field = nullptr;
    void* at = param(name, {"StructProperty"}, &field);
    if (!at || struct_name_of(field) != "Rotator") {
        bad_arg_ = true;
        return *this;
    }
    const double d[3] = {pitch, yaw, roll};  // FRotator's order
    std::memcpy(at, d, sizeof d);
    return *this;
}

Call& Call::name_arg(std::string_view name, Obj named) {
    void* at = param(name, {"NameProperty"});
    if (!at || !named) {
        bad_arg_ = true;
        return *this;
    }
    const auto key = rd<uint64_t>(named.p, L::obj_name);
    std::memcpy(at, &key, sizeof key);
    return *this;
}

Call& Call::name_arg(std::string_view name, StructRef s, std::string_view field) {
    void* at = param(name, {"NameProperty"});
    const Prop* p = struct_member(s, field, "NameProperty");
    if (!at || !p) {
        bad_arg_ = true;
        return *this;
    }
    std::memcpy(at, static_cast<const char*>(s.data) + p->offset, sizeof(uint64_t));
    return *this;
}

Call& Call::name_arg(std::string_view name, const Call& from, std::string_view out) {
    void* at = param(name, {"NameProperty"});
    const void* src = from.param(out, {"NameProperty"});
    if (!at || !src) {
        bad_arg_ = true;
        return *this;
    }
    std::memcpy(at, src, sizeof(uint64_t));
    return *this;
}

Call& Call::struct_arg(std::string_view name, StructRef s) {
    void* field = nullptr;
    void* at = param(name, {"StructProperty"}, &field);
    if (!at || !s || rd<void*>(field, kStructPropStructOff) != s.type) {
        bad_arg_ = true;
        return *this;
    }
    std::memcpy(at, s.data, static_cast<size_t>(describe(field).element_size));
    return *this;
}

Call& Call::array_arg(std::string_view name, const ArrayBuffer& b) {
    void* at = param(name, {"ArrayProperty"});
    if (!at) {
        bad_arg_ = true;
        return *this;
    }
    TArray<uint8_t> arr{static_cast<uint8_t*>(b.data), b.num, b.max};
    std::memcpy(at, &arr, sizeof arr);
    return *this;
}

StructRef Call::struct_out(std::string_view name) const {
    void* field = nullptr;
    const void* at = param(name, {"StructProperty"}, &field);
    if (!at) return {};
    return {at, rd<void*>(field, kStructPropStructOff)};
}

ArrayBuffer Call::array(std::string_view name) const {
    const void* at = param(name, {"ArrayProperty"});
    if (!at) return {};
    const auto arr = rd<TArray<uint8_t>>(at, 0);
    return {arr.data, arr.num, arr.max};
}

std::vector<Obj> Call::obj_array(std::string_view name) const {
    std::vector<Obj> out;
    void* field = nullptr;
    const void* at = param(name, {"ArrayProperty"}, &field);
    if (!at) return out;
    void* inner = rd<void*>(field, L::farray_inner);
    if (!inner || describe(inner).type != "ObjectProperty") return out;
    const auto arr = rd<TArray<void*>>(at, 0);
    if (!arr.data || arr.num <= 0 || arr.num > 100000) return out;
    out.reserve(static_cast<size_t>(arr.num));
    for (int32_t i = 0; i < arr.num; ++i) out.push_back(Obj{arr.data[i]});
    return out;
}

std::vector<StructRef> Call::struct_array(std::string_view name) const {
    std::vector<StructRef> out;
    void* field = nullptr;
    const void* at = param(name, {"ArrayProperty"}, &field);
    if (!at) return out;
    void* inner = rd<void*>(field, L::farray_inner);
    if (!inner) return out;
    const Prop in = describe(inner);
    if (in.type != "StructProperty" || in.element_size <= 0) return out;
    void* type = rd<void*>(inner, kStructPropStructOff);
    const auto arr = rd<TArray<uint8_t>>(at, 0);
    if (!arr.data || arr.num <= 0 || arr.num > 8192) return out;
    for (int32_t i = 0; i < arr.num; ++i) out.push_back({arr.data + static_cast<size_t>(i) * in.element_size, type});
    return out;
}

bool Call::invoke() {
    if (!fn_ || bad_arg_ || !target_) return false;
    g_real_pe(target_.p, fn_, parms_.data());
    return true;
}

Obj Call::obj(std::string_view name) const {
    const void* at = param(name, {"ObjectProperty", "ClassProperty"});
    return at ? Obj{rd<void*>(at, 0)} : Obj{};
}

std::optional<double> Call::number(std::string_view name) const {
    void* field = nullptr;
    const void* at = param(name, {"DoubleProperty", "FloatProperty", "IntProperty", "ByteProperty", "EnumProperty"}, &field);
    if (!at) return std::nullopt;
    const auto& d = describe(field);
    const std::string& t = d.type;
    if (t == "EnumProperty" && d.element_size == 4) return static_cast<double>(rd<int32_t>(at, 0));
    if (t == "DoubleProperty") return rd<double>(at, 0);
    if (t == "FloatProperty") return static_cast<double>(rd<float>(at, 0));
    if (t == "IntProperty") return static_cast<double>(rd<int32_t>(at, 0));
    return static_cast<double>(rd<uint8_t>(at, 0));
}

std::optional<std::string> Call::text(std::string_view name) const {
    const void* at = param(name, {"TextProperty"});
    if (!at || !rd<void*>(at, 0)) return std::nullopt;  // never assigned: no text data
    return text_to_string(at);
}

std::optional<bool> Call::boolean(std::string_view name) const {
    void* field = nullptr;
    const auto* at = static_cast<const uint8_t*>(param(name, {"BoolProperty"}, &field));
    if (!at) return std::nullopt;
    return (at[rd<uint8_t>(field, L::fbool_byte_offset)] & rd<uint8_t>(field, L::fbool_field_mask)) != 0;
}

std::optional<Vec3> Call::vec(std::string_view name) const {
    void* field = nullptr;
    const void* at = param(name, {"StructProperty"}, &field);
    if (!at || struct_name_of(field) != "Vector") return std::nullopt;
    return Vec3{rd<double>(at, 0), rd<double>(at, 8), rd<double>(at, 16)};
}

// ---- The local player ----

Obj player_controller() {
    Obj gi = obj_prop(world(), "OwningGameInstance");
    const auto locals = obj_array_prop(gi, "LocalPlayers");
    return locals.empty() ? Obj{} : obj_prop(locals[0], "PlayerController");
}

Obj player_pawn() {
    Obj pc = player_controller();
    Obj pawn = obj_prop(pc, "AcknowledgedPawn");
    return pawn ? pawn : obj_prop(pc, "Pawn");
}

// ---- Collision queries ----

namespace {
std::optional<Hit> read_hit(const Call& c) {
    const auto ret = c.boolean();
    const StructRef h = c.struct_out("OutHit");
    if (!ret || !h) return std::nullopt;
    Hit hit;
    hit.blocking = bool_field(h, "bBlockingHit").value_or(*ret);
    hit.start_penetrating = bool_field(h, "bStartPenetrating").value_or(false);
    hit.location = vector_field(struct_field(h, "Location")).value_or(Vec3{});
    hit.impact = vector_field(struct_field(h, "ImpactPoint")).value_or(Vec3{});
    hit.normal = vector_field(struct_field(h, "ImpactNormal")).value_or(Vec3{});
    if (Obj comp = weak_obj_field(h, "Component")) {
        hit.component = comp;
        hit.actor = outer(comp);
    }
    return hit;
}

// A line on its way across, moved a tenth of a millimetre aside. Unreal's walk over a landscape's squares
// (FHeightField::GridCast) never ends when a line meets a square's corner exactly, at the edge of one of its
// blocks of six: the game froze for good in Gestral Village (2026-12-25), on a line at 45 degrees between two
// cells of the map. That village's ground has squares of 20 cm; the levels played before it have 50 cm or more,
// where the same lines meet corners too but got through in a replay of the walk. The two amounts differ, so that
// neither diagonal stays on the corners. A line straight down, or a shape tested in place, doesn't walk.
struct Line {
    Vec3 a, b;
};
Line off_corners(const Vec3& a, const Vec3& b) {
    if (a.x == b.x && a.y == b.y) return {a, b};
    constexpr double kX = 0.01373, kY = -0.00719;
    return {{a.x + kX, a.y + kY, a.z}, {b.x + kX, b.y + kY, b.z}};
}
}  // namespace

Tracer::Tracer(Obj pawn) : pawn_(pawn) {
    line_ = Call::on_class("KismetSystemLibrary", "LineTraceSingleByProfile");
    capsule_ = Call::on_class("KismetSystemLibrary", "CapsuleTraceSingleByProfile");
    channel_line_ = Call::on_class("KismetSystemLibrary", "LineTraceSingle");
    pawn_class_ = find_class("Pawn");
    body_ = struct_prop(obj_prop(pawn, "CapsuleComponent"), "BodyInstance");
    if (body_) {
        if (auto n = name_field(body_, "CollisionProfileName"); n && *n != "None" && *n != "Custom" && *n != "NoCollision") {
            use_body_ = true;
            profile_ = *n;
        }
    }
    if (!use_body_) profile_ = "Pawn";
    ok_ = pawn && line_ && capsule_ && (use_body_ || pawn_class_);
}

// The engine reads the array in place during the call (a const reference parameter) and never
// frees it, so a vector the tracer owns serves as the TArray's buffer.
void Tracer::ignore(const std::vector<Obj>& actors) {
    ignored_.clear();
    for (Obj a : actors) {
        if (a) ignored_.push_back(a.p);
    }
}

void Tracer::as_channel(int channel, std::vector<Ref>& through) {
    body_channel_ = channel;
    through_ = &through;
    std::erase_if(through, [](const Ref& r) { return !resolve(r); });
    for (const Ref& r : through) ignored_.push_back(resolve(r).p);
}

bool Tracer::blocks_channel(Obj component) {
    for (const auto& [p, blocks] : asked_) {
        if (p == component.p) return blocks;
    }
    Call c(component, "GetCollisionResponseToChannel");
    // ECR_Block is 2. Unreadable: solid.
    const bool blocks = !c || !c.number_arg("Channel", body_channel_).invoke() || c.number().value_or(2) == 2;
    asked_.emplace_back(component.p, blocks);
    return blocks;
}

// Runs a prepared query, again without each thing met that isn't solid to the body's own channel.
std::optional<Hit> Tracer::past(Call& c) {
    for (int i = 0;; ++i) {
        c.array_arg("ActorsToIgnore", ignored_buf());
        if (!c.invoke()) return std::nullopt;
        auto hit = read_hit(c);
        if (i >= 32 || !hit || !hit->blocking || !hit->actor) return hit;
        if (open_) {
            const auto it = std::find_if(open_asked_.begin(), open_asked_.end(), [&](const auto& a) { return a.first == hit->actor.p; });
            const bool open = it != open_asked_.end() ? it->second : open_asked_.emplace_back(hit->actor.p, open_(hit->actor)).second;
            if (open) {
                ignored_.push_back(hit->actor.p);
                continue;
            }
        }
        if (body_channel_ < 0 || !hit->component || blocks_channel(hit->component)) return hit;
        ignored_.push_back(hit->actor.p);
        through_->push_back(ref(hit->actor));
    }
}

std::optional<Hit> Tracer::line(const Vec3& a, const Vec3& b) {
    if (!ok_) return std::nullopt;
    const Line l = off_corners(a, b);
    line_.obj_arg("WorldContextObject", pawn_).vec_arg("Start", l.a).vec_arg("End", l.b).bool_arg("bIgnoreSelf", true)
        .array_arg("ActorsToIgnore", ignored_buf());
    if (use_body_) line_.name_arg("ProfileName", body_, "CollisionProfileName");
    else line_.name_arg("ProfileName", pawn_class_);
    return past(line_);
}

// ETraceTypeQuery numbers the trace channels in order: Visibility, Camera, then the game's own trace
// channels (DefaultEngine.ini: FluidTrace, LandScape, WorldInteractive, MouseTargeting, IKTrace,
// Climbable, ...). So Climbable is TraceTypeQuery8, value 7. Derived from the engine's mapping
// rule, not yet confirmed in play: the level probe logs what it hits.
constexpr int kTraceClimbable = 7;

std::optional<Hit> Tracer::climbable(const Vec3& a, const Vec3& b) {
    if (!ok_ || !channel_line_) return std::nullopt;
    const Line l = off_corners(a, b);
    channel_line_.obj_arg("WorldContextObject", pawn_).vec_arg("Start", l.a).vec_arg("End", l.b)
        .number_arg("TraceChannel", kTraceClimbable).bool_arg("bIgnoreSelf", true).array_arg("ActorsToIgnore", ignored_buf());
    if (!channel_line_.invoke()) return std::nullopt;
    return read_hit(channel_line_);
}

std::optional<Hit> Tracer::visible(const Vec3& a, const Vec3& b) {
    if (!ok_ || !channel_line_) return std::nullopt;
    const Line l = off_corners(a, b);
    channel_line_.obj_arg("WorldContextObject", pawn_).vec_arg("Start", l.a).vec_arg("End", l.b)
        .number_arg("TraceChannel", 0).bool_arg("bIgnoreSelf", true).array_arg("ActorsToIgnore", ignored_buf());
    if (!channel_line_.invoke()) return std::nullopt;
    return read_hit(channel_line_);
}

// The game's free-aim ray in the world: LineTraceSingle on TraceTypeQuery5 (BP_FreeAim's
// PerformFreeAimRaycast passes 4), the WorldInteractive channel (ECC_GameTraceChannel3 in
// DefaultEngine.ini; trace types are Visibility, Camera, then the game's trace channels in order).
constexpr int kTraceWorldInteractive = 4;

std::optional<Hit> Tracer::aim_ray(const Vec3& a, const Vec3& b) {
    if (!ok_ || !channel_line_) return std::nullopt;
    const Line l = off_corners(a, b);
    channel_line_.obj_arg("WorldContextObject", pawn_).vec_arg("Start", l.a).vec_arg("End", l.b)
        .number_arg("TraceChannel", kTraceWorldInteractive).bool_arg("bIgnoreSelf", true).array_arg("ActorsToIgnore", ignored_buf());
    if (!channel_line_.invoke()) return std::nullopt;
    return read_hit(channel_line_);
}

// The battle shot's ray: AC_jRPG_BattleManager.ComputeFreeAim3rdPersonTargetLocation traces with
// TraceTypeQuery6 (it passes 5), complex shapes, ignoring the party; the projectile then goes there.
constexpr int kTraceMouseTargeting = 5;

std::optional<Hit> Tracer::shot_ray(const Vec3& a, const Vec3& b) {
    if (!ok_ || !channel_line_) return std::nullopt;
    const Line l = off_corners(a, b);
    channel_line_.obj_arg("WorldContextObject", pawn_).vec_arg("Start", l.a).vec_arg("End", l.b)
        .number_arg("TraceChannel", kTraceMouseTargeting).bool_arg("bTraceComplex", true).bool_arg("bIgnoreSelf", true)
        .array_arg("ActorsToIgnore", ignored_buf());
    const bool ran = channel_line_.invoke();
    channel_line_.bool_arg("bTraceComplex", false);  // the other queries share this call
    if (!ran) return std::nullopt;
    return read_hit(channel_line_);
}

std::optional<Hit> Tracer::capsule(const Vec3& a, const Vec3& b, double radius, double half_height) {
    if (!ok_) return std::nullopt;
    const Line l = off_corners(a, b);
    capsule_.obj_arg("WorldContextObject", pawn_).vec_arg("Start", l.a).vec_arg("End", l.b)
        .number_arg("Radius", radius).number_arg("HalfHeight", half_height).bool_arg("bIgnoreSelf", true)
        .array_arg("ActorsToIgnore", ignored_buf());
    if (use_body_) capsule_.name_arg("ProfileName", body_, "CollisionProfileName");
    else capsule_.name_arg("ProfileName", pawn_class_);
    return past(capsule_);
}

namespace {
// One kept buffer per query function, handed back each call (see ArrayBuffer).
ArrayBuffer g_actor_buffer, g_interface_buffer;

std::vector<Obj> actor_query(Obj ctx, std::string_view fn, std::string_view class_param, std::string_view cls_name, ArrayBuffer& buf) {
    Obj cls = find_class(cls_name);
    if (!ctx || !cls) return {};
    Call c = Call::on_class("GameplayStatics", fn);
    c.obj_arg("WorldContextObject", ctx).obj_arg(class_param, cls).array_arg("OutActors", buf);
    if (!c.invoke()) return {};
    buf = c.array("OutActors");
    return c.obj_array("OutActors");
}
}  // namespace

std::vector<Obj> actors_of_class(Obj ctx, std::string_view cls) {
    return actor_query(ctx, "GetAllActorsOfClass", "ActorClass", cls, g_actor_buffer);
}

std::vector<Obj> actors_with_interface(Obj ctx, std::string_view iface) {
    return actor_query(ctx, "GetAllActorsWithInterface", "Interface", iface, g_interface_buffer);
}

Overlap::Overlap(Obj ctx, uint8_t object_type) : call_(Call::on_class("KismetSystemLibrary", "CapsuleOverlapActors")), type_(object_type) {
    call_.obj_arg("WorldContextObject", ctx).obj_arg("ActorClassFilter", find_class("Actor"));
}

std::vector<Obj> Overlap::at(const Vec3& centre, double radius, double half_height) {
    static ArrayBuffer buf;  // handed back each call, as in actor_query
    if (!call_) return {};
    call_.vec_arg("CapsulePos", centre).number_arg("Radius", radius).number_arg("HalfHeight", half_height)
        .array_arg("ObjectTypes", ArrayBuffer{&type_, 1, 1}).array_arg("OutActors", buf);
    if (!call_.invoke()) return {};
    buf = call_.array("OutActors");
    return call_.obj_array("OutActors");
}

std::vector<Obj> parts_in_box(Obj ctx, const Vec3& centre, const Vec3& extent) {
    static ArrayBuffer buf;  // handed back each call, as in actor_query
    static std::array<uint8_t, 32> kinds = [] {
        std::array<uint8_t, 32> k{};
        for (size_t i = 0; i < k.size(); ++i) k[i] = static_cast<uint8_t>(i);
        return k;
    }();
    Call c = Call::on_class("KismetSystemLibrary", "BoxOverlapComponents");
    if (!c) return {};
    c.obj_arg("WorldContextObject", ctx).vec_arg("BoxPos", centre).vec_arg("Extent", extent)
        .array_arg("ObjectTypes", ArrayBuffer{kinds.data(), static_cast<int32_t>(kinds.size()), static_cast<int32_t>(kinds.size())})
        .array_arg("OutComponents", buf);
    if (!c.invoke()) return {};
    buf = c.array("OutComponents");
    return c.obj_array("OutComponents");
}

std::vector<Obj> components_of(Obj actor, std::string_view cls_name) {
    static ArrayBuffer buf;  // handed back each call: the engine's assignment frees the last one
    Obj cls = find_class(cls_name);
    if (!actor || !cls) return {};
    Call c(actor, "K2_GetComponentsByClass");
    c.obj_arg("ComponentClass", cls).array_arg("ReturnValue", buf);
    if (!c.invoke()) return {};
    buf = c.array("ReturnValue");
    return c.obj_array("ReturnValue");
}

std::optional<uint8_t> event_byte(std::string_view param) {
    if (!t_event_call || !t_event_call->parms) return std::nullopt;
    const Prop* p = find_prop(t_event_call->fn, param);
    if (!p || (p->type != "ByteProperty" && p->type != "EnumProperty") || describe(p->field).element_size != 1) return std::nullopt;
    return rd<uint8_t>(t_event_call->parms, p->offset);
}
std::optional<int32_t> event_int(std::string_view param) {
    if (!t_event_call || !t_event_call->parms) return std::nullopt;
    const Prop* p = find_prop(t_event_call->fn, param);
    if (!p || p->type != "IntProperty") return std::nullopt;
    return rd<int32_t>(t_event_call->parms, p->offset);
}
void watch_function(std::string_view function_name, int event_id) { g_watch_names[std::string(function_name)] = event_id; }
void set_event_handler(EventHandler h) { g_event = h; }
void set_tick_handler(TickHandler h, unsigned interval_ms) {
    g_tick = h;
    g_tick_ms = interval_ms;
}
void set_fault_handler(void (*h)()) { g_fault = h; }
void set_stage(const char* what) { t_stage = what; }

bool guarded(const char* feature, void (*body)(void*), void* ctx) {
    FaultInfo f;
    if (seh_call(body, ctx, &f)) return true;
    log::error("engine: {} in {} ({})", describe_fault(f), feature, stage_text());
    log_fault_stack(f);
    return false;
}

InstallResult install(const Addresses& a, uint32_t game_thread) {
    const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    g_base = base;
    g_gworld = a.gworld;
    g_objects = reinterpret_cast<ObjArray*>(base + a.gobjects);
    g_append = reinterpret_cast<AppendStringFn>(base + a.append_string);
    g_pe_target = reinterpret_cast<void*>(base + a.process_event);
    g_game_thread = game_thread;

    if (g_objects->num_elements < 0 || g_objects->num_elements > g_objects->max_elements || !g_objects->chunks) {
        log::error("engine: object array looks wrong ({} of {}); not hooking", g_objects->num_elements,
                   g_objects->max_elements);
        return InstallResult::Failed;
    }

    // Early in startup (splash screen) only CoreUObject's few thousand objects exist; the engine
    // module, which owns KismetTextLibrary, loads later.
    const ULONGLONG t0 = GetTickCount64();
    ScanResult scan;
    FaultInfo f;
    if (!seh_call(scan_objects, &scan, &f)) {
        log::warn("engine: {} while scanning objects; will retry", describe_fault(f));
        return InstallResult::NotReady;
    }
    if (!scan.conv_fn) return InstallResult::NotReady;
    const int conv = setup_text_conv(scan.conv_fn);
    if (conv == 0) return InstallResult::NotReady;
    log::info("engine: found Conv_TextToString after scanning {} objects in {} ms", scan.objects, GetTickCount64() - t0);
    if (conv < 0) return InstallResult::Failed;

    // The input layer may have initialised MinHook first.
    if (const MH_STATUS st = MH_Initialize(); st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) {
        log::error("engine: MinHook failed to initialise");
        return InstallResult::Failed;
    }
    if (MH_CreateHook(g_pe_target, reinterpret_cast<void*>(&detour), reinterpret_cast<void**>(&g_real_pe)) != MH_OK ||
        MH_EnableHook(g_pe_target) != MH_OK) {
        log::error("engine: could not hook ProcessEvent");
        return InstallResult::Failed;
    }
    log::info("engine: ProcessEvent hooked; game thread {}", game_thread);
    return InstallResult::Ok;
}

void uninstall() {
    if (g_pe_target) MH_DisableHook(g_pe_target);
    MH_Uninitialize();
}

}  // namespace e33::engine
