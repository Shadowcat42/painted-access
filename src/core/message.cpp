#include "core/message.h"

#include <algorithm>

#include "core/text.h"

namespace e33::core {

MessageBuilder& MessageBuilder::add(std::string_view part) {
    std::string cleaned = clean_game_text(part);
    if (cleaned.empty()) return *this;
    if (!parts_.empty() && iequals(parts_.back(), cleaned)) return *this;
    parts_.push_back(std::move(cleaned));
    return *this;
}

MessageBuilder& MessageBuilder::add_if(bool condition, std::string_view part) {
    if (condition) add(part);
    return *this;
}

std::string MessageBuilder::build() const {
    std::string out;
    for (const auto& p : parts_) {
        if (!out.empty()) out += ", ";
        out += p;
    }
    return out;
}

std::string counted_list(const std::vector<std::string_view>& items) {
    std::vector<std::pair<std::string_view, int>> counts;
    for (std::string_view item : items) {
        if (item.empty()) continue;
        auto it = std::find_if(counts.begin(), counts.end(), [&](const auto& c) { return c.first == item; });
        if (it == counts.end()) counts.emplace_back(item, 1);
        else ++it->second;
    }
    std::string out;
    for (const auto& [item, n] : counts) {
        if (!out.empty()) out += ", ";
        if (n > 1) out += std::to_string(n) + " ";
        out += item;
    }
    return out;
}

std::string hit_list(const std::vector<std::string>& numbers, const std::vector<std::string>& words) {
    const auto word = [&](size_t i) { return i < words.size() ? words[i] : std::string(); };
    bool alike = true;
    for (size_t i = 1; i < numbers.size(); ++i) alike = alike && word(i) == word(0);
    std::string out;
    for (size_t i = 0; i < numbers.size(); ++i) {
        if (i) out += ", ";
        out += numbers[i];
        if (!alike && !word(i).empty()) out += " " + word(i);
    }
    if (alike && !numbers.empty() && !word(0).empty()) out += ", " + word(0);
    return out;
}

}  // namespace e33::core
