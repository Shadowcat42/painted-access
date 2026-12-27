#include "core/race.h"

#include <cmath>

namespace e33::core {

RaceNews RaceWatch::update(const RaceSeen& s) {
    RaceNews n;
    if (!s.up) {
        if (phase_ != RacePhase::None) {
            (s.finished ? n.finished : n.cancelled) = true;
            phase_ = RacePhase::None;
        }
        return n;
    }
    if (phase_ == RacePhase::None) {
        n.began = true;
        phase_ = RacePhase::Countdown;
        count_ = -1;
        gone_ = 0;
        elapsed_ = 0;
    }
    if (s.count != count_) {
        // 0 before anything was counted: made, not started.
        n.count = s.count >= 0 && s.count <= 3 && !(s.count == 0 && count_ < 0) && !s.timing;
        // "Go!" is still up when the clock starts, and may be seen only then.
        if (s.timing && s.count == 0 && count_ > 0) n.count = true;
        count_ = s.count;
    }
    if (s.timing) {
        n.started = phase_ == RacePhase::Countdown;
        phase_ = RacePhase::Running;
        elapsed_ = s.elapsed;
        while (gone_ < times_.size() && (times_[gone_] <= 0 || elapsed_ > times_[gone_])) {
            if (times_[gone_] > 0) n.past = gone_;
            ++gone_;
        }
    }
    return n;
}

bool sprint_ahead(const P3& feet, const std::vector<Waypoint>& w, size_t next, bool sprinting) {
    if (next >= w.size() || w[next].move != Move::Walk) return false;
    // At a sprint a turn takes a circle of 1.4 m (720 cm/s against a ground friction of 5), so one of 25 degrees goes
    // 13 cm wide. Letting go of the sprint slows to a run within half a metre; the rest is for the frames in between.
    constexpr double kStraight = 0.906;  // cos 25
    const double room = sprinting ? 120 : 250;
    P3 at = feet;
    double hx = 0, hy = 0, ahead = 0;
    for (size_t i = next; i < w.size(); ++i) {
        if (w[i].move != Move::Walk) return w[i].move == Move::SprintJump && w[i].runup <= 0;
        const double dx = w[i].pos.x - at.x, dy = w[i].pos.y - at.y, d = std::hypot(dx, dy);
        // Points underfoot say nothing about the way: walked past within 75 cm.
        if (d > (i == next ? 75 : 1)) {
            if ((hx != 0 || hy != 0) && (dx * hx + dy * hy) < kStraight * d) return false;
            hx = dx / d;
            hy = dy / d;
            ahead += d;
            if (ahead > room) return true;
        }
        at = w[i].pos;
    }
    return true;  // the finish: nothing to slow down for
}

}  // namespace e33::core
