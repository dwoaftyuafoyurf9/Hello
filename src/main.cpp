#if __has_include(<Geode/ui/OverlayManager.hpp>)
#include <Geode/ui/OverlayManager.hpp>
#endif
#include "Manager.hpp"
#include "Overlay.hpp"

#include <Geode/modify/CCScheduler.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

// ---------------------------------------------------------------
// Floating GUI: created once, kept on top of every scene.
// ---------------------------------------------------------------
static Overlay* g_overlay = nullptr;

class $modify(CRMenuLayer, MenuLayer) {
	bool init() {
		if (!MenuLayer::init()) return false;
		if (!g_overlay) {
			g_overlay = Overlay::create();
			if (g_overlay) OverlayManager::get()->addChild(g_overlay);
		}
		return true;
	}
};

// ---------------------------------------------------------------
// Speedhack: scale the delta time of the whole game loop (only inside a level).
// GD's physics runs in fixed steps, so a replay recorded at one speed plays back
// identically at another.
// ---------------------------------------------------------------
class $modify(CRScheduler, CCScheduler) {
	void update(float dt) {
		auto& m = Manager::get();
		if (m.speedActive()) dt *= m.speed;
		CCScheduler::update(dt);
	}
};

// ---------------------------------------------------------------
// Physics hooks
// ---------------------------------------------------------------
class $modify(CRBaseGameLayer, GJBaseGameLayer) {
	void processCommands(float dt, bool isHalfTick, bool isLastTick) {
		auto& m = Manager::get();
		if (!typeinfo_cast<PlayLayer*>(this)) {
			GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
			return;
		}

		int step = Manager::stepOf(this);
		m.entryStep = step;

		// replay: inject everything belonging to this step before GD simulates it
		if (m.state == RState::Playing && !isHalfTick) m.inject(this, step);

		m.inProc = true;
		GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
		m.inProc = false;

		if (m.state == RState::Playing && m.finished()) {
			m.releaseAll(this);
			m.state = RState::Idle;
			m.note = "Replay finished";
		}
	}

	void handleButton(bool down, int button, bool isPlayer1) {
		auto& m = Manager::get();
		if (typeinfo_cast<PlayLayer*>(this)) {
			if (m.state == RState::Playing && !m.injecting) return;  // ignore real input during replay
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

	void levelComplete() {
		Manager::get().stop();
		PlayLayer::levelComplete();
	}

	void onQuit() {
		Manager::get().onLeaveLevel();
		PlayLayer::onQuit();
	}
};
