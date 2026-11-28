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

		// A "logical step" is one full physics step; GD may split it into several calls
		// (half ticks) when an input lands part-way through it.
		bool firstOfStep = !m.prevHalf;
		if (isHalfTick) ++m.halfCalls; else ++m.fullCalls;
		m.tick(this, dt, isHalfTick);
		if (firstOfStep) {
			m.stepFrame = m.frame;
			m.partial = 0.0;
			m.stepFirstAction = m.actions.size();
		}
		m.curHalf = isHalfTick;
		m.curDt = dt;

		if (m.state == RState::Recording && !m.resuming && firstOfStep) m.captureSnap(this);

		bool handled = false;
		if (m.replaying()) {
			if (firstOfStep) {
				m.syncRestore(typeinfo_cast<PlayLayer*>(this));  // Practice Sync
				m.correct(this);                                  // Position Fix
			}
			m.injectDue(this);

			// Sub-tick playback: split this step's dt at the recorded offset, then press/release
			if (!isHalfTick && m.nextIsSplit()) {
				float done = 0.f;
				m.inProc = true;
				while (m.nextIsSplit()) {
					auto const& a = m.actions[m.cursor];
					// offset is a fraction of the step, so Timewarp / step size changes can't desync it
					float target = static_cast<float>(std::clamp(a.sub, 0.0, 0.999) * static_cast<double>(dt));
					float d = target - done;
					if (d > 1e-7f) {
						GJBaseGameLayer::processCommands(d, true, false);
						done += d;
					}
					m.injecting = true;
					this->handleButton(a.down, a.button, a.p1);
					m.injecting = false;
					m.held[Manager::keyIdx(a.button, a.p1)] = a.down;
					++m.cursor;
					m.injectDue(this);  // anything else due at the same moment
				}
				GJBaseGameLayer::processCommands(dt - done, false, isLastTick);
				m.inProc = false;
				handled = true;
			}
		}

		// Auto Resume: caught up to the chosen point, give the controls back
		if (m.resuming && m.frame >= m.resumeTarget) {
			m.resuming = false;
			m.releaseAll(this);
			m.note = "Your turn - go!";
			m.toast = "YOUR TURN - GO!";
			m.toastGo = true;
		}

		if (!handled) {
			// inputs handled inside the original are tagged with this call's step/offset
			m.inProc = true;
			GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
			m.inProc = false;
		}

		if (!isHalfTick && m.state == RState::Recording) m.finalizeStep(m.partial + dt);
		if (isHalfTick) m.partial += dt;
		m.prevHalf = isHalfTick;

		if (m.state == RState::Playing && m.playbackFinished()) {
			m.releaseAll(this);
			m.state = RState::Idle;
			m.note = "Replay finished";
		}
	}

	void handleButton(bool down, int button, bool isPlayer1) {
		auto& m = Manager::get();
		if (typeinfo_cast<PlayLayer*>(this)) {
			if (!m.injecting && ((m.state == RState::Playing && m.blockInput) || m.resuming)) return;  // block real input during replay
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
