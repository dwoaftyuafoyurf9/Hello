#include "Bot.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <ctime>
#include <fstream>
#include <type_traits>

using namespace geode::prelude;

Bot& Bot::get() {
    static Bot instance;
    return instance;
}

// ------------------------------------------------------------------ settings

void Bot::loadSettings() {
    auto* m = Mod::get();
    noclip              = m->getSavedValue<bool>("noclip", false);
    speedEnabled        = m->getSavedValue<bool>("speed-enabled", false);
    speed               = static_cast<float>(m->getSavedValue<double>("speed", 1.0));
    tpsEnabled          = m->getSavedValue<bool>("tps-enabled", false);
    tps                 = static_cast<float>(m->getSavedValue<double>("tps", 240.0));
    respawnDelayEnabled = m->getSavedValue<bool>("respawn-enabled", false);
    respawnDelayMs      = m->getSavedValue<int>("respawn-ms", 1000);
    safeMode            = m->getSavedValue<bool>("safe-mode", true);
    frameCounter        = m->getSavedValue<bool>("frame-counter", true);
    autoSave            = m->getSavedValue<bool>("auto-save", true);
    ballInLevel         = m->getSavedValue<bool>("ball-in-level", true);
    ballOpacity         = m->getSavedValue<int>("ball-opacity", 220);
}

void Bot::saveSettings() {
    auto* m = Mod::get();
    m->setSavedValue<bool>("noclip", noclip);
    m->setSavedValue<bool>("speed-enabled", speedEnabled);
    m->setSavedValue<double>("speed", static_cast<double>(speed));
    m->setSavedValue<bool>("tps-enabled", tpsEnabled);
    m->setSavedValue<double>("tps", static_cast<double>(tps));
    m->setSavedValue<bool>("respawn-enabled", respawnDelayEnabled);
    m->setSavedValue<int>("respawn-ms", respawnDelayMs);
    m->setSavedValue<bool>("safe-mode", safeMode);
    m->setSavedValue<bool>("frame-counter", frameCounter);
    m->setSavedValue<bool>("auto-save", autoSave);
    m->setSavedValue<bool>("ball-in-level", ballInLevel);
    m->setSavedValue<int>("ball-opacity", ballOpacity);
}

void Bot::resetSettings() {
    noclip = false;
    speedEnabled = false;
    speed = 1.f;
    tpsEnabled = false;
    tps = 240.f;
    respawnDelayEnabled = false;
    respawnDelayMs = 1000;
    safeMode = true;
    frameCounter = true;
    autoSave = true;
    ballInLevel = true;
    ballOpacity = 220;
    applySpeed();
    saveSettings();
}

// ------------------------------------------------------------------ helpers

void Bot::applySpeed() {
    auto* director = CCDirector::get();
    if (!director) return;
    if (auto* scheduler = director->getScheduler()) {
        scheduler->setTimeScale(speedEnabled ? std::max(speed, 0.05f) : 1.f);
    }
}

bool Bot::isCheating() const {
    return noclip
        || (speedEnabled && std::abs(speed - 1.f) > 0.001f)
        || (tpsEnabled && std::abs(tps - 240.f) > 0.001f)
        || mode == BotMode::Play;
}

float Bot::effectiveTps() const {
    return tpsEnabled ? tps : 240.f;
}

size_t Bot::lowerBound(int frame) const {
    auto it = std::lower_bound(actions.begin(), actions.end(), frame,
        [](BotAction const& a, int f) { return a.frame < f; });
    return static_cast<size_t>(it - actions.begin());
}

void Bot::setMode(BotMode m) {
    // Leaving a recording: auto-save it.
    if (mode == BotMode::Record && m != BotMode::Record && !actions.empty() && autoSave) {
        auto name = saveAuto();
        if (!name.empty()) {
            Notification::create("Macro saved: " + name, NotificationIcon::Success)->show();
        }
    }

    mode = m;

    if (m == BotMode::Record) {
        actions.clear();
        cursor = 0;
        macroName.clear();
        recordedTps = effectiveTps();
    } else if (m == BotMode::Play) {
        cursor = 0;
    }

    // Restart the attempt so frame 0 lines up. GameManager holds the live PlayLayer.
    if (m != BotMode::Disabled) {
        if (auto* pl = GameManager::get()->m_playLayer) {
            pl->resetLevel();
        }
    }
}

std::string Bot::modeName() const {
    switch (mode) {
        case BotMode::Record: return "REC";
        case BotMode::Play: return "PLAY";
        default: return "IDLE";
    }
}

std::string Bot::macroInfo() const {
    if (mode == BotMode::Record) {
        return fmt::format("Recording... {} inputs", actions.size());
    }
    if (actions.empty()) return "No macro loaded";
    return fmt::format("{} ({} inputs, {} TPS)",
        macroName.empty() ? std::string("Unsaved macro") : macroName,
        actions.size(), static_cast<int>(recordedTps));
}

std::string Bot::statusLine(int frame) const {
    return fmt::format("{} | frame {} | {} inputs", modeName(), frame, actions.size());
}

// ------------------------------------------------------------------ macro files

// Mod::getSaveDir() may return asp::fs::Path on newer Geode, so convert defensively.
template <class P>
static std::filesystem::path toStdPath(P const& p) {
    if constexpr (std::is_convertible_v<P, std::filesystem::path>) {
        return p;
    } else if constexpr (requires { std::string(p.string()); }) {
        return std::filesystem::path(std::string(p.string()));
    } else if constexpr (requires { std::string(p.str()); }) {
        return std::filesystem::path(std::string(p.str()));
    } else if constexpr (requires { std::string(p.c_str()); }) {
        return std::filesystem::path(std::string(p.c_str()));
    } else if constexpr (requires { std::string(p.toString()); }) {
        return std::filesystem::path(std::string(p.toString()));
    } else {
        return std::filesystem::path(fmt::format("{}", p));
    }
}

static std::string sanitize(std::string s) {
    for (auto& c : s) {
        if (!std::isalnum(static_cast<unsigned char>(c))) c = '_';
    }
    if (s.size() > 24) s.resize(24);
    if (s.empty()) s = "level";
    return s;
}

std::filesystem::path Bot::macroDir() const {
    std::filesystem::path dir = toStdPath(Mod::get()->getSaveDir()) / "macros";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

std::vector<std::string> Bot::listMacros() const {
    std::vector<std::string> out;
    std::error_code ec;
    for (auto const& entry : std::filesystem::directory_iterator(macroDir(), ec)) {
        if (entry.is_regular_file() && entry.path().extension() == ".ccb") {
            out.push_back(geode::utils::string::pathToString(entry.path().stem()));
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool Bot::saveMacro(std::string const& name) {
    std::ofstream f(macroDir() / (name + ".ccb"));
    if (!f) return false;
    f << "CCB1 " << recordedTps << "\n";
    for (auto const& a : actions) {
        f << a.frame << ' ' << a.button << ' ' << (a.down ? 1 : 0) << ' ' << (a.player1 ? 1 : 0) << '\n';
    }
    return static_cast<bool>(f);
}

bool Bot::loadMacro(std::string const& name) {
    std::ifstream f(macroDir() / (name + ".ccb"));
    if (!f) return false;

    std::string magic;
    float fileTps = 240.f;
    if (!(f >> magic >> fileTps) || magic != "CCB1") return false;

    std::vector<BotAction> loaded;
    int frame, button, down, p1;
    while (f >> frame >> button >> down >> p1) {
        loaded.push_back({frame, button, down != 0, p1 != 0});
    }

    actions = std::move(loaded);
    macroName = name;
    cursor = 0;
    recordedTps = fileTps;

    // Match the physics rate the macro was recorded at.
    tpsEnabled = std::abs(fileTps - 240.f) > 0.001f;
    tps = fileTps;
    saveSettings();
    return true;
}

bool Bot::deleteMacro(std::string const& name) {
    std::error_code ec;
    return std::filesystem::remove(macroDir() / (name + ".ccb"), ec);
}

std::string Bot::saveAuto() {
    if (actions.empty()) return "";
    auto now = std::time(nullptr);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%m%d_%H%M%S", std::localtime(&now));
    auto name = sanitize(levelName) + "_" + buf;
    if (!saveMacro(name)) return "";
    macroName = name;
    return name;
}
