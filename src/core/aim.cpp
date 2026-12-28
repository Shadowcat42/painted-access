#include "core/aim.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <regex>

#include "core/strings.h"

namespace e33::core {

namespace {
constexpr double kDeg = 180.0 / std::numbers::pi;
double wrap180(double a) {
    a = std::fmod(a + 180.0, 360.0);
    if (a < 0) a += 360.0;
    return a - 180.0;
}
}  // namespace

AimOffset aim_offset(double cx, double cy, double cz, double cam_yaw, double cam_pitch, double tx, double ty, double tz) {
    const double dx = tx - cx, dy = ty - cy, dz = tz - cz;
    const double yaw = std::atan2(dy, dx) * kDeg;  // Unreal: Y is right of X, so positive yaw turns right
    const double pitch = std::atan2(dz, std::hypot(dx, dy)) * kDeg;
    return {wrap180(yaw - cam_yaw), wrap180(pitch - cam_pitch)};
}

float aim_pan(const AimOffset& o, double half_fov) {
    if (half_fov <= 0) half_fov = 45;
    return static_cast<float>(std::clamp(o.yaw / half_fov, -1.0, 1.0));
}

float aim_pitch(const AimOffset& o, double half_vfov) {
    if (half_vfov <= 0) half_vfov = 30;
    return static_cast<float>(std::pow(2.0, std::clamp(o.pitch / half_vfov, -1.0, 1.0)));
}

int aim_interval_ms(const AimOffset& o) {
    const double angle = std::min(40.0, std::hypot(o.yaw, o.pitch));
    return static_cast<int>(120 + (600 - 120) * angle / 40.0);
}

double ball_radius(double radius, double sx, double sy, double sz) {
    return radius * std::min({std::abs(sx), std::abs(sy), std::abs(sz)});
}

double capsule_radius(double radius, double sx, double sy) { return radius * std::max(std::abs(sx), std::abs(sy)); }

double box_radius(double ex, double ey, double ez, double sx, double sy, double sz) {
    return (ex * std::abs(sx) + ey * std::abs(sy) + ez * std::abs(sz)) / 3;
}

double angular_radius(double radius, double distance) {
    if (distance <= 0) return 90;
    return std::atan2(radius, distance) * kDeg;
}

bool on_point(const AimOffset& o, double angular_radius_deg, double min_deg) {
    return std::hypot(o.yaw, o.pitch) <= std::max(angular_radius_deg, min_deg);
}

Placement placement(const AimOffset& part, const AimOffset& centre) {
    const double dx = part.yaw - centre.yaw, dy = part.pitch - centre.pitch;
    const double t = std::max(0.5, std::max(std::abs(dx), std::abs(dy)) / 2);
    Placement p;
    if (dy > t) p.row = 0;
    else if (dy < -t) p.row = 2;
    if (dx < -t) p.column = 0;
    else if (dx > t) p.column = 2;
    return p;
}

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// The words that say nothing about what a part looks like, cut before matching.
std::string strip_generic(std::string_view name) {
    std::string s = lower(name);
    if (s.ends_with("_c")) s.resize(s.size() - 2);  // a class name's suffix
    for (std::string_view w : {"bp_", "freeaimtargetpart", "freeaimtarget", "freeaim", "targetpart", "weakpoint", "weakspot",
                               "external"}) {
        for (size_t at; (at = s.find(w)) != std::string::npos;) s.erase(at, w.size());
    }
    return s;
}

std::string_view word_in(const std::string& lowered) {
    for (const auto& pw : strings::part_words) {
        if (lowered.find(pw.key) != std::string::npos) return pw.word;
    }
    return {};
}

// Left or right from the name's own spelling: "Left", "_l", "L_", "armL", "LampR1", "pupil_R".
std::string_view side_in(std::string_view name) {
    const std::string l = lower(name);
    if (l.find("left") != std::string::npos) return strings::side_left;
    if (l.find("right") != std::string::npos) return strings::side_right;
    static const std::regex lower_side(R"((?:^|_)([lr])(?:_|\d|$))");
    static const std::regex camel_side(R"([a-z]([LR])\d*$)");
    std::smatch m;
    const std::string n(name);
    if (std::regex_search(l, m, lower_side)) return m[1] == "l" ? strings::side_left : strings::side_right;
    if (std::regex_search(n, m, camel_side)) return m[1] == "L" ? strings::side_left : strings::side_right;
    return {};
}

}  // namespace

const std::array<DiscPoint, kDiscPoints>& disc_points() {
    static const auto points = [] {
        std::array<DiscPoint, kDiscPoints> out{};
        size_t i = 1;
        for (const auto& [radius, n] : {std::pair{0.35, 6}, std::pair{0.65, 10}, std::pair{0.9, 14}}) {
            for (int k = 0; k < n; ++k) {
                const double a = 2 * 3.14159265358979 * k / n;
                out[i++] = {radius * std::cos(a), radius * std::sin(a)};
            }
        }
        return out;
    }();
    return points;
}

int best_showing(const std::array<bool, kDiscPoints>& shows, int before) {
    constexpr double kAround = 0.45;  // reaches the neighbours in the same ring and the next
    const auto& p = disc_points();
    std::array<int, kDiscPoints> room{};
    int best = -1;
    for (size_t i = 0; i < kDiscPoints; ++i) {
        if (!shows[i]) continue;
        int around = 0;
        bool all = true;
        for (size_t j = 0; j < kDiscPoints; ++j) {
            if (std::hypot(p[i].x - p[j].x, p[i].y - p[j].y) > kAround) continue;
            if (shows[j]) ++around;
            else all = false;
        }
        if (i == 0 && all) return 0;
        room[i] = around;
        if (best < 0 || around > room[static_cast<size_t>(best)]) best = static_cast<int>(i);
    }
    if (best >= 0 && before >= 0 && before < static_cast<int>(kDiscPoints) && shows[static_cast<size_t>(before)] &&
        room[static_cast<size_t>(before)] + 1 >= room[static_cast<size_t>(best)]) {
        return before;
    }
    return best;
}

std::string part_name(std::string_view component, std::string_view bone) {
    const std::string comp = strip_generic(component);
    std::string_view word = word_in(comp);
    std::string_view side = side_in(component);
    if (word.empty()) {
        word = word_in(lower(bone));
        if (word.empty()) return {};
        if (side.empty()) side = side_in(bone);
    } else if (side.empty()) {
        side = side_in(bone);
    }
    return side.empty() ? std::string(word) : strings::sided(side, word);
}

std::string world_target_word(std::string_view class_name) {
    const std::string cls = lower(class_name);
    for (const auto& w : strings::world_target_words) {
        if (cls.find(w.key) != std::string::npos) return std::string(w.word);
    }
    return std::string(strings::world_target_unknown);
}

}  // namespace e33::core
