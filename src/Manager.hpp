#pragma once
#include <Geode/Geode.hpp>
#include <algorithm>
#include <cmath>
#include <deque>

using namespace geode::prelude;

// =====================================================================
// Teto's Counting
//  * counts GD's physics steps ("frames", 240 per second)
//  * pause / resume, step back / forward, jump to a frame
//  * rewinding uses checkpoint snapshots taken every INTERVAL steps
//  * trajectory: simulate N steps ahead from the current frame, draw the path,
//    then restore the snapshot. Only done while paused.
// =====================================================================

class Manager {
public:
	static Manager& get() {
		static Manager inst;
		return inst;
	}

	static constexpr int INTERVAL = 8;     // snapshot spacing in steps
	static constexpr int MAXSNAPS = 900;   // 900 * 8 = 7200 steps = 30 s of history
	static constexpr int TRAJ_TAG = 0x7e70;
	static constexpr int kSteps[8] = {1, 2, 5, 10, 20, 50, 100, 240};

	bool inLevel = false;
	bool counting = false;
	bool frozen = false;
	bool stepping = false;     // we are driving PlayLayer::update ourselves
	bool simulating = false;   // trajectory simulation in progress
	bool simDied = false;
	bool trajOn = false;
	bool tapBack = false;
	bool trajDirty = false;
	bool audioPaused = false;
	int resetSeen = 0;
	int stepIdx = 3;
	int target = 0;
	int look = 120;
	int dieAt = -1;
	std::string note;

	struct Snap {
		int frame;
		CheckpointObject* cp;
	};
	std::deque<Snap> snaps;
	std::vector<CCPoint> pts;

	// ---------- tiny helpers (templates so missing members just skip) ----------
	template <class T>
	static int cur(T* gl) { return gl ? static_cast<int>(gl->m_gameState.m_currentProgress) : 0; }

	template <class T>
	static void zeroExtra(T* gl) {
		if constexpr (requires { gl->m_extraDelta = 0; }) gl->m_extraDelta = 0;
	}
	template <class T>
	static float timeWarp(T* gl) {
		if constexpr (requires { (float)gl->m_gameState.m_timeWarp; }) {
			return std::max(0.05f, (float)gl->m_gameState.m_timeWarp);
		} else {
			return 1.f;
		}
	}
	template <class T>
	static void fixCamera(T* gl) {
		if constexpr (requires { gl->updateCamera(0.f); }) gl->updateCamera(0.f);
	}
	template <class T>
	static CheckpointObject* mk(T* pl) {
		if constexpr (requires { pl->createCheckpoint(); }) return pl->createCheckpoint();
		else return nullptr;
	}
	template <class T>
	static void ld(T* pl, CheckpointObject* cp) {
		if constexpr (requires { pl->loadFromCheckpoint(cp); }) pl->loadFromCheckpoint(cp);
	}

	template <class V>
	static std::string verStr(V const& v) {
		if constexpr (requires { std::string(v.toVString()); }) return std::string(v.toVString());
		else if constexpr (requires { std::string(v.toString()); }) return "v" + std::string(v.toString());
		else return "";
	}
	static std::string version() { return verStr(Mod::get()->getVersion()); }

	int stepSize() const { return kSteps[std::clamp(stepIdx, 0, 7)]; }
	int curFrame() const { return cur(PlayLayer::get()); }

	// ---------- snapshots ----------
	void clearSnaps() {
		for (auto& s : snaps) if (s.cp) s.cp->release();
		snaps.clear();
	}

	void takeSnap(PlayLayer* pl, int f) {
		auto cp = mk(pl);
		if (!cp) return;
		cp->retain();
		snaps.push_back({f, cp});
		while ((int)snaps.size() > MAXSNAPS) {
			snaps.front().cp->release();
			snaps.pop_front();
		}
	}

	// called after every real physics update
	void afterUpdate(PlayLayer* pl) {
		if (!counting || simulating) return;
		int f = cur(pl);
		if (f % INTERVAL == 0 && (snaps.empty() || snaps.back().frame < f)) takeSnap(pl, f);
	}

	void onReset(PlayLayer* pl) {
		++resetSeen;
		clearSnaps();
		trajDirty = true;
		if (counting && !simulating) takeSnap(pl, cur(pl));
	}

	void onEnter() {
		inLevel = true;
		counting = frozen = stepping = simulating = false;
		clearSnaps();
		note.clear();
	}

	void onLeave() {
		setAudioPaused(false);
		inLevel = counting = frozen = stepping = simulating = false;
		clearSnaps();
		pts.clear();
	}

	// ---------- stepping ----------
	// run exactly one physics step through GD's own update
	bool advanceOne(PlayLayer* pl) {
		int before = cur(pl);
		int seen = resetSeen;
		float dt = 1.0001f / (240.f * timeWarp(pl));
		for (int i = 0; i < 4 && cur(pl) == before && resetSeen == seen; ++i) {
			stepping = true;
			pl->update(dt);
			stepping = false;
		}
		zeroExtra(pl);
		return cur(pl) != before && resetSeen == seen;
	}

	void advance(PlayLayer* pl, int n) {
		for (int i = 0; i < n; ++i) {
			if (!advanceOne(pl)) break;
		}
	}

	void rewindTo(PlayLayer* pl, int f) {
		if (snaps.empty()) {
			note = "No snapshots yet";
			return;
		}
		auto it = std::upper_bound(snaps.begin(), snaps.end(), f, [](int v, Snap const& s) { return v < s.frame; });
		if (it != snaps.begin()) --it;
		int sf = it->frame;
		CheckpointObject* cp = it->cp;
		ld(pl, cp);
		fixCamera(pl);
		// forget everything newer than the snapshot we restored (it gets re-taken while stepping forward)
		while (!snaps.empty() && snaps.back().frame > sf) {
			snaps.back().cp->release();
			snaps.pop_back();
		}
		int c = cur(pl);
		if (c < f) advance(pl, f - c);
		if (f < sf) note = fmt::format("Oldest frame is {}", sf);
	}

	void goTo(int f) {
		auto pl = PlayLayer::get();
		if (!pl || !inLevel || !counting) {
			note = "Start Count first";
			return;
		}
		f = std::max(0, f);
		int c = cur(pl);
		if (f < c) {
			rewindTo(pl, f);
		} else if (f > c) {
			advance(pl, std::min(f - c, 6000));
		}
		target = cur(pl);
		trajDirty = true;
		note = fmt::format("At frame {}", cur(pl));
	}

	void stepBack() { goTo(curFrame() - stepSize()); }
	void stepFwd() { goTo(curFrame() + stepSize()); }

	// ---------- controls ----------
	void setAudioPaused(bool v) {
		if (v == audioPaused) return;
		auto eng = FMODAudioEngine::sharedEngine();
		if (!eng || !eng->m_system) return;
		FMOD::ChannelGroup* g = nullptr;
		if (eng->m_system->getMasterChannelGroup(&g) == FMOD_OK && g) {
			g->setPaused(v);
			audioPaused = v;
		}
	}

	void toggleCount() {
		auto pl = PlayLayer::get();
		if (!pl || !inLevel) {
			note = "Enter a level first";
			return;
		}
		counting = !counting;
		frozen = false;
		clearSnaps();
		clearDraw(pl);
		if (counting) {
			takeSnap(pl, cur(pl));
			target = cur(pl);
			note = "Counting";
		} else {
			note = "Stopped";
		}
	}

	void toggleFreeze() {
		if (!counting) {
			note = "Start Count first";
			return;
		}
		frozen = !frozen;
		target = curFrame();
		trajDirty = true;
		note = frozen ? "Paused" : "Running";
	}

	void changeStep(int d) { stepIdx = std::clamp(stepIdx + d, 0, 7); }
	void changeTarget(int d) { target = std::max(0, target + d * stepSize()); }
	void changeLook(int d) {
		look = std::clamp(look + d * 30, 30, 600);
		trajDirty = true;
	}
	void toggleTraj() {
		trajOn = !trajOn;
		trajDirty = true;
		if (trajOn && !frozen) note = "Pause to see the trajectory";
	}

	// ---------- trajectory ----------
	void predict(PlayLayer* pl) {
		auto cp = mk(pl);
		if (!cp) {
			note = "Checkpoint API unavailable";
			return;
		}
		cp->retain();
		int start = cur(pl);
		int lastReset = resetSeen;
		simulating = true;
		simDied = false;
		dieAt = -1;
		pts.clear();
		pts.push_back(pl->m_player1->getPosition());
		for (int i = 1; i <= look; ++i) {
			if (!advanceOne(pl) || resetSeen != lastReset) break;
			pts.push_back(pl->m_player1->getPosition());
			if (simDied) {
				dieAt = i;
				break;
			}
		}
		simulating = false;
		ld(pl, cp);
		fixCamera(pl);
		cp->release();
		note = simDied ? fmt::format("Dies in {} frames (f{})", dieAt, start + dieAt)
					   : fmt::format("Survives the next {} frames", look);
	}

	void clearDraw(PlayLayer* pl) {
		if (pl && pl->m_objectLayer) pl->m_objectLayer->removeChildByTag(TRAJ_TAG);
	}

	void render(PlayLayer* pl) {
		clearDraw(pl);
		if (!pl->m_objectLayer || pts.size() < 2) return;
		auto d = CCDrawNode::create();
		d->setTag(TRAJ_TAG);
		ccColor4F line = simDied ? ccc4f(0.97f, 0.61f, 0.43f, 0.95f) : ccc4f(1.f, 0.93f, 0.89f, 0.95f);
		for (size_t i = 1; i < pts.size(); ++i) d->drawSegment(pts[i - 1], pts[i], 0.9f, line);
		if (simDied) {
			auto p = pts.back();
			d->drawDot(p, 5.f, ccc4f(0.85f, 0.47f, 0.34f, 1.f));
			d->drawSegment(p + ccp(-6, -6), p + ccp(6, 6), 1.2f, ccc4f(1.f, 0.93f, 0.89f, 1.f));
			d->drawSegment(p + ccp(-6, 6), p + ccp(6, -6), 1.2f, ccc4f(1.f, 0.93f, 0.89f, 1.f));
		}
		pl->m_objectLayer->addChild(d, 1000);
	}

	// called from the overlay's timer
	void maintain() {
		auto pl = PlayLayer::get();
		if (!inLevel || !pl || !counting) {
			setAudioPaused(false);
			return;
		}
		setAudioPaused(frozen);
		if (frozen && trajOn) {
			if (trajDirty) {
				trajDirty = false;
				predict(pl);
				render(pl);
			}
		} else {
			clearDraw(pl);
		}
	}
};
