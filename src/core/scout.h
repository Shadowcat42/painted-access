#pragma once
// A quick way for guide: the ground is looked over in big squares first, then only a strip along the way found there in
// small ones, a stretch at a time. The first stretch takes about a tenth of what the whole search in small squares does,
// so guide sets off on it while the rest is looked at (measured offline 2026-12-28, docs/navigation.md). Big squares miss
// narrow ground, and this doesn't jump or climb on them: "no way" here means nothing.

#include <vector>

#include "core/navgrid.h"

namespace e33::core {

// The game's low passages as ways through for the map in big squares: a crawl half a metre wide falls between them. Only
// for that map; the small squares then look at the passage itself.
std::vector<Link> crawl_links(const std::vector<CrouchZone>& zones);

class Scout {
public:
    static constexpr double kCell = 150;
    Scout();

    // The map in big squares: kept between searches, forgotten along with the small one.
    NavGrid& map() { return map_; }
    void set_limits(const MoveLimits& l);

    void stop();
    void start(const PlanRequest& r);  // from r.start to its goal, by the game's own links too
    enum class Stage : uint8_t { Idle, Sweep, Line, None };  // Line: a way in big squares; None: nothing (more) to find
    Stage stage() const { return stage_; }
    Stage sweep(WorldOracle& o);
    const PlanRequest& request() const { return req_; }
    double length() const;  // of the whole line, cm
    size_t places() const { return sweep_.expansions(); }

    // The next stretch in small squares, from a place on or near the line. A stretch that isn't there in small squares is
    // gone round: the sweep looks again from there, a few times.
    void zoom(NavGrid& fine, const P3& from);
    bool zooming() const { return zooming_; }
    const P3& from() const { return from_; }  // where that stretch begins
    void rest() { zooming_ = again_ = false; }  // the line is kept
    // Searching: call again. Found: route() leads on from there. Failed: no way this way; stage() is None.
    PlanStatus run(WorldOracle& o);
    const Planner& zoomed() const { return zoom_; }
    const std::vector<Waypoint>& route() const { return zoom_.route(); }
    bool to_goal() const { return done_ && !zooming_; }  // the last stretch went all the way
    double left() const;                    // cm of the line past the last stretch found, not one still looked at

private:
    void begin();  // a try at the stretch from from_
    NavGrid map_;
    PlanRequest req_;
    Planner sweep_, zoom_;
    Stage stage_ = Stage::Idle;
    std::vector<Waypoint> line_;
    NavGrid* fine_ = nullptr;
    P3 from_;
    size_t end_ = 0;  // the line's point the stretch goes to
    size_t got_ = 0;  // the one the last stretch found went to
    bool zooming_ = false, done_ = false, again_ = false;
    int try_ = 0, swept_ = 0;
};

}  // namespace e33::core
