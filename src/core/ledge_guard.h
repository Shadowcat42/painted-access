// Ledge guard, as in The Last of Us Part II: walking towards a drop plays a warning and holds the
// player back at the edge. Letting go of the stick re-arms it; keeping the stick pushed for the
// delay (about 2 s) means the drop is wanted, and the guard lets the player go. Pure: the game
// thread feeds it whether the stick is pushing over an edge, and the input layer applies the block.
#pragma once

#include <cstdint>

namespace e33::core {

class LedgeGuard {
public:
    struct Out {
        bool block = false;  // hold the stick back from the edge
        bool warn = false;   // play the warning now (once per approach)
    };
    // pushing_over_edge: the stick points the character at a drop close ahead.
    Out update(uint64_t now_ms, bool pushing_over_edge, uint64_t delay_ms);
    void reset() { *this = LedgeGuard{}; }
    bool released() const { return state_ == State::Released; }

private:
    enum class State : uint8_t { Idle, Holding, Released };
    State state_ = State::Idle;
    uint64_t since_ = 0;       // when holding began
    uint64_t last_push_ = 0;   // the last update that was pushing over the edge
};

// Takes out the part of the stick (x, y) that points along (nx, ny) (a unit vector, stick space),
// so the player can still move along the edge or away from it. Values are -1..1.
void remove_stick_component(float& x, float& y, float nx, float ny);

// A key that moves the character, and the way it pushes, in stick space.
struct MoveKey {
    int vk = 0;
    float x = 0, y = 0;
    bool operator==(const MoveKey&) const = default;
};

// The same for a key, which pushes fully or not at all: whether it pushes along (nx, ny).
inline bool pushes_along(const MoveKey& k, float nx, float ny) { return k.x * nx + k.y * ny > 0.1f; }

}  // namespace e33::core
