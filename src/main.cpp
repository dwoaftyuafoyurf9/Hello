#if __has_include(<Geode/ui/OverlayManager.hpp>)
#include <Geode/ui/OverlayManager.hpp>
#endif
#include "Manager.hpp"
#include "Overlay.hpp"

#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

static Overlay* g_overlay = nullptr;

class $modify(TCMenuLayer, MenuLayer) {
	bool init() {
		if (!MenuLayer::init()) return false;
		if (!g_overlay) {
			g_overlay = Overlay::create();
			if (g_overlay) OverlayManager::get()->addChild(g_overlay);
		}
		return true;
	}
};

class $modify(TCPlayLayer, PlayLayer) {
	bool init(GJGameLevel* level, bool dontCreateObjects) {
		if (!PlayLayer::init(level, dontCreateObjects)) return false;
		Manager::get().onEnter();
		return true;
	}

	void update(float dt) {
		auto& m = Manager::get();
		// paused: freeze the whole level unless we are stepping it ourselves
		if (m.counting && m.frozen && !m.stepping && !m.simulating) return;
		PlayLayer::update(dt);
		m.afterUpdate(this);
	}

	void destroyPlayer(PlayerObject* p, GameObject* o) {
		auto& m = Manager::get();
		if (m.simulating) {  // trajectory run: note the death, don't actually die
			m.simDied = true;
			return;
		}
		PlayLayer::destroyPlayer(p, o);
	}

	void resetLevel() {
		PlayLayer::resetLevel();
		Manager::get().onReset(this);
	}

	void onQuit() {
		Manager::get().onLeave();
		PlayLayer::onQuit();
	}
};
