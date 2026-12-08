#pragma once

#include "Macro.hpp"
#include "WindowSearch.hpp"

#include <Geode/Geode.hpp>
#include <deque>
#include <string>
#include <vector>

namespace dr {

enum class Mode { Disabled, Record, Play };

struct State {
    static State& get();

    // ---- macro + run state --------------------------------------------------------------
    Macro macro;
    Mode mode = Mode::Disabled;

    // A run only counts once the level has been (re)started AFTER the mode was chosen, so frame 0
    // of the macro always lines up with frame 0 of the physics. Until then we are only "armed".
    bool active = false;

    // Physics step counter. Incremented once per GJBaseGameLayer::processCommands call, which GD
    // runs once per physics step. Speedhack / FPS / lag change how many steps run per real second,
    // never what happens inside a step, so this index is immune to all of them.
    uint32_t frame = 0;

    size_t playIdx = 0;          // next input to replay
    bool injecting = false;      // true while WE call handleButton
    bool restoredFromCheckpoint = false;

    // drift diagnostics (playback)
    uint32_t desyncCount = 0;
    float maxDrift = 0.f;
    int32_t firstDesyncFrame = -1;
    int32_t deathFrame = -1;     // physics step of the first death this attempt (-1 = alive)

    // ---- options (persisted through Mod::setSavedValue) ----------------------------------
    bool noclip = false;
    double speed = 1.0;
    bool correctDrift = true;    // snap players to recorded state on each replayed press
    bool blockInput = true;      // ignore the real keyboard/touch while playing
    bool safeMode = true;        // mark attempts as test mode when cheats/macro are used
    bool showHud = true;
    bool showHitboxes = false;
    bool frameWindows = false;   // "Auto Frame Windows": analyze on first play, then show the counter

    // ---- frame windows: display ------------------------------------------------------------
    uint32_t winCounts[kWindowBuckets] = {};   // inputs reached so far, per bucket
    void buildWindowHud(PlayLayer* pl);                  // PlayLayer::init
    void rebuildWindowDisplay(PlayLayer* pl);            // counts + markers for inputs before `frame`
    void showWindow(PlayLayer* pl, Input const& in);     // when playback reaches an input

    // ---- frame windows: analysis -------------------------------------------------------------
    // The baseline is a normal playback. Shortly before each input a game checkpoint is taken
    // (a "job"). Between real frames the driver in main.cpp restores that checkpoint and re-runs
    // the next few frames with the input shifted earlier / later (see WindowSearch).
    struct Job {
        geode::Ref<CheckpointObject> cp;
        size_t index = 0;
        uint32_t startFrame = 0;
        uint32_t endFrame = 0;     // a trial that is still alive here has "survived"
        int maxBack = 0, maxFwd = 0;
        float px = 0.f, py = 0.f;   // player position when the checkpoint was made (to verify a restore)
    };
    struct Current {
        bool has = false;
        Job job;
        WindowSearch search;
        geode::Ref<CheckpointObject> now;   // baseline state, restored when the job is done
        uint32_t baseFrame = 0;
        size_t basePlayIdx = 0;
        bool trialRunning = false;
        bool isControl = false;     // the "press nothing" control trial
        uint32_t lastFrame = 0;
        int stall = 0;
    };
    bool analyzing = false;
    geode::Ref<CheckpointObject> startCp;   // state at 0%, used to go back to the start without a restart
    bool heldNow[4] = {false, false, false, false};   // buttons the macro currently holds
    bool recHeld[4] = {false, false, false, false};   // buttons currently held while recording
    std::vector<uint8_t> anSkip;  // inputs that are not real clicks/releases
    uint32_t lastCpFrame = 0;     // frame of the most recent analysis checkpoint (diagnostic)
    uint32_t colLast = 0;         // stage A stall detection
    int colStall = 0;
    bool pendingRestart = false;  // analysis done: restart the level from the scheduler hook
    int stallTrials = 0;
    int64_t trialDeathFrame = -1; // physics step at which the game called destroyPlayer in the trial
    int restoreFails = 0;         // trials whose checkpoint load did not move the player back
    std::string restoreMsg;       // diagnostic: last restore check
    bool controlDone = false;     // the no-input control trial has been run for this analysis
    std::string controlMsg;       // its outcome (diagnostic)
    bool trialFinished = false;   // the level end was reached during a trial (= survived)
    std::deque<std::string> trialLog;   // last few trial outcomes (diagnostic HUD)
    int64_t trialInjFrame = -1;   // step at which the measured input was actually injected
    std::string lastTrial;        // diagnostic: outcome of the last trial
    uint32_t cpFails = 0;         // checkpoints the game refused to create
    bool stepping = false;       // the driver is calling the game update itself (do not drive again)
    bool anEnded = false;       // the baseline reached the end of the level; only queued jobs remain
    size_t anNext = 0;            // next input that still needs a checkpoint
    size_t anDone = 0;            // inputs fully measured
    uint32_t mismatches = 0;      // inputs the simulator could not reproduce
    int anAttempts = 0;           // baseline restarts (a dying baseline must not loop forever)
    bool anGaveUp = false;        // analysis failed for this macro; do not auto-restart it again
    std::deque<Job> jobs;
    Current cur;
    bool trialActive = false, trialDied = false;
    size_t trialIdx = 0, trialNext = 0;
    int trialShift = 0;
    uint32_t trialEnd = 0;

    void beginAnalysis();
    void abortAnalysis();
    void snapshotJobs(GJBaseGameLayer* layer);
    void runTrialInputs(GJBaseGameLayer* layer);

    void loadSettings();
    void saveSettings() const;

    // ---- engine entry points, called from the hooks --------------------------------------
    bool isCheating() const;
    void setMode(Mode m);
    void onRestart(PlayLayer* pl);                   // after PlayLayer::resetLevel
    void beforeStep(GJBaseGameLayer* layer);         // top of processCommands
    void afterStep();                                // bottom of processCommands
    bool onButton(GJBaseGameLayer* layer, bool down, int button, bool flag);  // true = pass to game
    void onLevelComplete();
    void onLeaveLevel();

    std::string hudText() const;
    std::string statusLine() const;

    // ---- files -------------------------------------------------------------------------
    // Macros live in the "macros" folder inside the mod save dir. They are tracked BY NAME (a list kept in saved
    // values) so no asp::fs::Path <-> std::string conversion is ever needed.
    std::string currentFile;                                  // entry of the loaded/saved macro ("" = unsaved)
    bool saveMacro(std::string& nameOrError);                 // returns the file name on success
    bool saveCurrent(std::string& error);                     // overwrite currentFile (or save as new)
    bool loadMacro(std::string const& fileName, std::string& error);
    // Import raw macro bytes (e.g. from a file the user picked): loads it AND stores a copy in the macros folder.
    bool importMacroBytes(std::vector<uint8_t> const& bytes, std::string& nameOrError);
    static void deleteMacro(std::string const& fileName);
    static std::vector<std::string> listMacros();             // newest first
};

} // namespace dr
