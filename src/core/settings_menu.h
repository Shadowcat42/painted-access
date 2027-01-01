// The in-game settings menu, as a pure model over a Config: categories of settings, the cursor,
// and what to say after each key. No Windows, no engine: the input layer turns presses into
// MenuKeys and the UI layer speaks the replies, saves the ini and applies the config.
//
// Layout: a list of categories (and Help); Confirm opens one, Back returns, Back at the top closes.
// The command categories hold groups (navigation, explore, battle, general), opened the same way.
// Up and Down move. Left and Right change a value; Confirm flips a switch or steps a value. A
// binding (a command's chord or key, or the mod button) is set by pressing it: Confirm asks for
// it, and the next press is taken, or hold for a controller button. An input another command already uses is swapped over to
// that command, so nothing is ever left doubly bound.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/config.h"

namespace e33::core {

enum class MenuKey : uint8_t { Up, Down, Left, Right, Confirm, Back, Clear };

struct MenuReply {
    std::string speech;     // empty: say nothing
    bool changed = false;   // the config changed: save and apply it
    bool closed = false;    // the menu closed itself (Back at the top)
    bool help = false;      // speak the help (the Help entry)
    bool check_updates = false;  // look for a new version now
    bool download_maps = false;  // fetch the ready-made maps now
    int play_cue = -1;      // play this sound cue (an index into strings::cue_names): the glossary
};

// What a capture is waiting for.
enum class Capture : uint8_t { None, PadButton, Key };

class SettingsMenu {
public:
    explicit SettingsMenu(Config c = default_config());

    // Starts at the top; the reply is what to say on opening.
    MenuReply open();
    MenuReply press(MenuKey k);
    // While capture() is PadButton: the controller button going down and up, and the time each frame, which
    // tell a press from a hold.
    MenuReply pad_down(Button b, uint64_t now_ms);
    MenuReply pad_up(Button b);
    MenuReply pad_time(uint64_t now_ms);
    // What that came to (the mod button cancels).
    MenuReply pad_button(Chord c);
    // While capture() is Key: the virtual key pressed (Escape cancels, Backspace unbinds).
    MenuReply key(int vk);
    // Ends a capture without change (the other device's cancel: Escape while a button is wanted).
    MenuReply cancel();

    // Each frame: how far the maps' download is, in percent, or nothing when there's none. What to say: with the cursor on
    // that entry, each further tenth, at most every 3 seconds.
    std::string map_download(std::optional<int> percent, uint64_t now_ms);

    Capture capture() const { return capture_; }
    const Config& config() const { return cfg_; }
    void set_config(const Config& c) { cfg_ = c; }

private:
    enum class Id : uint8_t {
        AnnounceLayer, ButtonNames, ModButton, HoldMs, Damage,
        AutoMoves, LedgeGuard, GuideDirections, CueVolume, ScanRange, Directions, ClimbGuide, PadCommand, KeyCommand,
        Dialogue, Subtitles, RepeatSkills, PromptTargets, CharacterSwitch, SayDistance, SaySearch, SayFacing, SayPace, SayRideCamp, SayFlags, GlossaryCue,
        Explore, ExplorePings, ExploreWalls, ExploreThings, ExplorePeople, ExploreExits, ExploreTraversal, ExploreEnemies, ExploreBreakables, ExploreWays,
        WiderWindows, PressCue, PressLead, StrikeReach, StrikePing, EnemiesStay, Awareness, JumpHelp, MapTravel, AutoAim,
        UpdateCheck, CheckNow, DownloadMaps
    };
    struct Item {
        Id id;
        Command cmd = Command::Count;
        size_t cue = 0;  // GlossaryCue: which sound
    };
    struct Category {
        std::string name;
        std::vector<Item> items;
        std::vector<Category> groups;  // after the items, if any: a level of groups, each with its items
    };

    std::string label(const Item& it) const;
    std::string value(const Item& it) const;
    std::string describe_item(size_t i) const;
    std::string describe_category(size_t i) const;
    std::string describe_group(size_t i) const;  // an entry of a category with groups: its own items, then the groups
    const Category& current() const;  // the category or group whose items are listed
    MenuReply adjust(const Item& it, int dir);
    MenuReply start_capture(const Item& it);
    MenuReply bind_pad(Command c, std::optional<Chord> b);
    MenuReply bind_key(Command c, int vk);
    MenuReply set_mod_button(Button b);

    Config cfg_;
    std::vector<Category> cats_;
    bool in_category_ = false;
    bool in_group_ = false;  // in a group's items (the category has groups)
    size_t cat_ = 0;
    size_t grp_ = 0;  // the entry in a category with groups, counted from its own items
    size_t item_ = 0;
    Capture capture_ = Capture::None;
    std::optional<Button> down_;  // the button going to be bound, while it isn't clear if it's held
    uint64_t down_at_ = 0;
    std::optional<int> download_;  // percent
    int download_said_ = -1;       // the tenth last heard, -1 with the cursor elsewhere
    uint64_t download_said_at_ = 0;
};

}  // namespace e33::core
