#include "core/explore.h"

#include <algorithm>
#include <cmath>

namespace e33::core {

double hum_dir_bearing(HumDir d) {
    switch (d) {
        case HumDir::Right: return 90;
        case HumDir::Behind: return 180;
        case HumDir::Left: return -90;
        default: return 0;
    }
}

WallVoice wall_voice(HumDir d) {
    // A fifth up ahead, a major third right, the base left, a fourth down behind.
    switch (d) {
        case HumDir::Ahead: return {0.0f, 1.5f};
        case HumDir::Right: return {1.0f, 1.26f};
        case HumDir::Left: return {-1.0f, 1.0f};
        case HumDir::Behind: return {0.0f, 0.75f};
        default: return {};
    }
}

float wall_gain(double distance, double range) {
    if (range <= 0 || distance >= range) return 0;
    const double t = 1.0 - std::max(0.0, distance) / range;  // 1 touching, 0 at the range
    return static_cast<float>(kWallMinGain + (1.0 - kWallMinGain) * t * t);
}

float ping_pitch(double bearing_deg, double rise_cm) {
    const double off = std::min(180.0, std::fabs(std::remainder(bearing_deg, 360.0)));
    const double behind = off <= 90 ? 1.0 : 1.0 - (1.0 - kBehindPitch) * (off - 90) / 90;
    const double height = std::clamp(rise_cm / 600.0, -1.0, 1.0) * kHeightPitch;
    return static_cast<float>(behind + height);
}

float ping_gain(double distance_cm, double range_cm) {
    constexpr double kNear = 300, kFar = 0.3;
    if (distance_cm <= kNear || range_cm <= kNear) return 1.0f;
    const double t = std::clamp((distance_cm - kNear) / (range_cm - kNear), 0.0, 1.0);
    return static_cast<float>(1.0 - (1.0 - kFar) * t);
}

std::optional<size_t> PingSchedule::next(uint64_t now_ms, const std::vector<uint64_t>& ids) {
    if (ids.empty() || (any_ && now_ms - at_ < interval_)) return std::nullopt;
    size_t best = 0;
    bool best_never = false;
    uint64_t best_at = UINT64_MAX;
    for (size_t i = 0; i < ids.size(); ++i) {
        const auto it = last_.find(ids[i]);
        if (it == last_.end()) {
            if (!best_never) best = i, best_never = true;  // the first never-pinged, nearest first
            continue;
        }
        if (!best_never && it->second < best_at) best = i, best_at = it->second;
    }
    last_[ids[best]] = now_ms;
    at_ = now_ms;
    any_ = true;
    // Forget things long gone, so the map doesn't grow over a long session.
    if (last_.size() > 256) std::erase_if(last_, [&](const auto& e) { return now_ms - e.second > 60000; });
    return best;
}

}  // namespace e33::core
