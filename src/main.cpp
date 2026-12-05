#include "State.hpp"
#include "DarkPopup.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/CCScheduler.hpp>
#include <Geode/modify/CheckpointObject.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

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
        if (s.noclip && obj != m_anticheatSpike) return;
        // GD calls destroyPlayer with its hidden anti-cheat spike at the start of every attempt;
        // that is not a real death, so it must not count.
        if (s.active && s.deathFrame < 0 && obj != m_anticheatSpike) s.deathFrame = static_cast<int32_t>(s.frame);
        PlayLayer::destroyPlayer(player, obj);
    }

    void levelComplete() {
        dr::State::get().onLevelComplete();
        PlayLayer::levelComplete();
    }

    void onQuit() {
        dr::State::get().onLeaveLevel();
        PlayLayer::onQuit();
    }
};

// ------------------------------------------------------------------------------------------
// Speedhack: scale the scheduler delta. Physics still runs whole steps, so the frame counter
// stays exact whatever the speed is.
// ------------------------------------------------------------------------------------------
class $modify(DRScheduler, CCScheduler) {
    void update(float dt) {
        auto speed = dr::State::get().speed;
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
