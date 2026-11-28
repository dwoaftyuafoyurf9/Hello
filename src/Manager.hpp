#pragma once
#include <Geode/Geode.hpp>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>

using namespace geode::prelude;
namespace fs = std::filesystem;

enum class RState { Idle, Recording, Playing };

struct Action {
	int frame;       // physics step index (used when Frame Fix is ON)
	double time;     // game-clock seconds  (used when Frame Fix is OFF)
	uint8_t button;  // 1 = jump, 2 = left, 3 = right
	bool down;
	bool p1;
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

	RState state = RState::Idle;
	std::vector<Action> actions;
	std::vector<CpMark> checkpoints;
	size_t cursor = 0;
	int frame = 0;
	double elapsed = 0.0;
	bool injecting = false;

	bool frameFix = true;
	bool syncPitch = true;
	bool protect = true;
	float speed = 1.f;

	std::vector<std::string> macros;
	int macroIndex = 0;
	std::string note;

	Manager() {
		auto m = Mod::get();
		frameFix = m->getSavedValue<bool>("frame-fix", true);
		syncPitch = m->getSavedValue<bool>("sync-pitch", true);
		protect = m->getSavedValue<bool>("protect", true);
	}

	void persist() {
		auto m = Mod::get();
		m->setSavedValue("frame-fix", frameFix);
		m->setSavedValue("sync-pitch", syncPitch);
		m->setSavedValue("protect", protect);
	}

	// Stats/progress are not saved while a replay plays or speed != 1 (if Protect is on)
	bool isCheating() const {
		return protect && (speed != 1.f || state == RState::Playing);
	}

	// ---------- Speedhack ----------
	void setSpeed(float v) {
		speed = std::clamp(std::round(v * 100.f) / 100.f, 0.05f, 10.f);
		applySpeed();
	}

	void applySpeed() {
		if (auto d = CCDirector::get()) {
			if (auto s = d->getScheduler()) s->setTimeScale(speed);
		}
		if (auto eng = FMODAudioEngine::sharedEngine()) {
			if (eng->m_system) {
				FMOD::ChannelGroup* g = nullptr;
				if (eng->m_system->getMasterChannelGroup(&g) == FMOD_OK && g) {
					g->setPitch(syncPitch ? speed : 1.f);
				}
			}
		}
	}

	// ---------- State control ----------
	const char* stateName() const {
		switch (state) {
			case RState::Recording: return "Recording";
			case RState::Playing: return "Playing";
			default: return "Idle";
		}
	}

	void restart() {
		if (auto pl = PlayLayer::get()) {
			pl->resetLevelFromStart();
		} else {
			frame = 0;
			elapsed = 0.0;
			cursor = 0;
			checkpoints.clear();
		}
	}

	void startRecording() {
		actions.clear();
		cursor = 0;
		state = RState::Recording;
		note = PlayLayer::get() ? "Recording..." : "Armed: enter a level";
		restart();
	}

	void startPlaying() {
		if (actions.empty()) {
			note = "Nothing to play";
			return;
		}
		state = RState::Playing;
		cursor = 0;
		note = PlayLayer::get() ? "Playing..." : "Armed: enter a level";
		restart();
	}

	void stop() {
		if (state == RState::Recording) {
			note = fmt::format("Recorded {} actions", actions.size());
		} else if (state == RState::Playing) {
			note = "Playback stopped";
		}
		state = RState::Idle;
	}

	void onLeaveLevel() {
		if (state != RState::Idle) stop();
		checkpoints.clear();
	}

	// Called after every PlayLayer::resetLevel (death, restart, practice respawn)
	void onReset(PlayLayer* pl) {
		int startFrame = 0;
		double startTime = 0.0;

		size_t n = pl->m_checkpointArray ? pl->m_checkpointArray->count() : 0;
		if (checkpoints.size() > n) checkpoints.resize(n);  // keeps list in sync after checkpoint removal
		if (pl->m_isPracticeMode && n > 0 && n <= checkpoints.size()) {
			startFrame = checkpoints[n - 1].frame;
			startTime = checkpoints[n - 1].time;
		}
		frame = startFrame;
		elapsed = startTime;

		if (state == RState::Recording) {
			// drop everything recorded after the respawn point
			auto it = std::partition_point(actions.begin(), actions.end(),
				[&](const Action& a) { return a.frame < startFrame; });
			actions.erase(it, actions.end());
		} else if (state == RState::Playing) {
			auto it = std::partition_point(actions.begin(), actions.end(), [&](const Action& a) {
				return frameFix ? a.frame < startFrame : a.time < startTime - 1e-9;
			});
			cursor = static_cast<size_t>(it - actions.begin());
		}
	}

	void onCheckpointStored() { checkpoints.push_back({frame, elapsed}); }

	// ---------- Per-step logic ----------
	void tick(float dt) {
		++frame;
		elapsed += dt;
	}

	void record(bool down, int button, bool p1) {
		if (state != RState::Recording || injecting) return;
		actions.push_back({frame, elapsed, static_cast<uint8_t>(button), down, p1});
	}

	bool playbackFinished() const { return cursor >= actions.size(); }

	void injectDue(GJBaseGameLayer* gl) {
		injecting = true;
		while (cursor < actions.size()) {
			auto const& a = actions[cursor];
			bool due = frameFix ? (a.frame <= frame) : (a.time <= elapsed + 1e-9);
			if (!due) break;
			gl->handleButton(a.down, a.button, a.p1);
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
		macroIndex = std::clamp(macroIndex, 0, std::max(0, (int)macros.size() - 1));
	}

	std::string defaultName() const {
		int id = 0;
		if (auto pl = PlayLayer::get()) id = pl->m_level->m_levelID.value();
		return fmt::format("L{}_{}", id, (long long)std::time(nullptr));
	}

	template <class T>
	static void wr(std::ofstream& f, T v) { f.write(reinterpret_cast<char const*>(&v), sizeof(T)); }
	template <class T>
	static bool rd(std::ifstream& f, T& v) { return (bool)f.read(reinterpret_cast<char*>(&v), sizeof(T)); }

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
		wr<uint8_t>(f, 1);
		wr<uint32_t>(f, static_cast<uint32_t>(actions.size()));
		for (auto const& a : actions) {
			wr<int32_t>(f, a.frame);
			wr<double>(f, a.time);
			wr<uint8_t>(f, a.button);
			wr<uint8_t>(f, static_cast<uint8_t>((a.down ? 1 : 0) | (a.p1 ? 2 : 0)));
		}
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
		if (!f.read(magic, 4) || std::string(magic, 4) != "CRPL" || !rd(f, ver) || ver != 1 || !rd(f, count) ||
			count > 5000000) {
			note = "Invalid macro file";
			return false;
		}
		std::vector<Action> out;
		out.reserve(count);
		for (uint32_t i = 0; i < count; ++i) {
			int32_t fr;
			double t;
			uint8_t b, flags;
			if (!rd(f, fr) || !rd(f, t) || !rd(f, b) || !rd(f, flags)) {
				note = "Macro file truncated";
				return false;
			}
			out.push_back({fr, t, b, (flags & 1) != 0, (flags & 2) != 0});
		}
		actions = std::move(out);
		cursor = 0;
		note = fmt::format("Loaded {} ({} actions)", name, actions.size());
		return true;
	}

	bool remove(std::string const& name) {
		std::error_code ec;
		bool ok = fs::remove(dir() / (name + ".crp"), ec);
		note = ok ? "Deleted " + name : "Delete failed";
		return ok;
	}
};
