#include "State.hpp"

#include <Geode/ui/Notification.hpp>
#include <Geode/utils/file.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>

using namespace geode::prelude;

namespace dr {

State& State::get() {
    static State s;
    return s;
}

// ------------------------------------------------------------------------------------------
// settings
// ------------------------------------------------------------------------------------------

void State::loadSettings() {
    auto* m = Mod::get();
    noclip = m->getSavedValue<bool>("noclip", false);
    speed = std::clamp(m->getSavedValue<double>("speed", 1.0), 0.05, 10.0);
    correctDrift = m->getSavedValue<bool>("correct-drift", true);
    blockInput = m->getSavedValue<bool>("block-input", true);
    safeMode = m->getSavedValue<bool>("safe-mode", true);
    showHud = m->getSavedValue<bool>("show-hud", true);
    showHitboxes = m->getSavedValue<bool>("show-hitboxes", false);
    frameWindows = m->getSavedValue<bool>("frame-windows", false);
}

void State::saveSettings() const {
    auto* m = Mod::get();
    m->setSavedValue("noclip", noclip);
    m->setSavedValue("speed", speed);
    m->setSavedValue("correct-drift", correctDrift);
    m->setSavedValue("block-input", blockInput);
    m->setSavedValue("safe-mode", safeMode);
    m->setSavedValue("show-hud", showHud);
    m->setSavedValue("show-hitboxes", showHitboxes);
    m->setSavedValue("frame-windows", frameWindows);
}

bool State::isCheating() const {
    return noclip || showHitboxes || std::abs(speed - 1.0) > 1e-6 || (mode == Mode::Play && active);
}

// ------------------------------------------------------------------------------------------
// mode + restart handling
// ------------------------------------------------------------------------------------------

void State::setMode(Mode m) {
    if (mode == Mode::Record && m != Mode::Record && active && !macro.inputs.empty()) {
        std::string ignored;
        saveMacro(ignored);   // never lose a recording because someone pressed Disable
    }
    abortAnalysis();
    anGaveUp = false;
    mode = m;
    active = false;          // armed: starts at the next level restart
    playIdx = 0;
    desyncCount = 0;
    maxDrift = 0.f;
    firstDesyncFrame = -1;
    if (m == Mode::Record) {
        macro.clear();
        currentFile.clear();
    }
}

static void snapshot(GJBaseGameLayer* l, PlayerState& p1, PlayerState& p2) {
    if (l->m_player1) {
        auto pos = l->m_player1->getPosition();
        p1 = {pos.x, pos.y, l->m_player1->m_yVelocity};
    }
    if (l->m_player2) {
        auto pos = l->m_player2->getPosition();
        p2 = {pos.x, pos.y, l->m_player2->m_yVelocity};
    }
}

void State::onRestart(PlayLayer* pl) {
    deathFrame = -1;
    if (!restoredFromCheckpoint) frame = 0;
    restoredFromCheckpoint = false;

    if (mode == Mode::Disabled) return;
    active = true;

    if (mode == Mode::Record) {
        for (bool& h : recHeld) h = false;
        if (frame == 0) {
            macro.clear();
            currentFile.clear();
        } else {
            macro.truncateFrom(frame);   // practice-mode rewind: forget the abandoned future
        }
        macro.levelName = pl->m_level->m_levelName;
        macro.levelId = pl->m_level->m_levelID;
        macro.platformer = pl->m_level->isPlatformer();
        macro.tps = 240.f;
        macro.name = macro.levelName;

        // After a practice-checkpoint restore a button may already be held. The press that started
        // the hold is still in the macro (only the abandoned future was cut), so NO extra input is
        // added here - an invented press would be counted as a real input by the analysis. We only
        // remember the hold so the matching release is recorded.
        auto* base = static_cast<GJBaseGameLayer*>(pl);
        if (frame > 0 && base->m_player1) {
            for (int b = 1; b <= 3; ++b) recHeld[b] = base->m_player1->m_holdingButtons[b];
        }
    } else {
        playIdx = macro.firstInputAtOrAfter(frame);
        desyncCount = 0;
        maxDrift = 0.f;
        firstDesyncFrame = -1;

        bool needAnalysis = frameWindows && !anGaveUp && !macro.windowsAnalyzed && !macro.inputs.empty() && frame == 0;
        if (needAnalysis) {
            if (analyzing && ++anAttempts > 3) {
                // the baseline keeps dying, so the recording does not replay cleanly in this state
                abortAnalysis();
                anGaveUp = true;
                anAttempts = 0;
                Notification::create("Frame windows: macro does not replay cleanly, analysis stopped",
                                     NotificationIcon::Error, 3.f)->show();
            } else {
                if (!analyzing) anAttempts = 1;
                beginAnalysis();
            }
        } else if (analyzing) {
            abortAnalysis();
        }
        rebuildWindowDisplay(pl);
    }
}

// ------------------------------------------------------------------------------------------
// per-step logic
// ------------------------------------------------------------------------------------------

void State::beforeStep(GJBaseGameLayer* layer) {
    if (!active) return;

    if (trialActive) {            // the analyzer is re-running a few frames with a shifted input
        runTrialInputs(layer);
        return;
    }

    if (mode == Mode::Record) {
        // checkpoints of positions every kCheckpointInterval steps: lets playback prove it is in sync
        if (frame > 0 && frame % kCheckpointInterval == 0 &&
            (macro.checkpoints.empty() || macro.checkpoints.back().frame < frame)) {
            Checkpoint c;
            c.frame = frame;
            if (layer->m_player1) {
                auto p = layer->m_player1->getPosition();
                c.x1 = p.x;
                c.y1 = p.y;
            }
            if (layer->m_player2) {
                auto p = layer->m_player2->getPosition();
                c.x2 = p.x;
                c.y2 = p.y;
            }
            macro.checkpoints.push_back(c);
        }
        return;
    }

    if (mode != Mode::Play) return;

    // (analysis checkpoints are taken by the driver between steps, never inside this step)

    // 1. drift check against the recorded positions
    if (auto const* cp = macro.checkpointAt(frame); cp && layer->m_player1 && deathFrame < 0) {
        auto p = layer->m_player1->getPosition();
        float drift = std::max(std::abs(p.x - cp->x1), std::abs(p.y - cp->y1));
        if (drift > 0.5f) {
            ++desyncCount;
            if (firstDesyncFrame < 0) firstDesyncFrame = static_cast<int32_t>(frame);
        }
        maxDrift = std::max(maxDrift, drift);
    }

    // 2. replay every input scheduled for this exact step, in recorded order
    while (playIdx < macro.inputs.size() && macro.inputs[playIdx].frame <= frame) {
        auto const& in = macro.inputs[playIdx++];

        if (correctDrift && in.down) {
            if (layer->m_player1) {
                layer->m_player1->setPosition({in.p1.x, in.p1.y});
                layer->m_player1->m_yVelocity = in.p1.yVel;
            }
            if (layer->m_player2 && layer->m_gameState.m_isDualMode) {
                layer->m_player2->setPosition({in.p2.x, in.p2.y});
                layer->m_player2->m_yVelocity = in.p2.yVel;
            }
        }

        injecting = true;
        layer->handleButton(in.down, in.button, in.p1Flag);
        injecting = false;
        if (in.button < 4) heldNow[in.button] = in.down;

        // the counter only appears when playback reaches this exact input
        if (!analyzing && frameWindows && macro.windowsAnalyzed) {
            if (auto* pl = PlayLayer::get()) showWindow(pl, in);
        }
    }
}

void State::afterStep() {
    if (!active) return;
    ++frame;
    if (mode == Mode::Record) macro.totalFrames = frame;
}

bool State::onButton(GJBaseGameLayer* layer, bool down, int button, bool flag) {
    if (injecting || !active) return true;

    if (mode == Mode::Play) return !(blockInput || analyzing || trialActive);

    if (mode == Mode::Record) {
        // Only REAL clicks and releases: the game also calls handleButton itself (e.g. when a held
        // cube lands and re-jumps). Those repeat a state that is already set, so they are dropped.
        if (button < 1 || button > 3 || recHeld[button] == down) return true;
        recHeld[button] = down;
        Input in;
        in.frame = frame;
        in.button = static_cast<uint8_t>(button);
        in.down = down;
        in.p1Flag = flag;
        snapshot(layer, in.p1, in.p2);
        macro.inputs.push_back(in);
    }
    return true;
}

void State::onLevelComplete() {
    if (mode == Mode::Record && active) {
        macro.completed = true;
        macro.totalFrames = frame;
        std::string ignored;
        saveMacro(ignored);
    }
}

void State::onLeaveLevel() {
    if (mode == Mode::Record && active && !macro.inputs.empty() && !macro.completed) {
        std::string ignored;
        saveMacro(ignored);
    }
    abortAnalysis();
    active = false;
    frame = 0;
    playIdx = 0;
    restoredFromCheckpoint = false;
}

// ------------------------------------------------------------------------------------------
// text
// ------------------------------------------------------------------------------------------

std::string State::hudText() const {
    switch (mode) {
        case Mode::Disabled: return "";
        case Mode::Record:
            if (!active) return "REC armed - restart the level";
            return fmt::format("REC  frame {}  inputs {}", frame, macro.inputs.size());
        case Mode::Play: {
            if (!active) return "PLAY armed - restart the level";
            if (analyzing) {
                return fmt::format("ANALYZING frame windows  {}/{}\nbaseline f{} | queued {} | next {} | job {} | trial {} shift {} f{}/{} died {} | cpFail {} | ended {}",
                                   anDone, macro.inputs.size(), frame, jobs.size(), anNext,
                                   cur.has ? static_cast<int>(cur.job.index) : -1,
                                   trialActive ? "ON" : "off", trialShift, frame, trialEnd,
                                   trialDied ? 1 : 0, cpFails, anEnded ? 1 : 0) + "\n" + restoreMsg + "\n" + controlMsg+ [&] { std::string l; for (auto const& x : trialLog) l += "\n" + x; return l; }();
            }
            auto s = fmt::format("PLAY  frame {}/{}", frame, macro.totalFrames);
            if (desyncCount > 0) {
                s += fmt::format("  DESYNC x{} (max {:.1f}, first at frame {})", desyncCount, maxDrift, firstDesyncFrame);
            }
            if (deathFrame >= 0) s += fmt::format("  DIED @ {} (last checkpoint f{})", deathFrame, lastCpFrame);
            return s;
        }
    }
    return "";
}

std::string State::statusLine() const {
    if (macro.empty()) return "No macro loaded";
    return fmt::format("{} | {} frames | {} inputs{}", macro.name.empty() ? "macro" : macro.name,
                       macro.totalFrames, macro.inputs.size(), macro.completed ? " | complete" : "");
}

// ------------------------------------------------------------------------------------------
// files
// ------------------------------------------------------------------------------------------

static std::string sanitize(std::string s) {
    for (auto& c : s) {
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (!ok) c = '_';
    }
    if (s.empty()) s = "macro";
    if (s.size() > 40) s.resize(40);
    return s;
}

static std::vector<std::string> readManifest() {
    return Mod::get()->getSavedValue<std::vector<std::string>>("macro-files", {});
}

static void writeManifest(std::vector<std::string> const& v) {
    Mod::get()->setSavedValue("macro-files", v);
}

static void ensureMacroDir() {
    (void)file::createDirectoryAll(Mod::get()->getSaveDir() / "macros");
}

bool State::saveMacro(std::string& nameOrError) {
    if (macro.inputs.empty() && macro.totalFrames == 0) {
        nameOrError = "Nothing recorded";
        return false;
    }
    auto stamp = std::chrono::duration_cast<std::chrono::seconds>(
                     std::chrono::system_clock::now().time_since_epoch()).count();
    // entry is relative to the save dir; older entries without the folder prefix still resolve
    ensureMacroDir();
    std::string fileName = fmt::format("macros/{}_{}.teto", sanitize(macro.levelName), stamp);
    auto path = Mod::get()->getSaveDir() / fileName;
    auto res = file::writeBinary(path, macro.serialize());
    if (!res) {
        nameOrError = "Could not write macro file";
        return false;
    }
    auto list = readManifest();
    list.push_back(fileName);
    writeManifest(list);
    currentFile = fileName;
    nameOrError = fileName;
    return true;
}

bool State::saveCurrent(std::string& error) {
    if (currentFile.empty()) return saveMacro(error);
    auto path = Mod::get()->getSaveDir() / currentFile;
    auto res = file::writeBinary(path, macro.serialize());
    if (!res) {
        error = "Could not write macro file";
        return false;
    }
    return true;
}

bool State::loadMacro(std::string const& fileName, std::string& error) {
    auto path = Mod::get()->getSaveDir() / fileName;
    auto bytes = file::readBinary(path);
    if (!bytes) {
        error = "Could not read macro file";
        return false;
    }
    Macro m;
    if (!Macro::deserialize(bytes.unwrap(), m, error)) return false;
    macro = std::move(m);
    currentFile = fileName;
    anGaveUp = false;
    playIdx = 0;
    active = false;
    return true;
}

bool State::importMacroBytes(std::vector<uint8_t> const& bytes, std::string& nameOrError) {
    Macro m;
    if (!Macro::deserialize(bytes, m, nameOrError)) return false;
    macro = std::move(m);
    playIdx = 0;
    active = false;
    return saveMacro(nameOrError);   // copy into the macros folder
}

void State::deleteMacro(std::string const& fileName) {
    // Geode's file API has no remove(), so the file is emptied and dropped from the list.
    auto path = Mod::get()->getSaveDir() / fileName;
    (void)file::writeBinary(path, std::vector<uint8_t>{});
    auto list = readManifest();
    list.erase(std::remove(list.begin(), list.end(), fileName), list.end());
    writeManifest(list);
}

std::vector<std::string> State::listMacros() {
    auto list = readManifest();
    std::reverse(list.begin(), list.end());
    return list;
}

// ------------------------------------------------------------------------------------------
// frame-window analysis (the part that talks to the game is the driver in main.cpp)
// ------------------------------------------------------------------------------------------

void State::beginAnalysis() {
    abortAnalysis();
    for (auto& in : macro.inputs) in.window = 0;
    // inputs that do not change a button's state (e.g. a cube landing re-jump recorded by an older
    // build) are not real clicks/releases: never measure them
    anSkip.assign(macro.inputs.size(), 0);
    {
        bool held[4] = {false, false, false, false};
        for (size_t i = 0; i < macro.inputs.size(); ++i) {
            auto const& in = macro.inputs[i];
            if (in.button < 1 || in.button > 3 || held[in.button] == in.down) { anSkip[i] = 1; continue; }
            held[in.button] = in.down;
        }
    }
    lastCpFrame = 0;
    restoreFails = 0;
    restoreMsg.clear();
    controlDone = false;
    controlMsg.clear();
    stallTrials = 0;
    pendingRestart = false;
    colLast = 0;
    colStall = 0;
    analyzing = true;
    startCp = nullptr;
    anEnded = false;
    stepping = false;
    cpFails = 0;
    for (bool& h : heldNow) h = false;
    anNext = 0;
    anDone = 0;
    mismatches = 0;
}

void State::abortAnalysis() {
    analyzing = false;
    anEnded = false;
    startCp = nullptr;
    trialActive = false;
    trialDied = false;
    jobs.clear();
    cur = Current{};
}

// Called at the start of every baseline step: take a game checkpoint shortly before each input.
namespace {
inline bool isCubeMode(PlayerObject* p) {
    return p && !(p->m_isShip || p->m_isBird || p->m_isBall || p->m_isDart ||
                  p->m_isRobot || p->m_isSpider || p->m_isSwing);
}
// the checkpoint moment for this input has arrived (the game mode is only trustworthy then)
inline bool earliest_ok(uint32_t inFrame, int maxBack, uint32_t frame) {
    return inFrame - static_cast<uint32_t>(maxBack) <= frame;
}
}

void State::snapshotJobs(GJBaseGameLayer* layer) {
    auto* pl = PlayLayer::get();
    if (!pl) return;
    size_t n = macro.inputs.size();
    while (anNext < n) {
        if (anNext < anSkip.size() && anSkip[anNext]) { ++anNext; continue; }
        auto const& in = macro.inputs[anNext];
        uint32_t prev = anNext > 0 ? macro.inputs[anNext - 1].frame : 0;
        uint32_t next = anNext + 1 < n ? macro.inputs[anNext + 1].frame : in.frame + 60;
        if (next < in.frame) next = in.frame;

        // a shifted input may never cross its neighbours
        int maxBack = in.frame > prev ? std::min<int>(kMaxProbe, static_cast<int>(in.frame - prev) - 1) : 0;
        int maxFwd = next > in.frame ? std::min<int>(kMaxProbe, static_cast<int>(next - in.frame) - 1) : 0;
        maxBack = std::max(0, maxBack);
        maxFwd = std::max(0, maxFwd);

        // A release in cube mode does nothing, so it is not an input worth measuring.
        if (!in.down && layer && layer->m_player1) {
            if (earliest_ok(in.frame, maxBack, frame) && isCubeMode(layer->m_player1)) { ++anNext; continue; }
        }

        uint32_t earliest = in.frame - static_cast<uint32_t>(maxBack);
        if (earliest > frame) break;                          // not at that point of the run yet
        if (frame > in.frame) { ++anNext; continue; }         // already past it: leave unmeasured
        maxBack = std::min<int>(maxBack, static_cast<int>(in.frame - frame));

        Job job;
        job.cp = pl->createCheckpoint();
        if (!job.cp) { ++cpFails; ++anNext; continue; }
        if (layer && layer->m_player1) {
            job.px = layer->m_player1->getPositionX();
            job.py = layer->m_player1->getPositionY();
        }
        job.index = anNext;
        job.startFrame = frame;
        job.maxBack = maxBack;
        job.maxFwd = maxFwd;
        // survive until shortly after the next input (a mistimed jump usually kills quickly)
        // A mistimed jump often kills only a few jumps later, so look ahead over the next few inputs
        // (a short horizon made every input look like a 12 frame window).
        size_t look = std::min(anNext + 3, n - 1);
        // A jump lasts ~130 steps, so a mistimed one can only be judged after it has landed: run at
        // least 300 steps (1.25 s) past the input, and through the next few inputs.
        uint32_t horizon = std::max(in.frame + 300, macro.inputs[look].frame + 60);
        horizon = std::min(horizon, in.frame + 600);
        job.endFrame = horizon;   // NOT capped by the macro length: late inputs must still be judged
        lastCpFrame = frame;
        jobs.push_back(std::move(job));
        ++anNext;
    }
}

// Inputs during a trial: the recorded ones, except the measured input which is shifted.
void State::runTrialInputs(GJBaseGameLayer* layer) {
    while (trialNext < macro.inputs.size()) {
        auto const& in = macro.inputs[trialNext];
        int64_t scheduled = static_cast<int64_t>(in.frame) + (trialNext == trialIdx ? trialShift : 0);
        if (scheduled > static_cast<int64_t>(frame)) break;
        if (trialNext == trialIdx) trialInjFrame = frame;   // diagnostic: when the shifted input really happened
        injecting = true;
        layer->handleButton(in.down, in.button, in.p1Flag);
        injecting = false;
        ++trialNext;
    }
}

// ------------------------------------------------------------------------------------------
// frame-window display: histogram (top left) + a ring and number at each input reached
// ------------------------------------------------------------------------------------------

namespace {
constexpr ccColor3B kBucketColor[kWindowBuckets] = {
    {255, 70, 70},    // 1    red
    {255, 150, 50},   // 2    orange
    {255, 225, 70},   // 3    yellow
    {255, 255, 255},  // 4    white
    {110, 230, 120},  // 5-6  green
    {90, 200, 255},   // 7-8  light blue
    {130, 120, 255},  // 9-12 blue
};
constexpr char const* kBucketName[kWindowBuckets] = {"1:", "2:", "3:", "4:", "5-6:", "7-8:", "9-12:"};

void refreshHud(State& s, PlayLayer* pl) {
    auto* node = pl->m_uiLayer->getChildByID("dr-win"_spr);
    if (!node) return;
    node->setVisible(s.frameWindows && s.mode == Mode::Play && s.active && s.macro.windowsAnalyzed && !s.analyzing);
    for (int k = 0; k < kWindowBuckets; ++k) {
        if (auto* l = static_cast<CCLabelBMFont*>(node->getChildByTag(100 + k))) {
            l->setString(std::to_string(s.winCounts[k]).c_str());
        }
    }
}
} // namespace

void State::buildWindowHud(PlayLayer* pl) {
    auto node = CCNode::create();
    node->setID("dr-win"_spr);
    auto win = CCDirector::get()->getWinSize();
    for (int k = 0; k < kWindowBuckets; ++k) {
        float y = win.height - 34.f - (kWindowBuckets - 1 - k) * 15.f;   // 9-12 on top, 1 at the bottom
        auto name = CCLabelBMFont::create(kBucketName[k], "bigFont.fnt");
        name->setScale(0.4f);
        name->setColor(kBucketColor[k]);
        name->setAnchorPoint({0.f, 0.5f});
        name->setPosition({6.f, y});
        node->addChild(name);
        auto count = CCLabelBMFont::create("0", "bigFont.fnt");
        count->setScale(0.4f);
        count->setAnchorPoint({0.f, 0.5f});
        count->setPosition({64.f, y});
        count->setTag(100 + k);
        node->addChild(count);
    }
    node->setVisible(false);
    pl->m_uiLayer->addChild(node, 999);

    auto markers = CCNode::create();
    markers->setID("dr-markers"_spr);
    pl->m_objectLayer->addChild(markers, 1000);
}

void State::rebuildWindowDisplay(PlayLayer* pl) {
    for (auto& c : winCounts) c = 0;
    if (macro.windowsAnalyzed) {
        for (auto const& in : macro.inputs) {
            if (in.frame < frame && (in.window & 0x7F) > 0) ++winCounts[windowBucket(in.window & 0x7F)];
        }
    }
    if (auto* markers = pl->m_objectLayer->getChildByID("dr-markers"_spr)) markers->removeAllChildren();
    refreshHud(*this, pl);
}

void State::showWindow(PlayLayer* pl, Input const& in) {
    if (!in.down && isCubeMode(pl->m_player1)) return;   // a cube release is not a click: never shown/counted
    int win = in.window & 0x7F;
    bool capped = (in.window & 0x80) != 0;
    if (win == 0) return;
    int bucket = windowBucket(win);
    ++winCounts[bucket];
    refreshHud(*this, pl);

    auto* markers = pl->m_objectLayer->getChildByID("dr-markers"_spr);
    if (!markers) return;
    auto col = kBucketColor[bucket];

    // small thick ring with a thin black outline just inside and just outside it
    constexpr int segs = 32;
    constexpr float R = 10.f;
    CCPoint pts[segs];
    for (int i = 0; i < segs; ++i) {
        float a = 2.f * 3.14159265f * i / segs;
        pts[i] = ccp(R * std::cos(a), R * std::sin(a));
    }
    auto ring = CCDrawNode::create();
    ccColor4F none{0.f, 0.f, 0.f, 0.f};
    ring->drawPolygon(pts, segs, none, 6.5f, ccColor4F{0.f, 0.f, 0.f, 1.f});   // black, a hair wider than the colour
    ring->drawPolygon(pts, segs, none, 4.5f,
                      ccColor4F{col.r / 255.f, col.g / 255.f, col.b / 255.f, 1.f});   // thick colour on top
    ring->setPosition({in.p1.x, in.p1.y});
    markers->addChild(ring);

    // the number sits right next to the ring, on its left, with a small black outline
    std::string txt = std::to_string(win) + (capped ? "+" : "");
    float lx = in.p1.x - R - 6.f;
    float ly = in.p1.y + 1.f;
    constexpr float kOutline = 0.8f;
    constexpr float kScale = 0.42f;
    for (auto const& o : {ccp(kOutline, 0.f), ccp(-kOutline, 0.f), ccp(0.f, kOutline), ccp(0.f, -kOutline)}) {
        auto shadow = CCLabelBMFont::create(txt.c_str(), "bigFont.fnt");
        shadow->setScale(kScale);
        shadow->setColor({0, 0, 0});
        shadow->setAnchorPoint({1.f, 0.5f});
        shadow->setPosition({lx + o.x, ly + o.y});
        markers->addChild(shadow);
    }
    auto label = CCLabelBMFont::create(txt.c_str(), "bigFont.fnt");
    label->setScale(kScale);
    label->setColor(col);
    label->setAnchorPoint({1.f, 0.5f});
    label->setPosition({lx, ly});
    markers->addChild(label);
}

} // namespace dr
