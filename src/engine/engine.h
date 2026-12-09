// The only code that knows Unreal's memory layout. Everything above this layer sees opaque object
// handles and reads properties by name through the engine's own reflection data, so a new game
// build needs only the three addresses in core/game_versions.h, not a regenerated SDK.
//
// Threading: install() runs on the mod thread. Every other call must run on the game thread, which
// means inside the event or tick handlers this layer invokes from its ProcessEvent hook.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace e33::engine {

struct Addresses {
    uint32_t gobjects = 0;
    uint32_t append_string = 0;
    uint32_t process_event = 0;
    uint32_t gworld = 0;  // UWorld* GWorld
};

// A UObject pointer. Valid only during the current handler call: never store one.
struct Obj {
    void* p = nullptr;
    explicit operator bool() const { return p != nullptr; }
    bool operator==(const Obj&) const = default;
};

// A storable reference: resolve() gives the object back if it still exists.
struct Ref {
    int32_t index = -1;
    void* p = nullptr;
    bool operator==(const Ref&) const = default;
};

Ref ref(Obj o);
Obj resolve(Ref r);

// Object identity and type. Class names are as the engine stores them, without the C++ U/A
// prefix: "TextBlock", "WBP_BaseButton_C".
std::string name(Obj o);
std::string class_name(Obj o);
Obj outer(Obj o);
bool is_a(Obj o, std::string_view class_name);

// Reflected properties by name, searched through the class and its superclasses (cached).
// Each returns nullopt/empty when the property is missing or has a different type.
Obj obj_prop(Obj o, std::string_view prop);                           // null if missing or unset
std::optional<std::string> text_prop(Obj o, std::string_view prop);  // FText, as UTF-8
std::optional<int32_t> int_prop(Obj o, std::string_view prop);
std::optional<double> number_prop(Obj o, std::string_view prop);     // double or float
std::optional<int64_t> int64_prop(Obj o, std::string_view prop);
std::optional<bool> bool_prop(Obj o, std::string_view prop);
std::optional<uint8_t> byte_prop(Obj o, std::string_view prop);       // byte or 1-byte enum
std::vector<Obj> obj_array_prop(Obj o, std::string_view prop);
std::vector<std::string> text_array_prop(Obj o, std::string_view prop);
std::optional<std::string> name_prop(Obj o, std::string_view prop);   // FName

// A struct value inside an object or another struct (valid as long as its owner is).
struct StructRef {
    const void* data = nullptr;
    void* type = nullptr;  // the UScriptStruct
    explicit operator bool() const { return data && type; }
};
// Field names may omit a Blueprint struct's generated suffix ("EnhancedInputAction" finds
// "EnhancedInputAction_2_8E70...").
std::vector<StructRef> struct_array_prop(Obj o, std::string_view prop);
StructRef struct_prop(Obj o, std::string_view prop);
std::optional<double> number_field(StructRef s, std::string_view field);  // double or float
StructRef struct_field(StructRef s, std::string_view field);
Obj obj_field(StructRef s, std::string_view field);
std::optional<std::string> name_field(StructRef s, std::string_view field);

// Name of the first object property on `owner` that points at `target`, if any.
std::optional<std::string> prop_name_pointing_at(Obj owner, Obj target);

// Calls a UFunction by name whose parameters are all outputs of the types Call supports: e.g. "SetFocus" (none), "BP_GetDesiredFocusTarget" (returns an object), "GetMaxHP"
// (out double). False/null/nullopt if the function is missing or has other parameters.
bool call(Obj o, std::string_view function_name);
Obj call_obj(Obj o, std::string_view function_name);
std::optional<double> call_number(Obj o, std::string_view function_name, std::string_view out_param);

// First live (non-default) object whose class is exactly `class_name`. Walks the whole object
// array, so call it rarely (once per battle, not per tick).
Obj find_object_of_class(std::string_view class_name);
std::vector<Obj> find_objects_of_class(std::string_view class_name);

// ---- World and actors ----

// Unreal units: centimetres. X forward at yaw 0, Y right, Z up.
struct Vec3 {
    double x = 0, y = 0, z = 0;
};

Obj world();                                        // the current UWorld (GWorld)
Obj class_of(Obj o);                                // the object's UClass
Obj find_class(std::string_view class_name);        // a loaded UClass by name (cached), e.g. "NavigationSystemV1"
std::optional<Vec3> vector_field(StructRef s);      // an FVector struct's X, Y, Z
std::vector<std::pair<std::string, std::string>> text_props(Obj o);  // every FText property: name, text (diagnostics)

// Visits every live object; return false from fn to stop. Walks the whole object array (a few
// hundred thousand entries): call on demand, not every tick.
void for_each_object(bool (*fn)(Obj o, void* ctx), void* ctx);

// Calls a UFunction with arguments. Supported parameter types are plain values that need no
// construction: numbers, bools, bytes and enums, object and class pointers, and FVector/FRotator
// structs; a function with any other parameter makes the Call invalid (false). Arguments not set
// stay zero (null). Static (library) functions are called through on_class.
class Call {
public:
    Call(Obj target, std::string_view function_name);
    static Call on_class(std::string_view class_name, std::string_view function_name);
    explicit operator bool() const { return fn_ != nullptr; }
    bool takes_inputs() const;  // any parameter that isn't an output

    Call& obj_arg(std::string_view name, Obj v);
    Call& number_arg(std::string_view name, double v);
    Call& bool_arg(std::string_view name, bool v);
    Call& vec_arg(std::string_view name, const Vec3& v);
    bool invoke();  // false if the call is invalid or an argument name was wrong

    Obj obj(std::string_view name = "ReturnValue") const;
    std::optional<double> number(std::string_view name = "ReturnValue") const;
    std::optional<bool> boolean(std::string_view name = "ReturnValue") const;
    std::optional<Vec3> vec(std::string_view name = "ReturnValue") const;

private:
    Call() = default;
    void prepare();
    void* param(std::string_view name, std::initializer_list<std::string_view> types, void** field = nullptr) const;
    Obj target_;
    void* fn_ = nullptr;
    std::vector<uint8_t> parms_;
    bool bad_arg_ = false;
};

// Hooks. Register watches and handlers before install().
using EventHandler = void (*)(Obj self, int event_id);
using TickHandler = void (*)();
void watch_function(std::string_view function_name, int event_id);
void set_event_handler(EventHandler h);
void set_tick_handler(TickHandler h, unsigned interval_ms);
// Called once if a handler faults; the hook then stops calling handlers.
void set_fault_handler(void (*h)());

// Finds the helpers it needs and hooks ProcessEvent. `game_thread` is the process's main thread.
// NotReady means the engine hasn't finished loading its classes yet: call again a little later.
enum class InstallResult { Ok, NotReady, Failed };
InstallResult install(const Addresses& a, uint32_t game_thread);
void uninstall();

}  // namespace e33::engine
