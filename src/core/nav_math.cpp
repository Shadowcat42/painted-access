#include "core/nav_math.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>
#include <vector>

#include "core/message.h"
#include "core/strings.h"

namespace e33::core {

namespace {
double wrap180(double deg) {
    deg = std::fmod(deg, 360.0);
    if (deg > 180.0) deg -= 360.0;
    if (deg <= -180.0) deg += 360.0;
    return deg;
}

int sector8(double deg) {
    const double d = std::fmod(wrap180(deg) + 360.0 + 22.5, 360.0);
    return static_cast<int>(d / 45.0) % 8;
}
}  // namespace

double relative_bearing(double dx, double dy, double camera_yaw_deg) {
    const double target = std::atan2(dy, dx) * 180.0 / std::numbers::pi;
    return wrap180(target - camera_yaw_deg);
}

int direction_sector(double relative_deg) { return sector8(relative_deg); }
int compass_sector(double yaw_deg) { return sector8(yaw_deg); }

int DirectionGate::update(uint64_t /*now_ms*/, double relative_deg) {
    const int candidate = sector8(relative_deg);
    if (candidate == spoken_) return -1;
    // Change only once clearly into the next slice: a bearing wobbling on an edge flipped "ahead" and
    // "ahead right" every half second.
    if (spoken_ >= 0 && std::fabs(wrap180(relative_deg - spoken_ * 45.0)) < 22.5 + kEdgeMarginDeg) return -1;
    spoken_ = candidate;
    return candidate;
}

int snap_point(double yaw_from_north_deg, int step) {
    const double r = wrap180(yaw_from_north_deg) / 45.0;
    constexpr double kOn = 2.0 / 45.0;
    if (step < 0) return static_cast<int>(std::floor(r - kOn));
    if (step > 0) return static_cast<int>(std::ceil(r + kOn));
    return static_cast<int>(std::lround(r));
}

bool CameraTurnWatch::update(uint64_t now_ms, double yaw_deg, uint64_t look_age_ms) {
    if (!have_) {
        have_ = true;
        base_ = last_ = yaw_deg;
        moving_ = player_ = false;
        return false;
    }
    if (std::fabs(wrap180(yaw_deg - last_)) > 0.5) {
        changed_ = now_ms;
        moving_ = true;
    }
    if (moving_ && look_age_ms < kPlayerWindowMs) player_ = true;
    last_ = yaw_deg;
    if (!moving_ || now_ms - changed_ < kSettleMs) return false;
    const bool report = !player_ && std::fabs(wrap180(yaw_deg - base_)) >= kMinTurnDeg;
    base_ = yaw_deg;
    moving_ = player_ = false;
    return report;
}

int DistanceCountdown::update(double remaining_m) {
    const int step = static_cast<int>(std::floor(std::max(0.0, remaining_m) / kStepM));
    const int below = (step + 1) * kStepM;  // the multiple of 10 just above: "under 40"
    const int above = step * kStepM;        // the one just below: "past 50"
    if (said_ < 0) {
        said_ = below;
        return -1;
    }
    if (below < said_) return said_ = below;
    if (above >= said_ + kStepM) return said_ = above;
    return -1;
}

std::string describe_offset(double dx, double dy, double dz, double camera_yaw_deg, std::optional<double> compass_north) {
    const double flat_m = std::hypot(dx, dy) / 100.0;
    MessageBuilder mb;
    if (flat_m < 1.0) {
        mb.add(strings::here);
    } else {
        mb.add(strings::metres(static_cast<int>(std::lround(flat_m))));
        if (compass_north) mb.add(strings::compass_points[static_cast<size_t>(compass_sector(relative_bearing(dx, dy, *compass_north)))]);
        else mb.add(strings::directions[static_cast<size_t>(direction_sector(relative_bearing(dx, dy, camera_yaw_deg)))]);
    }
    // How far, not just which way: a chest 4 m up and one 20 m up both read "above" (2026-12-17).
    if (std::fabs(dz) > 300.0) mb.add(strings::height(static_cast<int>(std::lround(std::fabs(dz) / 100.0)), dz > 0));
    return mb.build();
}

std::string talker_name(const std::string& own, const std::vector<std::string>& speakers) {
    if (speakers.size() != 1 || own.find(speakers[0]) != std::string::npos) return own;
    return speakers[0];
}

std::string enemy_group(const std::vector<std::string>& names) {
    std::vector<std::pair<std::string, int>> groups;
    for (const auto& n : names) {
        if (n.empty()) continue;
        auto it = std::find_if(groups.begin(), groups.end(), [&](const auto& g) { return g.first == n; });
        if (it == groups.end()) groups.emplace_back(n, 1);
        else ++it->second;
    }
    MessageBuilder mb;
    for (const auto& [n, count] : groups) mb.add(strings::enemy_count(n, count));
    return mb.build();
}

double unsettled_order(double flat, double dz) { return flat + 3 * std::max(0.0, std::fabs(dz) - 300); }

std::string readable_name(std::string_view raw) {
    if (const size_t u = raw.find("_UAID_"); u != std::string_view::npos) raw = raw.substr(0, u);
    std::vector<std::string> tokens;
    std::string cur;
    for (char c : raw) {
        if (c == '_' || c == ' ') {
            if (!cur.empty()) tokens.push_back(std::move(cur));
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) tokens.push_back(std::move(cur));

    auto all_digits = [](const std::string& t) {
        for (char c : t) {
            if (!std::isdigit(static_cast<unsigned char>(c))) return false;
        }
        return true;
    };
    while (!tokens.empty() && (tokens.back() == "C" || all_digits(tokens.back()))) tokens.pop_back();
    // Naming-convention words that say nothing to a player, wherever they appear.
    auto noise = [](std::string t) {
        for (char& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return t == "bp" || t == "jrpg" || t == "npc" || t == "npcs" || t == "sm" || t == "sk" || t == "gpe" ||
               t == "abp" || t == "jrpgnpcdialog" || t == "dialog" || t == "dialogue" || t == "empty" || t == "empty3" || t == "character" || t == "camp" || t == "pawn";
    };
    std::vector<std::string> kept;
    for (auto& t : tokens) {
        if (!noise(t)) kept.push_back(t);
    }
    if (kept.empty() && !tokens.empty()) kept.push_back(tokens.back());
    tokens = std::move(kept);

    std::string out;
    for (size_t i = 0; i < tokens.size(); ++i) {
        if (!out.empty()) out += ' ';
        const std::string& t = tokens[i];
        for (size_t j = 0; j < t.size(); ++j) {
            const auto c = static_cast<unsigned char>(t[j]);
            if (j > 0 && std::isupper(c) && std::islower(static_cast<unsigned char>(t[j - 1]))) out += ' ';
            out += t[j];
        }
    }
    return out;
}

}  // namespace e33::core
