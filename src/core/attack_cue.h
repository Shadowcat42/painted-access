// When to press dodge or parry: the assist's timing (docs/assists.md, "Dodge and parry cue").
// Attacks run on a timeline whose hit times are known from the game's data (attack_table.inc).
// Given where a timeline is now, this says which hits are due a cue.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace e33::core {

enum class HitKind : uint8_t { Normal, Jump, Gradient };

struct TimedHit {
    float time;  // seconds into the attack's timeline
    HitKind kind;
    std::string_view needs = {};  // the enemy's yes-or-no property without which this hit doesn't come
    uint8_t sword = 0;           // which of Simon's following swords strikes, from 1; 0: not one of them
};
// The timeline's own slow motion: game speed at a time, straight lines between points, and the
// first and last points' speeds before and after them.
struct SpeedPoint {
    float time, speed;
};
struct Attack {
    std::string_view name;  // the level sequence ("SEQ_Lancelier_AttackFast"), or the animation
                            // montage an enemy's own script counts from ("ENM_Volester_AttackSlow_Montage"),
                            // or one of its Blueprint timelines ("Timeline_TurretRotationWhenShooting")
    std::span<const TimedHit> hits;
    std::span<const SpeedPoint> speeds;
};

std::span<const Attack> all_attacks();  // sorted by name
const Attack* find_attack(std::string_view name);
std::span<const std::string_view> timeline_attacks();  // the names above that are Blueprint timelines

// An attack's hits with those of Simon's following swords among them: they repeat most of his hits,
// 0.4 s apart, as many times as his phase and the attack call for (BP_EnemyBattle_Simon,
// TriggerExtraHit). Empty if this attack has none in this phase.
std::vector<TimedHit> with_following_swords(const Attack& attack, int phase);

// Real seconds the timeline takes from one of its times to another (0 if `to` is not later).
double real_seconds(std::span<const SpeedPoint> speeds, double from, double to);

// One attack under way: each hit gets at most one cue.
class HitCues {
public:
    explicit HitCues(const Attack& attack) : attack_(attack), done_(attack.hits.size(), false) {}
    // Call every frame with the timeline's time. Returns the hit to cue now, if any. A hit first
    // seen with less than half the lead left gets none (too late to act on), nor one less than
    // kMinGap after the hit cued before it (the two would blur).
    std::optional<size_t> due(double time, double lead_seconds);
    // A gradient hit still to come, so its cue is still to play.
    bool gradient_ahead() const;
    const Attack& attack() const { return attack_; }
    static constexpr double kMinGap = 0.12;

private:
    Attack attack_;  // its hits must outlive this
    std::vector<bool> done_;
    std::optional<size_t> last_;
};

}  // namespace e33::core
