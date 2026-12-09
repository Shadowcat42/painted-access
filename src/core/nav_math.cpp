#include "core/nav_math.h"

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

int DirectionGate::update(uint64_t now_ms, double relative_deg) {
    const int candidate = sector8(relative_deg);
    if (candidate == spoken_ && now_ms - spoken_at_ < kRepeatMs) return -1;
    spoken_ = candidate;
    spoken_at_ = now_ms;
    return candidate;
}

std::string describe_offset(double dx, double dy, double dz, double camera_yaw_deg) {
    const double flat_m = std::hypot(dx, dy) / 100.0;
    MessageBuilder mb;
    if (flat_m < 1.0) {
        mb.add(strings::here);
    } else {
        mb.add(strings::metres(static_cast<int>(std::lround(flat_m))));
        mb.add(strings::directions[static_cast<size_t>(direction_sector(relative_bearing(dx, dy, camera_yaw_deg)))]);
    }
    if (dz > 300.0) mb.add(strings::above);
    if (dz < -300.0) mb.add(strings::below);
    return mb.build();
}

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
               t == "abp" || t == "dialog" || t == "dialogue" || t == "empty" || t == "character" || t == "camp" || t == "pawn";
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
