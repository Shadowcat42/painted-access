// Marks: spots the player names and comes back to (explore mode). Each belongs to a level (the
// UWorld's name) and keeps where the player stood and which way the camera faced. Saved as text,
// one mark a line: level, x, y, z, yaw and name, separated by tabs.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace e33::core {

struct Mark {
    std::string level;
    std::string name;
    double x = 0, y = 0, z = 0;
    double yaw = 0;  // the camera's yaw when it was dropped, degrees
};

class Marks {
public:
    const std::vector<Mark>& all() const { return marks_; }
    // Indices into all() of this level's marks, in the order they were made.
    std::vector<size_t> in_level(std::string_view level) const;
    // Adds a mark; an empty or blank name becomes the next free "Mark N" in its level. Tabs and line
    // breaks in a name become spaces. Returns its index.
    size_t add(Mark m);
    void remove(size_t index);
    void rename(size_t index, std::string_view name);
    // "Mark N" with the lowest N no mark in the level is called.
    std::string default_name(std::string_view level) const;

    std::string text() const;
    // Reads text() back; lines it can't use are skipped and counted in `bad`.
    static Marks parse(std::string_view text, int* bad = nullptr);

private:
    std::vector<Mark> marks_;
};

// What the player took out of the scanner's lists and the explore sounds: one actor each, not everything
// with its name. Saved as text, one a line: level, id, x, y, z and name, separated by tabs.
struct HiddenThing {
    std::string level;
    std::string id;           // lasting_id
    double x = 0, y = 0, z = 0;  // where it was when hidden: the level may unload it when the player is far off
    std::string name;         // what it was called then
};

// The places the player knows (ui/places.cpp) are kept the same way.
class HiddenThings {
public:
    const std::vector<HiddenThing>& all() const { return things_; }
    const HiddenThing* find(std::string_view level, std::string_view id) const;
    bool any_in(std::string_view level) const;
    void add(HiddenThing t);  // again: replaces what was kept of it
    bool remove(std::string_view level, std::string_view id);

    std::string text(std::string_view what = "hidden things") const;  // `what`: for the file's first line
    static HiddenThings parse(std::string_view text, int* bad = nullptr);

private:
    std::vector<HiddenThing> things_;
};

// Numbers for people who share a name, so that one can be told from the next: "Gestral 3". A number belongs to one
// person for good, wherever the player goes. Saved as text, one a line: level, id, number and name, separated by tabs.
class NameNumbers {
public:
    struct Person {
        std::string id;  // lasting_id; empty: can't be known again, so gets no number
        std::string name;
    };
    // Everyone who can be met now, in the order they should be numbered. A name gets numbers once two are met
    // together: the game keeps a character it needs in several scenes as several actors, one shown at a time.
    // True if anything is new, so has to be saved.
    bool meet(std::string_view level, const std::vector<Person>& people);
    // What to call one: the name with their number, if they have one.
    std::string label(std::string_view level, std::string_view id, std::string_view name) const;

    size_t size() const { return entries_.size(); }
    std::string text() const;
    static NameNumbers parse(std::string_view text, int* bad = nullptr);

private:
    struct Entry {
        std::string level;
        std::string id;
        int number = 0;  // 0, with no id: the game itself has people called this name and a number
        std::string name;
    };
    std::vector<Entry> entries_;
};

// What tells one placed actor from all others, the same in every session: its own name, which the editor made
// unique ("..._C_UAID_C87F5451AA5EA6B701_1384740640"); an older plain one ("BP_Chest_Regular_2") only is within
// its part of the level, so that goes in front. Empty for one the game makes as it runs: those are numbered
// anew each time, down from 2147483647.
std::string lasting_id(std::string_view actor_name, std::string_view level_part);

}  // namespace e33::core
