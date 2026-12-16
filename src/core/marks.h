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

}  // namespace e33::core
