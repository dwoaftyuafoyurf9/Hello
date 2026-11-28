#include "Manager.hpp"
#include "Overlay.hpp"

#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/GJGameLevel.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

// ---------------------------------------------------------------
// Floating GUI: created once, kept alive across every scene.
// ---------------------------------------------------------------
static Overlay* g_overlay = nullptr;

static void ensureOverlay() {
	if (g_overlay) return;
	g_overlay = Overlay::create();
	if (!g_overlay) return;
	// Geode v5+: SceneManager is gone, OverlayManager keeps nodes on top of every scene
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
// Physics-step hooks: input recording / injection / frame counting
// ---------------------------------------------------------------
class $modify(CRBaseGameLayer, GJBaseGameLayer) {
	void processCommands(float dt, bool isHalfTick, bool isLastTick) {
		auto& m = Manager::get();
		bool inLevel = typeinfo_cast<PlayLayer*>(this) != nullptr;
		if (!inLevel) {
			GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
			return;
		}

		m.tick(dt);
		if (m.state == RState::Playing) {
			m.injectDue(this);
			if (m.playbackFinished()) {
				m.state = RState::Idle;
				m.note = "Replay finished";
			}
		}
		GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
	}

	void handleButton(bool down, int button, bool isPlayer1) {
		auto& m = Manager::get();
		if (typeinfo_cast<PlayLayer*>(this)) {
			if (m.state == RState::Playing && !m.injecting) return;  // block real input during playback
			if (m.state == RState::Recording) m.record(down, button, isPlayer1);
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
		Manager::get().checkpoints.clear();
		Manager::get().frame = 0;
		Manager::get().elapsed = 0.0;
		Manager::get().applySpeed();
		return true;
	}

	void resetLevel() {
		PlayLayer::resetLevel();
		Manager::get().onReset(this);
	}

	void storeCheckpoint(CheckpointObject* cp) {
		PlayLayer::storeCheckpoint(cp);
		Manager::get().onCheckpointStored();
	}

	void levelComplete() {
		auto& m = Manager::get();
		if (m.state == RState::Recording) m.stop();
		else if (m.state == RState::Playing) {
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
