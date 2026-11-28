#pragma once
#include <Geode/Geode.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <limits>
#include <type_traits>

using namespace geode::prelude;
namespace fs = std::filesystem;

enum class RState { Idle, Recording, Playing };

struct Action {
	int frame;       // physics step (Frame Fix ON)
	double time;     // accumulated game time (Frame Fix OFF)
	uint8_t button;  // 1 = jump, 2 = left, 3 = right
	bool down;
	bool p1;
	double sub;      // fraction (0..1) of the physics step at which the input happened (0 = step start)
};

// Player state at the start of a physics step (used by Position Fix)
struct Snap {
	int frame;
	float x1, y1, vy1;
	float x2, y2, vy2;
	float rot1, rot2;  // NaN = not recorded (older macro files)
	uint32_t fl1, fl2; // hidden state bit flags (0xFFFFFFFF = not recorded)
};

struct CpMark {
	int frame;
	double time;
};

class Manager {
public:
	static Manager& get() {
		static Manager inst;
		return inst;
	}

	// ---- macro state ----
	RState state = RState::Idle;
	std::vector<Action> actions;
	std::vector<Snap> snaps;
	std::vector<int> restores;  // frames where the run respawned from a practice checkpoint
	size_t restoreCursor = 0;

	// ---- Auto Resume: after a death while recording, replay the good part, then hand control back ----
	bool resuming = false;
	int resumeTarget = 0;
	int lastFrame = 0;  // last frame simulated (the frame you died on)
	std::string toast;  // short on-screen message shown by the overlay
	bool toastGo = false;

	// ---- drift tracker (Playing only): where does the replay stop matching the recording? ----
	int driftCount = 0;        // number of corrections Position Fix had to make
	int firstDriftFrame = -1;  // frame of the first correction
	float firstDriftAmount = 0.f;
	float maxDrift = 0.f;
	int lastDriftFrame = -1;
	unsigned long halfCalls = 0;  // processCommands calls flagged as half ticks (does GD split steps here?)
	unsigned long fullCalls = 0;
	std::vector<CpMark> checkpoints;
	size_t cursor = 0;
	size_t snapCursor = 0;
	int frame = 0;
	double elapsed = 0.0;
	bool injecting = false;
	bool inLevel = false;
	bool curHalf = false;
	bool inProc = false;
	bool prevHalf = false;   // previous processCommands call was a partial (half) tick
	int stepFrame = 0;       // frame number at the first call of the current logical physics step
	double partial = 0.0;    // seconds of the current step already simulated by half ticks
	double curDt = 0.0;      // dt of the processCommands call in progress
	size_t stepFirstAction = 0;  // index of the first action recorded in the current logical step
	bool held[6] = {false, false, false, false, false, false};

	// ---- settings ----
	bool frameFix = true;
	bool posFix = true;
	bool subTick = true;
	bool practiceSync = true;
	bool autoResume = true;
	float resumeRewind = 2.0f;  // seconds to go back from the death point
	bool autoSave = true;
	bool syncPitch = true;
	bool protect = true;
	bool speedInLevelOnly = true;
	bool blockInput = true;
	float speed = 1.f;
	float uiScale = 0.85f;
	float uiOpacity = 0.8f;
	float ballOpacity = 0.95f;

	// ---- macro list ----
	std::vector<std::string> macros;
	std::string selected;
	int page = 0;
	std::string note;

	float lastPitch = -1.f;

	Manager() {
		auto m = Mod::get();
		frameFix = m->getSavedValue<bool>("frame-fix", true);
		posFix = m->getSavedValue<bool>("pos-fix", true);
		subTick = m->getSavedValue<bool>("sub-tick", true);
		practiceSync = m->getSavedValue<bool>("practice-sync", true);
		autoResume = m->getSavedValue<bool>("auto-resume", true);
		resumeRewind = (float)m->getSavedValue<double>("resume-rewind", 2.0);
		autoSave = m->getSavedValue<bool>("auto-save", true);
		syncPitch = m->getSavedValue<bool>("sync-pitch", true);
		protect = m->getSavedValue<bool>("protect", true);
		speedInLevelOnly = m->getSavedValue<bool>("speed-level-only", true);
		blockInput = m->getSavedValue<bool>("block-input", true);
		uiScale = (float)m->getSavedValue<double>("ui-scale", 0.85);
		uiOpacity = (float)m->getSavedValue<double>("ui-opacity", 0.8);
		ballOpacity = (float)m->getSavedValue<double>("ball-opacity", 0.95);
	}

	void persist() {
		auto m = Mod::get();
		m->setSavedValue("frame-fix", frameFix);
		m->setSavedValue("pos-fix", posFix);
		m->setSavedValue("sub-tick", subTick);
		m->setSavedValue("practice-sync", practiceSync);
		m->setSavedValue("auto-resume", autoResume);
		m->setSavedValue("resume-rewind", (double)resumeRewind);
		m->setSavedValue("auto-save", autoSave);
		m->setSavedValue("sync-pitch", syncPitch);
		m->setSavedValue("protect", protect);
		m->setSavedValue("speed-level-only", speedInLevelOnly);
		m->setSavedValue("block-input", blockInput);
		m->setSavedValue("ui-scale", (double)uiScale);
		m->setSavedValue("ui-opacity", (double)uiOpacity);
		m->setSavedValue("ball-opacity", (double)ballOpacity);
	}

	// Version comes straight from mod.json via the Geode loader
	template <class V>
	static std::string verStr(V const& v) {
		if constexpr (requires { std::string(v.toVString()); }) {
			return std::string(v.toVString());
		} else if constexpr (requires { std::string(v.toString()); }) {
			return "v" + std::string(v.toString());
		} else {
			return "";
		}
	}
	static std::string version() { return verStr(Mod::get()->getVersion()); }

	// ---------- Speedhack ----------
	// The actual time scaling is done in the CCScheduler::update hook (main.cpp).
	bool speedActive() const { return speed != 1.f && (!speedInLevelOnly || inLevel); }

	void setSpeed(float v) { speed = std::clamp(std::round(v * 100.f) / 100.f, 0.1f, 10.f); }

	void applyAudio() {
		float pitch = (syncPitch && speedActive()) ? speed : 1.f;
		if (pitch == lastPitch) return;
		auto eng = FMODAudioEngine::sharedEngine();
		if (!eng || !eng->m_system) return;
		FMOD::ChannelGroup* g = nullptr;
		if (eng->m_system->getMasterChannelGroup(&g) == FMOD_OK && g) {
			g->setPitch(pitch);
			lastPitch = pitch;
		}
	}

	// Stats/progress are not saved while a replay plays or speed != 1 (if Protect is on)
	bool isCheating() const { return protect && (speedActive() || state == RState::Playing || resuming); }

	// replaying our own inputs (a normal replay, or the catch-up phase of Auto Resume)
	bool replaying() const { return state == RState::Playing || resuming; }

	// ---------- Frame source ----------
	// Prefer GD's own physics-step counter (exact, survives practice respawns);
	// fall back to our own counter if the member isn't available.
	template <class T>
	static int stepOf(T* gl, int fallback) {
		if constexpr (requires { gl->m_gameState.m_currentProgress; }) {
			return static_cast<int>(gl->m_gameState.m_currentProgress);
		} else {
			return fallback;
		}
	}

	template <class P>
	static float vyOf(P* p) {
		if constexpr (requires { p->m_yVelocity; }) return static_cast<float>(p->m_yVelocity);
		else return 0.f;
	}
	template <class P>
	static void setVy(P* p, float v) {
		if constexpr (requires { p->m_yVelocity = v; }) p->m_yVelocity = v;
	}

	// Hidden player state that a practice-checkpoint restore does not reproduce exactly.
	// Every member is optional: if the bindings don't have it, it is skipped at compile time.
	template <class P>
	static uint32_t flagsOf(P* p) {
		uint32_t f = 0;
		if constexpr (requires { p->m_isOnGround; }) { if (p->m_isOnGround) f |= 1; }
		if constexpr (requires { p->m_isUpsideDown; }) { if (p->m_isUpsideDown) f |= 2; }
		if constexpr (requires { p->m_isOnSlope; }) { if (p->m_isOnSlope) f |= 4; }
		if constexpr (requires { p->m_wasOnSlope; }) { if (p->m_wasOnSlope) f |= 8; }
		if constexpr (requires { p->m_isDashing; }) { if (p->m_isDashing) f |= 16; }
		return f;
	}
	template <class P>
	static void setFlags(P* p, uint32_t f) {
		if constexpr (requires { p->m_isOnGround = true; }) p->m_isOnGround = (f & 1) != 0;
		if constexpr (requires { p->m_isUpsideDown = true; }) p->m_isUpsideDown = (f & 2) != 0;
		if constexpr (requires { p->m_isOnSlope = true; }) p->m_isOnSlope = (f & 4) != 0;
		if constexpr (requires { p->m_wasOnSlope = true; }) p->m_wasOnSlope = (f & 8) != 0;
		if constexpr (requires { p->m_isDashing = true; }) p->m_isDashing = (f & 16) != 0;
	}

	static int keyIdx(int button, bool p1) { return (p1 ? 0 : 3) + std::clamp(button - 1, 0, 2); }

	// ---------- State control ----------
	const char* stateName() const {
		if (resuming) return "Resuming";
		switch (state) {
			case RState::Recording: return "Recording";
			case RState::Playing: return "Playing";
			default: return "Idle";
		}
	}

	double lengthSeconds() const { return actions.empty() ? 0.0 : actions.back().frame / 240.0; }

	void restart() {
		if (auto pl = PlayLayer::get()) pl->resetLevelFromStart();
	}

	void startRecording() {
		actions.clear();
		snaps.clear();
		restores.clear();
		cursor = snapCursor = restoreCursor = 0;
		state = RState::Recording;
		resuming = false;
		note = inLevel ? "Recording..." : "Armed: enter a level";
		restart();
	}

	void startPlaying() {
		if (actions.empty()) {
			note = "Nothing to play";
			return;
		}
		state = RState::Playing;
		cursor = snapCursor = restoreCursor = 0;
		driftCount = 0;
		firstDriftFrame = lastDriftFrame = -1;
		firstDriftAmount = maxDrift = 0.f;
		note = inLevel ? "Playing..." : "Armed: enter a level";
		restart();
	}

	void releaseAll(GJBaseGameLayer* gl) {
		if (!gl) return;
		injecting = true;
		for (int i = 0; i < 6; ++i) {
			if (held[i]) {
				gl->handleButton(false, (i % 3) + 1, i < 3);
				held[i] = false;
			}
		}
		injecting = false;
	}

	void finishRecording() {
		state = RState::Idle;
		note = fmt::format("Recorded {} actions", actions.size());
		if (autoSave && !actions.empty()) {
			std::string n = autoName();
			if (save(n)) {
				refreshList();
				selected = n;
			}
		}
	}

	void stop() {
		resuming = false;
		if (state == RState::Recording) {
			finishRecording();
		} else if (state == RState::Playing) {
			state = RState::Idle;
			releaseAll(PlayLayer::get());
			note = "Playback stopped";
		}
	}

	// remove the last N physics steps from the current macro (fix a bad recording)
	void trimLast(int frames) {
		if (actions.empty()) {
			note = "Nothing to trim";
			return;
		}
		int cut = actions.back().frame - frames;
		actions.erase(std::remove_if(actions.begin(), actions.end(), [&](const Action& a) { return a.frame > cut; }),
			actions.end());
		snaps.erase(std::remove_if(snaps.begin(), snaps.end(), [&](const Snap& s) { return s.frame > cut; }), snaps.end());
		restores.erase(std::remove_if(restores.begin(), restores.end(), [&](int f) { return f > cut; }), restores.end());
		cursor = snapCursor = restoreCursor = 0;
		note = fmt::format("Trimmed to {:.1f}s", lengthSeconds());
	}

	void onEnterLevel() {
		inLevel = true;
		checkpoints.clear();
		frame = 0;
		elapsed = 0.0;
		prevHalf = false;
		partial = 0.0;
		for (auto& h : held) h = false;
	}

	void onLeaveLevel() {
		resuming = false;
		if (state == RState::Recording) finishRecording();
		state = RState::Idle;
		inLevel = false;
		checkpoints.clear();
		for (auto& h : held) h = false;
	}

	// Called after every PlayLayer::resetLevel (death, restart, practice respawn)
	void onReset(PlayLayer* pl) {
		size_t n = pl->m_checkpointArray ? pl->m_checkpointArray->count() : 0;
		if (checkpoints.size() > n) checkpoints.resize(n);  // stay in sync after checkpoint removal

		int fallbackFrame = 0;
		double startTime = 0.0;
		if (pl->m_isPracticeMode && n > 0 && n <= checkpoints.size()) {
			fallbackFrame = checkpoints[n - 1].frame;
			startTime = checkpoints[n - 1].time;
		}
		frame = stepOf(pl, fallbackFrame);
		elapsed = startTime;
		int startFrame = frame;
		prevHalf = false;
		partial = 0.0;
		for (auto& h : held) h = false;

		bool isRestore = pl->m_isPracticeMode && n > 0 && n <= checkpoints.size();
		auto snapIt = std::partition_point(snaps.begin(), snaps.end(), [&](const Snap& s) { return s.frame < startFrame; });

		// Auto Resume: died (or restarted) in a normal run while recording -> keep the good part
		bool resumed = false;
		if (state == RState::Recording && autoResume && !isRestore && !pl->m_isPracticeMode && startFrame == 0 &&
			!actions.empty()) {
			int target = std::max(0, lastFrame - static_cast<int>(std::lround(resumeRewind * 240.f)));
			if (target > 0) {
				actions.erase(std::remove_if(actions.begin(), actions.end(), [&](const Action& a) { return a.frame >= target; }),
					actions.end());
				snaps.erase(std::remove_if(snaps.begin(), snaps.end(), [&](const Snap& sn) { return sn.frame >= target; }),
					snaps.end());
				cursor = snapCursor = restoreCursor = 0;
				resuming = true;
				resumeTarget = target;
				driftCount = 0;
				firstDriftFrame = lastDriftFrame = -1;
				firstDriftAmount = maxDrift = 0.f;
				note = fmt::format("Resuming to {:.1f}s - then it's your turn", target / 240.0);
				toast = "Catching up... wait for GO";
				toastGo = false;
				resumed = true;
			}
		}

		if (resumed) {
			// nothing else to trim, the prefix is kept
		} else if (state == RState::Recording) {
			resuming = false;
			auto it = std::partition_point(actions.begin(), actions.end(),
				[&](const Action& a) { return a.frame < startFrame; });
			actions.erase(it, actions.end());
			snaps.erase(snapIt, snaps.end());
			restores.erase(std::remove_if(restores.begin(), restores.end(), [&](int f) { return f >= startFrame; }),
				restores.end());
			if (isRestore) restores.push_back(startFrame);
		} else if (state == RState::Playing) {
			auto it = std::partition_point(actions.begin(), actions.end(), [&](const Action& a) {
				return frameFix ? a.frame < startFrame : a.time < startTime - 1e-9;
			});
			cursor = static_cast<size_t>(it - actions.begin());
			snapCursor = static_cast<size_t>(snapIt - snaps.begin());
			restoreCursor = static_cast<size_t>(std::lower_bound(restores.begin(), restores.end(), startFrame) - restores.begin());

			// re-press anything that was held at the respawn point
			if (cursor > 0) {
				bool st[6] = {false, false, false, false, false, false};
				for (size_t i = 0; i < cursor; ++i) st[keyIdx(actions[i].button, actions[i].p1)] = actions[i].down;
				injecting = true;
				for (int i = 0; i < 6; ++i) {
					if (st[i]) {
						pl->handleButton(true, (i % 3) + 1, i < 3);
						held[i] = true;
					}
				}
				injecting = false;
			}
		}
	}

	void onCheckpointStored(PlayLayer* pl) { checkpoints.push_back({stepOf(pl, frame), elapsed}); }

	// ---------- Per-step logic ----------
	void tick(GJBaseGameLayer* gl, float dt, bool half) {
		frame = stepOf(gl, half ? frame : frame + 1);
		lastFrame = frame;
		elapsed += dt;
	}

	void record(GJBaseGameLayer* gl, bool down, int button, bool p1) {
		if (state != RState::Recording || injecting || resuming) return;
		// frame = first call of the logical step; sub = how far into that step the input landed
		int f = inProc ? stepFrame : stepOf(gl, frame);
		double sub = inProc ? (curHalf ? partial + curDt : partial) : 0.0;
		actions.push_back({f, elapsed, static_cast<uint8_t>(button), down, p1, sub});
	}

	void captureSnap(GJBaseGameLayer* gl) {
		if (!gl->m_player1) return;
		if (!snaps.empty() && snaps.back().frame == frame) return;
		Snap s{};
		s.frame = frame;
		auto p1 = gl->m_player1;
		s.x1 = p1->getPositionX();
		s.y1 = p1->getPositionY();
		s.vy1 = vyOf(p1);
		s.rot1 = p1->getRotation();
		s.fl1 = flagsOf(p1);
		s.fl2 = 0;
		s.rot2 = 0.f;
		if (auto p2 = gl->m_player2) {
			s.x2 = p2->getPositionX();
			s.y2 = p2->getPositionY();
			s.vy2 = vyOf(p2);
			s.rot2 = p2->getRotation();
			s.fl2 = flagsOf(p2);
		}
		snaps.push_back(s);
	}

	// Position Fix: if the replay drifted from the recording, snap the player back
	void correct(GJBaseGameLayer* gl) {
		if (!posFix || snaps.empty() || !gl->m_player1) return;
		while (snapCursor < snaps.size() && snaps[snapCursor].frame < frame) ++snapCursor;
		if (snapCursor >= snaps.size() || snaps[snapCursor].frame != frame) return;
		auto const& s = snaps[snapCursor++];
		float d = fix(gl->m_player1, s.x1, s.y1, s.vy1, s.rot1, s.fl1);
		if (gl->m_player2) d = std::max(d, fix(gl->m_player2, s.x2, s.y2, s.vy2, s.rot2, s.fl2));
		if (d > 0.f) {
			if (firstDriftFrame < 0) {
				firstDriftFrame = frame;
				firstDriftAmount = d;
			}
			lastDriftFrame = frame;
			maxDrift = std::max(maxDrift, d);
			++driftCount;
		}
	}

	// Forces the exact recorded state every step so no drift can accumulate.
	// Returns how far the player had drifted (0 = it matched the recording exactly).
	template <class P>
	static float fix(P* p, float x, float y, float vy, float rot, uint32_t fl) {
		if (!p) return 0.f;
		auto pos = p->getPosition();
		float dx = std::fabs(pos.x - x), dy = std::fabs(pos.y - y), dv = std::fabs(vyOf(p) - vy);
		float drift = 0.f;
		if (dx > 1e-5f || dy > 1e-5f || dv > 1e-5f) {
			drift = std::max({dx, dy, dv});
			p->setPosition(ccp(x, y));
			setVy(p, vy);
		}
		if (!std::isnan(rot) && std::fabs(p->getRotation() - rot) > 0.01f) p->setRotation(rot);
		if (fl != 0xFFFFFFFFu && flagsOf(p) != fl) {
			setFlags(p, fl);
			drift = std::max(drift, 0.0001f);  // a hidden-state mismatch also counts as drift
		}
		return drift;
	}

	// Sub-tick offsets are stored as a fraction of the step, so they stay correct under Timewarp.
	// Called when a logical step ends: converts the seconds captured by record() into a fraction.
	void finalizeStep(double totalDt) {
		if (totalDt <= 0.0) return;
		for (size_t i = std::min(stepFirstAction, actions.size()); i < actions.size(); ++i) {
			if (actions[i].sub > 0.0) actions[i].sub = std::clamp(actions[i].sub / totalDt, 0.0, 0.999);
		}
	}

	// Practice Sync: the recording respawned from a practice checkpoint at these frames. Replaying from
	// the level start never goes through GD's checkpoint restore, so do the same create+load here.
	template <class T>
	static void doRestore(T* pl) {
		if constexpr (requires { pl->loadFromCheckpoint(pl->createCheckpoint()); }) {
			if (auto cp = pl->createCheckpoint()) pl->loadFromCheckpoint(cp);
		}
	}

	void syncRestore(PlayLayer* pl) {
		if (!practiceSync || restores.empty() || !pl || pl->m_isPracticeMode) return;
		while (restoreCursor < restores.size() && restores[restoreCursor] < frame) ++restoreCursor;
		if (restoreCursor < restores.size() && restores[restoreCursor] == frame) {
			++restoreCursor;
			doRestore(pl);
			frame = stepOf(pl, frame);
		}
	}

	bool playbackFinished() const { return cursor >= actions.size(); }

	// true if the next action belongs to this step and happened part-way through it
	bool nextIsSplit() const {
		if (!subTick || !frameFix || cursor >= actions.size()) return false;
		auto const& a = actions[cursor];
		return a.frame == frame && a.sub > 1e-7;
	}

	// inject every action that is due at the start of this step (sub-tick ones are handled by the split in main.cpp)
	void injectDue(GJBaseGameLayer* gl) {
		injecting = true;
		while (cursor < actions.size()) {
			auto const& a = actions[cursor];
			bool due = frameFix ? (a.frame <= frame) : (a.time <= elapsed + 1e-9);
			if (!due) break;
			if (nextIsSplit()) break;
			gl->handleButton(a.down, a.button, a.p1);
			held[keyIdx(a.button, a.p1)] = a.down;
			++cursor;
		}
		injecting = false;
	}

	// ---------- Macro files ----------
	// Geode v6 returns asp::fs::Path from getSaveDir(); convert to std::filesystem::path
	template <class P>
	static fs::path toStd(P const& p) {
		if constexpr (std::is_convertible_v<P, fs::path>) {
			return fs::path(p);
		} else if constexpr (requires { std::string(p.toString()); }) {
			return fs::path(std::string(p.toString()));
		} else if constexpr (requires { std::string(p.string()); }) {
			return fs::path(std::string(p.string()));
		} else {
			return fs::path(std::string(p.c_str()));
		}
	}

	static fs::path dir() {
		fs::path d = toStd(Mod::get()->getSaveDir()) / "macros";
		std::error_code ec;
		fs::create_directories(d, ec);
		return d;
	}

	void refreshList() {
		macros.clear();
		std::error_code ec;
		for (auto& e : fs::directory_iterator(dir(), ec)) {
			if (e.path().extension() == ".crp") macros.push_back(e.path().stem().string());
		}
		std::sort(macros.begin(), macros.end());
		if (!selected.empty() && std::find(macros.begin(), macros.end(), selected) == macros.end()) selected.clear();
		int pages = std::max(1, ((int)macros.size() + 3) / 4);
		page = std::clamp(page, 0, pages - 1);
	}

	// "<level name> <n>", safe for file names and unique
	std::string autoName() const {
		std::string base = "Macro";
		if (auto pl = PlayLayer::get()) {
			std::string n = pl->m_level->m_levelName;
			if (!n.empty()) base = n;
		}
		for (auto& ch : base) {
			if (!(std::isalnum((unsigned char)ch) || ch == ' ' || ch == '-' || ch == '_')) ch = '_';
		}
		for (int i = 1; i < 10000; ++i) {
			std::string cand = fmt::format("{} {}", base, i);
			if (!fs::exists(dir() / (cand + ".crp"))) return cand;
		}
		return fmt::format("{} {}", base, (long long)std::time(nullptr));
	}

	template <class T>
	static void wr(std::ofstream& f, T v) { f.write(reinterpret_cast<char const*>(&v), sizeof(T)); }
	template <class T>
	static bool rd(std::ifstream& f, T& v) { return (bool)f.read(reinterpret_cast<char*>(&v), sizeof(T)); }

	// File format v2: actions (with half-tick flag) followed by player snapshots
	bool save(std::string const& name) {
		if (actions.empty()) {
			note = "No actions to save";
			return false;
		}
		std::ofstream f(dir() / (name + ".crp"), std::ios::binary);
		if (!f) {
			note = "Could not write file";
			return false;
		}
		f.write("CRPL", 4);
		wr<uint8_t>(f, 5);
		wr<uint32_t>(f, static_cast<uint32_t>(actions.size()));
		for (auto const& a : actions) {
			wr<int32_t>(f, a.frame);
			wr<double>(f, a.time);
			wr<uint8_t>(f, a.button);
			wr<uint8_t>(f, static_cast<uint8_t>((a.down ? 1 : 0) | (a.p1 ? 2 : 0)));
			wr<double>(f, a.sub);
		}
		wr<uint32_t>(f, static_cast<uint32_t>(snaps.size()));
		for (auto const& s : snaps) {
			wr<int32_t>(f, s.frame);
			wr<float>(f, s.x1);
			wr<float>(f, s.y1);
			wr<float>(f, s.vy1);
			wr<float>(f, s.x2);
			wr<float>(f, s.y2);
			wr<float>(f, s.vy2);
			wr<float>(f, s.rot1);
			wr<float>(f, s.rot2);
			wr<uint32_t>(f, s.fl1);
			wr<uint32_t>(f, s.fl2);
		}
		wr<uint32_t>(f, static_cast<uint32_t>(restores.size()));
		for (int r : restores) wr<int32_t>(f, r);
		note = "Saved " + name;
		return true;
	}

	bool load(std::string const& name) {
		std::ifstream f(dir() / (name + ".crp"), std::ios::binary);
		if (!f) {
			note = "File not found";
			return false;
		}
		char magic[4];
		uint8_t ver = 0;
		uint32_t count = 0;
		if (!f.read(magic, 4) || std::string(magic, 4) != "CRPL" || !rd(f, ver) || (ver < 1 || ver > 5) ||
			!rd(f, count) || count > 5000000) {
			note = "Invalid macro file";
			return false;
		}
		std::vector<Action> out;
		out.reserve(count);
		for (uint32_t i = 0; i < count; ++i) {
			int32_t fr;
			double t;
			uint8_t b, flags;
			double sub = 0.0;
			if (!rd(f, fr) || !rd(f, t) || !rd(f, b) || !rd(f, flags) || (ver >= 3 && !rd(f, sub))) {
				note = "Macro file truncated";
				return false;
			}
			if (ver == 3) sub = 0.0;  // v3 stored seconds, not a fraction: can't be used safely
			out.push_back({fr, t, b, (flags & 1) != 0, (flags & 2) != 0, sub});
		}
		std::vector<Snap> sn;
		if (ver >= 2) {
			uint32_t sc = 0;
			if (!rd(f, sc) || sc > 20000000) {
				note = "Macro file truncated";
				return false;
			}
			sn.reserve(sc);
			for (uint32_t i = 0; i < sc; ++i) {
				Snap s{};
				s.rot1 = s.rot2 = std::numeric_limits<float>::quiet_NaN();
				s.fl1 = s.fl2 = 0xFFFFFFFFu;
				int32_t fr;
				if (!rd(f, fr) || !rd(f, s.x1) || !rd(f, s.y1) || !rd(f, s.vy1) || !rd(f, s.x2) || !rd(f, s.y2) ||
					!rd(f, s.vy2) || (ver >= 4 && (!rd(f, s.rot1) || !rd(f, s.rot2))) ||
					(ver >= 5 && (!rd(f, s.fl1) || !rd(f, s.fl2)))) {
					note = "Macro file truncated";
					return false;
				}
				s.frame = fr;
				sn.push_back(s);
			}
		}
		std::vector<int> rs;
		if (ver >= 5) {
			uint32_t rc = 0;
			if (!rd(f, rc) || rc > 1000000) {
				note = "Macro file truncated";
				return false;
			}
			for (uint32_t i = 0; i < rc; ++i) {
				int32_t r;
				if (!rd(f, r)) {
					note = "Macro file truncated";
					return false;
				}
				rs.push_back(r);
			}
		}
		actions = std::move(out);
		snaps = std::move(sn);
		restores = std::move(rs);
		cursor = snapCursor = restoreCursor = 0;
		note = fmt::format("Loaded {} actions", actions.size());
		return true;
	}

	bool remove(std::string const& name) {
		std::error_code ec;
		bool ok = fs::remove(dir() / (name + ".crp"), ec);
		note = ok ? "Deleted " + name : "Delete failed";
		return ok;
	}
};
