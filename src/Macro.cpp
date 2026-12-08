#include "Macro.hpp"

#include <algorithm>
#include <cstring>

namespace dr {

namespace {

constexpr char kMagic[4] = {'T', 'E', 'T', 'O'};        // .teto, version 2
constexpr char kMagicV1[4] = {'D', 'R', 'M', '1'};      // older files, version 1 (still readable)
constexpr uint32_t kVersion = 2;
// Sanity limits so a corrupt / hostile file cannot make us allocate gigabytes.
constexpr uint32_t kMaxInputs = 5'000'000;
constexpr uint32_t kMaxCheckpoints = 5'000'000;
constexpr uint32_t kMaxString = 4096;

struct Writer {
    std::vector<uint8_t>& out;
    template <class T>
    void put(T v) {
        static_assert(std::is_trivially_copyable_v<T>);
        uint8_t buf[sizeof(T)];
        std::memcpy(buf, &v, sizeof(T));
        // little endian on every platform GD runs on; swap if ever built on big endian
        for (size_t i = 0; i < sizeof(T); ++i) out.push_back(buf[i]);
    }
    void str(std::string const& s) {
        auto len = static_cast<uint32_t>(std::min<size_t>(s.size(), kMaxString));
        put<uint32_t>(len);
        out.insert(out.end(), s.begin(), s.begin() + len);
    }
    void player(PlayerState const& p) {
        put<float>(p.x);
        put<float>(p.y);
        put<double>(p.yVel);
    }
};

struct Reader {
    std::vector<uint8_t> const& in;
    size_t pos = 0;
    bool ok = true;

    template <class T>
    T get() {
        T v{};
        if (!ok || pos + sizeof(T) > in.size()) {
            ok = false;
            return v;
        }
        std::memcpy(&v, in.data() + pos, sizeof(T));
        pos += sizeof(T);
        return v;
    }
    std::string str() {
        auto len = get<uint32_t>();
        if (!ok || len > kMaxString || pos + len > in.size()) {
            ok = false;
            return {};
        }
        std::string s(reinterpret_cast<char const*>(in.data() + pos), len);
        pos += len;
        return s;
    }
    PlayerState player() {
        PlayerState p;
        p.x = get<float>();
        p.y = get<float>();
        p.yVel = get<double>();
        return p;
    }
};

} // namespace

void Macro::truncateFrom(uint32_t frame) {
    inputs.erase(
        std::remove_if(inputs.begin(), inputs.end(), [&](Input const& i) { return i.frame >= frame; }),
        inputs.end()
    );
    checkpoints.erase(
        std::remove_if(checkpoints.begin(), checkpoints.end(), [&](Checkpoint const& c) { return c.frame >= frame; }),
        checkpoints.end()
    );
    if (totalFrames > frame) totalFrames = frame;
    completed = false;
}

size_t Macro::firstInputAtOrAfter(uint32_t frame) const {
    // inputs are appended in non-decreasing frame order, so binary search is valid
    auto it = std::lower_bound(inputs.begin(), inputs.end(), frame, [](Input const& i, uint32_t f) { return i.frame < f; });
    return static_cast<size_t>(it - inputs.begin());
}

Checkpoint const* Macro::checkpointAt(uint32_t frame) const {
    auto it = std::lower_bound(checkpoints.begin(), checkpoints.end(), frame, [](Checkpoint const& c, uint32_t f) { return c.frame < f; });
    if (it != checkpoints.end() && it->frame == frame) return &*it;
    return nullptr;
}

std::vector<uint8_t> Macro::serialize() const {
    std::vector<uint8_t> out;
    out.reserve(64 + inputs.size() * 48 + checkpoints.size() * 20);
    out.insert(out.end(), kMagic, kMagic + 4);
    Writer w{out};
    w.put<uint32_t>(kVersion);
    w.str(name);
    w.str(levelName);
    w.put<int32_t>(levelId);
    w.put<uint8_t>(platformer ? 1 : 0);
    w.put<uint8_t>(completed ? 1 : 0);
    w.put<float>(tps);
    w.put<uint32_t>(totalFrames);
    w.put<uint8_t>(windowsAnalyzed ? 2 : 0);   // 2 = current measuring algorithm

    w.put<uint32_t>(static_cast<uint32_t>(inputs.size()));
    for (auto const& i : inputs) {
        w.put<uint32_t>(i.frame);
        w.put<uint8_t>(i.button);
        w.put<uint8_t>(i.down ? 1 : 0);
        w.put<uint8_t>(i.p1Flag ? 1 : 0);
        w.player(i.p1);
        w.player(i.p2);
        w.put<uint8_t>(i.window);
    }

    w.put<uint32_t>(static_cast<uint32_t>(checkpoints.size()));
    for (auto const& c : checkpoints) {
        w.put<uint32_t>(c.frame);
        w.put<float>(c.x1);
        w.put<float>(c.y1);
        w.put<float>(c.x2);
        w.put<float>(c.y2);
    }
    return out;
}

bool Macro::deserialize(std::vector<uint8_t> const& bytes, Macro& out, std::string& error) {
    bool v2 = bytes.size() >= 8 && std::memcmp(bytes.data(), kMagic, 4) == 0;
    bool v1 = bytes.size() >= 8 && std::memcmp(bytes.data(), kMagicV1, 4) == 0;
    if (!v1 && !v2) {
        error = "Not a Teto's Replay macro (bad header)";
        return false;
    }
    Reader r{bytes, 4};
    auto version = r.get<uint32_t>();
    if (version != (v2 ? kVersion : 1u)) {
        error = "Unsupported macro version " + std::to_string(version);
        return false;
    }

    Macro m;
    m.name = r.str();
    m.levelName = r.str();
    m.levelId = r.get<int32_t>();
    m.platformer = r.get<uint8_t>() != 0;
    m.completed = r.get<uint8_t>() != 0;
    m.tps = r.get<float>();
    m.totalFrames = r.get<uint32_t>();
    if (v2) m.windowsAnalyzed = r.get<uint8_t>() == 2;   // measurements by older builds are ignored (re-measured)

    auto nInputs = r.get<uint32_t>();
    if (!r.ok || nInputs > kMaxInputs) {
        error = "Corrupt macro (input count)";
        return false;
    }
    m.inputs.reserve(nInputs);
    uint32_t prev = 0;
    for (uint32_t k = 0; k < nInputs; ++k) {
        Input i;
        i.frame = r.get<uint32_t>();
        i.button = r.get<uint8_t>();
        i.down = r.get<uint8_t>() != 0;
        i.p1Flag = r.get<uint8_t>() != 0;
        i.p1 = r.player();
        i.p2 = r.player();
        if (v2) i.window = r.get<uint8_t>();
        if (!r.ok) {
            error = "Corrupt macro (truncated inputs)";
            return false;
        }
        if (i.frame < prev) {
            error = "Corrupt macro (inputs out of order)";
            return false;
        }
        prev = i.frame;
        m.inputs.push_back(i);
    }

    auto nCheckpoints = r.get<uint32_t>();
    if (!r.ok || nCheckpoints > kMaxCheckpoints) {
        error = "Corrupt macro (checkpoint count)";
        return false;
    }
    m.checkpoints.reserve(nCheckpoints);
    for (uint32_t k = 0; k < nCheckpoints; ++k) {
        Checkpoint c;
        c.frame = r.get<uint32_t>();
        c.x1 = r.get<float>();
        c.y1 = r.get<float>();
        c.x2 = r.get<float>();
        c.y2 = r.get<float>();
        if (!r.ok) {
            error = "Corrupt macro (truncated checkpoints)";
            return false;
        }
        m.checkpoints.push_back(c);
    }

    out = std::move(m);
    return true;
}

} // namespace dr
