#pragma once
#include <Geode/Geode.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <type_traits>

using namespace geode::prelude;
namespace fs = std::filesystem;

// =====================================================================
// ClaudeReplay - minimal record / replay engine
//
//  * Every input is tagged with GD's own physics step number (m_currentProgress).
//  * Recording: tag = the step GD is processing when the input is handled.
//  * Replay: at the start of every step, inject every input tagged with that step.
//  * Nothing else touches the game. No state writes, no speed changes.
// =====================================================================

enum class RState { Idle, Recording, Playing };

struct Action {
	int frame;
	uint8_t button;  // 1 = jump, 2 = left, 3 = right
	bool down;
	bool p1;
};

class Manager {
public:
	static Manager& get() {
		static Manager inst;
		return inst;
	}

	RState state = RState::Idle;
	std::vector<Action> actions;
	size_t cursor = 0;

	bool inLevel = false;
	bool inProc = false;       // inside GD's own processCommands
	bool injecting = false;    // we are injecting an input ourselves
	int entryStep = 0;         // step number at the start of the current processCommands call
	bool held[6] = {false, false, false, false, false, false};

	std::vector<std::string> macros;
	std::string selected;
	int page = 0;
	std::string note;

	// ---- speedhack: scales the game loop's delta time (see CCScheduler hook in main.cpp) ----
	float speed = 1.f;
	float lastPitch = -1.f;
	bool speedActive() const { return inLevel && speed != 1.f; }
	void setSpeed(float v) { speed = std::clamp(std::round(v * 100.f) / 100.f, 0.1f, 10.f); }

	// keep the music in step with the game speed
	void applyAudio() {
		float pitch = speedActive() ? speed : 1.f;
		if (pitch == lastPitch) return;
		auto eng = FMODAudioEngine::sharedEngine();
		if (!eng || !eng->m_system) return;
		FMOD::ChannelGroup* g = nullptr;
		if (eng->m_system->getMasterChannelGroup(&g) == FMOD_OK && g) {
			g->setPitch(pitch);
			lastPitch = pitch;
		}
	}

	// GD's physics step counter
	static int stepOf(GJBaseGameLayer* gl) { return static_cast<int>(gl->m_gameState.m_currentProgress); }

	// version comes straight from mod.json through the Geode loader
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

	const char* stateName() const {
		switch (state) {
			case RState::Recording: return "Recording";
			case RState::Playing: return "Playing";
			default: return "Idle";
		}
	}

	static int keyIdx(int button, bool p1) { return (p1 ? 0 : 3) + std::clamp(button - 1, 0, 2); }

	// ---------- control ----------
	void restart() {
		if (auto pl = PlayLayer::get()) pl->resetLevelFromStart();
	}

	void startRecording() {
		actions.clear();
		cursor = 0;
		state = RState::Recording;
		note = inLevel ? "Recording..." : "Enter a level to start";
		restart();
	}

	void startPlaying() {
		if (actions.empty()) {
			note = "Nothing to play";
			return;
		}
		cursor = 0;
		state = RState::Playing;
		note = inLevel ? "Playing..." : "Enter a level to start";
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

	void stop() {
		if (state == RState::Recording) {
			state = RState::Idle;
			note = fmt::format("Recorded {} inputs", actions.size());
			if (!actions.empty()) {
				std::string n = autoName();
				if (save(n)) {
					refreshList();
					selected = n;
				}
			}
		} else if (state == RState::Playing) {
			state = RState::Idle;
			releaseAll(PlayLayer::get());
			note = "Stopped";
		}
	}

	// ---------- level lifecycle ----------
	void onEnterLevel() {
		inLevel = true;
		for (auto& h : held) h = false;
	}

	void onLeaveLevel() {
		if (state != RState::Idle) stop();
		inLevel = false;
		for (auto& h : held) h = false;
	}

	// after every PlayLayer::resetLevel (death, restart, practice respawn)
	void onReset(PlayLayer* pl) {
		int p0 = stepOf(pl);
		for (auto& h : held) h = false;
		if (state == RState::Recording) {
			// drop everything recorded at or after the respawn step
			actions.erase(std::remove_if(actions.begin(), actions.end(), [&](const Action& a) { return a.frame >= p0; }),
				actions.end());
		} else if (state == RState::Playing) {
			cursor = static_cast<size_t>(std::partition_point(actions.begin(), actions.end(),
				[&](const Action& a) { return a.frame < p0; }) - actions.begin());
		}
	}

	// ---------- per-step logic ----------
	void record(GJBaseGameLayer* gl, bool down, int button, bool p1) {
		if (state != RState::Recording || injecting) return;
		// handled inside a step -> that step; handed over just before one -> the next (current) step
		int f = inProc ? entryStep : stepOf(gl);
		actions.push_back({f, static_cast<uint8_t>(button), down, p1});
	}

	bool finished() const { return cursor >= actions.size(); }

	void inject(GJBaseGameLayer* gl, int step) {
		injecting = true;
		while (cursor < actions.size() && actions[cursor].frame <= step) {
			auto const& a = actions[cursor];
			gl->handleButton(a.down, a.button, a.p1);
			held[keyIdx(a.button, a.p1)] = a.down;
			++cursor;
		}
		injecting = false;
	}

	// ---------- macro files ----------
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
			if (e.path().extension() == ".crx") macros.push_back(e.path().stem().string());
		}
		std::sort(macros.begin(), macros.end());
		if (!selected.empty() && std::find(macros.begin(), macros.end(), selected) == macros.end()) selected.clear();
		int pages = std::max(1, ((int)macros.size() + 2) / 3);
		page = std::clamp(page, 0, pages - 1);
	}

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
			if (!fs::exists(dir() / (cand + ".crx"))) return cand;
		}
		return fmt::format("{} {}", base, (long long)std::time(nullptr));
	}

	template <class T>
	static void wr(std::ofstream& f, T v) { f.write(reinterpret_cast<char const*>(&v), sizeof(T)); }
	template <class T>
	static bool rd(std::ifstream& f, T& v) { return (bool)f.read(reinterpret_cast<char*>(&v), sizeof(T)); }

	bool save(std::string const& name) {
		std::ofstream f(dir() / (name + ".crx"), std::ios::binary);
		if (!f) {
			note = "Could not save";
			return false;
		}
		f.write("CRX1", 4);
		wr<uint32_t>(f, static_cast<uint32_t>(actions.size()));
		for (auto const& a : actions) {
			wr<int32_t>(f, a.frame);
			wr<uint8_t>(f, a.button);
			wr<uint8_t>(f, static_cast<uint8_t>((a.down ? 1 : 0) | (a.p1 ? 2 : 0)));
		}
		note = "Saved " + name;
		return true;
	}

	bool load(std::string const& name) {
		std::ifstream f(dir() / (name + ".crx"), std::ios::binary);
		char magic[4];
		uint32_t count = 0;
		if (!f || !f.read(magic, 4) || std::string(magic, 4) != "CRX1" || !rd(f, count) || count > 5000000) {
			note = "Could not load";
			return false;
		}
		std::vector<Action> out;
		out.reserve(count);
		for (uint32_t i = 0; i < count; ++i) {
			int32_t fr;
			uint8_t b, flags;
			if (!rd(f, fr) || !rd(f, b) || !rd(f, flags)) {
				note = "File damaged";
				return false;
			}
			out.push_back({fr, b, (flags & 1) != 0, (flags & 2) != 0});
		}
		actions = std::move(out);
		cursor = 0;
		note = fmt::format("Loaded {} inputs", actions.size());
		return true;
	}

	bool remove(std::string const& name) {
		std::error_code ec;
		bool ok = fs::remove(dir() / (name + ".crx"), ec);
		note = ok ? "Deleted" : "Delete failed";
		return ok;
	}
};
