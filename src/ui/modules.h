// Internal interface between the readers in src/ui. ui.cpp owns the engine hooks and dispatches
// to each module; all of these run on the game thread.
#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include <string_view>

#include "core/config.h"
#include "core/explore.h"
#include "core/explored.h"
#include "core/riding.h"
#include "core/ways.h"
#include "speech/speech.h"
#include "ui/widgets.h"

namespace e33::ui {

// A screen, dialog or announcement that changes what the player is looking at. Speaks with
// interrupt, makes the next focus move queue behind it instead of cutting it off, and forgets
// the last focus so returning to the same control speaks it again. (focus.cpp)
void speak_context(std::string_view text, speech::Kind kind);

namespace focus {
void on_focus_received(Obj button);
void left_buttons();  // focus went to something that isn't a button
void on_activated(Obj screen);
void on_modal_input_changed(Obj modal);  // WBP_ModalPopup_C.OnInputMethodChanged ran
std::string modal_prompts(Obj modal);    // its buttons: "X, Confirm. Circle, Cancel"
void tick();
}  // namespace focus

// Screens whose text appears on its own (dialogue, tutorials, notifications): read when it changes.
namespace screens {
void on_activated(Obj screen);
void on_deactivated(Obj screen);
void tick();
// A widget's PreConstruct ran: the ones that are never activated as screens (a chapter title card,
// placed by the level sequence) start being watched here.
void on_preconstruct(Obj widget);
void on_appeared(Obj widget);  // a widget's appear animation finished (tutorial hints)
void set_config(const core::Config& c);  // read_dialogue, read_subtitles
std::string conversation_line();  // the line in the conversation box on screen (also while it asks for a choice), else empty
// Starts reading a widget with a spec that's never activated, unless it's already read.
void watch(Obj widget);
// The subtitle widget made a line (SF_SubtitlesWidget.OnSubtitleWidgetCreated_BP): its lines are read.
void on_subtitle(Obj widget);
}  // namespace screens

// A one-line text prompt (naming a mark): says `speech`, then takes typed keys until Enter (done
// gets the text) or Escape (done gets nothing). While it's up the game sees neither keyboard nor
// controller, as with the settings menu; on the controller X saves and Circle cancels. (ui.cpp)
namespace prompt {
void open(std::string speech, std::string initial, std::function<void(std::optional<std::string>)> done);
bool is_open();
}  // namespace prompt

// The explorable world: scanner, guided walking, auto-walk. (nav.cpp)
namespace nav {
void on_command(core::Command c);
// The scanner's view of an actor, for explore mode's pings: which kind of ping it gets, or nothing
// (not a thing a sighted player would see as one: story triggers, looted chests, hidden actors; nor
// a Pétank, which has its own sounds), and where it's used from.
enum class PingKind : uint8_t { Loot, Thing, Person, Exit, Enemy, Breakable };
struct Pingable {
    PingKind kind;
    engine::Vec3 at;
    std::string name;  // for the log
};
// interactable: the actor came from the game's interaction interface (BPI_Interaction): kept as a
// thing to use even when the scanner has no category for its class.
std::optional<Pingable> pingable(Obj actor, const engine::Vec3& from, bool interactable = false);
// The classes whose actors can be pinged (each listed through GetAllActorsOfClass); actors with the
// interaction interface (BPI_Interaction_C) are gathered too.
const std::vector<const char*>& pingable_classes();
// Where the marks file lives (in the mod's folder); read at once.
void set_marks_path(const std::filesystem::path& path);
void set_config(const core::Config& config);
void set_travel_path(const std::filesystem::path& path);  // the entrances the player was seen at (core/travel.h)
void set_hidden_path(const std::filesystem::path& path);  // likewise, what the player hid
void set_numbers_path(const std::filesystem::path& path);  // the numbers of people who share a name
bool hidden_by_player(Obj actor);
std::string lasting_id_of(Obj actor);  // the same in every session; empty for one made as the game runs
// A BP_GPE_Rope_C: hanging or still rolled up, and the ends it can be used from as it is.
struct RopeState {
    bool down = false, from_top = false, from_bottom = false;
};
RopeState rope_state(Obj rope);
void frame();                          // every engine tick (~5 ms): routes, auto-moves, ledge guard
void on_entrance(Obj entrance);        // something walked into a level entrance's box
void on_cage_layer(Obj layer);         // a paint cage's layer is fading: one of its locks was broken
void on_screen_activated(Obj screen);  // a menu, dialogue or battle: auto-walk stops
// Where to go to use an actor: its interaction point (the nearer end of a rope), else its origin.
std::optional<engine::Vec3> target_point(Obj actor, const engine::Vec3& from);
// The space a target is reached in, when it isn't a point on the ground: a story trigger zone's
// box or sphere (the game triggers it when the player's body touches it), or the range a grapple
// point can be used from. An upright cylinder: within `radius` across of `centre`, and within
// `half_height` of it in height.
struct TargetShape {
    engine::Vec3 centre;
    double radius = 0;
    double half_height = 0;
};
std::optional<TargetShape> target_shape(Obj actor);
// Where someone is talked to, if that isn't on the level their body is at: Esquie in his nest stands 32 m under the
// platform he's talked to from. Nothing for everyone else.
std::optional<engine::Vec3> talk_spot(Obj actor);
std::string offset_to(const engine::Vec3& at);  // "3 metres, north", from the player
// A world free-aim target's spoken name: the game's name for enemies and talking characters, else
// what it is ("barrel").
std::string aim_target_name(Obj actor);
// What an interaction prompt is for, named as the scanner names it, without the prompt's own words; empty if unknown.
std::string usable_name(Obj actor);
}  // namespace nav

// Pétanks: names, bases and how to drive one onto its base. (petank.cpp)
namespace petank {
bool is(Obj actor);
bool is_base(Obj actor);
std::string_view colour(Obj pet_or_base);  // empty: none to name
bool base_lit(Obj base);
bool on_base(Obj pet);
bool running(Obj pet);
// What to do next about one, for guide and autowalk.
enum class Stage : uint8_t { None, Behind, Push, Running, OnBase };
struct Chase {
    Stage stage = Stage::None;
    engine::Vec3 goal;                  // where to walk
    std::optional<engine::Vec3> avoid;  // going round: keep this far from it, or it runs the wrong way
    double avoid_radius = 0;
    int hop = 0;                        // counts the points it has been at
};
std::optional<Chase> chase(Obj pet, const engine::Vec3& feet);
void forget();
}  // namespace petank

// Two beeps as a cutscene takes the controls, two when the player has them back. (cutscenes.cpp)
namespace cutscenes {
void on_title();  // the title screen came up: whatever was playing is gone
void frame();
}  // namespace cutscenes

// Who the player has switched to while exploring. (switching.cpp)
namespace switching {
void set_config(const core::Config& config);
void on_pressed();  // the game's switch character button
void frame();
}  // namespace switching

// Gestral Beach volleyball: the balls by ear, the rafts' health, the countdown. (volley.cpp)
namespace volley {
void set_config(const core::Config& config);
void on_construct(Obj widget);  // any widget's Construct: the countdown starts a game
void on_shot(Obj shooter);      // ShootProjectile ran: a ball is on its way
void frame();
}  // namespace volley

// The race on Gestral Beach: its countdown, clock and end. (race.cpp)
namespace race {
void on_construct(Obj widget);  // any widget's Construct: the timer begins a race
void frame();
bool is_finish(Obj actor);      // the finish line
bool counting();                // the countdown: the game holds the controls until "Go!"
bool running();                 // the clock runs
bool just_ended();              // over, in the last few seconds: the player may have been moved
std::string time_words();       // "12 seconds"; empty unless one is running
struct Course {
    engine::Vec3 start;
    engine::Ref finish;
};
const std::optional<Course>& course();  // while the race is in the level
}  // namespace race

// Doors, gates and the switches that work them. (doors.cpp)
namespace doors {
enum class State : uint8_t { Closed, Locked, Partly, Open };  // Locked: tried, and standing on that side
bool is_door(Obj actor);
bool listed(Obj actor);  // one entry per gate, and no hidden passage given away
std::string_view door_name(Obj door);
State state(Obj door);
std::string_view state_word(Obj door);
std::optional<nav::TargetShape> shape(Obj door);
bool is_switch(Obj actor);
std::string_view switch_name(Obj sw);
bool switch_used(Obj sw);
void on_interact(Obj active, Obj pawn);  // the interact button went to this
void on_moved(Obj actor);                // a timeline of it ended
struct Near {
    engine::Ref ref;
    std::string words;
};
// The ways through a door that isn't open, on foot: from where it's used to its other side. `shut`
// where it can't be opened from; the player has to find another way, or whatever opens it.
struct Way {
    engine::Vec3 from, to;
    bool shut = true;
};
std::vector<Way> ways(Obj door);
std::vector<Obj> all(Obj pawn);          // every door and gate of the level, one entry per gate
std::string_view behind(Obj door);       // "behind a closed door"
void rooms_frame(const engine::Vec3& feet);  // names a room when the player comes into it
std::string_view room_of(const engine::Vec3& at, Obj thing);  // empty unless the player has been in it
std::optional<Near> shut_near(const engine::Vec3& feet, Obj pawn);
}  // namespace doors

// The world map screen: its icons, reticle and prompts. (world_map.cpp)
namespace world_map {
struct Place {
    std::string tag;    // the map's tag for the entrance
    std::string level;  // the level's row name
    std::string title;  // as shown; empty while the game hides it
    bool objective = false;
    bool hovered = false;  // under the reticle
};
void set_config(const core::Config& config);
void on_activated(Obj screen);
bool open();
std::vector<Place> places();
std::string controls();  // the prompts down the side
void tick();
}  // namespace world_map

namespace nav {
void on_map_opened();                                           // says what's on it
void on_map_hover(const world_map::Place& place, bool opening);  // the reticle rests on an icon
}  // namespace nav

// Routes on the mod's own map, auto-moves, sound cues, ledge guard, and the
// [navprobe] measurements. (nav_route.cpp)
namespace route {
void set_config(const core::Config& config);
bool active();
bool walking();
void start(engine::Ref target, std::string name, bool walk);
void stop();                                         // silently
void ground_changed(Obj thing);  // this moved or let the player through: map the ground round it again, and replan
void level_part_changed();       // the game put in or took out a part of the level
void race_began();               // a race's countdown: whatever route there was starts again from here
void on_platform(Obj platform);  // a jellyfish set off or stopped: its invisible walls went on or off
std::string_view ride_name(Obj platform);  // a platform the player rides, by what it looks like
void shut_at(const engine::Vec3& at);  // a way through there closed: walked ground no longer counts
void log_where(std::string_view what);
  // a log line: `what`, with where the player's feet are and whether in the air
// Whether the player can walk to something from here, from the mod's survey of all the ground around.
// Unknown until the survey has been there. Shut: only through a closed door.
enum class Reach : uint8_t { Yes, Unknown, Shut, No };
struct ReachInfo {
    Reach reach = Reach::Unknown;
    double cost = 0;   // Yes: how far to walk from here (moves other than walking count extra)
    engine::Ref door;  // Shut: the door
    core::Past past = core::Past::None;  // No, on the world map: what's in the way, once that's known
};
std::string_view past_words(core::Past p);  // "past rough ground", or empty
ReachInfo reach_of(Obj target, const engine::Vec3& at);  // target may be null: just a spot
bool surveyed();  // the survey of this ground is finished and still holds
// The target turned out to have another name: the route's later lines use it. False if it isn't the
// current route's target.
bool rename_target(engine::Ref target, std::string_view name);
void stop(std::string_view say, speech::Kind kind);  // and say why
void frame();
void on_screen_activated(Obj screen, bool stops_walking);
void on_fall_kill();
void toggle_ledge_guard();
void maps_changed();  // a ready-made map has arrived: the level's is looked for again if it has none (any thread)
void play_glossary_cue(size_t index);  // a sound from the glossary (strings::cue_names order)
// The yaw the game's movement follows, degrees. BP_jRPG_Character_World's Forward/RightMovementAction
// move along GetAimingRotation's yaw, except while UseCachedAimingRotationForInputs is set: a camera
// cut with the stick held (OnTargetViewAboutToChanged) saves CachedAimingRotation, which stays in use
// until the stick is let go. Falls back to the controller's ControlRotation.
double movement_yaw(Obj pawn, Obj controller);
// [navigation] directions = compass: directions are spoken as the level's compass points.
bool compass_mode();
// The game holds the camera (a fixed view): it can't be turned, and directions are the stick's.
bool camera_fixed();
// The current level's north as a world yaw (degrees), as the game's compass shows it.
double north_yaw();
// The wider world map, by its own player controller. Not the pawn's bIsWorldMapPawn: the base
// character's start-up script sets that to false on the world map too.
bool on_world_map(Obj controller);
// The mod turned the camera itself (snap command) and said so: no "facing" announcement for it.
void camera_turned_by_mod();

// ---- For explore mode (explore.cpp) ----
// The player's body, now.
struct Body {
    Obj pawn, controller;
    engine::Vec3 feet;
    double yaw = 0;  // movement_yaw: what the stick moves along
    double radius = 35, half_height = 90;
    bool airborne = false;  // falling, or in a traversal move (ladder, rope, climb, grapple, short jump)
    bool custom = false;    // in a traversal move
    bool riding = false;    // on Esquie
    bool flying = false;    // and in the air with him
};
std::optional<Body> body();
// Flying: how high over the ground or water below, or empty.
std::string height_words(const Body& b);
// Why the player isn't free to move (paused, battle or its start, a conversation, a cutscene, a
// menu, anything else that makes the game hold the controls), or empty while they are.
std::string held_reason(const Body& b);
// Why every navigation sound must be quiet now: held_reason, the game window not in front, or either
// of those only just over. Empty while the player plays.
// The one rule for guide, the ledge guard and explore; logged as "[nav] sounds: ...".
std::string quiet_reason(const Body& b);
// How far from the body's edge the nearest wall is along a world yaw (degrees), up to `range` cm:
// lines at knee and chest height; walkable slopes (stairs, ramps) and people don't count.
// On the world map, `kind` says when it's rough ground or water that stops the player there.
struct WallNear {
    double distance = 0;
    core::Past kind = core::Past::None;
};
std::optional<WallNear> wall_near(const Body& b, double world_yaw, double range);
// Can the player see `to`: a line on the Visibility channel from eye height that hits nothing, or
// `target` itself, or ends within `near` cm of `to` (a big thing's edge shows past what's beside
// it). Invisible walls are looked through. When it can't, `blocker` (if given) says what the line
// hit and where, for the log.
bool in_sight(const Body& b, const engine::Vec3& to, Obj target, std::string* blocker = nullptr, double near = 75);
// The same for a level's exit or a world map entrance, whose foot is at `foot`: its foot, eye level or middle in view.
bool exit_in_sight(const Body& b, const engine::Vec3& foot, Obj exit, std::string* blocker = nullptr);
// The level's traversal points: ladders and ropes at each end, short-jump spots, climbing walls'
// entry holds, where each is used from; grapple points at the grapple itself (its "Grapple" mesh),
// and only while the player is nearer its throw area than its landing spot (its take-off side),
// the one thing a sighted player sees of them; the throw area is an invisible sphere 15-19 m away. `jump` for jump spots (the jump cue);
// the rest use the traversal cue. Re-read every 10 s.
struct TraversalPoint {
    engine::Ref actor;
    engine::Vec3 at;
    bool jump = false;
    bool grapple = false;  // seen from further (explore's grapple range)
    // Grapples: how far the grapple is from the far edge of its throw area, across and up or down,
    // so it's heard from anywhere it can be thrown from. 0 for the rest.
    double reach = 0, reach_height = 0;
    core::Move move = core::Move::Climb;
    bool up = false;  // leads up from here (else down, or across)
};
std::vector<TraversalPoint> traversal_points(const Body& b);
// The ways on from where the player stands (core/ways.h; docs/navigation.md, "Ways on"), only those whose
// mouth is in sight. Worked out while someone asks (want_ways, each tick), again every 3 m.
struct WaysOn {
    engine::Vec3 from;    // where they were worked out
    uint64_t serial = 0;  // counts them
    struct One {
        core::Way way;
        bool low = false;        // the game crouches the player there
        bool walked = false;     // been there this visit
        bool came_from = false;  // the latest of those
    };
    std::vector<One> ways;
};
void want_ways();
// The ground of the latest survey, big or for the ways on, once for each: for the unexplored spots. It's read from the
// survey over several ticks, so nullopt until that's done.
std::optional<core::Explored::Look> take_ground();
// A look like that from somewhere else: an unexplored spot. Only without a ready-made map, whose big survey is soon done, and
// with no route on; look_from_free says whether one can begin.
bool look_from_free();
void look_from(const engine::Vec3& at);
const WaysOn* ways_on();  // null until known, and once they no longer hold
// Guide to a fixed point (a mark) rather than an actor. On arrival, autowalk turns the camera to
// `face_yaw` if given.
void start_point(engine::Vec3 at, std::string name, bool walk, std::optional<double> face_yaw, bool unexplored = false);
}  // namespace route

// Explore mode: the wall hum and the pings for things nearby, while walking freely. (explore.cpp)
namespace explore {
void set_config(const core::Config& config);
void toggle();
void frame();  // every engine tick; runs at about 20 Hz
void play_wall_sample(core::HumDir d, core::Past kind = core::Past::None);  // the sound glossary: half a second of that direction's hum
}  // namespace explore

// Named places: the expedition flags' areas, the level's exits seen, and "where am I". (places.cpp)
namespace places {
struct Place {
    std::string id;    // a flag's tag, or nav::lasting_id_of the exit
    std::string name;  // as the scanner says it
    engine::Vec3 at;
    engine::Ref actor;  // may have unloaded: `at` still holds
    bool flag = false;
};
void set_config(const core::Config& config);
const std::vector<Place>& known();  // seen now or in an earlier visit, loaded or not
bool knows(const std::string& id);
void learn_exit(Obj exit, const std::string& name, const engine::Vec3& at);  // the scanner told the player of it
void set_known_path(const std::filesystem::path& path);  // where they're kept; read at once
std::string flag_label(Obj flag);   // "Sanctuary Maze, expedition flag"; the name only once it's been used
void where_am_i();
void frame();  // every engine tick; runs at about 4 Hz
}  // namespace places

// Where the player hasn't been yet in this level, kept for each save. (unexplored.cpp)
namespace unexplored {
void set_folder(const std::filesystem::path& folder);
void frame();                                              // every engine tick; runs at about 4 Hz
void walked(const engine::Vec3& feet);                     // the player walks here
bool kept();                                               // false where no record is kept: the world map, the camp
const std::vector<core::Explored::Spot>& spots();          // the hidden ones too
bool explored(const engine::Vec3& spot);                    // no spot there any more: the player has been, or it was nothing
std::optional<bool> hide(const engine::Vec3& at);          // the spot there, or no longer: which it is now
}  // namespace unexplored

// Boulders falling down a wall the player climbs: each one's lane and how soon it's there. (boulders.cpp)
namespace boulders {
void frame();           // every engine tick; runs at about 30 Hz, on such a wall only
void on_spawn(Obj manager);  // the game dropped some
void play_sample();     // the sound glossary: one coming down and going past
}  // namespace boulders

// Optional assists beyond parity, all off by default: wider defense windows, strike reach, the
// strike ping, enemy awareness. (assists.cpp)
namespace assists {
void set_config(const core::Config& config);
void frame();  // every engine tick; runs at about 10 Hz
bool pinging(engine::Ref enemy);  // the strike range ping is sounding for this one
}  // namespace assists

// The dodge and parry cue, an assist of its own file and fault guard. (press_cue.cpp)
namespace press_cue {
void set_config(const core::Config& config);
void frame();  // every engine tick
void reset();  // a battle starts
// This enemy's attack has a gradient hit whose cue this assist will play at the moment to press:
// the general gradient cue, at the game's effect, then stays quiet so the sound comes only once.
bool gradient_ahead(Obj enemy);
// The game's Jump flare appeared: with the assist off, the jump sound plays with it.
void on_jump_flare();
// A hit on `who` just landed or was avoided ("damage", "dodge", "parry", "jump"): logged against
// what was expected.
void on_outcome(Obj who, std::string_view what);
}  // namespace press_cue

namespace battle {
void on_activated(Obj screen);
void tick();
bool active();           // a battle is on
void on_review(core::Command c);  // next/previous fighter or line in the review lists
// The current character's HP, AP or gauge (Overcharge, Stains...); on an enemy's turn, everyone's.
void speak_hp();
void speak_ap();
void speak_mechanic();
void set_config(const core::Config& config);
void on_manager_event(Obj self);  // a battle manager function ran: that manager is the live one
void on_gradient_gauge();  // the gradient gauge's widget was told of a change
void on_damage_popup(Obj widget);  // a widget was constructed: a damage number's "Weakness!", "Resistant"..., a heal number's "Absorbed"
void on_action_banner_hidden(Obj banner);  // WBP_HUD_BattleActionTooltip_C.Disappear ran
Obj manager();           // the live battle manager while a battle is on, else null
Obj reviewed_fighter();  // the character picked in the review lists, if any
}  // namespace battle

// The victory screen: a headline, then sections on the battle review commands. (results.cpp)
// The review buffer for menu pages (character, skills, skill tree, pictos): what a page shows at
// once, in sections, read with the battle review commands. (review.cpp)
namespace review {
struct Section {
    std::string name;                // said before the section's first line; may be empty
    std::vector<std::string> lines;
};
void on_activated(Obj screen);    // a page that has a buffer became the one to review
void on_focus(Obj button, Obj owner);  // focus moved: the buffers start over, the item's first
// A skill tooltip, a picto card: name, then a line per detail. Shared with focus and screens.
std::optional<Section> skill_section(Obj tooltip);
std::optional<Section> picto_section(Obj cartridge);
std::optional<Section> weapon_section(Obj tooltip);  // a WBP_WeaponTooltip
std::string produced_stains(Obj root);  // a skill's stain icons as words, "" if none
std::string skill_extra(Obj entry);  // an entry of a skill's extra-effects row (stains, stance, rank...), "" if none
bool open();                      // such a page is up
void on_review(core::Command c);  // fighter: section; line: a line in it
void speak_resource();            // how much the player has of what this page spends
Obj focused_owner();              // the widget the focused button is part of, while such a page is up; else null
Obj focused_any();                // the same on any page
}  // namespace review

// What the focused weapon, outfit or haircut looks like, on the pages that show its picture. (looks.cpp)
namespace looks {
bool available();  // one of them has focus
void speak();
}  // namespace looks

// The expedition flag's menu: its title, the party's health, elixirs and tints. (rest_point.cpp)
namespace rest_point {
void on_activated(Obj screen);
void before_focus();  // focus is about to be read: the title comes first
void tick();          // Expedition Status as it opens; what changed (resting, healing)
std::string to_spend(Obj menu);  // "Chroma Elixirs 3 / 5"
std::vector<review::Section> sections(Obj menu);
}  // namespace rest_point

// The merchant's shop, and the character picker its fight opens. (merchant.cpp)
namespace merchant {
void on_activated(Obj screen);
void before_focus();                       // the shop's title and the player's Chroma, before the first row
std::string describe_row(Obj row);         // the focused row's line
std::string describe_character(Obj card);  // a card of the character picker
std::string read_details(Obj details);     // the focused row's card (WBP_ItemDetailsPanel)
void tick();                               // says what buying changed
std::vector<review::Section> sections(Obj panel, Obj row);  // row: the focused one, or null
std::string chroma(Obj gold);              // a WBP_GoldAmount's number, as shown; empty while hidden
}  // namespace merchant

// The Curator's weapon upgrades and expedition resources. (curator.cpp)
namespace curator {
std::string in_hand(Obj box);  // the owned counts of a box of WBP_ResourceQuantity: "3 Recoat"
std::string to_spend(Obj page, Obj entry);  // the same for the Curator's pages; entry: the focused card's widget, or null
std::string cost_beside(Obj tooltip);  // the focused weapon's materials; empty outside the Curator's list
bool upgrading(Obj inside);            // a weapon was picked: its card is shown before and after
std::string describe_upgrade_button(Obj upgrade);  // WBP_BS_WeaponUpgrade
std::string read_upgrade(Obj upgrade);             // what the upgrade changes and needs
std::vector<review::Section> upgrade_sections(Obj page);  // empty unless upgrading
void on_activated(Obj screen);
std::string describe_card(Obj entry);  // a character's or tint's card on the resources screen
void tick();                           // says what an upgrade there changed
std::vector<review::Section> resource_sections(Obj panel, Obj entry);  // entry: the focused card's widget, or null
}  // namespace curator

// Which button does what on the screen that's up, from the game's own prompts. (prompts.cpp)
namespace prompts {
void on_activated(Obj screen);
void on_deactivated(Obj screen);
void on_focus(Obj button);
bool live(Obj w);                  // neither it nor anything that holds it is hidden or put away
std::vector<std::string> lines();  // "hold Square, Fight Merchant", one per prompt shown
std::string one(Obj textual, bool hold);  // a WBP_TextualInputActionBinding's; hold: the button around it is held
void speak();
}  // namespace prompts

// The Pictos and skills pages: which panel has focus, and the steps of equipping. (loadout.cpp)
namespace loadout {
inline constexpr int kSkillSlots = 6;
// Said before the focused item: the panel when focus moves into it, what to choose next, or that
// the item was equipped. Call it on every focus move: one elsewhere starts it over.
std::string prefix(Obj button, Obj owner);
bool just_equipped();                     // that prefix said the item was equipped
std::string skill_position(Obj element);  // "3 of 6" for a slot on the skills page, else empty
void watch_tooltip(Obj element);          // reads the skills page's tooltip after its slots too
void tick();                              // says when the focused slot is emptied
}  // namespace loadout

// The game menu's first page: who is in the party, and adding and removing them. (party.cpp)
namespace party {
std::string line(Obj card);                // "Gustave, in party, Level 32, 972 / 972"
std::vector<std::string> lines(Obj page);  // every card's
void on_focus(Obj owner);                  // on every focus move, whatever it's on
void on_toggle_pressed();                  // the add/remove button, handled by the game already
void tick();                               // says when the focused character is added or removed
}  // namespace party

namespace focus {
std::optional<review::Section> setting(Obj row);  // a settings row: name, value, tooltip; none if it isn't one
}  // namespace focus

// The game's rebinding page, keyboard and controller. (keybinds.cpp)
namespace keybinds {
void on_row_focus(Obj row);                 // WBP_Settings_MappingOptionEntry got focus
void on_button_focus(Obj button, Obj owner);  // focus went to a button, whatever it's on
std::string tab(Obj list);                  // "Controls, Keybinds" for a list of bindings; empty for anything else
void tick();                                // says a key being waited for, and what it was set to
std::optional<review::Section> focused(Obj row);  // the row in focus; none if it isn't one
std::vector<review::Section> sections(Obj page);  // every binding, by heading
}  // namespace keybinds

// Moving in the Pictos and Lumina lists: up and down stop at the column's ends, and the Pictos list keeps the
// player's place. (tile_lists.cpp)
namespace tile_lists {
bool on_focus(Obj button, Obj owner);  // true: focus is being moved back, so don't say this one
void frame();                          // carries out the move on_focus asked for
Obj stuck();                           // a button on_focus kept quiet that focus stayed on after all, once
void on_leave_slots(Obj page);         // the Pictos page's script for moving sideways off a slot ran
}  // namespace tile_lists

// The character sheet on the menu pages. (sheet.cpp)
namespace lumina {
// A Lumina entry (WBP_GM_LuminaElementShort or WBP_GM_COV_LuminaElement): "Critical Burn, Lumina
// cost 5" and what it shows of its state. with_off says "inactive" when it's off.
std::string entry_line(Obj entry, bool with_off = false);
std::string state(Obj entry, bool with_off);
std::optional<double> state_key(Obj entry);  // changes whenever state() does
std::vector<std::string> description(Obj tooltip);  // WBP_LuminaTooltip, shown
}  // namespace lumina

namespace sheet {
std::string summary(Obj overview);                    // the character page's headline
std::vector<review::Section> sections(Obj sheet);     // headline, Combat Stats, Attributes
}  // namespace sheet

namespace results {
std::string summary(Obj panel);   // the headline; remembers the panel for review
bool open();                      // the victory screen is up
void on_review(core::Command c);  // fighter: section (the headline first); line: a line in it
}  // namespace results

// Timing and feedback cues in battle, and free aim in battle and the world. (combat_cues.cpp)
namespace cues {
void set_config(const core::Config& config);  // the autoaim assist
void on_construct(Obj widget);  // a widget's Construct ran: the parry and dodge popups
void on_qte_window(Obj qte);    // WBP_HUD_QTE_C.OnAppearAnimationFinished: the QTE window opens
void frame();                   // every engine tick: attack kinds, jump counter window, free aim
void on_lamp_lit(Obj lampmaster);  // its Lamp Trial flashed one of its lamps
void reset();                   // a battle starts or ends
bool battle_aiming();            // free aim is open in battle
// While aiming in the world: mod + R1 / L1 step through the targets the shot can reach, nearest
// first ("Lamp, 12 metres"); the tone and the on-target tick then follow that one.
bool world_aiming();
void select_world_target(int step);
bool shot_clear(Obj target);  // could a free-aim shot from where the player stands hit this target?
// While aiming in battle: a line per aim point after the enemy's centre ("head, upper"), in the
// order the review lines use; empty when not aiming. Spent ones (nothing left to hit) are left out.
std::vector<std::string> aim_point_names(Obj enemy);
// The chosen aim point is kept as the target itself, since lines shift when one is spent:
// its line now (0, the centre, when none is chosen or it's spent), and choosing by line.
size_t aim_line(Obj enemy);
void choose_aim_line(Obj enemy, size_t line);
}  // namespace cues

// The game's input bindings, named for speech. (bindings.cpp)
namespace bindings {
void set_config(const core::Config& config);
std::string shown_by(Obj prompt);  // the key a WBP_ButtonBinding shows right now, named; empty if unknown
std::string shown_key(Obj input);  // the same for a WBP_InputActionBinding, the icon itself
std::string for_action(std::string_view action);  // "R1", or a keyboard key; empty if unknown
std::string for_key(std::string_view engine_key);  // "Gamepad_FaceButton_Bottom" -> "Cross"; empty if not a pad key
// A UI prompt's key for the device the game is showing prompts for: the pad key's name, or the
// keyboard key ("Escape", "Space Bar") while the game is in keyboard and mouse mode.
std::string for_prompt(std::string_view pad_key, std::string_view keyboard_key);
bool keyboard();               // the game shows keyboard and mouse prompts (CommonUI input type)
void find_input_subsystem();   // walks the object array once: call at the title screen only
std::string resolve_icon(std::string_view tag);   // for core::set_icon_resolver

// What the mod itself does in the world, on whatever the game has it on now.
enum class Deed { Jump, Sprint, Interact };
std::string_view deed_name(Deed d);
std::optional<core::Button> pad_button(Deed d);  // none if it's on nothing, or on something that isn't a button
std::string for_pad(Deed d);                     // the same, named: also "left stick up"; empty if on nothing
std::string for_deed(Deed d);                    // for the device the game shows prompts for
void tick();                                     // tells the input layer about them
int interact_key();                              // the keyboard's virtual key for it; 0 if it's on none
void watch_action(std::string_view action);      // input::watch_button for its button and key
Obj input_subsystem();                           // EnhancedInputLocalPlayerSubsystem; none until the title screen has been up
Obj live_action(std::string_view action);        // the input action, if a context that's on now has it
std::string key_words(std::string_view engine_key);  // any key: "Square", "Space Bar"; empty for None
}  // namespace bindings

// What autowalk does to the character, with a controller or without. (drive.cpp)
namespace drive {
bool can_feed();                            // the game's input system takes movement without a controller
bool ready();                               // there's a way to move the character
bool can(bindings::Deed d);                 // it's on something the mod can press
void press(bindings::Deed d, unsigned ms);
void hold(bindings::Deed d, bool down);     // run
void release();                             // whatever is pressed; the walk stick is input's
void stop_all();                            // and what the game is being fed, at once
void frame();                               // after the route's: passes its stick on
}  // namespace drive

}  // namespace e33::ui
