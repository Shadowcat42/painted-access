#include "core/places.h"

namespace e33::core {

std::string NearestPlace::update(const std::vector<std::pair<std::string, double>>& places) {
    const std::pair<std::string, double>*best = nullptr, *now = nullptr;
    for (const auto& p : places) {
        if (!best || p.second < best->second) best = &p;
        if (p.first == current_ && (!now || p.second < now->second)) now = &p;
    }
    if (!best || best->first == current_) return {};
    if (now && best->second + margin > now->second) return {};
    if (now && best->second > range) return {};  // not near it yet
    const bool say = now && best->second > at;
    current_ = best->first;
    return say ? current_ : std::string();
}

}  // namespace e33::core
