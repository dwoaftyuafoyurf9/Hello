#pragma once

#include "Macro.hpp"

#include <Geode/Geode.hpp>
#include <filesystem>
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

    // ---- options (persisted through Mod::setSavedValue) ----------------------------------
    bool noclip = false;
    double speed = 1.0;
    bool correctDrift = true;    // snap players to recorded state on each replayed press
    bool blockInput = true;      // ignore the real keyboard/touch while playing
    bool safeMode = true;        // mark attempts as test mode when cheats/macro are used
    bool showHud = true;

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
    static std::filesystem::path macroDir();
    bool saveMacro(std::string& pathOrError);
    bool loadMacro(std::filesystem::path const& path, std::string& error);
    static std::vector<std::filesystem::path> listMacros();
};

} // namespace dr
