#include <Geode/Geode.hpp>
#include <Geode/modify/CCDirector.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include "Bot.hpp"
#include "BotMenu.hpp"
#include "Theme.hpp"

using namespace geode::prelude;

// All live-game lookups go through GameManager (not SceneManager).
static bool isPlayLayer(GJBaseGameLayer* layer) {
    auto* pl = GameManager::get()->m_playLayer;
    return pl && static_cast<GJBaseGameLayer*>(pl) == layer;
}

$execute {
    Bot::get().loadSettings();
}

// ---------------------------------------------------------------------------
// Floating ball + speedhack: runs on every scene change.
// ---------------------------------------------------------------------------
class $modify(BotDirector, CCDirector) {
    void willSwitchToScene(CCScene* scene) {
        CCDirector::willSwitchToScene(scene);
        BotUI::attachBall(scene);
        Bot::get().applySpeed();
    }
};

// ---------------------------------------------------------------------------
// Record / playback / TPS bypass
// ---------------------------------------------------------------------------
class $modify(BotGameLayer, GJBaseGameLayer) {
    void handleButton(bool down, int button, bool isPlayer1) {
        auto& bot = Bot::get();
        if (isPlayLayer(this)) {
            // While a macro plays, the bot owns the input.
            if (bot.mode == BotMode::Play && !bot.injecting) return;

            if (bot.mode == BotMode::Record && !bot.injecting) {
                bot.actions.push_back({static_cast<int>(m_gameState.m_currentProgress), button, down, isPlayer1});
            }
        }
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }

    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        auto& bot = Bot::get();
        if (bot.mode == BotMode::Play && isPlayLayer(this) && !m_player1->m_isDead) {
            int frame = static_cast<int>(m_gameState.m_currentProgress);
            bot.injecting = true;
            while (bot.cursor < bot.actions.size() && bot.actions[bot.cursor].frame <= frame) {
                auto const& a = bot.actions[bot.cursor++];
                GJBaseGameLayer::handleButton(a.down, a.button, a.player1);
            }
            bot.injecting = false;
        }
        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
    }

    // EXPERIMENTAL: fixed-step accumulator at the chosen TPS.
    float getModifiedDelta(float dt) {
        auto& bot = Bot::get();
        if (!bot.tpsEnabled || !isPlayLayer(this)) {
            return GJBaseGameLayer::getModifiedDelta(dt);
        }
        float step = 1.f / bot.tps;
        bot.tpsAccum += dt;
        int steps = std::max(1, static_cast<int>(bot.tpsAccum / step));
        float total = steps * step;
        bot.tpsAccum = std::max(0.f, bot.tpsAccum - total);
        return total;
    }
};

// ---------------------------------------------------------------------------
// Gameplay hacks + status label
// ---------------------------------------------------------------------------
class $modify(BotPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;

        auto& bot = Bot::get();
        bot.levelName = m_level->m_levelName;

        auto winSize = CCDirector::get()->getWinSize();
        auto* label = CCLabelBMFont::create("", "bigFont.fnt");
        label->setID("claude-status-label"_spr);
        label->setAnchorPoint({0.f, 1.f});
        label->setPosition({8.f, winSize.height - 8.f});
        label->setScale(0.35f);
        label->setColor(theme::ORANGE_LIGHT);
        label->setOpacity(200);
        this->addChild(label, 1000);
        return true;
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        auto* label = static_cast<CCLabelBMFont*>(this->getChildByID("claude-status-label"_spr));
        if (!label) return;
        auto& bot = Bot::get();
        label->setVisible(bot.frameCounter);
        if (bot.frameCounter) {
            label->setString(bot.statusLine(static_cast<int>(m_gameState.m_currentProgress)).c_str());
        }
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        auto& bot = Bot::get();
        bot.respawnPending = false;
        bot.tpsAccum = 0.f;

        int frame = static_cast<int>(m_gameState.m_currentProgress);
        if (bot.mode == BotMode::Record) {
            // Drop everything after the point we respawned at.
            bot.actions.resize(bot.lowerBound(frame));
        } else if (bot.mode == BotMode::Play) {
            bot.cursor = bot.lowerBound(frame);
        }
    }

    void destroyPlayer(PlayerObject* player, GameObject* obj) {
        auto& bot = Bot::get();

        if (bot.noclip && obj != m_anticheatSpike) return;

        // Safe mode: treat the attempt as a test run so nothing gets saved.
        bool oldTest = m_isTestMode;
        if (bot.safeMode && bot.isCheating()) m_isTestMode = true;
        PlayLayer::destroyPlayer(player, obj);
        m_isTestMode = oldTest;

        if (bot.respawnDelayEnabled && m_player1->m_isDead && !bot.respawnPending) {
            bot.respawnPending = true;
            this->runAction(CCSequence::create(
                CCDelayTime::create(bot.respawnDelayMs / 1000.f),
                CCCallFunc::create(this, callfunc_selector(BotPlayLayer::fireRespawn)),
                nullptr
            ));
        }
    }

    void fireRespawn() {
        auto& bot = Bot::get();
        bot.respawnPending = false;
        bot.allowReset = true;
        this->delayedResetLevel();
    }

    void delayedResetLevel() {
        auto& bot = Bot::get();
        // Swallow the game's own 1s reset when a custom delay is active.
        if (bot.respawnDelayEnabled && !bot.allowReset) return;
        bot.allowReset = false;
        PlayLayer::delayedResetLevel();
    }

    void levelComplete() {
        auto& bot = Bot::get();

        if (bot.mode == BotMode::Record) {
            bot.setMode(BotMode::Disabled); // auto-saves the macro
        }

        bool oldTest = m_isTestMode;
        if (bot.safeMode && bot.isCheating()) m_isTestMode = true;
        PlayLayer::levelComplete();
        m_isTestMode = oldTest;
    }

    void onQuit() {
        auto& bot = Bot::get();
        bot.mode = BotMode::Disabled; // keep recorded inputs in memory, stop driving
        bot.respawnPending = false;
        PlayLayer::onQuit();
    }
};
