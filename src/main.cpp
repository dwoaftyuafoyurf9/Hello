// GD Bot for Geode v6.0.0 / Geometry Dash 2.2091
//
// Features
//  - Records every press/release with the exact physics frame it happened on.
//  - Records the full per-frame player state (X/Y position, X/Y velocity, rotation, P1 + P2)
//    for every physics frame generated while recording.
//  - Replays by injecting inputs on their exact frames, and (optionally) corrects any drift
//    against the recorded position/velocity.
//  - Speedhack via CCScheduler.
//  - Removing a checkpoint / dying / restarting truncates the macro back to the frame you
//    actually resume from, so no stale inputs or frames survive.
//
// NOTE: written against Geode bindings as I know them; verify hook signatures against the
// bindings shipped with your installed SDK (see README comments marked VERIFY).

#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/CCScheduler.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

using namespace geode::prelude;

namespace gdbot {

    enum class Mode { Off, Record, Replay };

    constexpr uint32_t kMagic = 0x4D424447; // "GDBM"
    constexpr uint16_t kVersion = 1;

    struct Input {
        uint32_t frame = 0;
        uint8_t button = 1;
        bool down = false;
        bool p1 = true;
    };

    struct PState {
        double x = 0, y = 0, xVel = 0, yVel = 0;
        float rot = 0;
    };

    struct FrameRec {
        PState p1, p2;
    };

    struct Macro {
        uint32_t levelID = 0;
        float speed = 1.f;
        std::vector<Input> inputs;
        std::vector<FrameRec> frames; // frames[n] = state AFTER physics step n

        uint32_t presses() const {
            return (uint32_t)std::count_if(inputs.begin(), inputs.end(), [](Input const& i) { return i.down; });
        }
        uint32_t releases() const {
            return (uint32_t)std::count_if(inputs.begin(), inputs.end(), [](Input const& i) { return !i.down; });
        }
        // index of first input with frame >= f
        size_t firstInputAt(uint32_t f) const {
            return std::lower_bound(inputs.begin(), inputs.end(), f,
                [](Input const& i, uint32_t fr) { return i.frame < fr; }) - inputs.begin();
        }
        // Drop everything from frame f onward (we resume AT step f, so it gets re-recorded).
        void truncate(uint32_t f) {
            inputs.resize(firstInputAt(f));
            if (frames.size() > f) frames.resize(f);
        }
    };

    // ---- tiny binary (de)serializer -------------------------------------------------
    struct Writer {
        std::vector<uint8_t> b;
        template <class T> void put(T v) {
            auto p = reinterpret_cast<uint8_t const*>(&v);
            b.insert(b.end(), p, p + sizeof(T));
        }
    };
    struct Reader {
        std::vector<uint8_t> const& b;
        size_t i = 0;
        bool ok = true;
        template <class T> T get() {
            T v{};
            if (i + sizeof(T) > b.size()) { ok = false; return v; }
            std::memcpy(&v, &b[i], sizeof(T));
            i += sizeof(T);
            return v;
        }
    };

    static void putState(Writer& w, PState const& s) {
        w.put<double>(s.x); w.put<double>(s.y);
        w.put<double>(s.xVel); w.put<double>(s.yVel);
        w.put<float>(s.rot);
    }
    static PState getState(Reader& r) {
        PState s;
        s.x = r.get<double>(); s.y = r.get<double>();
        s.xVel = r.get<double>(); s.yVel = r.get<double>();
        s.rot = r.get<float>();
        return s;
    }

    static std::string cleanName(std::string n) {
        for (auto& c : n) {
            if (!(std::isalnum((unsigned char)c) || c == '_' || c == '-')) c = '_';
        }
        if (n.empty()) n = "macro";
        return n;
    }

    static auto macroPath() {
        auto dir = Mod::get()->getSaveDir() / "macros";
        (void)utils::file::createDirectoryAll(dir);
        return dir / (cleanName(Mod::get()->getSettingValue<std::string>("macro-name")) + ".gdbm");
    }

    // Cached speedhack value (read from settings occasionally, never per physics step)
    inline std::atomic<float> g_speed{1.f};

    static float readSpeedSetting() {
        double s = Mod::get()->getSettingValue<double>("speedhack");
        if (s < 0.05) s = 0.05;
        if (s > 10.0) s = 10.0;
        return (float)s;
    }

    // ---- global bot state -------------------------------------------------------------
    struct Bot {
        bool correction = true;     // cached settings (reading settings every step is slow)
        double tolerance = 0.01;
        Mode mode = Mode::Off;
        Macro macro;
        uint32_t stepFrame = 0;     // physics frame currently being simulated
        bool inStep = false;
        size_t cursor = 0;          // next input to inject (replay)
        bool injecting = false;     // our own handleButton call
        uint32_t corrections = 0;   // replay drift corrections applied
        uint32_t lateInputs = 0;    // inputs that were applied after their frame (should stay 0)
        int lastCpCount = 0;        // checkpoint count last seen (to detect removal)
        bool respawnQueued = false;

        static Bot& get() { static Bot b; return b; }

        void begin(GJGameLevel* level) {
            macro = Macro{};
            cursor = 0; corrections = 0; lateInputs = 0; stepFrame = 0; inStep = false; injecting = false;

            correction = Mod::get()->getSettingValue<bool>("correction");
            tolerance = Mod::get()->getSettingValue<double>("tolerance");
            g_speed = readSpeedSetting();

            auto m = Mod::get()->getSettingValue<std::string>("mode");
            mode = m == "Record" ? Mode::Record : (m == "Replay" ? Mode::Replay : Mode::Off);
            uint32_t id = level ? (uint32_t)level->m_levelID.value() : 0;

            if (mode == Mode::Record) {
                macro.levelID = id;
                macro.speed = (float)Mod::get()->getSettingValue<double>("speedhack");
                log::info("GDBot: recording");
            }
            else if (mode == Mode::Replay) {
                if (!load(id)) mode = Mode::Off;
            }
        }

        bool save() {
            Writer w;
            w.put<uint32_t>(kMagic);
            w.put<uint16_t>(kVersion);
            w.put<uint32_t>(macro.levelID);
            w.put<float>(macro.speed);
            w.put<uint32_t>(macro.presses());
            w.put<uint32_t>(macro.releases());
            w.put<uint32_t>((uint32_t)macro.frames.size());
            w.put<uint32_t>((uint32_t)macro.inputs.size());
            for (auto const& i : macro.inputs) {
                w.put<uint32_t>(i.frame);
                w.put<uint8_t>(i.button);
                w.put<uint8_t>(i.down ? 1 : 0);
                w.put<uint8_t>(i.p1 ? 1 : 0);
            }
            for (auto const& f : macro.frames) {
                putState(w, f.p1);
                putState(w, f.p2);
            }
            auto res = utils::file::writeBinary(macroPath(), w.b);
            if (res.isErr()) {
                log::error("GDBot: failed to save macro");
                return false;
            }
            log::info("GDBot: saved {} inputs ({} presses, {} releases), {} frames",
                macro.inputs.size(), macro.presses(), macro.releases(), macro.frames.size());
            return true;
        }

        bool load(uint32_t levelID) {
            auto res = utils::file::readBinary(macroPath());
            if (res.isErr()) {
                log::error("GDBot: macro file not found/readable");
                return false;
            }
            auto const& bytes = res.unwrap();
            Reader r{bytes};
            if (r.get<uint32_t>() != kMagic || r.get<uint16_t>() != kVersion) {
                log::error("GDBot: bad macro header/version");
                return false;
            }
            Macro m;
            m.levelID = r.get<uint32_t>();
            m.speed = r.get<float>();
            uint32_t presses = r.get<uint32_t>();
            uint32_t releases = r.get<uint32_t>();
            uint32_t frameCount = r.get<uint32_t>();
            uint32_t inputCount = r.get<uint32_t>();
            // sanity limits before allocating
            if (!r.ok || inputCount > 50'000'000 || frameCount > 100'000'000) return false;
            m.inputs.resize(inputCount);
            for (auto& i : m.inputs) {
                i.frame = r.get<uint32_t>();
                i.button = r.get<uint8_t>();
                i.down = r.get<uint8_t>() != 0;
                i.p1 = r.get<uint8_t>() != 0;
            }
            m.frames.resize(frameCount);
            for (auto& f : m.frames) {
                f.p1 = getState(r);
                f.p2 = getState(r);
            }
            if (!r.ok) { log::error("GDBot: macro file truncated"); return false; }
            if (m.presses() != presses || m.releases() != releases) {
                log::error("GDBot: macro integrity check failed (input counts differ)");
                return false;
            }
            if (m.levelID != levelID) {
                log::error("GDBot: macro was recorded on a different level");
                return false;
            }
            macro = std::move(m);
            log::info("GDBot: loaded {} inputs, {} frames", macro.inputs.size(), macro.frames.size());
            return true;
        }

        void finish() {
            if (mode == Mode::Record && !macro.frames.empty()) {
                bool ok = save();
                Notification::create(ok ? "GDBot: macro saved" : "GDBot: save FAILED",
                    ok ? NotificationIcon::Success : NotificationIcon::Error)->show();
            }
            else if (mode == Mode::Replay) {
                log::info("GDBot: replay finished, {} corrections, {} late inputs", corrections, lateInputs);
            }
        }
    };

    static bool isActive(GJBaseGameLayer* gl) {
        auto pl = PlayLayer::get();
        return pl && static_cast<GJBaseGameLayer*>(pl) == gl && Bot::get().mode != Mode::Off;
    }

    static PState capture(PlayerObject* p) {
        PState s;
        if (!p) return s;
        s.x = p->getPositionX();
        s.y = p->getPositionY();
        s.xVel = 0; // filled in by the caller as per-step X displacement (no m_xVelocity in 2.2091)
        s.yVel = p->m_yVelocity;
        s.rot = p->getRotation();
        return s;
    }

    // returns true if a correction was applied
    static bool correct(PlayerObject* p, PState const& t, double tol) {
        if (!p) return false;
        double dx = std::fabs(p->getPositionX() - t.x);
        double dy = std::fabs(p->getPositionY() - t.y);
        if (dx <= tol && dy <= tol) return false;
        p->setPosition(ccp((float)t.x, (float)t.y));
        p->m_yVelocity = t.yVel;
        p->setRotation(t.rot);
        return true;
    }

} // namespace gdbot

using gdbot::Bot;
using gdbot::Mode;

// ---------------------------------------------------------------------------------------
// Physics step hook: inject inputs before the step, capture/verify state after it.
// VERIFY: signature of GJBaseGameLayer::processCommands in the 2.2091 bindings
// (some versions take extra bool args). Match it exactly.
// ---------------------------------------------------------------------------------------
class $modify(BotGameLayer, GJBaseGameLayer) {
    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        auto& b = Bot::get();
        if (!gdbot::isActive(this) || m_player1->m_isDead) {
            return GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
        }

        // Checkpoint removal detection (no removeLastCheckpoint hook exists in 2.2091 bindings).
        // Creating a checkpoint raises the count, removing one lowers it. On a drop we respawn
        // at the checkpoint we fall back to; resetLevel (below) truncates the macro to the real
        // resume frame. The respawn is queued so it never runs in the middle of a physics step.
        if (b.mode == Mode::Record) {
            auto pl = PlayLayer::get();
            if (pl && pl->m_checkpointArray) {
                int cnt = (int)pl->m_checkpointArray->count();
                if (cnt < b.lastCpCount && pl->m_isPracticeMode && !b.respawnQueued) {
                    b.respawnQueued = true;
                    Loader::get()->queueInMainThread([] {
                        if (auto p = PlayLayer::get()) p->resetLevel();
                        Bot::get().respawnQueued = false;
                    });
                }
                b.lastCpCount = cnt;
            }
        }

        b.stepFrame = (uint32_t)m_gameState.m_currentProgress; // physics step counter
        b.inStep = true;

        if (b.mode == Mode::Replay) {
            auto& in = b.macro.inputs;
            while (b.cursor < in.size() && in[b.cursor].frame <= b.stepFrame) {
                auto const& i = in[b.cursor++];
                if (i.frame < b.stepFrame) b.lateInputs++;
                b.injecting = true;
                static_cast<GJBaseGameLayer*>(this)->handleButton(i.down, i.button, i.p1);
                b.injecting = false;
            }
        }

        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);

        if (b.mode == Mode::Record) {
            auto& fr = b.macro.frames;
            if (fr.size() > b.stepFrame) fr.resize(b.stepFrame);
            gdbot::FrameRec rec;
            rec.p1 = gdbot::capture(m_player1);
            rec.p2 = gdbot::capture(m_player2);
            if (!fr.empty()) {
                rec.p1.xVel = rec.p1.x - fr.back().p1.x;
                rec.p2.xVel = rec.p2.x - fr.back().p2.x;
            }
            // never leave a hole: pad (should not happen) so index == frame number
            while (fr.size() < b.stepFrame) fr.push_back(rec);
            fr.push_back(rec);
        }
        else if (b.mode == Mode::Replay && b.stepFrame < b.macro.frames.size()
                 && b.correction) {
            double tol = b.tolerance;
            auto const& t = b.macro.frames[b.stepFrame];
            if (gdbot::correct(m_player1, t.p1, tol)) b.corrections++;
            if (m_gameState.m_isDualMode && gdbot::correct(m_player2, t.p2, tol)) b.corrections++;
        }

        b.inStep = false;
    }

    // VERIFY: handleButton(bool down, int button, bool isPlayer1)
    void handleButton(bool down, int button, bool isPlayer1) {
        auto& b = Bot::get();
        if (!gdbot::isActive(this)) {
            return GJBaseGameLayer::handleButton(down, button, isPlayer1);
        }
        uint32_t frame = b.inStep ? b.stepFrame : (uint32_t)m_gameState.m_currentProgress;

        if (b.mode == Mode::Replay && !b.injecting && frame < b.macro.frames.size()) {
            return; // block real input while the macro is driving
        }
        if (b.mode == Mode::Record && !b.injecting) {
            gdbot::Input i;
            i.frame = frame;
            i.button = (uint8_t)button;
            i.down = down;
            i.p1 = isPlayer1;
            b.macro.inputs.push_back(i);
        }
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }
};

// ---------------------------------------------------------------------------------------
// Level lifecycle, respawn truncation, checkpoint removal
// ---------------------------------------------------------------------------------------
class $modify(BotPlayLayer, PlayLayer) {
    struct Fields {
        CCLabelBMFont* label = nullptr;
    };

    static void setBotMode(char const* m) {
        auto pl = PlayLayer::get();
        if (!pl) return;
        auto& b = Bot::get();
        bool start = std::string(m) != "Off";
        // Recording/replaying must begin at the start of the level so frame numbers line up.
        if (start && pl->m_checkpointArray && pl->m_checkpointArray->count() > 0) {
            Notification::create("GDBot: remove checkpoints / restart the level first",
                NotificationIcon::Warning)->show();
            return;
        }
        b.finish(); // saves the macro if we were recording
        (void)Mod::get()->setSettingValue<std::string>("mode", m);
        b.begin(pl->m_level);
        if (start) {
            if (std::string(m) == "Replay" && b.mode != Mode::Replay) {
                Notification::create("GDBot: couldn't load macro (name/level?)",
                    NotificationIcon::Error)->show();
                return;
            }
            pl->resetLevel();
        }
    }

    static void changeSpeed(float delta) {
        float s = gdbot::g_speed + delta;
        if (s < 0.05f) s = 0.05f;
        if (s > 10.f) s = 10.f;
        s = std::round(s * 100.f) / 100.f;
        gdbot::g_speed = s;
        (void)Mod::get()->setSettingValue<double>("speedhack", (double)s);
    }

    void buildBotUI() {
        auto win = CCDirector::get()->getWinSize();
        auto menu = CCMenu::create();
        menu->setPosition({0, 0});
        menu->setZOrder(1000);

        auto label = CCLabelBMFont::create("GDBot", "chatFont.fnt");
        label->setScale(0.6f);
        label->setAnchorPoint({0, 1});
        label->setPosition({6, win.height - 6});
        label->setZOrder(1000);
        m_fields->label = label;
        this->addChild(label);

        struct Btn { char const* text; std::function<void()> fn; };
        std::vector<Btn> btns = {
            {"Rec",  [] { setBotMode("Record"); }},
            {"Play", [] { setBotMode("Replay"); }},
            {"Stop", [] { setBotMode("Off"); }},
            {"Spd-", [] { changeSpeed(-0.25f); }},
            {"Spd+", [] { changeSpeed(+0.25f); }},
        };
        float x = 28.f;
        for (auto& b : btns) {
            auto spr = ButtonSprite::create(b.text);
            spr->setScale(0.5f);
            auto fn = b.fn;
            auto item = CCMenuItemExt::createSpriteExtra(spr, [fn](CCMenuItemSpriteExtra*) { fn(); });
            item->setPosition({x, win.height - 34.f});
            menu->addChild(item);
            x += 46.f;
        }
        this->addChild(menu);
        this->schedule(schedule_selector(BotPlayLayer::updateBotUI), 0.1f);
    }

    void updateBotUI(float) {
        if (!m_fields->label) return;
        auto& b = Bot::get();
        char const* mode = b.mode == Mode::Record ? "REC" : (b.mode == Mode::Replay ? "PLAY" : "OFF");
        m_fields->label->setString(fmt::format(
            "{} | frame {} | {} in / {} out | {} frames | speed {:.2f}x | fixes {}",
            mode, (uint32_t)m_gameState.m_currentProgress,
            b.macro.presses(), b.macro.releases(), b.macro.frames.size(),
            gdbot::g_speed.load(), b.corrections).c_str());
    }

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        Bot::get().begin(level); // before init so the first resetLevel sees the right state
        if (!PlayLayer::init(level, dontCreateObjects)) {
            Bot::get().mode = Mode::Off;
            return false;
        }
        this->buildBotUI();
        return true;
    }

    // Every respawn (death, restart, practice checkpoint) lands on a specific physics frame.
    // Read it AFTER the original ran, so it is exactly the frame the game resumes from, and
    // throw away everything recorded at or after it.
    void resetLevel() {
        PlayLayer::resetLevel();
        auto& b = Bot::get();
        if (b.mode == Mode::Off) return;
        uint32_t resume = (uint32_t)m_gameState.m_currentProgress;
        if (b.mode == Mode::Record) {
            b.macro.truncate(resume);
        }
        b.cursor = b.macro.firstInputAt(resume);
        b.stepFrame = resume;
        b.lastCpCount = m_checkpointArray ? (int)m_checkpointArray->count() : 0;
    }

    void levelComplete() {
        PlayLayer::levelComplete();
        Bot::get().finish();
    }

    void onQuit() {
        Bot::get().finish();
        Bot::get().mode = Mode::Off;
        PlayLayer::onQuit();
    }
};

// ---------------------------------------------------------------------------------------
// Speedhack
// ---------------------------------------------------------------------------------------
class $modify(BotScheduler, CCScheduler) {
    void update(float dt) {
        static int tick = 0;
        if (++tick >= 30) { // pick up changes made in the settings page
            tick = 0;
            gdbot::g_speed = gdbot::readSpeedSetting();
        }
        float s = gdbot::g_speed;
        if (s == 1.f) return CCScheduler::update(dt);
        CCScheduler::update(dt * s);
    }
};
