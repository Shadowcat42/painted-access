#include "core/attack_cue.h"

#include <algorithm>

namespace e33::core {

namespace {

struct Row {
    std::string_view name;
    uint32_t hit, hits, speed, speeds;
};

#include "core/attack_table.inc"

double speed_at(std::span<const SpeedPoint> s, double t) {
    if (s.empty()) return 1.0;
    if (t <= s.front().time) return s.front().speed;
    if (t >= s.back().time) return s.back().speed;
    const auto hi = std::upper_bound(s.begin(), s.end(), t, [](double v, const SpeedPoint& p) { return v < p.time; });
    const auto lo = hi - 1;
    const double span = hi->time - lo->time;
    return span > 0 ? lo->speed + (hi->speed - lo->speed) * (t - lo->time) / span : hi->speed;
}

}  // namespace

std::span<const Attack> all_attacks() {
    static const std::vector<Attack> attacks = [] {
        std::vector<Attack> out;
        const std::span<const TimedHit> hits(kHits);
        const std::span<const SpeedPoint> speeds(kSpeeds);
        for (const Row& r : kRows) out.push_back({r.name, hits.subspan(r.hit, r.hits), speeds.subspan(r.speed, r.speeds)});
        return out;
    }();
    return attacks;
}

const Attack* find_attack(std::string_view name) {
    const auto all = all_attacks();
    const auto it = std::lower_bound(all.begin(), all.end(), name, [](const Attack& a, std::string_view n) { return a.name < n; });
    return it != all.end() && it->name == name ? &*it : nullptr;
}

std::span<const std::string_view> timeline_attacks() { return kTimelines; }

double real_seconds(std::span<const SpeedPoint> speeds, double from, double to) {
    if (to <= from) return 0;
    if (speeds.empty()) return to - from;
    const int steps = std::clamp(static_cast<int>((to - from) / 0.005), 1, 4000);
    const double h = (to - from) / steps;
    double sum = 0;
    for (int i = 0; i < steps; ++i) sum += h / std::max(0.01, speed_at(speeds, from + h * (i + 0.5)));
    return sum;
}

std::optional<size_t> HitCues::due(double time, double lead) {
    const auto hits = attack_->hits;
    for (size_t i = 0; i < hits.size(); ++i) {
        if (done_[i]) continue;
        // Game speed is at most a few times normal, so a hit this far off can't be due.
        if (hits[i].time - time > lead * 4 + 1) return std::nullopt;
        const double left = real_seconds(attack_->speeds, time, hits[i].time);
        if (left > lead) return std::nullopt;
        done_[i] = true;
        if (left < lead / 2) continue;
        if (last_ && real_seconds(attack_->speeds, hits[*last_].time, hits[i].time) < kMinGap) continue;
        last_ = i;
        return i;
    }
    return std::nullopt;
}

bool HitCues::gradient_ahead() const {
    for (size_t i = 0; i < done_.size(); ++i) {
        if (!done_[i] && attack_->hits[i].kind == HitKind::Gradient) return true;
    }
    return false;
}

}  // namespace e33::core
