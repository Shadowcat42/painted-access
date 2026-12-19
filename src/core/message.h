// Builds one spoken line from parts: label, role, value, state, position.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace e33::core {

class MessageBuilder {
public:
    // Adds a part after cleaning it with clean_game_text. Empty parts are dropped, as is a part
    // equal (ignoring case) to the previous one, because widgets often repeat their label in a
    // child text block.
    MessageBuilder& add(std::string_view part);
    MessageBuilder& add_if(bool condition, std::string_view part);

    bool empty() const { return parts_.empty(); }

    // Joins parts with ", ".
    std::string build() const;

private:
    std::vector<std::string> parts_;
};

// Items with repeats counted, in the order each first appears: {"Ice", "Light", "Ice"} ->
// "2 Ice, Light". Empty items are skipped; empty result when there are none.
std::string counted_list(const std::vector<std::string_view>& items);

// Damage numbers with what each hit's popup said ("Weakness!", or empty), in order. One word for
// them all comes last ("35, 17, Weakness!"); mixed, each follows its own number ("35 Weakness!, 17").
std::string hit_list(const std::vector<std::string>& numbers, const std::vector<std::string>& words);

}  // namespace e33::core
