#include "core/message.h"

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

}  // namespace e33::core
