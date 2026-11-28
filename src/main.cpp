#include "Manager.hpp"
#include "Overlay.hpp"

#if __has_include(<Geode/ui/OverlayManager.hpp>)
#include <Geode/ui/OverlayManager.hpp>
#endif
#include <Geode/modify/CCScheduler.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/GJGameLevel.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

// ---------------------------------------------------------------
// Floating GUI: created once, kept on top of every scene.
// ---------------------------------------------------------------
static Overlay* g_overlay = nullptr;

static void ensureOverlay() {
	if (g_overlay) return;
	g_overlay = Overlay::create();
	if (!g_overlay) return;
	OverlayManager::get()->addChild(g_overlay);
}

class $modify(CRMenuLayer, MenuLayer) {
	bool init() {
		if (!MenuLayer::init()) return false;
		ensureOverlay();
		return true;
	}
};

// ---------------------------------------------------------------
// Speedhack: scale the delta time of the whole game loop.
// (CCScheduler::setTimeScale alone only affected audio.)
// ---------------------------------------------------------------
class $modify(CRScheduler, CCScheduler) {
	void update(float dt) {
		auto& m = Manager::get();
		if (m.speedActive()) dt *= m.speed;
		CCScheduler::update(dt);
	}
};

// ---------------------------------------------------------------
// Physics-step hooks: input recording / injection / frame counting
// ---------------------------------------------------------------
class $modify(CRBaseGameLayer, GJBaseGameLayer) {
	void processCommands(float dt, bool isHalfTick, bool isLastTick) {
		auto& m = Manager::get();
		if (!typeinfo_cast<PlayLayer*>(this)) {
			GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
			return;
		}

		m.tick(this, dt, isHalfTick);
		m.curHalf = isHalfTick;

		if (m.state == RState::Recording && !isHalfTick) m.captureSnap(this);

		if (m.state == RState::Playing) {
			if (!isHalfTick) m.correct(this);  // Position Fix
			m.injectDue(this, isHalfTick);
			if (m.playbackFinished()) {
				m.releaseAll(this);
				m.state = RState::Idle;
				m.note = "Replay finished";
			}
		}

		// inputs handled inside the original are tagged with this call's (frame, half-tick)
		m.inProc = true;
		GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
		m.inProc = false;
	}

	void handleButton(bool down, int button, bool isPlayer1) {
		auto& m = Manager::get();
		if (typeinfo_cast<PlayLayer*>(this)) {
			if (m.state == RState::Playing && !m.injecting && m.blockInput) return;  // block real input during replay
			if (m.state == RState::Recording) m.record(this, down, button, isPlayer1);
		}
		GJBaseGameLayer::handleButton(down, button, isPlayer1);
	}
};

// ---------------------------------------------------------------
// Level lifecycle
// ---------------------------------------------------------------
class $modify(CRPlayLayer, PlayLayer) {
	bool init(GJGameLevel* level, bool dontCreateObjects) {
		if (!PlayLayer::init(level, dontCreateObjects)) return false;
		Manager::get().onEnterLevel();
		return true;
	}

	void resetLevel() {
		PlayLayer::resetLevel();
		Manager::get().onReset(this);
	}

	void storeCheckpoint(CheckpointObject* cp) {
		PlayLayer::storeCheckpoint(cp);
		Manager::get().onCheckpointStored(this);
	}

	void levelComplete() {
		auto& m = Manager::get();
		if (m.state == RState::Recording) m.stop();
		else if (m.state == RState::Playing) {
			m.releaseAll(this);
			m.state = RState::Idle;
			m.note = "Replay complete";
		}
		PlayLayer::levelComplete();
	}

	void onQuit() {
		Manager::get().onLeaveLevel();
		PlayLayer::onQuit();
	}
};

// ---------------------------------------------------------------
// Protect: don't save progress made with speedhack / replays
// ---------------------------------------------------------------
class $modify(CRGameLevel, GJGameLevel) {
	void savePercentage(int percent, bool isPracticeMode, int clicks, int attempts, bool isChkValid) {
		if (Manager::get().isCheating()) return;
		GJGameLevel::savePercentage(percent, isPracticeMode, clicks, attempts, isChkValid);
	}
};
