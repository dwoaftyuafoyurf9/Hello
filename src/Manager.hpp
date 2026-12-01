#pragma once
#include <Geode/Geode.hpp>
#include <Geode/Bindings.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <deque>
#include <map>
#include <sstream>
#include <unordered_map>
#include <vector>

using namespace geode::prelude;

// =====================================================================
// Teto's Counting
//  * shows the current physics frame (240 per second)
//  * Pause freezes the whole level; step back / forward; go to any frame
//  * rewinding loads a checkpoint snapshot, then replays your recorded
//    inputs up to the wanted frame
//  * marks: a coloured ring with a number, saved per level
// =====================================================================

class Manager {
public:
	static Manager& get() {
		static Manager inst;
		return inst;
	}

	static constexpr int INTERVAL = 8;        // snapshot spacing while running
	static constexpr int DENSE = 40;          // snapshot every frame for the last N stepped frames
	static constexpr int MAXSNAPS = 900;
	static constexpr int MAXADVANCE = 24000;  // most frames one jump may simulate (100 s)
	static constexpr int MARKS_TAG = 0x7e71;
	static constexpr int kSteps[8] = {1, 2, 5, 10, 20, 50, 100, 240};

	static ccColor3B markColorAt(int i) {
		static const ccColor3B list[8] = {
			{255, 35, 35}, {255, 145, 25}, {255, 230, 40}, {60, 220, 80},
			{40, 220, 255}, {60, 110, 255}, {190, 80, 255}, {255, 255, 255}};
		return list[std::clamp(i, 0, 7)];
	}

	bool inLevel = false;
	bool history = true;     // take snapshots (needed to go backwards)
	bool frozen = false;
	bool stepping = false;   // we are driving the level's update ourselves
	bool restoring = false;  // a checkpoint load / reset is running
	bool tapBack = false;
	int resetSeen = 0;
	int stepIdx = 0;         // starts at 1 frame
	int diedAt = -1;
	std::string note;

	// ---------- text typed into the panel ----------
	std::string gotoText, markFrameText, markNumText;
	int markColor = 0;

	struct Mark {
		int frame = 0;
		int number = 0;
		int color = 0;
		bool placed = false;  // false until the player has been seen on that frame
		float x = 0.f, y = 0.f;
	};
	std::vector<Mark> marks;
	bool marksDirty = true;

private:
	struct PState {
		bool valid = false;
		float rot = 0.f;
		double yVel = 0.0;
		bool ground = false;
		bool buffered = false;
		std::array<bool, 4> held{};
	};
	struct Snap {
		int frame;
		CheckpointObject* cp;
		PState p1, p2;
	};
	struct Input {
		bool down;
		int button;
		bool p1;
	};

	std::deque<Snap> snaps;
	std::multimap<int, Input> inputs;
	std::unordered_map<int, CCPoint> trail;
	std::string levelKey;
	int recordedEnd = 0;     // inputs are known for frames below this
	int injectedFrame = -1;
	int stepKey = 0;
	bool inCommands = false;
	bool injecting = false;
	bool audioPaused = false;
	bool tainted = false;
	bool oldTestMode = false;
	int pauseFrame = 0;
	unsigned pauseMs = 0;

	// ---------- tiny helpers (templates so missing members just skip) ----------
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
	template <class P>
	static bool isDead(P* p) {
		if constexpr (requires { (bool)p->m_isDead; }) return p && p->m_isDead;
		else return false;
	}
	template <class P>
	static PState capture(P* p) {
		PState s;
		if (!p) return s;
		s.valid = true;
		s.rot = p->getRotation();
		if constexpr (requires { s.yVel = p->m_yVelocity; }) s.yVel = p->m_yVelocity;
		if constexpr (requires { s.ground = p->m_isOnGround; }) s.ground = p->m_isOnGround;
		if constexpr (requires { s.buffered = p->m_jumpBuffered; }) s.buffered = p->m_jumpBuffered;
		if constexpr (requires { s.held[1] = p->m_holdingButtons[1]; }) {
			for (int i = 1; i < 4; ++i) s.held[i] = p->m_holdingButtons[i];
		}
		return s;
	}
	template <class P>
	static void apply(P* p, PState const& s) {
		if (!p || !s.valid) return;
		p->setRotation(s.rot);
		if constexpr (requires { p->m_yVelocity = s.yVel; }) p->m_yVelocity = s.yVel;
		if constexpr (requires { p->m_isOnGround = s.ground; }) p->m_isOnGround = s.ground;
		if constexpr (requires { p->m_jumpBuffered = s.buffered; }) p->m_jumpBuffered = s.buffered;
		if constexpr (requires { p->m_holdingButtons[1] = true; }) {
			for (int i = 1; i < 4; ++i) p->m_holdingButtons[i] = s.held[i];
		}
	}
	template <class E>
	static unsigned musicMs(E* e) {
		if constexpr (requires { e->getMusicTimeMS(0); }) return e->getMusicTimeMS(0);
		else return 0u;
	}
	template <class E>
	static void seekMusic(E* e, unsigned ms) {
		if constexpr (requires { e->setMusicTimeMS(ms, false, 0); }) e->setMusicTimeMS(ms, false, 0);
	}
	template <class V>
	static std::string verStr(V const& v) {
		if constexpr (requires { std::string(v.toVString()); }) return std::string(v.toVString());
		else if constexpr (requires { std::string(v.toString()); }) return "v" + std::string(v.toString());
		else return "";
	}

	// pause (or resume) every action and timer inside the level: particles, effects, animations
	static void freezeNodes(CCNode* n, bool v) {
		if (!n) return;
		if (v) n->pauseSchedulerAndActions();
		else n->resumeSchedulerAndActions();
		if (auto kids = n->getChildren()) {
			for (unsigned i = 0; i < kids->count(); ++i) {
				freezeNodes(static_cast<CCNode*>(kids->objectAtIndex(i)), v);
			}
		}
	}

	// ---------- snapshots ----------
	void clearSnaps() {
		for (auto& s : snaps) s.cp->release();
		snaps.clear();
	}

	void takeSnap(PlayLayer* pl) {
		int f = cur(pl);
		if (!snaps.empty() && snaps.back().frame >= f) return;
		auto cp = mk(pl);
		if (!cp) {
			note = "Checkpoint API unavailable";
			return;
		}
		cp->retain();
		snaps.push_back({f, cp, capture(pl->m_player1), capture(pl->m_player2)});
		// keep the very first one, so every frame of the attempt stays reachable
		while ((int)snaps.size() > MAXSNAPS) {
			auto it = snaps.begin() + 1;
			it->cp->release();
			snaps.erase(it);
		}
	}

	// ---------- marks ----------
	void recordPos(GJBaseGameLayer* gl) {
		if (restoring || !gl->m_player1 || isDead(gl->m_player1)) return;
		int f = cur(gl);
		auto p = gl->m_player1->getPosition();
		trail[f] = p;
		for (auto& m : marks) {
			if (m.frame != f) continue;
			if (m.placed && m.x == p.x && m.y == p.y) continue;
			m.placed = true;
			m.x = p.x;
			m.y = p.y;
			marksDirty = true;
		}
	}

	void loadMarks() {
		marks.clear();
		std::stringstream all(Mod::get()->getSavedValue<std::string>(levelKey, std::string()));
		std::string item;
		while (std::getline(all, item, ';')) {
			Mark m;
			int placed = 0;
			if (std::sscanf(item.c_str(), "%d,%d,%d,%d,%f,%f", &m.frame, &m.number, &m.color, &placed, &m.x, &m.y) == 6) {
				m.placed = placed != 0;
				marks.push_back(m);
			}
		}
		marksDirty = true;
	}

	void saveMarks() {
		if (levelKey.empty()) return;
		std::string out;
		for (auto const& m : marks) {
			out += fmt::format("{},{},{},{},{},{};", m.frame, m.number, m.color, m.placed ? 1 : 0, m.x, m.y);
		}
		Mod::get()->setSavedValue(levelKey, out);
	}

	// ---------- stepping ----------
	// run exactly one physics frame through GD's own update
	bool advanceOne(PlayLayer* pl) {
		int before = cur(pl);
		int seen = resetSeen;
		for (int i = 0; i < 4 && cur(pl) == before && resetSeen == seen; ++i) {
			stepping = true;
			pl->update(1.f / 240.f);
			stepping = false;
		}
		return cur(pl) != before && resetSeen == seen;
	}

	void advance(PlayLayer* pl, int n) {
		n = std::min(n, MAXADVANCE);
		for (int i = 0; i < n && diedAt < 0; ++i) {
			bool moved = advanceOne(pl);
			if (diedAt >= 0) diedAt = cur(pl);  // the frame the death happens on
			if (!moved) break;
			recordPos(pl);
			if (history && (n - i <= DENSE || snaps.empty() || cur(pl) - snaps.back().frame >= INTERVAL)) takeSnap(pl);
		}
		freezeNodes(pl, true);  // objects spawned while stepping must be frozen too
	}

	bool rewindTo(PlayLayer* pl, int f) {
		if (snaps.empty()) {
			note = "No history yet (is History on?)";
			return false;
		}
		// newest snapshot *before* f, so at least one real update redraws the screen
		auto it = std::upper_bound(snaps.begin(), snaps.end(), f - 1, [](int v, Snap const& s) { return v < s.frame; });
		if (it != snaps.begin()) --it;
		Snap s = *it;
		f = std::max(f, s.frame);

		restoring = true;
		ld(pl, s.cp);
		apply(pl->m_player1, s.p1);
		apply(pl->m_player2, s.p2);
		pl->m_queuedButtons.clear();
		restoring = false;
		fixCamera(pl);

		// forget everything newer than the snapshot we restored (it is re-taken while stepping)
		while (!snaps.empty() && snaps.back().frame > s.frame) {
			snaps.back().cp->release();
			snaps.pop_back();
		}
		diedAt = -1;
		injectedFrame = -1;
		if (cur(pl) < f) advance(pl, f - cur(pl));
		return true;
	}

	void markTainted(PlayLayer* pl) {
		if (tainted) return;
		tainted = true;
		oldTestMode = pl->m_isTestMode;
		pl->m_isTestMode = true;  // safe mode: an attempt you paused or rewound saves no progress
	}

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

	void freeze(PlayLayer* pl) {
		frozen = true;
		markTainted(pl);
		pauseFrame = cur(pl);
		pauseMs = musicMs(FMODAudioEngine::sharedEngine());
		setAudioPaused(true);
		if (history) takeSnap(pl);
		freezeNodes(pl, true);
		note = "Paused";
	}

	void unfreeze(PlayLayer* pl) {
		// resuming on the frame you die: go one back so the death happens normally
		if (diedAt >= 0) rewindTo(pl, diedAt - 1);
		diedAt = -1;
		int f = cur(pl);

		// anything recorded after this frame belongs to the old run
		inputs.erase(inputs.lower_bound(f), inputs.end());
		recordedEnd = f;
		injectedFrame = -1;

		frozen = false;
		freezeNodes(pl, false);

		// let go of any button the restored run was still holding
		std::map<std::pair<int, bool>, bool> held;
		for (auto const& [frame, in] : inputs) held[{in.button, in.p1}] = in.down;
		for (auto const& [key, down] : held) {
			if (down) pl->handleButton(false, key.first, key.second);
		}

		if (f != pauseFrame) {
			long long ms = (long long)pauseMs + (long long)(f - pauseFrame) * 1000 / 240;
			seekMusic(FMODAudioEngine::sharedEngine(), (unsigned)std::max(0LL, ms));
		}
		setAudioPaused(false);
		note = "Running";
	}

	// the level we may act on right now, or nullptr (with a message)
	PlayLayer* usable() {
		auto pl = PlayLayer::get();
		if (!pl || !inLevel) {
			note = "Enter a level first";
			return nullptr;
		}
		if (menuOpen()) {
			note = "Close the pause menu first";
			return nullptr;
		}
		return pl;
	}

public:
	template <class T>
	static int cur(T* gl) { return gl ? static_cast<int>(gl->m_gameState.m_currentProgress) : 0; }

	static std::string version() { return verStr(Mod::get()->getVersion()); }

	static bool menuOpen() {
		auto scene = CCDirector::get()->getRunningScene();
		return scene && scene->template getChildByType<PauseLayer>(0);
	}

	int stepSize() const { return kSteps[std::clamp(stepIdx, 0, 7)]; }
	int curFrame() const { return cur(PlayLayer::get()); }

	// ---------- game events (called from main.cpp) ----------
	void onEnter(GJGameLevel* level) {
		inLevel = true;
		frozen = stepping = restoring = inCommands = injecting = tainted = false;
		clearSnaps();
		inputs.clear();
		trail.clear();
		recordedEnd = 0;
		injectedFrame = diedAt = -1;
		note.clear();
		int id = level ? static_cast<int>(level->m_levelID.value()) : 0;
		levelKey = id > 0 ? fmt::format("marks-{}", id)
						  : "marks-local-" + (level ? std::string(level->m_levelName) : std::string());
		loadMarks();
	}

	void onLeave() {
		saveMarks();
		setAudioPaused(false);
		inLevel = frozen = stepping = restoring = false;
		clearSnaps();
		inputs.clear();
		trail.clear();
		marks.clear();
		levelKey.clear();
	}

	void beforeReset(PlayLayer* pl) {
		restoring = true;
		if (tainted) {
			pl->m_isTestMode = oldTestMode;
			tainted = false;
		}
	}

	void onReset(PlayLayer* pl) {
		restoring = false;
		++resetSeen;
		clearSnaps();
		inputs.clear();
		trail.clear();
		recordedEnd = 0;
		injectedFrame = diedAt = -1;
		if (history) takeSnap(pl);
		recordPos(pl);
		marksDirty = true;
		saveMarks();
		if (frozen) {  // restarted while paused: stay paused on the first frame
			markTainted(pl);
			pauseFrame = cur(pl);
			pauseMs = musicMs(FMODAudioEngine::sharedEngine());
		}
	}

	// called after every normal (not stepped) update
	void afterUpdate(PlayLayer* pl) {
		recordPos(pl);
		if (isDead(pl->m_player1)) return;
		if (history && (snaps.empty() || cur(pl) - snaps.back().frame >= INTERVAL)) takeSnap(pl);
	}

	// called at the start of every physics frame
	void beforeCommands(GJBaseGameLayer* gl) {
		recordPos(gl);
		int f = cur(gl);
		stepKey = f;
		inCommands = true;
		// stepping through frames we already played: press the same buttons again
		if (stepping && f < recordedEnd && injectedFrame != f) {
			injectedFrame = f;
			std::vector<Input> now;
			auto range = inputs.equal_range(f);
			for (auto it = range.first; it != range.second; ++it) now.push_back(it->second);
			for (auto const& in : now) {
				injecting = true;
				gl->handleButton(in.down, in.button, in.p1);
				injecting = false;
			}
		}
	}

	void afterCommands() {
		inCommands = false;
		recordedEnd = std::max(recordedEnd, stepKey + 1);
	}

	void onButton(GJBaseGameLayer* gl, bool down, int button, bool p1) {
		if (injecting || restoring) return;
		int f = inCommands ? stepKey : cur(gl);
		// a new press while paused starts a new version of the run from here
		if (frozen && down && f < recordedEnd) {
			inputs.erase(inputs.lower_bound(f), inputs.end());
			recordedEnd = f;
		}
		inputs.emplace(f, Input{down, button, p1});
	}

	// ---------- controls ----------
	void toggleFreeze() {
		auto pl = usable();
		if (!pl) return;
		if (frozen) {
			unfreeze(pl);
		} else if (isDead(pl->m_player1)) {
			note = "Wait for the respawn";
		} else {
			freeze(pl);
		}
	}

	void goTo(int f) {
		auto pl = usable();
		if (!pl) return;
		if (!frozen) {
			if (isDead(pl->m_player1)) {
				note = "Wait for the respawn";
				return;
			}
			freeze(pl);
		}
		f = std::max(0, f);
		int c = cur(pl);
		if (f < c) {
			if (!rewindTo(pl, f)) return;
		} else if (f > c) {
			if (diedAt >= 0) {
				note = fmt::format("You die on frame {}. Step back", diedAt);
				return;
			}
			advance(pl, f - c);
		}
		saveMarks();
		if (diedAt >= 0) note = fmt::format("You die on frame {}", diedAt);
		else if (cur(pl) != f) note = fmt::format("Stopped at frame {}", cur(pl));
		else note = fmt::format("At frame {}", f);
	}

	void stepBack() { goTo(curFrame() - stepSize()); }
	void stepFwd() { goTo(curFrame() + stepSize()); }
	void changeStep(int d) { stepIdx = std::clamp(stepIdx + d, 0, 7); }

	// go to the nearest mark before (dir < 0) or after (dir > 0) the current frame
	void jumpMark(int dir) {
		int c = curFrame(), best = -1;
		for (auto const& m : marks) {
			if (dir < 0 && m.frame < c && (best < 0 || m.frame > best)) best = m.frame;
			if (dir > 0 && m.frame > c && (best < 0 || m.frame < best)) best = m.frame;
		}
		if (best < 0) note = dir < 0 ? "No earlier mark" : "No later mark";
		else goTo(best);
	}

	void toggleHistory() {
		history = !history;
		if (!history) clearSnaps();
		else if (auto pl = PlayLayer::get(); pl && inLevel) takeSnap(pl);
		note = history ? "History on" : "History off (no going back)";
	}

	// frame < 0 means "the current frame", number < 0 means "next number"
	void addMark(int frame, int number) {
		auto pl = PlayLayer::get();
		if (!pl || !inLevel) {
			note = "Enter a level first";
			return;
		}
		if (frame < 0) frame = cur(pl);
		if (number < 0) {
			number = 1;
			for (auto const& m : marks) number = std::max(number, m.number + 1);
		}
		Mark m;
		m.frame = frame;
		m.number = number;
		m.color = markColor;
		if (frame == cur(pl) && pl->m_player1) trail[frame] = pl->m_player1->getPosition();
		if (auto it = trail.find(frame); it != trail.end()) {
			m.placed = true;
			m.x = it->second.x;
			m.y = it->second.y;
		}
		std::erase_if(marks, [frame](Mark const& o) { return o.frame == frame; });
		marks.push_back(m);
		marksDirty = true;
		saveMarks();
		note = m.placed ? fmt::format("Mark {} on frame {}", number, frame)
						: fmt::format("Mark {} appears once you reach f{}", number, frame);
	}

	void removeMark(int frame) {
		if (frame < 0) frame = curFrame();
		auto n = std::erase_if(marks, [frame](Mark const& o) { return o.frame == frame; });
		marksDirty = true;
		saveMarks();
		note = n ? fmt::format("Removed mark on frame {}", frame) : fmt::format("No mark on frame {}", frame);
	}

	void clearMarks() {
		marks.clear();
		marksDirty = true;
		saveMarks();
		note = "All marks cleared";
	}

	// ---------- drawing ----------
	void drawMarks(PlayLayer* pl) {
		if (!marksDirty || !pl->m_objectLayer) return;
		marksDirty = false;
		pl->m_objectLayer->removeChildByTag(MARKS_TAG);
		auto root = CCNode::create();
		root->setTag(MARKS_TAG);
		for (auto const& m : marks) {
			if (!m.placed) continue;
			auto c = markColorAt(m.color);
			auto d = CCDrawNode::create();
			auto ring = [&](float width, ccColor4F col) {
				constexpr int N = 28;
				constexpr float R = 13.f, TAU = 6.2831853f;
				for (int i = 0; i < N; ++i) {
					float a = TAU * i / N, b = TAU * (i + 1) / N;
					d->drawSegment(ccp(m.x + R * std::cos(a), m.y + R * std::sin(a)),
						ccp(m.x + R * std::cos(b), m.y + R * std::sin(b)), width, col);
				}
			};
			ring(3.6f, ccc4f(0.f, 0.f, 0.f, 1.f));  // dark outline
			ring(2.4f, ccc4f(c.r / 255.f, c.g / 255.f, c.b / 255.f, 1.f));
			root->addChild(d);
			auto l = CCLabelBMFont::create(fmt::format("{}", m.number).c_str(), "bigFont.fnt");
			l->setColor(c);
			l->setScale(0.55f);
			l->setAnchorPoint({1.f, 0.5f});
			l->setPosition(ccp(m.x - 20.f, m.y));
			root->addChild(l, 1);
		}
		pl->m_objectLayer->addChild(root, 1000);
	}

	// called from the overlay's timer: keeps a paused level paused
	void maintain() {
		auto pl = PlayLayer::get();
		if (!inLevel || !pl) {
			setAudioPaused(false);
			return;
		}
		if (frozen && !menuOpen()) {
			setAudioPaused(true);
			freezeNodes(pl, true);
		}
	}
};
