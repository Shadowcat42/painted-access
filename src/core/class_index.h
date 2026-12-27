// The classes the game has loaded, by name, and the background walk of its object array that keeps the
// list up to date. Looking a class up that isn't loaded used to walk the whole array, comparing names
// as text: a dozen of those came due together every minute, 0.2 to 0.6 s with the game standing still
// (2026-12-25).
#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace e33::core {

template <class Handle>
class ClassIndex {
public:
    // One found by the walk. `key` is the engine's number for the name. Of two with the same name the
    // one already known stays, unless it's gone (`good` says so).
    template <class NameOf, class Good>
    void add(uint64_t key, const Handle& h, NameOf&& name_of, Good&& good) {
        const auto [it, fresh] = by_key_.try_emplace(key, h);
        if (fresh) {
            keys_.emplace(name_of(), key);
        } else if (!(it->second == h) && !good(it->second)) {
            it->second = h;
        }
    }
    std::optional<Handle> find(std::string_view name) const {
        const auto k = keys_.find(std::string(name));
        if (k == keys_.end()) return std::nullopt;
        return by_key_.at(k->second);
    }
    // Not in the list: whether to walk everything at once for it. Only the first time it's asked for, and
    // when that hasn't just been done for another; after that the background walk finds it.
    bool walk_for(std::string_view name, uint64_t now) {
        if (!asked_.emplace(name).second) return false;
        return !walked_ || now - *walked_ > kJustWalkedMs;
    }
    void walked(uint64_t now) { walked_ = now; }
    // It was there and has gone: the next time it's asked for counts as the first.
    void gone(std::string_view name) { asked_.erase(std::string(name)); }
    size_t size() const { return by_key_.size(); }

    static constexpr uint64_t kJustWalkedMs = 1000;

private:
    std::unordered_map<uint64_t, Handle> by_key_;
    std::unordered_map<std::string, uint64_t> keys_;
    std::unordered_set<std::string> asked_;
    std::optional<uint64_t> walked_;
};

// Where the background walk is: a stretch at a time, then a rest before it begins again.
class ClassWalk {
public:
    static constexpr int32_t kStretch = 1024;  // objects between looks at the clock
    static constexpr uint64_t kRestMs = 2000;
    static constexpr uint64_t kEveryMs = 10;  // a turn at most this often, like the ground mapping

    // Whether this tick is one of its turns.
    bool turn(uint64_t now) {
        if (at_ == 0 && done_ && now - *done_ < kRestMs) return false;
        if (ran_ && now - *ran_ < kEveryMs) return false;
        ran_ = now;
        return true;
    }
    // The next stretch of `count` objects: from `first` up to `end`. The array can grow and shrink on the way.
    struct Stretch {
        int32_t first = 0, end = 0;
        bool last = false;
    };
    Stretch next(int32_t count, uint64_t now) {
        Stretch s{std::min(at_, count), std::min(at_ + kStretch, count), false};
        at_ = s.end;
        if (at_ >= count) {
            s.last = true;
            at_ = 0;
            done_ = now;
        }
        return s;
    }

private:
    int32_t at_ = 0;
    std::optional<uint64_t> ran_, done_;
};

}  // namespace e33::core
