#if __has_include(<Geode/ui/OverlayManager.hpp>)
#include <Geode/ui/OverlayManager.hpp>
#endif
#include "Manager.hpp"
#include "Overlay.hpp"

#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <utility>

// If this fails, your GD bindings use another processCommands signature. Without
// this check Geode would silently skip the hook and rewinding would lose inputs.
template <class T>
concept HasStepCommands = requires(T* g) { g->processCommands(0.f, false, false); };
static_assert(HasStepCommands<GJBaseGameLayer>, "Teto's Counting needs processCommands(float, bool, bool)");

// getModifiedDelta returns float on some GD versions and double on others
using DeltaType = decltype(std::declval<GJBaseGameLayer&>().getModifiedDelta(0.f));

class $modify(TCMenuLayer, MenuLayer) {
	bool init() {
		if (!MenuLayer::init()) return false;
		// looked up by ID: newer Geode empties OverlayManager when textures reload
		auto manager = OverlayManager::get();
		if (!manager->getChildByID("overlay"_spr)) {
			if (auto overlay = Overlay::create()) {
				overlay->setID("overlay"_spr);
				manager->addChild(overlay);
			}
		}
		return true;
	}
};

class $modify(TCBaseLayer, GJBaseGameLayer) {
	// true only for a normal level (not the editor)
	bool isLevel() {
		auto pl = PlayLayer::get();
		return pl && static_cast<GJBaseGameLayer*>(pl) == static_cast<GJBaseGameLayer*>(this) && Manager::get().inLevel;
	}

	void update(float dt) {
		if (!this->isLevel()) return GJBaseGameLayer::update(dt);
		auto& m = Manager::get();
		// paused: freeze the whole level unless we are stepping it ourselves
		if (m.frozen && !m.stepping && !m.restoring) return;
		GJBaseGameLayer::update(dt);
		if (!m.stepping && !m.restoring) m.afterUpdate(PlayLayer::get());
	}

	// while stepping, every update is exactly one physics frame
	DeltaType getModifiedDelta(float dt) {
		if (!Manager::get().stepping || !this->isLevel()) return GJBaseGameLayer::getModifiedDelta(dt);
		m_extraDelta = 0;
		double warp = std::clamp(static_cast<double>(m_gameState.m_timeWarp), 0.001, 1.0);
		return static_cast<DeltaType>(warp / 240.0);
	}

	void processCommands(float dt, bool isHalfTick, bool isLastTick) {
		if (!this->isLevel()) return GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
		if (!Manager::get().allowStep(isHalfTick)) return;
		Manager::get().beforeCommands(this);
		GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
		Manager::get().afterCommands();
	}

	// remember every press and release so rewinding can replay them
	void handleButton(bool down, int button, bool isPlayer1) {
		if (this->isLevel()) Manager::get().onButton(this, down, button, isPlayer1);
		GJBaseGameLayer::handleButton(down, button, isPlayer1);
	}
};

class $modify(TCPlayLayer, PlayLayer) {
	bool init(GJGameLevel* level, bool dontCreateObjects) {
		// before the original: it can already reset the level
		Manager::get().onEnter(level);
		if (!PlayLayer::init(level, dontCreateObjects)) {
			Manager::get().onLeave();
			return false;
		}
		return true;
	}

	void destroyPlayer(PlayerObject* p, GameObject* o) {
		auto& m = Manager::get();
		// frame stepping into a death: note it, don't actually die
		if (m.stepping && o != m_anticheatSpike) {
			m.diedAt = Manager::cur(this);
			return;
		}
		if (o != m_anticheatSpike) m.onDeath(this);  // remember it, so Back works from here
		PlayLayer::destroyPlayer(p, o);
	}

	void resetLevel() {
		Manager::get().beforeReset(this);
		PlayLayer::resetLevel();
		Manager::get().onReset(this);
	}

	void onQuit() {
		Manager::get().onLeave();
		PlayLayer::onQuit();
	}
};
