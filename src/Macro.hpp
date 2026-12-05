#pragma once
// Pure C++ macro data + binary format. No Geode dependency on purpose, so it can be unit-tested on a host machine.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace dr {

// A position checkpoint is stored every N physics steps so playback can detect drift.
constexpr uint32_t kCheckpointInterval = 120;

struct PlayerState {
    float x = 0.f;
    float y = 0.f;
    double yVel = 0.0;
};

// One button event. `frame` is the PHYSICS STEP index (GJGameState::m_currentProgress),
// never wall-clock time, so Speedhack / FPS / lag cannot shift it.
struct Input {
    uint32_t frame = 0;
    uint8_t button = 1;     // 1 = jump, 2 = left, 3 = right (platformer)
    bool down = false;
    bool p1Flag = true;     // raw 3rd argument of GJBaseGameLayer::handleButton, replayed verbatim
    PlayerState p1;         // snapshot of both players at the moment of the input ("frame fixes")
    PlayerState p2;
    uint8_t window = 0;     // frame window measured by the analyzer (0 = not measured)
};

struct Checkpoint {
    uint32_t frame = 0;
    float x1 = 0.f, y1 = 0.f, x2 = 0.f, y2 = 0.f;
};

struct Macro {
    std::string name;
    std::string levelName;
    int32_t levelId = 0;
    bool platformer = false;
    bool completed = false;      // level was finished while recording
    bool windowsAnalyzed = false; // every input has a measured frame window
    float tps = 240.f;           // physics ticks per second used while recording
    uint32_t totalFrames = 0;    // total physics steps of the whole run  <-- the "full proof" frame count
    std::vector<Input> inputs;
    std::vector<Checkpoint> checkpoints;

    bool empty() const { return inputs.empty() && totalFrames == 0; }
    void clear() { *this = Macro{}; }

    // Drop everything recorded at or after `frame` (used when a practice checkpoint rewinds the run).
    void truncateFrom(uint32_t frame);
    // Index of the first input whose frame >= `frame` (inputs.size() if none).
    size_t firstInputAtOrAfter(uint32_t frame) const;
    Checkpoint const* checkpointAt(uint32_t frame) const;

    std::vector<uint8_t> serialize() const;
    static bool deserialize(std::vector<uint8_t> const& bytes, Macro& out, std::string& error);
};

} // namespace dr
