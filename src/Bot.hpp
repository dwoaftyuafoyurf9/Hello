#pragma once
#include <Geode/Geode.hpp>
#include <filesystem>
#include <string>
#include <vector>

enum class BotMode { Disabled = 0, Record = 1, Play = 2 };

struct BotAction {
    int frame;
    int button;
    bool down;
    bool player1;
};

class Bot {
public:
    static Bot& get();

    // ---- macro state ----
    BotMode mode = BotMode::Disabled;
    std::vector<BotAction> actions;
    size_t cursor = 0;
    std::string macroName;
    std::string levelName = "level";
    float recordedTps = 240.f;
    bool injecting = false;

    // ---- hacks ----
    bool noclip = false;
    bool speedEnabled = false;
    float speed = 1.f;
    bool tpsEnabled = false;
    float tps = 240.f;
    bool respawnDelayEnabled = false;
    int respawnDelayMs = 1000;
    bool safeMode = true;

    // ---- extras / ui ----
    bool frameCounter = true;
    bool autoSave = true;
    bool ballInLevel = true;
    int ballOpacity = 220;

    // ---- runtime (not saved) ----
    float tpsAccum = 0.f;
    bool allowReset = false;
    bool respawnPending = false;

    void loadSettings();
    void saveSettings();
    void resetSettings();

    void setMode(BotMode m);
    void applySpeed();
    bool isCheating() const;
    float effectiveTps() const;
    size_t lowerBound(int frame) const;

    std::string modeName() const;
    std::string macroInfo() const;
    std::string statusLine(int frame) const;

    // ---- macro files ----
    std::filesystem::path macroDir() const;
    std::vector<std::string> listMacros() const;
    bool saveMacro(std::string const& name);
    bool loadMacro(std::string const& name);
    bool deleteMacro(std::string const& name);
    std::string saveAuto();
};
