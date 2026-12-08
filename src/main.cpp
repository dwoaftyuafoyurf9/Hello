#include "State.hpp"
#include "DarkPopup.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/CCScheduler.hpp>
#include <Geode/modify/CheckpointObject.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <chrono>

using namespace geode::prelude;

static bool isPlayLayerInstance(GJBaseGameLayer* l) {
    auto* pl = PlayLayer::get();
    return pl && static_cast<GJBaseGameLayer*>(pl) == l;
}

$execute {
    dr::State::get().loadSettings();
}

// ------------------------------------------------------------------------------------------
// The physics step: this is where frames are counted and inputs are replayed / recorded.
// GJBaseGameLayer::processCommands runs once per physics step (240 / s at default TPS).
// ------------------------------------------------------------------------------------------
bool runAnalysisTick(PlayLayer* pl);   // defined after DRPlayLayer

class $modify(DRBaseLayer, GJBaseGameLayer) {
    // GD 2.2091 signature. Half ticks are NOT physics steps, so they never advance the frame
    // counter (assumption: the game also calls this for half ticks - see README).
    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        if (isHalfTick || !isPlayLayerInstance(this)) {
            return GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
        }

        auto& s = dr::State::get();
        s.beforeStep(this);
        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
        s.afterStep();

        // HUD refresh (cheap: only every 6th step)
        if (s.frame % 6 == 0) {
            if (auto* pl = PlayLayer::get()) {
                if (auto* hud = static_cast<CCLabelBMFont*>(pl->m_uiLayer->getChildByID("dr-hud"_spr))) {
                    hud->setString(s.hudText().c_str());
                    hud->setVisible(s.showHud && s.mode != dr::Mode::Disabled);
                }
            }
        }
    }

    // Show Hitboxes: GD draws hitboxes when the "Show Hitboxes" game variable (0166) is on.
    // Turn it on only for the duration of GD's own draw call, so the user's setting is never changed.
    void updateDebugDraw() {
        if (!dr::State::get().showHitboxes || !isPlayLayerInstance(this)) {
            return GJBaseGameLayer::updateDebugDraw();
        }
        auto* gm = GameManager::get();
        bool previous = gm->getGameVariable("0166");
        gm->setGameVariable("0166", true);
        GJBaseGameLayer::updateDebugDraw();
        gm->setGameVariable("0166", previous);
    }

    void handleButton(bool down, int button, bool isPlayer1) {
        if (!isPlayLayerInstance(this)) return GJBaseGameLayer::handleButton(down, button, isPlayer1);

        if (!dr::State::get().onButton(this, down, button, isPlayer1)) return;
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }
};

// ------------------------------------------------------------------------------------------
// Frame bookkeeping for practice-mode checkpoints
// ------------------------------------------------------------------------------------------
class $modify(DRCheckpoint, CheckpointObject) {
    struct Fields {
        uint32_t frame = 0;
    };
};

class $modify(DRPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;

        auto& s = dr::State::get();
        s.frame = 0;
        s.active = false;
        s.restoredFromCheckpoint = false;

        auto hud = CCLabelBMFont::create("", "bigFont.fnt");
        hud->setID("dr-hud"_spr);
        hud->setScale(0.35f);
        hud->setAnchorPoint({0.f, 1.f});
        hud->setOpacity(170);
        hud->setColor({160, 140, 255});
        auto win = CCDirector::get()->getWinSize();
        hud->setPosition({6.f, win.height - 6.f});
        hud->setZOrder(1000);
        m_uiLayer->addChild(hud);

        s.buildWindowHud(this);
        return true;
    }

    void resetLevel() {
        auto& s = dr::State::get();
        s.restoredFromCheckpoint = false;
        PlayLayer::resetLevel();   // may call loadFromCheckpoint(), which sets the flag + frame
        s.onRestart(this);

        // Safe mode: cheats or a macro in use -> this attempt will not save progress.
        if (s.safeMode && s.isCheating()) m_isTestMode = true;
    }

    void storeCheckpoint(CheckpointObject* cp) {
        PlayLayer::storeCheckpoint(cp);
        if (cp) static_cast<DRCheckpoint*>(cp)->m_fields->frame = dr::State::get().frame;
    }

    void loadFromCheckpoint(CheckpointObject* cp) {
        PlayLayer::loadFromCheckpoint(cp);
        if (cp) {
            auto& s = dr::State::get();
            s.frame = static_cast<DRCheckpoint*>(cp)->m_fields->frame;
            s.restoredFromCheckpoint = true;
        }
    }

    void destroyPlayer(PlayerObject* player, GameObject* obj) {
        // noclip, but never swallow the anti-cheat spike (it exists to catch exactly this)
        auto& s = dr::State::get();
        // frame-window trial: note the death, but swallow it so the real attempt is never affected
        if (s.trialActive && obj != m_anticheatSpike) {
            if (!s.trialDied) s.trialDeathFrame = s.frame;   // the exact step the game killed the player
            s.trialDied = true;
            return;
        }
        if (s.noclip && obj != m_anticheatSpike) return;
        // GD calls destroyPlayer with its hidden anti-cheat spike at the start of every attempt;
        // that is not a real death, so it must not count.
        if (s.active && s.deathFrame < 0 && obj != m_anticheatSpike) s.deathFrame = static_cast<int32_t>(s.frame);
        PlayLayer::destroyPlayer(player, obj);
    }

    void levelComplete() {
        auto& s = dr::State::get();
        // The analysis baseline reached the end: do NOT show the end screen (that froze the
        // analysis on "Analyzing"). Mark the baseline as finished; the driver finishes the queued
        // jobs, saves, and restarts the level.
        if (s.analyzing) {
            if (s.trialActive) s.trialFinished = true;   // a trial reached the level end: it survived
            else if (!s.cur.trialRunning) s.anEnded = true;
            return;
        }
        s.onLevelComplete();
        PlayLayer::levelComplete();
    }

    // ---------------------------------------------------------------------------------------
    // Frame-window analysis driver.
    //
    // While `analyzing`, the baseline is a normal playback. Whenever a job is waiting we freeze
    // the baseline (we simply do not call the real update), and spend a few milliseconds per real
    // frame on trials:  restore the checkpoint taken shortly before the input -> run the game
    // forward with the input shifted -> did the player survive?  When a job is finished the
    // baseline state is restored from a second checkpoint and playback continues.
    // ---------------------------------------------------------------------------------------
    // Called every real frame from the GJBaseGameLayer::update hook (the PlayLayer::update hook
    // was never reached on this build, which is what left the analysis stuck).
    // Returns true when the baseline must stay frozen this frame.
public:
    bool analysisTick() {
        auto& s = dr::State::get();
        if (!(s.analyzing && s.mode == dr::Mode::Play && s.active)) return false;
        bool frozen = driveAnalysis();
        if (s.analyzing) refreshHud();   // the HUD must not wait for processCommands
        return frozen;
    }

    void refreshHud() {
        auto& s = dr::State::get();
        if (auto* hud = static_cast<CCLabelBMFont*>(m_uiLayer->getChildByID("dr-hud"_spr))) {
            hud->setString(s.hudText().c_str());
            hud->setVisible(s.showHud);
        }
    }

    // make the player's held buttons match the macro just before input index `upto`
    void syncHolds(size_t upto) {
        auto& s = dr::State::get();
        if (!m_player1) return;
        bool held[4] = {false, false, false, false};
        for (size_t k = 0; k < upto && k < s.macro.inputs.size(); ++k) {
            auto const& in = s.macro.inputs[k];
            if (in.button < 4) held[in.button] = in.down;
        }
        for (int b = 1; b <= 3; ++b) {
            if (m_player1->m_holdingButtons[b] != held[b]) {
                s.injecting = true;
                GJBaseGameLayer::handleButton(held[b], b, true);
                s.injecting = false;
            }
        }
    }

    // returns false when the saved state could not be restored (the analysis is then aborted)
    bool beginTrial(int shift) {
        auto& s = dr::State::get();
        auto& job = s.cur.job;
        // GD may only honour a checkpoint load in practice mode, so it is switched on just for the call
        bool practice = m_isPracticeMode;
        m_isPracticeMode = true;
        PlayLayer::loadFromCheckpoint(job.cp);   // the original: our own hook must not see this
        m_isPracticeMode = practice;
        if (m_player1) {
            float x = m_player1->getPositionX(), y = m_player1->getPositionY();
            s.restoreMsg = fmt::format("restore job {}: saved x{:.0f} y{:.1f} -> now x{:.0f} y{:.1f}", job.index,
                                       job.px, job.py, x, y);
            if (std::abs(x - job.px) > 3.f || std::abs(y - job.py) > 3.f) {
                // the player is NOT where the checkpoint was taken: every result would be meaningless
                if (++s.restoreFails >= 3) {
                    abortWith(fmt::format("Frame windows: the game does not restore saved states in this build (saved x{:.0f}, got x{:.0f}); analysis stopped",
                                          job.px, x));
                    return false;
                }
            }
        }
        this->updateCamera(1.f / 60.f);          // objects around the player must be active for collisions
        s.frame = job.startFrame;
        syncHolds(job.index);
        s.trialActive = true;
        s.trialDied = false;
        s.trialDeathFrame = -1;
        s.trialInjFrame = -1;
        s.trialFinished = false;
        s.trialIdx = job.index;
        s.trialNext = job.index;
        s.trialShift = shift;
        s.trialEnd = job.endFrame;
        s.cur.trialRunning = true;
        s.cur.lastFrame = s.frame;
        s.cur.stall = 0;
        return true;
    }

    void finishJob() {
        auto& s = dr::State::get();
        auto result = s.cur.search.result();
        if (result.mismatch) ++s.mismatches;
        if (s.cur.job.index < s.macro.inputs.size()) {
            s.macro.inputs[s.cur.job.index].window =
                result.mismatch ? 0
                                : static_cast<uint8_t>(std::clamp(result.window, 1, 127) | (result.capped ? 0x80 : 0));
        }
        s.trialActive = false;
        ++s.anDone;
        s.cur = dr::State::Current{};
    }

    void abortWith(std::string const& why) {
        auto& s = dr::State::get();
        s.abortAnalysis();
        s.anGaveUp = true;
        Notification::create(why, NotificationIcon::Error, 3.f)->show();
    }

    void finishAnalysis() {
        auto& s = dr::State::get();
        s.analyzing = false;
        s.anEnded = false;
        s.macro.windowsAnalyzed = true;
        std::string err;
        bool saved = s.saveCurrent(err);
        size_t n = s.macro.inputs.size();
        size_t measured = 0;
        for (auto const& in : s.macro.inputs) if (in.window > 0) ++measured;
        std::string msg = fmt::format("Frame windows ready: {} of {} inputs measured", measured, n);
        if (s.cpFails > 0) msg += fmt::format(" ({} checkpoints failed)", s.cpFails);
        if (s.mismatches > 0) msg += fmt::format(" ({} could not be reproduced)", s.mismatches);
        if (!saved) msg += " - could not save: " + err;
        Notification::create(msg, s.mismatches * 2 > n ? NotificationIcon::Warning : NotificationIcon::Success, 4.f)->show();
        // Return to frame 0 with the game's OWN restart (the same thing pressing restart does), so
        // the level is rebuilt cleanly - the trials mutate level state, and loading a saved state
        // left the player dying at frame 1. It runs from the scheduler hook, outside the game's
        // update, on the next frame.
        s.pendingRestart = true;
        s.jobs.clear();
        s.cur = dr::State::Current{};
    }

    // returns true when the baseline must stay frozen this real frame
    bool driveAnalysis() {
        auto& s = dr::State::get();
        auto& cur = s.cur;


        // Phase 1: the baseline plays the whole level UNINTERRUPTED (it is never restored from a
        // checkpoint, so it cannot desync); snapshotJobs only takes checkpoints along the way.
        // Phase 2 (below): once the end is reached, the trials run from those checkpoints.
        // Start counting as soon as every input has its checkpoint (no more inputs to come): the
        // level is still alive then. Waiting for the level END left the game in its "level
        // complete" state, where it no longer steps, so the trials never advanced.
        bool reachedEnd = s.anEnded || s.anNext >= s.macro.inputs.size();
        if (!reachedEnd) {
            // STAGE A - collect checkpoints. The macro plays through the SAME beforeStep code as a
            // normal playback (nothing extra happens inside the physics step any more). Between
            // single physics steps - never inside one - we ask the game to save a state before each
            // input. The game is stepped by this loop, one 1/240 s update at a time.
            auto t0 = std::chrono::steady_clock::now();
            while (std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(8)) {
                s.snapshotJobs(this);
                if (s.anNext >= s.macro.inputs.size() || s.anEnded) break;

                s.stepping = true;
                PlayLayer::update(1.f / 240.f);
                s.stepping = false;

                if (s.deathFrame >= 0) {
                    abortWith(fmt::format("Frame windows: the macro died at frame {} (last checkpoint f{}); analysis stopped",
                                          s.deathFrame, s.lastCpFrame));
                    return false;
                }
                if (s.frame == s.colLast) {
                    if (++s.colStall > 2000) {
                        abortWith(fmt::format("Frame windows: collecting - the game stopped advancing at frame {} (dead {}), analysis stopped",
                                              s.frame, (m_player1 && m_player1->m_isDead) ? 1 : 0));
                        return false;
                    }
                } else {
                    s.colStall = 0;
                    s.colLast = s.frame;
                }
            }
            this->updateCamera(1.f / 60.f);
            return true;   // the game is driven by this loop, not by the scheduler
        }

        if (!cur.has) {
            if (s.jobs.empty()) {
                finishAnalysis();   // everything measured: jump back to frame 0
                return true;
            }
            cur.job = std::move(s.jobs.front());
            s.jobs.pop_front();
            cur.search = dr::WindowSearch(cur.job.maxBack, cur.job.maxFwd, 3, 5);
            cur.trialRunning = false;
            cur.has = true;
        }

        auto start = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - start < std::chrono::milliseconds(8)) {
            if (!cur.trialRunning) {
                if (!s.controlDone) {
                    // CONTROL trial: the measured input is never pressed (shift 100000). The player
                    // must then die somewhere; if it survives, deaths/collisions do not work inside
                    // trials and every measured window would be meaningless.
                    cur.isControl = true;
                    if (!beginTrial(100000)) return false;
                } else {
                    if (cur.search.done()) {
                        finishJob();
                        return true;
                    }
                    if (!beginTrial(cur.search.nextShift())) return false;
                }
            }

            s.stepping = true;               // our update hook must let this call straight through
            PlayLayer::update(1.f / 60.f);   // a few physics steps
            s.stepping = false;

            if (s.frame == cur.lastFrame) {
                if (++cur.stall > 200) {
                    // the game does not step any more: the player is dead by a path we do not
                    // intercept (some game modes). Count the trial as a death and carry on.
                    if (++s.stallTrials > 40) {
                        abortWith(fmt::format("Frame windows: testing input {} - the game stopped advancing (frame {}, dead {}), analysis stopped",
                                              cur.job.index, s.frame, (m_player1 && m_player1->m_isDead) ? 1 : 0));
                        return false;
                    }
                    s.trialDied = true;
                    cur.stall = 0;
                }
            } else {
                cur.stall = 0;
                cur.lastFrame = s.frame;
            }

            // second way to notice a death: the game's own dead flag (in case destroyPlayer was not
            // the path that killed the player in this game mode)
            if (!s.trialDied && m_player1 && m_player1->m_isDead) {
                s.trialDeathFrame = s.frame;
                s.trialDied = true;
            }

            if (s.trialDied || s.trialFinished || s.frame >= s.trialEnd) {
                s.lastTrial = fmt::format("input {} (f{}) shift {:+d} injected f{}: {} f{} (end f{})", cur.job.index,
                                          s.macro.inputs[cur.job.index].frame, s.trialShift, s.trialInjFrame,
                                          s.trialDied ? "DIED at" : "survived to",
                                          s.trialDied ? s.trialDeathFrame : static_cast<int64_t>(s.frame), s.trialEnd);
                if (m_player1) {
                    s.lastTrial += fmt::format(" | player x{:.0f} y{:.1f} dead{}", m_player1->getPositionX(),
                                               m_player1->getPositionY(), m_player1->m_isDead ? 1 : 0);
                }
                s.trialLog.push_back(s.lastTrial);
                if (s.trialLog.size() > 4) s.trialLog.pop_front();
                if (cur.isControl) {
                    cur.isControl = false;
                    s.controlDone = true;
                    s.controlMsg = s.trialDied ? "control (no input): player DIED - collisions work in trials"
                                               : "control (no input): player SURVIVED - collisions/deaths do NOT work in trials!";
                    if (!s.trialDied) {
                        Notification::create("Frame windows: with NO input the player survived the test. Deaths are not detected inside tests, so results are unreliable.",
                                             NotificationIcon::Warning, 5.f)->show();
                    }
                } else {
                    cur.search.report(!s.trialDied);
                }
                s.trialActive = false;
                cur.trialRunning = false;
            }
        }
        this->updateCamera(1.f / 60.f);   // keep the camera on the player so the trials are visible
        return true;
    }

    void onQuit() {
        dr::State::get().onLeaveLevel();
        PlayLayer::onQuit();
    }
};

bool runAnalysisTick(PlayLayer* pl) {
    return static_cast<DRPlayLayer*>(pl)->analysisTick();
}

// ------------------------------------------------------------------------------------------
// Speedhack: scale the scheduler delta. Physics still runs whole steps, so the frame counter
// stays exact whatever the speed is.
// ------------------------------------------------------------------------------------------
class $modify(DRScheduler, CCScheduler) {
    void update(float dt) {
        auto& s = dr::State::get();
        // frame-window analysis is driven from here: this hook is known to run every frame, and
        // it adds no extra hook on the game's own update (which broke normal playback)
        if (s.pendingRestart) {
            s.pendingRestart = false;
            if (auto* pl = PlayLayer::get()) pl->resetLevel();
        }
        if (s.analyzing && !s.stepping) {
            if (auto* pl = PlayLayer::get()) {
                if (runAnalysisTick(pl)) return;   // game frozen this frame while trials run
            }
        }
        // frame-window analysis runs the baseline at 3x (trials call PlayLayer::update directly
        // with a fixed step, so they are unaffected)
        // DIAGNOSTIC: 0 = keep the user's own speed during analysis; set to 3.0 for the 3x baseline.
        constexpr double kAnalysisSpeed = 0.0;
        double speed = (s.analyzing && kAnalysisSpeed > 0.0) ? kAnalysisSpeed : s.speed;
        CCScheduler::update(speed == 1.0 ? dt : static_cast<float>(dt * speed));
    }
};

// ------------------------------------------------------------------------------------------
// Entry point: a button on the pause screen
// ------------------------------------------------------------------------------------------
class $modify(DRPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();

        auto spr = ButtonSprite::create("Teto's Replay", "bigFont.fnt", "GJ_button_06.png", 0.6f);
        spr->setScale(0.7f);
        auto btn = CCMenuItemExt::createSpriteExtra(spr, [](CCMenuItemSpriteExtra*) {
            DarkPopup::create()->show();
        });

        auto menu = CCMenu::create();
        menu->setID("dr-menu"_spr);
        menu->addChild(btn);
        auto win = CCDirector::get()->getWinSize();
        menu->setPosition({win.width - 70.f, 22.f});
        this->addChild(menu);
    }
};
