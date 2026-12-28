#include "core/scout.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace e33::core {

namespace {
constexpr double kStretch = 2000;    // cm of a stretch
constexpr double kLastBit = 1000;    // less than that past it: go all the way
constexpr size_t kMaxPlaces = 5000;  // of a sweep; those that found a way took 47,000 checks at most (offline)
constexpr int kMaxSweeps = 3;
struct Try {
    bool walk_only;
    double margin;
};
// Looking for jumps and climbs takes most of a search's checks, and a way in big squares has none.
constexpr Try kTries[] = {{true, 250}, {false, 250}, {false, 700}};

NavSettings settings() {
    NavSettings s;
    s.cell = Scout::kCell;
    s.limits.can_jump = false;
    return s;
}
}  // namespace

Scout::Scout() : map_(settings()) {}

void Scout::set_limits(const MoveLimits& l) {
    MoveLimits own = l;
    own.can_jump = false;
    map_.set_limits(own);
}

void Scout::stop() {
    stage_ = Stage::Idle;
    zooming_ = done_ = again_ = false;
    line_.clear();
    sweep_ = {};
    zoom_ = {};
    fine_ = nullptr;
}

void Scout::start(const PlanRequest& r) {
    stop();
    req_ = r;
    swept_ = 0;
    begin();
}

void Scout::begin() {
    PlanRequest r = req_;
    if (swept_) r.start = from_;
    r.survey = r.ground_only = false;
    r.strip = nullptr;
    r.loose_start = true;
    r.raw = true;
    r.max_expansions = kMaxPlaces;
    // Near enough: the last stretch goes to the goal itself.
    r.goal_radius = std::max(r.goal_radius, kCell) + 100;
    sweep_.start(map_, r);
    ++swept_;
    line_.clear();
    got_ = 0;
    stage_ = Stage::Sweep;
}

Scout::Stage Scout::sweep(WorldOracle& o) {
    if (stage_ != Stage::Sweep) return stage_;
    const auto st = sweep_.run(o);
    if (st == PlanStatus::Searching) return stage_;
    stage_ = st == PlanStatus::Found ? Stage::Line : Stage::None;
    if (stage_ == Stage::Line) line_ = sweep_.route();
    return stage_;
}

double Scout::length() const {
    double sum = 0;
    for (size_t i = 1; i < line_.size(); ++i) sum += flat_distance(line_[i - 1].pos, line_[i].pos);
    return sum;
}

double Scout::left() const {
    if (to_goal() || line_.empty()) return 0;
    double sum = 0;
    for (size_t i = got_ + 1; i < line_.size(); ++i) sum += flat_distance(line_[i - 1].pos, line_[i].pos);
    return sum + flat_distance(line_.back().pos, req_.goal);
}

void Scout::zoom(NavGrid& fine, const P3& from) {
    fine_ = &fine;
    from_ = from;
    try_ = 0;
    zooming_ = true;
    done_ = again_ = false;
}

PlanStatus Scout::run(WorldOracle& o) {
    if (!zooming_ || !fine_) return PlanStatus::Failed;
    if (stage_ == Stage::Sweep) {
        if (sweep(o) == Stage::Sweep) return PlanStatus::Searching;
        again_ = false;
    }
    if (stage_ != Stage::Line) {
        zooming_ = false;
        stage_ = Stage::None;
        return PlanStatus::Failed;
    }
    if (!again_) {
        // From the line's point nearest the start, as far as a stretch goes.
        size_t near = 0;
        double best = 1e18;
        for (size_t i = 0; i < line_.size(); ++i) {
            const P3& p = line_[i].pos;
            if (const double d = flat_distance(p, from_) + 2 * std::fabs(p.z - from_.z); d < best) best = d, near = i;
        }
        double sum = 0;
        end_ = near;
        while (end_ + 1 < line_.size() && sum < kStretch) {
            sum += flat_distance(line_[end_].pos, line_[end_ + 1].pos);
            ++end_;
        }
        double rest = 0;
        for (size_t i = end_ + 1; i < line_.size(); ++i) rest += flat_distance(line_[i - 1].pos, line_[i].pos);
        const bool whole = rest < kLastBit;
        std::vector<P3> way{from_};
        bool walked = true;
        if (whole) end_ = line_.size() - 1;
        for (size_t i = near; i <= end_; ++i) {
            way.push_back(line_[i].pos);
            if (i > near && line_[i].move != Move::Walk && line_[i].move != Move::Drop) walked = false;
        }
        if (whole) way.push_back(req_.goal);
        if (!walked && kTries[try_].walk_only) ++try_;
        PlanRequest r = req_;
        r.start = from_;
        r.survey = false;
        r.ground_only = kTries[try_].walk_only;
        r.max_expansions = 20000;
        if (!whole) {
            r.goal = line_[end_].pos;
            r.goal_radius = 150;
            r.goal_height = 100;
        }
        r.strip = std::make_shared<const Strip>(way, kTries[try_].margin);
        zoom_ = {};
        zoom_.start(*fine_, r);
        done_ = whole;
        again_ = true;
    }
    const auto st = zoom_.run(o);
    if (st == PlanStatus::Searching) return st;
    again_ = false;
    if (st == PlanStatus::Found) {
        zooming_ = false;
        got_ = end_;
        return st;
    }
    done_ = false;
    if (++try_ < static_cast<int>(std::size(kTries))) return PlanStatus::Searching;
    try_ = 0;
    if (swept_ >= kMaxSweeps) {
        zooming_ = false;
        stage_ = Stage::None;
        return PlanStatus::Failed;
    }
    // It ends there in small squares: another way round.
    const auto& got = zoom_.route();
    map_.penalize(got.empty() ? from_ : got.back().pos, 300);
    begin();
    return PlanStatus::Searching;
}

}  // namespace e33::core
