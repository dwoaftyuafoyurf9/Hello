#pragma once
// Geode-free, resumable search for an input's "frame window".
//
// The game simulation is asynchronous (it runs in slices across real frames), so instead of a
// blocking loop this is a small state machine:
//
//     WindowSearch s(maxBack, maxFwd);
//     while (!s.done()) { s.report(simulateWithShift(s.nextShift())); }
//     auto r = s.result();
//
// For one input it tests shift 0 (sanity: the recorded timing itself must survive), then 1, 2, 3...
// frames EARLIER until a shift fails, then 1, 2, 3... frames LATER until a shift fails.
//     window = framesBack + framesForward + 1     (3 back + 2 forward = a 6 frame window)
// The recorded frame itself counts, so a frame-perfect input shows as 1.
// The whole search is repeated 3-5 times; it stops once the last three repeats agree.

#include <algorithm>
#include <vector>

namespace dr {

constexpr int kMaxProbe = 12;   // never probe further than this many frames each way
constexpr bool kCountRecordedFrame = true;    // the frame the input was recorded on counts too

struct WindowResult {
    int window = 0;          // 0 = unknown
    bool stable = false;     // the last two repeats agreed
    bool mismatch = false;   // shift 0 failed: the simulator could not reproduce the recording
    bool capped = false;     // a direction ended because the probe limit / neighbour input was reached,
                             // not because a shift failed: the true window may be larger ("8+")
};

class WindowSearch {
public:
    WindowSearch() = default;
    WindowSearch(int maxBack, int maxFwd, int minRepeats = 3, int maxRepeats = 5)
        : m_maxBack(std::max(0, maxBack)), m_maxFwd(std::max(0, maxFwd)),
          m_minRepeats(std::max(1, minRepeats)), m_maxRepeats(std::max(minRepeats, maxRepeats)) {}

    bool done() const { return m_done; }

    // The shift to simulate next. Negative = earlier than recorded, positive = later.
    int nextShift() const {
        switch (m_phase) {
            case Phase::Zero: return 0;
            case Phase::Back: return -(m_back + 1);
            case Phase::Fwd:  return m_fwd + 1;
        }
        return 0;
    }

    // survived = the run lived through the whole test horizon with this shift.
    void report(bool survived) {
        if (m_done) return;
        switch (m_phase) {
            case Phase::Zero:
                if (!survived) {
                    m_mismatch = m_runs.empty();   // first run: simulator problem
                    m_unstable = !m_runs.empty();  // later run: results changed between repeats
                    m_done = true;
                    return;
                }
                enterBack();
                return;
            case Phase::Back:
                if (survived && ++m_back < m_maxBack) return;
                if (survived) m_anyCapped = true;    // never failed: stopped by the limit
                enterFwd();
                return;
            case Phase::Fwd:
                if (survived && ++m_fwd < m_maxFwd) return;
                if (survived) m_anyCapped = true;
                finishRun();
                return;
        }
    }

    WindowResult result() const {
        WindowResult r;
        r.mismatch = m_mismatch;
        if (m_mismatch || m_runs.empty()) return r;
        r.window = *std::min_element(m_runs.begin(), m_runs.end());
        r.stable = !m_unstable && lastThreeAgree();
        r.capped = m_anyCapped;
        return r;
    }

private:
    enum class Phase { Zero, Back, Fwd };

    void enterBack() {
        m_phase = Phase::Back;
        if (m_maxBack <= 0) { m_anyCapped = true; enterFwd(); }
    }
    void enterFwd() {
        m_phase = Phase::Fwd;
        if (m_maxFwd <= 0) { m_anyCapped = true; finishRun(); }
    }
    void finishRun() {
        m_runs.push_back(std::max(1, m_back + m_fwd + (kCountRecordedFrame ? 1 : 0)));
        m_back = m_fwd = 0;
        m_phase = Phase::Zero;
        int n = static_cast<int>(m_runs.size());
        if ((n >= m_minRepeats && lastThreeAgree()) || n >= m_maxRepeats) m_done = true;
    }
    bool lastThreeAgree() const {
        size_t n = m_runs.size();
        return n >= 3 && m_runs[n - 1] == m_runs[n - 2] && m_runs[n - 2] == m_runs[n - 3];
    }

    int m_maxBack = 0, m_maxFwd = 0, m_minRepeats = 3, m_maxRepeats = 5;
    Phase m_phase = Phase::Zero;
    int m_back = 0, m_fwd = 0;
    std::vector<int> m_runs;
    bool m_done = false, m_mismatch = false, m_unstable = false, m_anyCapped = false;
};

// Histogram buckets used by the display: 1, 2, 3, 4, 5-6, 7-8, 9+ (shown as "9-12")
constexpr int kWindowBuckets = 7;
inline int windowBucket(int window) {
    if (window <= 4) return std::max(1, window) - 1;
    if (window <= 6) return 4;
    if (window <= 8) return 5;
    return 6;
}

} // namespace dr
