#include "State.hpp"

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
}

void State::saveSettings() const {
    auto* m = Mod::get();
    m->setSavedValue("noclip", noclip);
    m->setSavedValue("speed", speed);
    m->setSavedValue("correct-drift", correctDrift);
    m->setSavedValue("block-input", blockInput);
    m->setSavedValue("safe-mode", safeMode);
    m->setSavedValue("show-hud", showHud);
}

bool State::isCheating() const {
    return noclip || std::abs(speed - 1.0) > 1e-6 || (mode == Mode::Play && active);
}

// ------------------------------------------------------------------------------------------
// mode + restart handling
// ------------------------------------------------------------------------------------------

void State::setMode(Mode m) {
    if (mode == Mode::Record && m != Mode::Record && active && !macro.inputs.empty()) {
        std::string ignored;
        saveMacro(ignored);   // never lose a recording because someone pressed Disable
    }
    mode = m;
    active = false;          // armed: starts at the next level restart
    playIdx = 0;
    desyncCount = 0;
    maxDrift = 0.f;
    firstDesyncFrame = -1;
    if (m == Mode::Record) macro.clear();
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
        if (frame == 0) {
            macro.clear();
        } else {
            macro.truncateFrom(frame);   // practice-mode rewind: forget the abandoned future
        }
        macro.levelName = pl->m_level->m_levelName;
        macro.levelId = pl->m_level->m_levelID;
        macro.platformer = pl->m_level->isPlatformer();
        macro.tps = 240.f;
        macro.name = macro.levelName;

        // If a button is already held after a checkpoint restore there will be no press event
        // for it, so record one now or playback would start the segment with the button up.
        auto* base = static_cast<GJBaseGameLayer*>(pl);
        if (frame > 0 && base->m_player1) {
            for (int b = 1; b <= 3; ++b) {
                if (!base->m_player1->m_holdingButtons[b]) continue;
                Input in;
                in.frame = frame;
                in.button = static_cast<uint8_t>(b);
                in.down = true;
                in.p1Flag = true;
                snapshot(base, in.p1, in.p2);
                macro.inputs.push_back(in);
            }
        }
    } else {
        playIdx = macro.firstInputAtOrAfter(frame);
        desyncCount = 0;
        maxDrift = 0.f;
        firstDesyncFrame = -1;
    }
}

// ------------------------------------------------------------------------------------------
// per-step logic
// ------------------------------------------------------------------------------------------

void State::beforeStep(GJBaseGameLayer* layer) {
    if (!active) return;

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
    }
}

void State::afterStep() {
    if (!active) return;
    ++frame;
    if (mode == Mode::Record) macro.totalFrames = frame;
}

bool State::onButton(GJBaseGameLayer* layer, bool down, int button, bool flag) {
    if (injecting || !active) return true;

    if (mode == Mode::Play) return !blockInput;

    if (mode == Mode::Record) {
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
            auto s = fmt::format("PLAY  frame {}/{}", frame, macro.totalFrames);
            if (desyncCount > 0) {
                s += fmt::format("  DESYNC x{} (max {:.1f}, first at frame {})", desyncCount, maxDrift, firstDesyncFrame);
            }
            if (deathFrame >= 0) s += fmt::format("  DIED @ {}", deathFrame);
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
    std::string fileName = fmt::format("macros/{}_{}.drm", sanitize(macro.levelName), stamp);
    auto path = Mod::get()->getSaveDir() / fileName;
    auto res = file::writeBinary(path, macro.serialize());
    if (!res) {
        nameOrError = "Could not write macro file";
        return false;
    }
    auto list = readManifest();
    list.push_back(fileName);
    writeManifest(list);
    nameOrError = fileName;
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

} // namespace dr
