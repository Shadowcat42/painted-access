// The only code that knows Unreal's memory layout. Everything above this layer sees opaque object
// handles and reads properties by name through the engine's own reflection data, so a new game
// build needs only the three addresses in core/game_versions.h, not a regenerated SDK.
//
// Threading: install() runs on the mod thread. Every other call must run on the game thread, which
// means inside the event or tick handlers this layer invokes from its ProcessEvent hook.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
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
Obj interface_prop(Obj o, std::string_view prop);                     // a TScriptInterface's object
std::optional<std::string> text_prop(Obj o, std::string_view prop);  // FText, as UTF-8
std::optional<int32_t> int_prop(Obj o, std::string_view prop);
std::optional<double> number_prop(Obj o, std::string_view prop);     // double or float
std::optional<int64_t> int64_prop(Obj o, std::string_view prop);
std::optional<bool> bool_prop(Obj o, std::string_view prop);
std::optional<uint8_t> byte_prop(Obj o, std::string_view prop);       // byte or 1-byte enum
std::vector<Obj> obj_array_prop(Obj o, std::string_view prop);
std::vector<std::string> text_array_prop(Obj o, std::string_view prop);
std::vector<std::string> name_array_prop(Obj o, std::string_view prop);  // TArray<FName>
std::vector<uint8_t> byte_array_prop(Obj o, std::string_view prop);   // bytes or Blueprint enums
std::vector<bool> bool_array_prop(Obj o, std::string_view prop);
std::optional<std::string> name_prop(Obj o, std::string_view prop);   // FName
// Writes, for the assists that change the game's own values (double or float; bool). False if the
// property is missing or of another type.
bool set_number_prop(Obj o, std::string_view prop, double v);
bool set_bool_prop(Obj o, std::string_view prop, bool v);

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
std::optional<int32_t> int_field(StructRef s, std::string_view field);
bool set_number_field(StructRef s, std::string_view field, double v);    // writes into the owner
StructRef struct_field(StructRef s, std::string_view field);
Obj obj_field(StructRef s, std::string_view field);
std::vector<Obj> obj_array_field(StructRef s, std::string_view field);  // a TArray of objects
std::optional<std::string> name_field(StructRef s, std::string_view field);
std::optional<std::string> text_field(StructRef s, std::string_view field);  // FText, as UTF-8
// The values of a TMap field whose values are structs (any key type), in the map's slot order.
std::vector<StructRef> struct_map_values(StructRef s, std::string_view field);
// A soft reference's path inside its package ("PersistentLevel.BP_EnemyGroup_C_..."), whether or not
// the actor it names is loaded. Empty if unset.
std::string soft_path_prop(Obj o, std::string_view prop);
// An object's TMap property from structs to objects: each key and its object, in slot order.
std::vector<std::pair<StructRef, Obj>> struct_object_map_prop(Obj o, std::string_view prop);
// The object a TMap<int32, object> property holds under a number; null if there's none.
Obj int_object_map_find(Obj o, std::string_view prop, int32_t key);
// The row an FDataTableRowHandle (DataTable, RowName) names, typed by the table's RowStruct;
// empty if the table or the row isn't there. Reads the table's RowMap directly.
StructRef data_table_row(StructRef handle);
std::vector<StructRef> data_table_rows(Obj table);  // every row of a UDataTable
// A TMap field from gameplay tags to texts: each tag's name and its text.
std::vector<std::pair<std::string, std::string>> tag_text_map_field(StructRef s, std::string_view field);
// An object's TMap property from names to structs: the struct for `key`, empty if it isn't there.
StructRef name_struct_map_find(Obj o, std::string_view prop, std::string_view key);
// The bool a TMap<FName, bool> property holds under a name; nothing if it isn't there.
std::optional<bool> name_bool_map_find(Obj o, std::string_view prop, std::string_view key);
std::vector<StructRef> struct_set_field(StructRef s, std::string_view field);  // a TSet of structs, in slot order
std::vector<StructRef> struct_array_field(StructRef s, std::string_view field);  // a TArray of structs

std::optional<bool> bool_field(StructRef s, std::string_view field);
// A TWeakObjectPtr field, resolved: null if unset or the object is gone.
Obj weak_obj_field(StructRef s, std::string_view field);

// A class property's value (TSubclassOf): the UClass, null if unset.
Obj class_prop(Obj o, std::string_view prop);
// The objects of class `of` that a Blueprint class's own scripts mention, each once.
std::vector<Obj> script_objects(Obj cls, std::string_view of);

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
// A loaded UClass by name, e.g. "NavigationSystemV1", from a list of those loaded: one that isn't costs nothing to
// ask for. One the game loads later is in the list within about 2.5 s.
Obj find_class(std::string_view class_name);
void classes_frame();    // each tick: keeps that list up to date
bool classes_walking();  // it's taking up to 1 ms in 10 now
std::optional<Vec3> vector_field(StructRef s);      // an FVector struct's X, Y, Z
std::vector<std::pair<std::string, std::string>> text_props(Obj o);  // every FText property: name, text (diagnostics)

// Visits every live object; return false from fn to stop. Walks the whole object array (a few
// hundred thousand entries): call on demand, not every tick.
void for_each_object(bool (*fn)(Obj o, void* ctx), void* ctx);

// A TArray an engine function fills in. Handing the same buffer back on the next call lets the engine
// reuse its allocation (it resets the array before filling it) instead of leaking a new one each time.
struct ArrayBuffer {
    void* data = nullptr;
    int32_t num = 0;
    int32_t max = 0;
};

// Calls a UFunction with arguments. Supported parameter types are values that are valid when all
// zero: numbers, bools, bytes and enums, object and class pointers, FNames (None), TArrays (empty),
// FText outputs, and the structs FVector, FRotator, FLinearColor, FQualifiedFrameTime, FHitResult and FTimerHandle; a function with any other parameter
// makes the Call invalid (false). Arguments not set stay zero (null). Static (library) functions are
// called through on_class. A Call can be invoked again with new arguments.
class Call {
public:
    Call(Obj target, std::string_view function_name);
    static Call on_class(std::string_view class_name, std::string_view function_name);
    // A function `target` has from a native interface ("EnhancedInputSubsystemInterface"): it's in the interface's
    // class, not in the target's or its parents'. The caller makes sure that the target has it.
    static Call on_interface(Obj target, std::string_view interface_name, std::string_view function_name);
    explicit operator bool() const { return fn_ != nullptr; }
    bool takes_inputs() const;  // any parameter that isn't an output

    Call& obj_arg(std::string_view name, Obj v);
    Call& number_arg(std::string_view name, double v);
    Call& bool_arg(std::string_view name, bool v);
    Call& vec_arg(std::string_view name, const Vec3& v);
    Call& rot_arg(std::string_view name, double pitch, double yaw, double roll);  // an FRotator, degrees
    Call& name_arg(std::string_view name, Obj named);  // an FName: the name of an existing object (a class "Pawn" gives "Pawn")
    Call& name_arg(std::string_view name, StructRef s, std::string_view field);  // an FName copied from a struct field
    Call& name_arg(std::string_view name, const Call& from, std::string_view out);  // an FName output of another call
    Call& struct_arg(std::string_view name, StructRef s);  // plain data only (a tag, a vector), of the parameter's own type
    Call& array_arg(std::string_view name, const ArrayBuffer& b);
    bool invoke();  // false if the call is invalid or an argument name was wrong

    Obj obj(std::string_view name = "ReturnValue") const;
    std::optional<double> number(std::string_view name = "ReturnValue") const;
    std::optional<bool> boolean(std::string_view name = "ReturnValue") const;
    std::optional<std::string> text(std::string_view name) const;  // an FText output
    std::optional<Vec3> vec(std::string_view name = "ReturnValue") const;
    StructRef struct_out(std::string_view name) const;     // valid while this Call lives
    std::vector<Obj> obj_array(std::string_view name) const;
    std::vector<StructRef> struct_array(std::string_view name) const;  // valid until the array's next use
    ArrayBuffer array(std::string_view name) const;

private:
    friend class Tracer;
    Call() = default;
    void prepare();
    void* param(std::string_view name, std::initializer_list<std::string_view> types, void** field = nullptr) const;
    Obj target_;
    void* fn_ = nullptr;
    std::vector<uint8_t> parms_;
    bool bad_arg_ = false;
};

// ---- The local player ----
Obj player_controller();  // GWorld -> OwningGameInstance -> LocalPlayers[0] -> PlayerController
Obj player_pawn();        // its acknowledged (else possessed) pawn

// ---- Collision queries (game thread) ----

struct Hit {
    bool blocking = false;
    bool start_penetrating = false;  // the shape began inside something
    Vec3 location;                   // for shapes: the shape's centre at the hit
    Vec3 impact;                     // the contact point
    Vec3 normal;                     // the surface's normal at the contact
    Obj actor;                       // what was hit (its component's owner)
    Obj component;                   // the very component
};

// Traces that see the world the way the player's capsule collides with it: by the capsule's own
// collision profile (falling back to the "Pawn" profile), so walls block them and triggers don't.
// The pawn itself is ignored. One per tick: holds the prepared calls.
class Tracer {
public:
    explicit Tracer(Obj pawn);
    explicit operator bool() const { return ok_; }
    std::optional<Hit> line(const Vec3& a, const Vec3& b);
    // A capsule swept from a to b (centres). a == b tests whether it fits there (start_penetrating).
    std::optional<Hit> capsule(const Vec3& a, const Vec3& b, double radius, double half_height);
    // A line on the game's "Climbable" trace channel (ECC_GameTraceChannel6, which its mantle check
    // uses as WalkableSurfaceDetectionChannel): it hits only what may be mantled onto.
    std::optional<Hit> climbable(const Vec3& a, const Vec3& b);
    // A line on the Visibility channel (TraceTypeQuery1): what blocks sight rather than movement.
    // Whether the game's invisible walls block it isn't known yet (explore mode logs it).
    std::optional<Hit> visible(const Vec3& a, const Vec3& b);
    // The game's own free-aim ray in the world (WorldInteractive channel): the first thing it hits
    // is what the crosshair is on, if that thing is a target.
    std::optional<Hit> aim_ray(const Vec3& a, const Vec3& b);
    // The game's own free-aim ray in battle (MouseTargeting channel): the first thing it hits is
    // where the shot lands.
    std::optional<Hit> shot_ray(const Vec3& a, const Vec3& b);
    const std::string& profile() const { return profile_; }
    // Actors every later query looks through (ActorsToIgnore), besides the pawn: the characters, so
    // the remembered map holds only what doesn't walk off. Pass only actors valid this tick.
    void ignore(const std::vector<Obj>& actors);
    // For a body on a collision channel of its own that has no profile (Esquie's): also look through whatever
    // doesn't block that channel. What it looks through is added to `through`, for the next tracer.
    void as_channel(int channel, std::vector<Ref>& through);
    // Also look through the actors `open` says yes to. Asked once per actor.
    void see_through(std::function<bool(Obj)> open) { open_ = std::move(open); }

private:
    std::optional<Hit> past(Call& c);
    bool blocks_channel(Obj component);
    std::function<bool(Obj)> open_;
    std::vector<std::pair<void*, bool>> open_asked_;
    int body_channel_ = -1;
    std::vector<Ref>* through_ = nullptr;
    std::vector<std::pair<void*, bool>> asked_;  // components already asked, this tracer
    std::vector<void*> ignored_;
    ArrayBuffer ignored_buf() const {
        return {const_cast<void**>(ignored_.data()), static_cast<int32_t>(ignored_.size()), static_cast<int32_t>(ignored_.size())};
    }
    Obj pawn_;
    StructRef body_;  // the capsule's BodyInstance, whose CollisionProfileName we pass
    Obj pawn_class_;  // fallback profile name source
    bool use_body_ = false;
    bool ok_ = false;
    std::string profile_;
    Call line_, capsule_, channel_line_;
};

// Every actor of a class (exact class or subclasses) in the world, through the engine's actor
// iterator, which walks only the level's actors, not the whole object array.
std::vector<Obj> actors_of_class(Obj world_context, std::string_view class_name);
// Every actor implementing a Blueprint interface (e.g. "BPI_CustomMoveZone_Ladder_C").
std::vector<Obj> actors_with_interface(Obj world_context, std::string_view interface_class);
// Every actor whose collision of one kind (EObjectTypeQuery) touches an upright capsule. Holds the prepared call.
class Overlap {
public:
    Overlap(Obj world_context, uint8_t object_type);
    std::vector<Obj> at(const Vec3& centre, double radius, double half_height);

private:
    Call call_;
    uint8_t type_;
};
// Every solid or overlapping part, of any kind of collision, that touches an upright box (half sizes in `extent`).
std::vector<Obj> parts_in_box(Obj world_context, const Vec3& centre, const Vec3& extent);
// An actor's components of a class or its subclasses (K2_GetComponentsByClass).
std::vector<Obj> components_of(Obj actor, std::string_view cls);

// Hooks. Register watches and handlers before install().
using EventHandler = void (*)(Obj self, int event_id);
using TickHandler = void (*)();
// "Class_C.Function" watches that class's own function only, for names many classes share.
void watch_function(std::string_view function_name, int event_id);
// A byte or enum argument of the function whose event is being handled (event handler only).
std::optional<uint8_t> event_byte(std::string_view param);
// The same for a whole-number argument.
std::optional<int32_t> event_int(std::string_view param);
void set_event_handler(EventHandler h);
void set_tick_handler(TickHandler h, unsigned interval_ms);
// Called once if a handler faults outside any guarded() feature; the hook then stops calling handlers.
void set_fault_handler(void (*h)());
// Runs `body` under its own fault guard (game thread, inside a handler). A fault is logged with
// where it happened (instruction, address touched, call stack) and false comes back: the caller
// turns that one feature off, and the rest of the mod carries on.
bool guarded(const char* feature, void (*body)(void*), void* ctx);
template <class Fn>
bool guard(const char* feature, Fn&& fn) {
    return guarded(feature, [](void* c) { (*static_cast<std::remove_reference_t<Fn>*>(c))(); }, &fn);
}
// What the mod is doing now, named in the fault line if it faults (a static string; null clears).
// The fault line alone ("in ProcessEvent handler") couldn't say which module (2026-12-16).
void set_stage(const char* what);

// Finds the helpers it needs and hooks ProcessEvent. `game_thread` is the process's main thread.
// NotReady means the engine hasn't finished loading its classes yet: call again a little later.
enum class InstallResult { Ok, NotReady, Failed };
InstallResult install(const Addresses& a, uint32_t game_thread);
void uninstall();

}  // namespace e33::engine
