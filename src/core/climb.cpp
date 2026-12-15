#include "core/climb.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace e33::core {

namespace {

bool entry(const Hold& h) { return h.top || h.bottom; }

// Across (along the camera's right) and up from `from` to `to`.
std::pair<double, double> wall_offset(const P3& from, const P3& to, double camera_yaw) {
    const double yaw = camera_yaw * std::numbers::pi / 180.0;
    const double dx = to.x - from.x, dy = to.y - from.y;
    // The camera's right at yaw y is (-sin y, cos y): Unreal's Y is right of X.
    return {-dx * std::sin(yaw) + dy * std::cos(yaw), to.z - from.z};
}

}  // namespace

std::vector<ClimbPath> single_path_climbs(const std::vector<Hold>& holds) {
    const int n = static_cast<int>(holds.size());
    // Links both ways (the game's data has them both ways; this doesn't rely on it).
    std::vector<std::vector<int>> adj(holds.size());
    for (int i = 0; i < n; ++i) {
        for (int j : holds[i].links) {
            if (j < 0 || j >= n || j == i) continue;
            if (std::find(adj[i].begin(), adj[i].end(), j) == adj[i].end()) adj[i].push_back(j);
            if (std::find(adj[j].begin(), adj[j].end(), i) == adj[j].end()) adj[j].push_back(i);
        }
    }
    std::vector<ClimbPath> out;
    std::vector<bool> seen(holds.size());
    for (int s = 0; s < n; ++s) {
        if (seen[s]) continue;
        std::vector<int> wall{s};
        seen[s] = true;
        for (size_t k = 0; k < wall.size(); ++k) {
            for (int j : adj[wall[k]]) {
                if (!seen[j]) {
                    seen[j] = true;
                    wall.push_back(j);
                }
            }
        }
        if (wall.size() < 2) continue;
        bool chain = true;
        std::vector<int> ends, entries;
        for (int h : wall) {
            if (adj[h].size() > 2) chain = false;
            if (adj[h].size() == 1) ends.push_back(h);
            if (entry(holds[h])) entries.push_back(h);
        }
        // A chain has two ends (a ring has none); both entry holds, and no other.
        if (!chain || ends.size() != 2 || entries.size() != 2) continue;
        if (!entry(holds[ends[0]]) || !entry(holds[ends[1]])) continue;
        ClimbPath p;
        for (int prev = -1, cur = ends[0];;) {
            p.holds.push_back(cur);
            int next = -1;
            for (int j : adj[cur]) {
                if (j != prev) next = j;
            }
            if (next < 0) break;
            prev = cur;
            cur = next;
        }
        if (p.holds.size() != wall.size()) continue;
        out.push_back(p);
        std::reverse(p.holds.begin(), p.holds.end());
        out.push_back(std::move(p));
    }
    return out;
}

bool exits_up(const Hold& end) { return end.top; }

WallDir wall_dir(const P3& from, const P3& to, double camera_yaw) {
    const auto [across, up] = wall_offset(from, to, camera_yaw);
    // Clockwise from up, in 45-degree sectors.
    double deg = std::atan2(across, up) * 180.0 / std::numbers::pi;
    if (deg < 0) deg += 360;
    return static_cast<WallDir>(static_cast<int>(std::lround(deg / 45.0)) % 8);
}

std::pair<double, double> climb_stick(const P3& from, const P3& to, double camera_yaw) {
    const auto [across, up] = wall_offset(from, to, camera_yaw);
    const double len = std::hypot(across, up);
    if (len < 1) return {0, 1};
    return {across / len, up / len};
}

}  // namespace e33::core
