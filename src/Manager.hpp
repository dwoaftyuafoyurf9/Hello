#pragma once
#include <Geode/Geode.hpp>
#include <Geode/Bindings.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <map>
#include <memory>
#include <sstream>
#include <type_traits>
#include <unordered_map>
#include <vector>

using namespace geode::prelude;

// =====================================================================
// Teto's Counting
//  * shows the current physics frame (240 per second)
//  * Pause freezes the level; step back / forward; go to any frame
//  * click while paused; every press and release is remembered
//  * going back, two ways:
//      Accurate: restart the attempt and replay your clicks up to the frame
//      Fast:     load a checkpoint snapshot, then replay the last few frames
//    (practice and platformer can only use Fast)
//  * marks: a ring with a number in any colour, saved per level
// =====================================================================

class Manager {
public:
	static Manager& get() {
		static Manager inst;
		return inst;
	}

	static constexpr int INTERVAL = 8;     // snapshot spacing (Fast rewind)
	static constexpr int DENSE = 40;       // snapshot every frame near the end of a jump
	static constexpr int MAXSNAPS = 900;
	static constexpr int MARKS_TAG = 0x7e71;
	static constexpr int kSteps[8] = {1, 2, 5, 10, 20, 50, 100, 240};

	bool inLevel = false;
	bool frozen = false;
	bool stepping = false;     // we are driving the level's update ourselves
	bool restoring = false;    // a checkpoint load / reset is running
	int diedAt = -1;           // a frame step ran into a death
	int stepsLeft = 0;         // physics frames still allowed in the stepped update
	int stepsRan = 0;          // physics frames the stepped update really ran
	int endFrame = -1;         // frame the level ended on
	bool lastDirect = false;   // the last button had to be applied directly
	bool marksWhenReached = true;  // a mark only shows once you reach its frame
	int jobTarget = -1;        // frame we are travelling to, -1 = idle
	std::string note;

	// ---------- options (remembered) ----------
	bool fastRewind = false;
	bool clickSteps = true;    // a click while paused moves one frame
	bool tapBack = false;      // tapping the level goes back instead of clicking
	bool showBar = true;       // frame bar on screen
	int stepIdx = 0;

	// ---------- text typed into the panel ----------
	std::string gotoText, markFrameText, markNumText;
	ccColor3B markColor = {255, 40, 30};

	struct Mark {
		int frame = 0;
		std::string label;
		ccColor3B color = {255, 40, 30};
		bool placed = false;  // false until the player has been seen on that frame
		float x = 0.f, y = 0.f;
	};
	std::vector<Mark> marks;
	bool marksDirty = true;
	unsigned drawnSig = 0;

private:
	struct PState {
		bool valid = false;
		float rot = 0.f;
		std::vector<double> values;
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
		bool applied;  // already part of the state we are in
	};
	struct Release {
		int button;
		bool p1;
	};

	std::deque<Snap> snaps;
	std::multimap<int, Input> inputs;
	std::vector<Release> pendingReleases;  // let go after the next frame
	std::unordered_map<int, CCPoint> trail;
	std::string levelKey;
	int resetSeen = 0;
	int stepKey = 0;
	int lastDeath = -1;
	int jobStart = 0;
	bool restartJob = false;  // the current job replays from a restart
	bool inCommands = false;
	bool injecting = false;
	bool replaying = false;   // our own restart for an accurate rewind
	bool liveClick = false;   // a new press arrived while paused
	bool pressStepped = true;
	bool audioPaused = false;
	bool musicMoved = false;
	bool tainted = false;
	bool oldTestMode = false;
	int pauseFrame = 0;
	unsigned pauseMs = 0;

	Manager() {
		auto mod = Mod::get();
		fastRewind = mod->getSavedValue<bool>("fast-rewind", false);
		clickSteps = mod->getSavedValue<bool>("click-steps", true);
		marksWhenReached = mod->getSavedValue<bool>("marks-reached", true);
		tapBack = mod->getSavedValue<bool>("tap-back", false);
		showBar = mod->getSavedValue<bool>("show-bar", true);
		stepIdx = std::clamp(static_cast<int>(mod->getSavedValue<double>("step", 0.0)), 0, 7);
		markColor.r = static_cast<GLubyte>(mod->getSavedValue<double>("mark-r", 255.0));
		markColor.g = static_cast<GLubyte>(mod->getSavedValue<double>("mark-g", 40.0));
		markColor.b = static_cast<GLubyte>(mod->getSavedValue<double>("mark-b", 30.0));
	}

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
	template <class T>
	static bool isPractice(T* pl) {
		if constexpr (requires { (bool)pl->m_isPracticeMode; }) return pl->m_isPracticeMode;
		else return false;
	}
	template <class T>
	static bool completed(T* pl) {
		bool over = false;
		if constexpr (requires { (bool)pl->m_hasCompletedLevel; }) over = over || pl->m_hasCompletedLevel;
		if constexpr (requires { (bool)pl->m_levelEndAnimationStarted; }) over = over || pl->m_levelEndAnimationStarted;
		return over;
	}
	// apply queued inputs right away, on versions where handleButton only queues them
	template <class T>
	static void flushQueue(T* gl) {
		if (gl->m_queuedButtons.empty()) return;
		if constexpr (requires { gl->processQueuedButtons(0.f, true); }) gl->processQueuedButtons(0.f, true);
		else if constexpr (requires { gl->processQueuedButtons(); }) gl->processQueuedButtons();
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

	// player values GD's checkpoints do not fully restore (jumping, rotation, ground, orbs, dash)
	template <class P, class F>
	static void playerFields(P* p, F f) {
#define TC_FIELD(name) if constexpr (requires { f(p->name); }) f(p->name);
		TC_FIELD(m_yVelocity) TC_FIELD(m_yVelocityBeforeSlope) TC_FIELD(m_groundYVelocity)
		TC_FIELD(m_fallSpeed) TC_FIELD(m_platformerXVelocity)
		TC_FIELD(m_jumpBuffered) TC_FIELD(m_wasJumpBuffered) TC_FIELD(m_stateJumpBuffered)
		TC_FIELD(m_statePreJump) TC_FIELD(m_stateRingJump) TC_FIELD(m_wasRobotJump)
		TC_FIELD(m_hasEverJumped) TC_FIELD(m_slopeJumpCount) TC_FIELD(m_lastJumpTime)
		TC_FIELD(m_isRotating) TC_FIELD(m_isBallRotating) TC_FIELD(m_ballSpinning)
		TC_FIELD(m_ballRollSpeed) TC_FIELD(m_rotationSpeed) TC_FIELD(m_rotateSpeed)
		TC_FIELD(m_isOnGround) TC_FIELD(m_touchingGround) TC_FIELD(m_wasTouchingGround)
		TC_FIELD(m_stateOnGround) TC_FIELD(m_lastLandTime) TC_FIELD(m_landedSinceFlip)
		TC_FIELD(m_holdingLeft) TC_FIELD(m_holdingRight) TC_FIELD(m_leftPressedFirst)
		TC_FIELD(m_isDashing) TC_FIELD(m_dashX) TC_FIELD(m_dashY) TC_FIELD(m_dashAngle)
		TC_FIELD(m_dashStartTime) TC_FIELD(m_touchedRing) TC_FIELD(m_touchedCustomRing)
		TC_FIELD(m_hasEverHitRing) TC_FIELD(m_ringJumpedSincePress) TC_FIELD(m_usedRingThisStep)
#undef TC_FIELD
	}
	template <class P>
	static PState capture(P* p) {
		PState s;
		if (!p) return s;
		s.valid = true;
		s.rot = p->getRotation();
		playerFields(p, [&s](auto& x) { s.values.push_back(static_cast<double>(x)); });
		if constexpr (requires { s.held[1] = p->m_holdingButtons[1]; }) {
			for (int i = 1; i < 4; ++i) s.held[i] = p->m_holdingButtons[i];
		}
		return s;
	}
	template <class P>
	static void apply(P* p, PState const& s) {
		if (!p || !s.valid) return;
		p->setRotation(s.rot);
		size_t i = 0;
		playerFields(p, [&](auto& x) {
			if (i < s.values.size()) x = static_cast<std::remove_reference_t<decltype(x)>>(s.values[i++]);
		});
		if constexpr (requires { p->m_holdingButtons[1] = true; }) {
			for (int b = 1; b < 4; ++b) p->m_holdingButtons[b] = s.held[b];
		}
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

	// ---------- snapshots (Fast rewind) ----------
	bool wantsSnaps(PlayLayer*) const { return true; }

	void clearSnaps() {
		for (auto& s : snaps) s.cp->release();
		snaps.clear();
	}

	void takeSnap(PlayLayer* pl) {
		int f = cur(pl);
		if (isDead(pl->m_player1) || (!snaps.empty() && snaps.back().frame >= f)) return;
		auto cp = mk(pl);
		if (!cp) return;
		cp->retain();
		snaps.push_back({f, cp, capture(pl->m_player1), capture(pl->m_player2)});
		// keep the very first one, so old frames stay reachable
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
			if (m.frame > f || m.placed) continue;  // a placed mark never moves again
			auto at = trail.find(m.frame);       // reached (or passed): use where the player was on its frame
			auto where = at != trail.end() ? at->second : p;
			m.placed = true;
			m.x = where.x;
			m.y = where.y;
			marksDirty = true;
		}
	}

	void loadMarks() {
		marks.clear();
		std::stringstream all(Mod::get()->getSavedValue<std::string>(levelKey, std::string()));
		std::string item;
		while (std::getline(all, item, ';')) {
			std::stringstream one(item);
			std::vector<std::string> v;
			std::string part;
			while (std::getline(one, part, ',')) v.push_back(part);
			auto num = [&v](size_t i) { return std::atof(v[i].c_str()); };
			Mark m;
			size_t pos;
			if (v.size() == 8) {  // frame,label,r,g,b,placed,x,y
				m.color = {static_cast<GLubyte>(num(2)), static_cast<GLubyte>(num(3)), static_cast<GLubyte>(num(4))};
				pos = 5;
			} else if (v.size() == 6) {  // previous version: frame,number,colour index,placed,x,y
				static const ccColor3B old[8] = {{255, 35, 35}, {255, 145, 25}, {255, 230, 40}, {60, 220, 80},
					{40, 220, 255}, {60, 110, 255}, {190, 80, 255}, {255, 255, 255}};
				m.color = old[std::clamp(static_cast<int>(num(2)), 0, 7)];
				pos = 3;
			} else {
				continue;
			}
			m.frame = static_cast<int>(num(0));
			m.label = v[1];
			m.placed = num(pos) != 0;
			m.x = static_cast<float>(num(pos + 1));
			m.y = static_cast<float>(num(pos + 2));
			marks.push_back(m);
		}
		marksDirty = true;
	}

	void saveMarks() {
		if (levelKey.empty()) return;
		std::string out;
		for (auto const& m : marks) {
			out += fmt::format("{},{},{},{},{},{},{},{};", m.frame, m.label, static_cast<int>(m.color.r),
				static_cast<int>(m.color.g), static_cast<int>(m.color.b), m.placed ? 1 : 0, m.x, m.y);
		}
		Mod::get()->setSavedValue(levelKey, out);
	}

	// ---------- inputs ----------
	// the game queues presses and applies them later; if that did not happen, press the player ourselves
	template <class G>
	void ensureButton(G* gl, bool down, int button, bool p1) {
		auto* p = p1 ? gl->m_player1 : gl->m_player2;
		if (!p) return;
		if constexpr (requires {
			p->m_holdingButtons.find(button)->second;
			p->pushButton(static_cast<PlayerButton>(button));
			p->releaseButton(static_cast<PlayerButton>(button));
		}) {
			auto it = p->m_holdingButtons.find(button);
			bool held = it != p->m_holdingButtons.end() && it->second;
			if (held == down) return;
			if (down) p->pushButton(static_cast<PlayerButton>(button));
			else p->releaseButton(static_cast<PlayerButton>(button));
			gl->m_queuedButtons.clear();  // our own command is applied now: do not apply it twice
			lastDirect = true;
		}
	}

	void sendButton(PlayLayer* pl, bool down, int button, bool p1) {
		lastDirect = false;
		pl->handleButton(down, button, p1);
		flushQueue(pl);
		ensureButton(pl, down, button, p1);
	}

	// forget recorded inputs that have not happened yet in the state we are in
	void cutFuture(int f) {
		for (auto it = inputs.lower_bound(f); it != inputs.end();) {
			if (!it->second.applied) it = inputs.erase(it);
			else ++it;
		}
	}

	// ---------- stepping ----------
	// run exactly one physics frame through GD's own update
	bool advanceOne(PlayLayer* pl) {
		int before = cur(pl);
		int seen = resetSeen;
		for (int i = 0; i < 4 && cur(pl) == before && resetSeen == seen; ++i) {
			stepping = true;
			stepsLeft = 1;  // the game must never run a second frame in this update
			stepsRan = 0;
			pl->update(1.f / 240.f);
			stepping = false;
			stepsLeft = 0;
			// the frame counter must match the physics frames that really ran
			if (resetSeen == seen && cur(pl) != before + stepsRan) {
				pl->m_gameState.m_currentProgress = static_cast<decltype(pl->m_gameState.m_currentProgress)>(before + stepsRan);
			}
		}
		return cur(pl) != before && resetSeen == seen;
	}

	void finishJob(PlayLayer* pl) {
		int wanted = jobTarget;
		jobTarget = -1;
		saveMarks();
		if (diedAt >= 0) note = fmt::format("You die on frame {}", diedAt);
		else if (cur(pl) != wanted) note = fmt::format("Stopped at frame {}", cur(pl));
		else note = fmt::format("At frame {}", wanted);
	}

	void startJob(PlayLayer* pl, int target) {
		jobStart = cur(pl);
		jobTarget = target;
		work();
	}

	void noteEnd(PlayLayer* pl) {
		if (endFrame < 0 && completed(pl)) endFrame = cur(pl);
	}

	void releasePending(PlayLayer* pl) {
		if (pendingReleases.empty()) return;
		auto list = std::move(pendingReleases);
		pendingReleases.clear();
		for (auto const& r : list) sendButton(pl, false, r.button, r.p1);
	}

	// load the newest snapshot before f (so at least one real update redraws the screen)
	int loadSnap(PlayLayer* pl, int f) {
		auto it = std::upper_bound(snaps.begin(), snaps.end(), f - 1, [](int v, Snap const& s) { return v < s.frame; });
		if (it != snaps.begin()) --it;
		Snap s = *it;
		restoring = true;
		ld(pl, s.cp);
		apply(pl->m_player1, s.p1);
		apply(pl->m_player2, s.p2);
		pl->m_queuedButtons.clear();
		restoring = false;
		fixCamera(pl);
		pruneSnaps(s.frame);
		for (auto& [frame, in] : inputs) in.applied = frame < s.frame;
		return s.frame;
	}

	// forget snapshots after frame f: the run changed there
	void pruneSnaps(int f) {
		while (!snaps.empty() && snaps.back().frame > f) {
			snaps.back().cp->release();
			snaps.pop_back();
		}
	}

	bool rewind(PlayLayer* pl, int f) {
		bool restart = canRestart(pl) &&
			(!fastRewind || isDead(pl->m_player1) || snaps.empty() || snaps.front().frame >= f);
		if (!restart && isDead(pl->m_player1)) {
			note = "Wait for the respawn";
			return false;
		}
		if (!restart && snaps.empty()) {
			note = "No history here yet";
			return false;
		}
		jobTarget = -1;
		pendingReleases.clear();
		if (restart) {
			replaying = true;
			pl->resetLevel();
			replaying = false;
			pl->m_queuedButtons.clear();
		} else {
			f = std::max(f, loadSnap(pl, f));
		}
		musicMoved = true;
		diedAt = lastDeath = -1;
		restartJob = restart;
		startJob(pl, f);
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
		liveClick = false;
		markTainted(pl);
		pauseFrame = cur(pl);
		pauseMs = musicMs(FMODAudioEngine::sharedEngine());
		musicMoved = false;
		setAudioPaused(true);
		if (wantsSnaps(pl)) takeSnap(pl);
		freezeNodes(pl, true);
		note = "Paused";
	}

	void unfreeze(PlayLayer* pl) {
		jobTarget = -1;
		int f = cur(pl);
		cutFuture(f);  // anything not replayed yet belongs to the old run
		frozen = false;
		freezeNodes(pl, false);

		// let go of any button the paused run was still holding
		std::map<std::pair<int, bool>, bool> held;
		for (auto const& [frame, in] : inputs) held[{in.button, in.p1}] = in.down;
		for (auto const& r : pendingReleases) held.erase({r.button, r.p1});  // those wait one frame
		for (auto const& [key, down] : held) {
			if (down) sendButton(pl, false, key.first, key.second);
		}

		if (f != pauseFrame || musicMoved) {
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

	// practice and platformer restart from a checkpoint, so they cannot replay from the start
	static bool canRestart(PlayLayer* pl) { return !isPractice(pl) && !pl->m_isPlatformer; }

	static bool menuOpen() {
		auto scene = CCDirector::get()->getRunningScene();
		return scene && scene->template getChildByType<PauseLayer>(0);
	}

	int stepSize() const { return kSteps[std::clamp(stepIdx, 0, 7)]; }
	int curFrame() const {
		int c = cur(PlayLayer::get());
		return endFrame >= 0 ? std::min(c, endFrame) : c;
	}
	bool busy() const { return jobTarget >= 0; }
	int progress() const {
		int span = jobTarget - jobStart;
		return span > 0 ? std::clamp((curFrame() - jobStart) * 100 / span, 0, 100) : 100;
	}

	void saveOptions() {
		auto mod = Mod::get();
		mod->setSavedValue("fast-rewind", fastRewind);
		mod->setSavedValue("click-steps", clickSteps);
		mod->setSavedValue("marks-reached", marksWhenReached);
		mod->setSavedValue("tap-back", tapBack);
		mod->setSavedValue("show-bar", showBar);
		mod->setSavedValue("step", static_cast<double>(stepIdx));
		mod->setSavedValue("mark-r", static_cast<double>(markColor.r));
		mod->setSavedValue("mark-g", static_cast<double>(markColor.g));
		mod->setSavedValue("mark-b", static_cast<double>(markColor.b));
	}

	// ---------- game events (called from main.cpp) ----------
	void onEnter(GJGameLevel* level) {
		inLevel = true;
		frozen = stepping = restoring = inCommands = injecting = replaying = liveClick = tainted = false;
		clearSnaps();
		inputs.clear();
		pendingReleases.clear();
		trail.clear();
		jobTarget = diedAt = lastDeath = -1;
		endFrame = -1;
		note.clear();
		int id = level ? static_cast<int>(level->m_levelID.value()) : 0;
		levelKey = id > 0 ? fmt::format("marks-{}", id)
						  : "marks-local-" + (level ? std::string(level->m_levelName) : std::string());
		loadMarks();
	}

	void onLeave() {
		saveMarks();
		saveOptions();
		setAudioPaused(false);
		inLevel = frozen = stepping = restoring = false;
		jobTarget = -1;
		clearSnaps();
		inputs.clear();
		trail.clear();
		marks.clear();
		levelKey.clear();
	}

	void beforeReset(PlayLayer* pl) {
		restoring = true;
		if (tainted && !replaying) {
			pl->m_isTestMode = oldTestMode;
			tainted = false;
		}
	}

	void onReset(PlayLayer* pl) {
		restoring = false;
		++resetSeen;
		if (!replaying) clearSnaps();
		pendingReleases.clear();
		diedAt = lastDeath = -1;
		if (!replaying) endFrame = -1;
		if (replaying) {  // our own restart: keep the recording and play it again
			for (auto& [frame, in] : inputs) in.applied = false;
			// start with nothing held; the recording presses whatever was held
			if constexpr (requires { (bool)pl->m_player1->m_holdingButtons[1]; }) {
				injecting = true;
				for (int b = 1; b < 4; ++b) {
					if (pl->m_player1 && pl->m_player1->m_holdingButtons[b]) sendButton(pl, false, b, true);
				}
				injecting = false;
			}
		} else {
			jobTarget = -1;
			inputs.clear();
			trail.clear();
			// a button already held when the attempt starts is part of the recording
			if constexpr (requires { (bool)pl->m_player1->m_holdingButtons[1]; }) {
				for (int b = 1; b < 4; ++b) {
					if (pl->m_player1 && pl->m_player1->m_holdingButtons[b]) inputs.emplace(cur(pl), Input{true, b, true, true});
				}
			}
		}
		if (wantsSnaps(pl)) takeSnap(pl);
		recordPos(pl);
		marksDirty = true;
		saveMarks();
		if (frozen && !replaying) {  // restarted while paused: stay paused on the first frame
			markTainted(pl);
			pauseFrame = cur(pl);
			pauseMs = musicMs(FMODAudioEngine::sharedEngine());
		}
	}

	// called after every normal (not stepped) update
	void afterUpdate(PlayLayer* pl) {
		recordPos(pl);
		noteEnd(pl);
		releasePending(pl);
		if (wantsSnaps(pl) && (snaps.empty() || cur(pl) - snaps.back().frame >= INTERVAL)) takeSnap(pl);
	}

	// called at the start of every physics frame
	void beforeCommands(GJBaseGameLayer* gl) {
		recordPos(gl);
		int f = cur(gl);
		stepKey = f;
		inCommands = true;
		if (!stepping) return;
		// replaying frames we already played: press the same buttons again
		std::vector<Input> now;
		auto range = inputs.equal_range(f);
		for (auto it = range.first; it != range.second; ++it) {
			if (it->second.applied) continue;
			it->second.applied = true;
			now.push_back(it->second);
		}
		for (auto const& in : now) {
			injecting = true;
			gl->handleButton(in.down, in.button, in.p1);
			flushQueue(gl);
			ensureButton(gl, in.down, in.button, in.p1);
			injecting = false;
		}
	}

	void afterCommands() { inCommands = false; }

	// false = skip this physics frame (only while stepping, and only after the one we wanted)
	bool allowStep(bool isHalfTick) {
		if (!stepping || isHalfTick) return true;  // half ticks belong to the frame they sit in
		if (stepsLeft <= 0) return false;
		--stepsLeft;
		++stepsRan;
		return true;
	}

	void onButton(GJBaseGameLayer* gl, bool down, int button, bool p1) {
		if (injecting || restoring) return;
		int f = inCommands ? stepKey : cur(gl);
		if (frozen && !stepping) {  // a new input while paused starts a new version of the run
			cutFuture(f);
			pruneSnaps(f);
			if (down) {
				liveClick = true;
				pressStepped = false;
			}
		}
		inputs.emplace(f, Input{down, button, p1, true});
	}

	// a real death while the level is running
	void onDeath(PlayLayer* pl) {
		if (lastDeath < 0) lastDeath = cur(pl);
	}

	// ---------- every rendered frame ----------
	// travel towards jobTarget, a few milliseconds at a time so the screen never locks up
	void work() {
		auto pl = PlayLayer::get();
		if (!busy() || !pl || !inLevel || menuOpen()) return;
		auto start = std::chrono::steady_clock::now();
		// real inputs wait until we arrive, so they cannot disturb the replay
		auto waiting = pl->m_queuedButtons;
		pl->m_queuedButtons.clear();
		while (busy()) {
			if (cur(pl) >= jobTarget || diedAt >= 0 || completed(pl)) {
				finishJob(pl);
				break;
			}
			bool moved = advanceOne(pl);
			noteEnd(pl);
			if (!moved && diedAt < 0 && restartJob && !snaps.empty()) {
				// the replay cannot run (the game is still counting down after the restart):
				// use the snapshots instead of staying at the start
				restartJob = false;
				pl->m_queuedButtons.clear();
				int got = loadSnap(pl, jobTarget);
				if (got > 0) {
					note = "Used a checkpoint (the restart would not run)";
					continue;
				}
			}
			if (diedAt >= 0) diedAt = cur(pl);  // the frame the death happens on
			if (!moved) {
				finishJob(pl);
				break;
			}
			recordPos(pl);
			if (wantsSnaps(pl) && (jobTarget - cur(pl) <= DENSE || snaps.empty() || cur(pl) - snaps.back().frame >= INTERVAL))
				takeSnap(pl);
			pressStepped = true;
			releasePending(pl);
			if (cur(pl) >= jobTarget) {
				finishJob(pl);
				break;
			}
			if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(12)) break;
		}
		for (auto const& command : waiting) pl->m_queuedButtons.push_back(command);
		freezeNodes(pl, true);  // objects spawned while stepping must be frozen too
	}

	// a press and its release waiting together would cancel out: release after the frame
	template <class Q>
	void splitQueued(Q& q) {
		if constexpr (requires { (bool)q[0].m_isPush; static_cast<int>(q[0].m_button); (bool)q[0].m_isPlayer2; }) {
			for (size_t i = 0; i < q.size(); ++i) {
				if (!q[i].m_isPush) continue;
				for (size_t j = i + 1; j < q.size(); ++j) {
					if (!q[j].m_isPush && q[j].m_button == q[i].m_button && q[j].m_isPlayer2 == q[i].m_isPlayer2) {
						pendingReleases.push_back({static_cast<int>(q[j].m_button), !q[j].m_isPlayer2});
						q.erase(q.begin() + j);
						break;
					}
				}
			}
		}
	}

	// clicks the game itself queued while paused (keyboard, controller, platformer buttons)
	void pumpLive() {
		auto pl = PlayLayer::get();
		if (!pl || !inLevel || !frozen || busy() || menuOpen()) return;
		auto& q = pl->m_queuedButtons;
		if (!q.empty()) {
			splitQueued(q);
			flushQueue(pl);
		}
		if (liveClick) {
			liveClick = false;
			if (clickSteps && diedAt < 0) startJob(pl, cur(pl) + 1);
		}
	}

	void frameUpdate() {
		pumpLive();
		work();
		if (auto pl = PlayLayer::get(); pl && inLevel) drawMarks(pl);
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

	// ---------- controls ----------
	void toggleFreeze() {
		auto pl = usable();
		if (!pl) return;
		if (!frozen) {
			freeze(pl);
		} else if (diedAt >= 0) {
			int d = diedAt;
			if (rewind(pl, d - 1)) note = "Moved before the death. Resume again";
		} else {
			unfreeze(pl);
		}
	}

	void goTo(int f) {
		auto pl = usable();
		if (!pl) return;
		if (!frozen) freeze(pl);
		f = std::max(0, f);
		if (endFrame >= 0 && f > endFrame) {
			f = endFrame;
			note = fmt::format("The level ends on frame {}", endFrame);
		}
		int c = cur(pl);
		bool dead = isDead(pl->m_player1);
		if (f < c || dead) {
			rewind(pl, f);
		} else if (f > c) {
			if (diedAt >= 0) note = fmt::format("You die on frame {}. Go back", diedAt);
			else startJob(pl, f);
		} else {
			jobTarget = -1;
			note = fmt::format("At frame {}", f);
		}
	}

	// after a death, "back" counts from the frame you died on
	int refFrame() const {
		if (busy()) return jobTarget;
		auto pl = PlayLayer::get();
		if (pl && lastDeath >= 0 && isDead(pl->m_player1)) return lastDeath;
		return cur(pl);
	}
	void stepBack() { goTo(refFrame() - stepSize()); }
	void stepFwd() { goTo((busy() ? jobTarget : curFrame()) + stepSize()); }

	// is the jump button down in the state we are looking at?
	bool holding() const {
		int c = curFrame();
		bool down = false;
		for (auto const& [frame, in] : inputs) {
			if (in.button == 1 && in.p1 && (frame < c || (frame == c && in.applied))) down = in.down;
		}
		return down;
	}

	// returns true if the button really went down
	bool press() {
		auto pl = usable();
		if (!pl) return false;
		if (!frozen) {
			note = "Pause first, then click";
			return false;
		}
		if (busy() || diedAt >= 0) {
			note = busy() ? "Still moving..." : "You die here. Go back";
			return false;
		}
		if (holding()) sendButton(pl, false, 1, true);  // held from an earlier click: let go so this is a new press
		sendButton(pl, true, 1, true);
		liveClick = false;
		note = fmt::format("Clicked on frame {}{}", cur(pl), lastDirect ? " (direct)" : "");
		if (clickSteps) startJob(pl, cur(pl) + 1);
		return true;
	}

	void release() {
		auto pl = PlayLayer::get();
		if (!pl || !inLevel || !frozen || busy()) return;
		// pressed and released on the same frame would do nothing: let go after the next one
		if (!pressStepped) pendingReleases.push_back({1, true});
		else sendButton(pl, false, 1, true);
	}

	void click() {
		if (press()) release();
	}

	void toggleHold() {
		if (holding()) release();
		else press();
	}

	// go back to the frame of your last click and forget that click
	void undoClick() {
		auto pl = usable();
		if (!pl) return;
		if (!frozen) freeze(pl);
		int c = refFrame();
		auto last = inputs.end();
		for (auto it = inputs.begin(); it != inputs.end(); ++it) {
			if (it->second.down && (it->first < c || (it->first == c && it->second.applied))) last = it;
		}
		if (last == inputs.end()) {
			note = "No click to undo";
			return;
		}
		int t = last->first;
		auto all = inputs;
		inputs = std::multimap<int, Input>(inputs.begin(), last);
		pendingReleases.clear();
		if (rewind(pl, t)) note = fmt::format("Removed the click on frame {}", t);
		else inputs = all;
	}

	void changeStep(int d) {
		stepIdx = std::clamp(stepIdx + d, 0, 7);
		saveOptions();
	}

	void setFast(bool v) {
		fastRewind = v;
		if (auto pl = PlayLayer::get(); pl && inLevel) {
			if (!wantsSnaps(pl)) clearSnaps();
			else takeSnap(pl);
		}
		saveOptions();
		note = v ? "Fast rewind (may be less exact)" : "Accurate rewind";
	}

	// ---------- mark controls ----------
	static std::string nextLabel(std::vector<Mark> const& list) {
		int n = 1;
		for (auto const& m : list) n = std::max(n, static_cast<int>(std::atof(m.label.c_str())) + 1);
		return std::to_string(n);
	}

	// frame < 0 means "the current frame", an empty label means "next number"
	void addMark(int frame, std::string label) {
		auto pl = PlayLayer::get();
		if (!pl || !inLevel) {
			note = "Enter a level first";
			return;
		}
		if (frame < 0) frame = cur(pl);
		Mark m;
		m.frame = frame;
		m.color = markColor;
		for (auto const& old : marks) {
			if (old.frame == frame && label.empty()) label = old.label;
		}
		m.label = label.empty() ? nextLabel(marks) : label;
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
		note = m.placed ? fmt::format("Mark {} on frame {}", m.label, frame)
						: fmt::format("Mark {} appears when you reach {}", m.label, frame);
	}

	// pick a colour; a mark already on that frame is repainted at once
	void setMarkColor(ccColor3B c, int frame) {
		markColor = c;
		if (frame < 0) frame = curFrame();
		for (auto& m : marks) {
			if (m.frame != frame) continue;
			m.color = c;
			marksDirty = true;
		}
	}

	void commitColor() {
		saveOptions();
		saveMarks();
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

	// ---------- drawing ----------
	// a coloured ring with a thin black outline outside and a smaller black circle inside
	static void drawRing(CCDrawNode* d, CCPoint c, ccColor3B col) {
		constexpr int N = 36;
		constexpr float MID = 8.1f, TAU = 6.2831853f;
		auto ring = [&](float half, ccColor4F color) {
			for (int i = 0; i < N; ++i) {
				float a = TAU * i / N, b = TAU * (i + 1) / N;
				d->drawSegment(ccp(c.x + MID * std::cos(a), c.y + MID * std::sin(a)),
					ccp(c.x + MID * std::cos(b), c.y + MID * std::sin(b)), half, color);
			}
		};
		ring(2.9f, ccc4f(0.f, 0.f, 0.f, 1.f));  // black: outline outside, small circle inside
		auto red = ccc4f(col.r / 255.f, col.g / 255.f, col.b / 255.f, 1.f);
		for (int i = 0; i < N; ++i) {
			float a = TAU * i / N, b = TAU * (i + 1) / N, R = 7.8f;
			d->drawSegment(ccp(c.x + R * std::cos(a), c.y + R * std::sin(a)), ccp(c.x + R * std::cos(b), c.y + R * std::sin(b)), 1.6f, red);
		}
	}

	bool shows(Mark const& m, int now) const { return m.placed && (!marksWhenReached || m.frame <= now); }

	void drawMarks(PlayLayer* pl) {
		if (!pl->m_objectLayer) return;
		int now = curFrame();
		unsigned sig = 0;
		for (size_t i = 0; i < marks.size(); ++i) {
			if (shows(marks[i], now)) sig |= 1u << (i % 31);
		}
		if (!marksDirty && sig == drawnSig) return;
		drawnSig = sig;
		marksDirty = false;
		pl->m_objectLayer->removeChildByTag(MARKS_TAG);
		auto root = CCNode::create();
		root->setTag(MARKS_TAG);
		for (auto const& m : marks) {
			if (!shows(m, now)) continue;
			auto d = CCDrawNode::create();
			drawRing(d, ccp(m.x, m.y), m.color);
			root->addChild(d);
			auto l = CCLabelBMFont::create(m.label.c_str(), "bigFont.fnt");
			l->setColor(m.color);
			l->setScale(0.45f);
			l->setAnchorPoint({1.f, 0.5f});
			l->setPosition(ccp(m.x - 14.f, m.y));
			root->addChild(l, 1);
		}
		pl->m_objectLayer->addChild(root, 1000);
	}
};
