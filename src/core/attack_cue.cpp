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

std::vector<TimedHit> with_following_swords(const Attack& attack, int phase) {
    constexpr std::string_view kPrefix = "SEQ_Simon_Skill_";
    constexpr float kApart = 0.4f;
    if (!attack.name.starts_with(kPrefix) || attack.name.size() <= kPrefix.size()) return {};
    const char skill = attack.name[kPrefix.size()];
    const auto repeats = [&](size_t i) {
        switch (skill) {
            case '1':
            case '2':
            case '4':  // the three combos, but never the hit to jump
                return attack.hits[i].kind == HitKind::Jump ? 0 : std::clamp(phase - 1, 0, 3);
            case '3':  // the ultimate sword: its third to sixth hits
                return phase >= 4 && i >= 2 && i <= 5 ? 1 : 0;
            case '7':  // light speed: all but the last
                return phase >= 4 && i + 1 < attack.hits.size() ? 1 : 0;
            default: return 0;
        }
    };
    std::vector<TimedHit> out;
    for (size_t i = 0; i < attack.hits.size(); ++i) {
        out.push_back(attack.hits[i]);
        for (int n = 1; n <= repeats(i); ++n) out.push_back({attack.hits[i].time + kApart * n, HitKind::Normal, {}, static_cast<uint8_t>(n)});
    }
    if (out.size() == attack.hits.size()) return {};
    std::stable_sort(out.begin(), out.end(), [](const TimedHit& x, const TimedHit& y) { return x.time < y.time; });
    return out;
}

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
    const auto hits = attack_.hits;
    for (size_t i = 0; i < hits.size(); ++i) {
        if (done_[i]) continue;
        // Game speed is at most a few times normal, so a hit this far off can't be due.
        if (hits[i].time - time > lead * 4 + 1) return std::nullopt;
        const double left = real_seconds(attack_.speeds, time, hits[i].time);
        if (left > lead) return std::nullopt;
        done_[i] = true;
        if (left < lead / 2) continue;
        if (last_ && real_seconds(attack_.speeds, hits[*last_].time, hits[i].time) < kMinGap) continue;
        last_ = i;
        return i;
    }
    return std::nullopt;
}

bool HitCues::gradient_ahead() const {
    for (size_t i = 0; i < done_.size(); ++i) {
        if (!done_[i] && attack_.hits[i].kind == HitKind::Gradient) return true;
    }
    return false;
}

}  // namespace e33::core
