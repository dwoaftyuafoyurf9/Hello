#pragma once
#include "Manager.hpp"
#include <chrono>
#include <functional>
#if __has_include(<Geode/ui/Notification.hpp>)
#include <Geode/ui/Notification.hpp>
#endif

using Scale9 = cocos2d::extension::CCScale9Sprite;

// Claude Code palette (everything is orange-tinted and translucent, no black)
static constexpr ccColor3B CL_ORANGE = {217, 119, 87};  // frame
static constexpr ccColor3B CL_DEEP = {150, 72, 50};     // content / sidebar wells
static constexpr ccColor3B CL_ROW = {128, 60, 41};      // rows
static constexpr ccColor3B CL_WELL = {104, 47, 31};     // value boxes
static constexpr ccColor3B CL_BTN = {182, 92, 64};      // idle button
static constexpr ccColor3B CL_BTN_ON = {255, 152, 104}; // active button
static constexpr ccColor3B CL_WHITE = {255, 255, 255};
static constexpr ccColor3B CL_CREAM = {255, 232, 218};

class Overlay : public CCLayer {
protected:
	using Clock = std::chrono::steady_clock;

	static constexpr float PW = 430.f;  // panel design size (fits GD's 320 high screen at scale <= 1.2)
	static constexpr float PH = 250.f;
	static constexpr float BALL_S = 40.f;  // icon size
	static constexpr float CX = 112.f;     // content area
	static constexpr float CW = 308.f;
	static constexpr float CTOP = 194.f;
	static constexpr float CBOT = 12.f;

	struct Widget {
		CCRect rect;                    // panel-local design coordinates
		std::function<void()> tap;      // may be empty (display-only widget)
		std::function<void()> refresh;  // update visuals in place, never rebuilds structure
	};
	struct Bg {
		Ref<Scale9> node;
		float base;  // base opacity 0..255
	};
	struct Ctx {
		CCNode* node;
		std::vector<Widget>* list;
		std::vector<Bg>* bgs;
	};

	// ball (the icon itself)
	CCNode* m_ball = nullptr;
	CCSprite* m_ballLogo = nullptr;
	CCDrawNode* m_dot = nullptr;
	RState m_dotState = RState::Idle;
	bool m_dotResuming = false;

	// panel
	CCNode* m_panel = nullptr;
	CCNode* m_tabNode = nullptr;
	std::vector<Widget> m_chrome, m_tab;
	std::vector<Bg> m_chromeBgs, m_tabBgs;
	int m_tabIdx = 0;
	bool m_open = false;
	bool m_dirty = false;
	CCPoint m_rest;  // bottom-left of the panel at full scale

	// open/close animation (uses the real clock, so it is unaffected by the speedhack)
	bool m_animating = false;
	bool m_animOpening = false;
	Clock::time_point m_animStart;
	float m_animRel = 1.f;  // 1 = resting scale
	float m_fade = 1.f;

	// touch
	enum class Drag { None, Ball, Panel, Button };
	Drag m_drag = Drag::None;
	CCPoint m_start, m_last;
	float m_moved = 0.f;
	Widget* m_pressed = nullptr;

	Ctx chromeCtx() { return {m_panel, &m_chrome, &m_chromeBgs}; }
	Ctx tabCtx() { return {m_tabNode, &m_tab, &m_tabBgs}; }

	// =====================================================================
	// init
	// =====================================================================
	bool init() override {
		if (!CCLayer::init()) return false;
		this->setTouchEnabled(true);
		auto& m = Manager::get();
		auto win = CCDirector::get()->getWinSize();
		auto mod = Mod::get();

		// ---------------- floating ball = the icon ----------------
		m_ball = CCNode::create();
		auto logo = CCSprite::create("logo.png"_spr);
		if (logo) {
			logo->setScale(BALL_S / logo->getContentSize().width);
			m_ball->addChild(logo, 1);
			m_ballLogo = logo;
		} else {
			auto dot = CCDrawNode::create();
			dot->drawDot(ccp(0, 0), BALL_S / 2.f, ccc4f(0.85f, 0.47f, 0.34f, 0.9f));
			m_ball->addChild(dot, 1);
		}
		m_dot = CCDrawNode::create();
		m_dot->setPosition(ccp(BALL_S / 2.f - 4.f, BALL_S / 2.f - 4.f));
		m_ball->addChild(m_dot, 2);
		float h = BALL_S / 2.f;
		float bx = (float)mod->getSavedValue<double>("ball-x", win.width - 36.0);
		float by = (float)mod->getSavedValue<double>("ball-y", win.height * 0.6);
		m_ball->setPosition(ccp(std::clamp(bx, h, win.width - h), std::clamp(by, h, win.height - h)));
		this->addChild(m_ball, 2);

		// ---------------- panel ----------------
		m_panel = CCNode::create();
		m_panel->setContentSize({PW, PH});
		m_panel->setAnchorPoint({0.f, 0.f});
		this->addChild(m_panel, 1);
		buildChrome();
		float px = (float)mod->getSavedValue<double>("panel-x", win.width / 2.0 - PW * m.uiScale / 2.0);
		float py = (float)mod->getSavedValue<double>("panel-y", win.height / 2.0 - PH * m.uiScale / 2.0);
		m_rest = ccp(px, py);
		clampPanel();
		m_panel->setVisible(false);

		applyOpacity();
		redrawDot();
		this->schedule(schedule_selector(Overlay::tick), 0.1f);
		return true;
	}

	void registerWithTouchDispatcher() override {
		CCTouchDispatcher::get()->addTargetedDelegate(this, -600, true);
	}

	// =====================================================================
	// transform / opacity helpers
	// =====================================================================
	void syncXform() {
		auto& m = Manager::get();
		float s = m.uiScale * m_animRel;
		m_panel->setScale(s);
		// keep the panel centred while it scales during the animation
		m_panel->setPosition(ccp(m_rest.x + PW * (m.uiScale - s) / 2.f, m_rest.y + PH * (m.uiScale - s) / 2.f));
	}

	void applyScale() { clampPanel(); }

	void clampPanel() {
		auto& m = Manager::get();
		auto win = CCDirector::get()->getWinSize();
		float w = PW * m.uiScale, h = PH * m.uiScale;
		m_rest.x = std::clamp(m_rest.x, 0.f, std::max(0.f, win.width - w));
		m_rest.y = std::clamp(m_rest.y, 0.f, std::max(0.f, win.height - h));
		syncXform();
	}

	static void fadeNode(CCNode* n, float f) {
		if (!n || !n->getChildren()) return;
		for (auto child : CCArrayExt<CCNode*>(n->getChildren())) {
			if (typeinfo_cast<Scale9*>(child)) continue;  // backgrounds are handled through the Bg lists
			if (auto l = typeinfo_cast<CCLabelBMFont*>(child)) {
				l->setOpacity(static_cast<GLubyte>(255.f * f));
			} else if (auto s = typeinfo_cast<CCSprite*>(child)) {
				s->setOpacity(static_cast<GLubyte>(255.f * f));
			} else {
				fadeNode(child, f);
			}
		}
	}

	void setFade(float f) {
		m_fade = std::clamp(f, 0.f, 1.f);
		applyOpacity();
		fadeNode(m_panel, m_fade);
	}

	void applyOpacity() {
		auto& m = Manager::get();
		for (auto* list : {&m_chromeBgs, &m_tabBgs}) {
			for (auto& b : *list) {
				if (b.node) b.node->setOpacity(static_cast<GLubyte>(std::clamp(b.base * m.uiOpacity * m_fade, 0.f, 255.f)));
			}
		}
		if (m_ballLogo) m_ballLogo->setOpacity(static_cast<GLubyte>(255.f * m.ballOpacity));
		redrawDot();
	}

	// small status dot on the corner of the icon: red = recording, green = playing
	void redrawDot() {
		auto& m = Manager::get();
		m_dot->clear();
		m_dotResuming = m.resuming;
		if (m.resuming) {
			// yellow = the bot is replaying your earlier run, wait. It turns red when it's your turn.
			m_dot->drawDot(ccp(0, 0), 6.5f, ccc4f(1.f, 0.82f, 0.2f, 1.f));
		} else if (m.state == RState::Recording) {
			m_dot->drawDot(ccp(0, 0), 5.5f, ccc4f(1.f, 0.31f, 0.31f, 1.f));
		} else if (m.state == RState::Playing) {
			m_dot->drawDot(ccp(0, 0), 5.5f, ccc4f(0.43f, 0.9f, 0.51f, 1.f));
		}
		m_dotState = m.state;
	}

	// =====================================================================
	// small UI helpers
	// =====================================================================
	Scale9* box(Ctx c, CCRect r, ccColor3B col, float op, int z = 2) {
		auto s = Scale9::create("square02_001.png");
		if (!s) return nullptr;
		s->setContentSize(r.size);
		s->setAnchorPoint({0.f, 0.f});
		s->setPosition(r.origin);
		s->setColor(col);
		s->setOpacity(static_cast<GLubyte>(std::clamp(op * Manager::get().uiOpacity * m_fade, 0.f, 255.f)));
		c.node->addChild(s, z);
		c.bgs->push_back({Ref<Scale9>(s), op});
		return s;
	}

	static void setLabel(CCLabelBMFont* l, std::string const& s, float base, float maxW) {
		if (std::string(l->getString()) != s) l->setString(s.c_str());
		l->setScale(base);
		float w = l->getContentSize().width * base;
		if (maxW > 0.f && w > maxW) l->setScale(base * maxW / w);
	}

	CCLabelBMFont* text(Ctx c, std::string const& s, CCPoint pos, float scale, CCPoint anchor = {0.5f, 0.5f},
		float maxW = 0.f, ccColor3B col = CL_WHITE, int z = 6) {
		auto l = CCLabelBMFont::create(s.c_str(), "bigFont.fnt");
		l->setAnchorPoint(anchor);
		l->setPosition(pos);
		l->setColor(col);
		setLabel(l, s, scale, maxW);
		c.node->addChild(l, z);
		return l;
	}

	CCNode* iconOrText(Ctx c, char const* frame, std::string const& fallback, CCPoint pos, float scale) {
		auto s = CCSprite::createWithSpriteFrameName(frame);
		if (s) {
			s->setPosition(pos);
			s->setScale(scale);
			c.node->addChild(s, 6);
			return s;
		}
		return text(c, fallback, pos, 0.5f);
	}

	// ---- push button (text + highlighted state) ----
	void addButton(Ctx c, CCRect r, std::function<std::string()> label, std::function<bool()> active,
		std::function<void()> tap, float fs = 0.42f) {
		auto off = box(c, r, CL_BTN, 185, 2);
		auto on = box(c, r, CL_BTN_ON, 250, 3);
		float maxW = r.size.width - 8.f;
		auto lbl = text(c, label(), ccp(r.origin.x + r.size.width / 2.f, r.origin.y + r.size.height / 2.f), fs,
			{0.5f, 0.5f}, maxW, CL_WHITE, 6);
		Widget w;
		w.rect = r;
		w.tap = std::move(tap);
		w.refresh = [=]() {
			bool a = active ? active() : false;
			if (on) on->setVisible(a);
			if (off) off->setVisible(!a);
			setLabel(lbl, label(), fs, maxW);
		};
		w.refresh();
		c.list->push_back(std::move(w));
	}

	// ---- row with a check box on the right ----
	void addToggle(Ctx c, CCRect r, std::string const& name, std::function<bool()> get, std::function<void()> flip) {
		box(c, r, CL_ROW, 175, 2);
		text(c, name, ccp(r.origin.x + 10.f, r.origin.y + r.size.height / 2.f), 0.42f, {0.f, 0.5f}, r.size.width - 56.f);
		CCPoint cp = ccp(r.origin.x + r.size.width - 20.f, r.origin.y + r.size.height / 2.f);
		auto chOn = CCSprite::createWithSpriteFrameName("GJ_checkOn_001.png");
		auto chOff = CCSprite::createWithSpriteFrameName("GJ_checkOff_001.png");
		for (auto s : {chOn, chOff}) {
			if (!s) continue;
			s->setPosition(cp);
			s->setScale(0.6f);
			c.node->addChild(s, 6);
		}
		CCLabelBMFont* fb = nullptr;
		if (!chOn || !chOff) fb = text(c, "", cp, 0.45f);
		Widget w;
		w.rect = r;
		w.tap = std::move(flip);
		w.refresh = [=]() {
			bool v = get();
			if (chOn) chOn->setVisible(v);
			if (chOff) chOff->setVisible(!v);
			if (fb) setLabel(fb, v ? "ON" : "OFF", 0.4f, 0.f);
		};
		w.refresh();
		c.list->push_back(std::move(w));
	}

	// ---- row with < value > ----
	void addStepper(Ctx c, CCRect r, std::string const& name, std::function<std::string()> value,
		std::function<void()> minus, std::function<void()> plus, std::function<void()> reset) {
		box(c, r, CL_ROW, 175, 2);
		float vx = r.origin.x + r.size.width - 98.f;
		float cy = r.origin.y + r.size.height / 2.f;
		text(c, name, ccp(r.origin.x + 10.f, cy), 0.42f, {0.f, 0.5f}, r.size.width - 136.f);
		box(c, {vx, r.origin.y + 4.f, 60.f, r.size.height - 8.f}, CL_WELL, 200, 3);
		auto val = text(c, value(), ccp(vx + 30.f, cy), 0.4f, {0.5f, 0.5f}, 54.f);
		iconOrText(c, "edit_leftBtn_001.png", "<", ccp(vx - 16.f, cy), 0.62f);
		iconOrText(c, "edit_rightBtn_001.png", ">", ccp(vx + 76.f, cy), 0.62f);

		Widget a;
		a.rect = {vx - 30.f, r.origin.y, 28.f, r.size.height};
		a.tap = std::move(minus);
		c.list->push_back(std::move(a));
		Widget b;
		b.rect = {vx + 62.f, r.origin.y, 28.f, r.size.height};
		b.tap = std::move(plus);
		c.list->push_back(std::move(b));
		Widget v;
		v.rect = {vx, r.origin.y, 60.f, r.size.height};
		v.tap = std::move(reset);
		v.refresh = [=]() { setLabel(val, value(), 0.4f, 54.f); };
		c.list->push_back(std::move(v));
	}

	// =====================================================================
	// chrome (frame, header, tab buttons) - built once
	// =====================================================================
	void buildChrome() {
		auto c = chromeCtx();
		box(c, {0, 0, PW, PH}, CL_ORANGE, 185, 0);
		box(c, {8, 8, 96, 188}, CL_DEEP, 140, 1);
		box(c, {108, 8, 314, 188}, CL_DEEP, 130, 1);

		// header
		auto logo = CCSprite::create("logo.png"_spr);
		if (logo) {
			logo->setScale(28.f / logo->getContentSize().width);
			logo->setPosition(ccp(26.f, PH - 25.f));
			m_panel->addChild(logo, 6);
		}
		auto title = text(c, "ClaudeReplay", ccp(48.f, PH - 25.f), 0.6f, {0.f, 0.5f});
		float tw = title->getContentSize().width * title->getScale();
		// version is read straight from mod.json through the Geode loader
		text(c, Manager::version(), ccp(48.f + tw + 8.f, PH - 27.f), 0.34f, {0.f, 0.5f}, 0.f, CL_CREAM);
		box(c, {8, PH - 44.f, PW - 16.f, 2.f}, {255, 255, 255}, 80, 2);

		// close button
		{
			CCRect r = {PW - 36.f, PH - 40.f, 30.f, 30.f};
			auto s = CCSprite::createWithSpriteFrameName("GJ_closeBtn_001.png");
			if (s) {
				s->setScale(0.55f);
				s->setPosition(ccp(r.origin.x + 15.f, r.origin.y + 15.f));
				m_panel->addChild(s, 6);
			} else {
				text(c, "X", ccp(r.origin.x + 15.f, r.origin.y + 15.f), 0.6f);
			}
			Widget w;
			w.rect = r;
			w.tap = [this] { setOpen(false); };
			m_chrome.push_back(std::move(w));
		}

		// tabs
		static char const* names[] = {"Main", "Macros", "Hacks", "Accuracy", "Settings"};
		for (int i = 0; i < 5; ++i) {
			addButton(c, {12.f, 164.f - i * 34.f, 88.f, 28.f}, [i] { return std::string(names[i]); },
				[this, i] { return m_tabIdx == i; },
				[this, i] {
					m_tabIdx = i;
					m_dirty = true;
				}, 0.45f);
		}
	}

	// =====================================================================
	// tabs - rebuilt only on tab change / structural change, never on a timer
	// =====================================================================
	void buildTab() {
		if (m_tabNode) {
			m_tabNode->removeFromParent();
			m_tabNode = nullptr;
		}
		m_tab.clear();
		m_tabBgs.clear();
		m_pressed = nullptr;
		m_tabNode = CCNode::create();
		m_panel->addChild(m_tabNode, 5);
		auto c = tabCtx();
		switch (m_tabIdx) {
			case 0: buildMain(c); break;
			case 1: buildMacros(c); break;
			case 2: buildHacks(c); break;
			case 3: buildAccuracy(c); break;
			default: buildSettings(c); break;
		}
		for (auto& w : m_chrome) if (w.refresh) w.refresh();
		if (m_fade < 1.f) fadeNode(m_tabNode, m_fade);
	}

	void buildMain(Ctx c) {
		auto& m = Manager::get();
		float x = CX + 4.f, w = CW - 8.f;

		// status
		box(c, {x, CTOP - 30.f, w, 28.f}, CL_WELL, 190, 2);
		auto st = text(c, "", ccp(CX + CW / 2.f, CTOP - 16.f), 0.4f, {0.5f, 0.5f}, w - 12.f);
		{
			Widget sw;
			sw.refresh = [st, &m, w]() {
				setLabel(st, fmt::format("{} | {} acts | {:.1f}s | f{}", m.stateName(), m.actions.size(),
					m.lengthSeconds(), m.frame), 0.4f, w - 12.f);
				st->setColor(m.state == RState::Recording ? ccColor3B{255, 225, 150}
					: m.state == RState::Playing ? ccColor3B{200, 255, 200} : CL_WHITE);
			};
			sw.refresh();
			c.list->push_back(std::move(sw));
		}

		// transport
		float bw = (w - 8.f) / 3.f;
		float by = CTOP - 66.f;
		addButton(c, {x, by, bw, 30.f}, [&m] { return std::string(m.state == RState::Recording ? "Stop Rec" : "Record"); },
			[&m] { return m.state == RState::Recording; }, [&m] {
				if (m.state == RState::Recording) m.stop(); else m.startRecording();
			});
		addButton(c, {x + bw + 4.f, by, bw, 30.f}, [&m] { return std::string(m.state == RState::Playing ? "Stop Play" : "Play"); },
			[&m] { return m.state == RState::Playing; }, [&m] {
				if (m.state == RState::Playing) m.stop(); else m.startPlaying();
			});
		addButton(c, {x + (bw + 4.f) * 2, by, bw, 30.f}, [] { return std::string("Stop"); }, nullptr, [&m] { m.stop(); });

		// speedhack
		addStepper(c, {x, CTOP - 102.f, w, 30.f}, "Speedhack", [&m] { return fmt::format("{:.2f}", m.speed); },
			[&m] { m.setSpeed(m.speed - 0.1f); }, [&m] { m.setSpeed(m.speed + 0.1f); }, [&m] { m.setSpeed(1.f); });

		addToggle(c, {x, CTOP - 136.f, w, 30.f}, "Frame Fix", [&m] { return m.frameFix; }, [&m] {
			m.frameFix = !m.frameFix;
			m.persist();
		});
		addToggle(c, {x, CTOP - 170.f, w, 30.f}, "Sync Music Pitch", [&m] { return m.syncPitch; }, [&m] {
			m.syncPitch = !m.syncPitch;
			m.persist();
			m.lastPitch = -1.f;
			m.applyAudio();
		});

		// note
		auto note = text(c, "", ccp(CX + CW / 2.f, CBOT + 1.f), 0.32f, {0.5f, 0.5f}, w - 6.f, CL_CREAM);
		Widget nw;
		nw.refresh = [note, &m, w]() { setLabel(note, m.note, 0.32f, w - 6.f); };
		nw.refresh();
		c.list->push_back(std::move(nw));
	}

	void buildMacros(Ctx c) {
		auto& m = Manager::get();
		m.refreshList();
		float x = CX + 4.f, w = CW - 8.f;
		int pages = std::max(1, ((int)m.macros.size() + 3) / 4);
		m.page = std::clamp(m.page, 0, pages - 1);

		if (m.macros.empty()) {
			text(c, "No macros saved yet", ccp(CX + CW / 2.f, CTOP - 60.f), 0.45f, {0.5f, 0.5f}, w - 10.f, CL_CREAM);
			text(c, "Record, then press Save", ccp(CX + CW / 2.f, CTOP - 82.f), 0.34f, {0.5f, 0.5f}, w - 10.f, CL_CREAM);
		}
		for (int i = 0; i < 4; ++i) {
			int idx = m.page * 4 + i;
			if (idx >= (int)m.macros.size()) break;
			std::string name = m.macros[idx];
			float y = CTOP - 36.f - i * 32.f;
			addButton(c, {x, y, w - 46.f, 28.f}, [name] { return name; }, [&m, name] { return m.selected == name; },
				[&m, name] { m.selected = name; }, 0.4f);
			addButton(c, {x + w - 42.f, y, 42.f, 28.f}, [] { return std::string("X"); }, nullptr, [this, &m, name] {
				m.remove(name);
				m.refreshList();
				m_dirty = true;
			}, 0.45f);
		}

		// bottom bar
		float by = CBOT + 18.f;
		auto sel = text(c, "", ccp(x + 2.f, CBOT + 10.f), 0.3f, {0.f, 0.5f}, w - 6.f, CL_CREAM);
		{
			Widget sw;
			sw.refresh = [sel, &m, w]() {
				setLabel(sel, m.selected.empty() ? std::string("No macro selected") : "Selected: " + m.selected, 0.3f, w - 6.f);
			};
			sw.refresh();
			c.list->push_back(std::move(sw));
		}
		addButton(c, {x, by, 64.f, 26.f}, [] { return std::string("Save"); }, nullptr, [this, &m] {
			std::string n = m.autoName();
			if (m.save(n)) {
				m.refreshList();
				m.selected = n;
				m_dirty = true;
			}
		}, 0.42f);
		addButton(c, {x + 68.f, by, 64.f, 26.f}, [] { return std::string("Load"); }, nullptr, [&m] {
			if (!m.selected.empty()) m.load(m.selected);
			else m.note = "Select a macro first";
		}, 0.42f);
		addButton(c, {x + w - 100.f, by, 26.f, 26.f}, [] { return std::string("<"); }, nullptr, [this, &m, pages] {
			m.page = (m.page + pages - 1) % pages;
			m_dirty = true;
		}, 0.45f);
		text(c, fmt::format("{}/{}", m.page + 1, pages), ccp(x + w - 50.f, by + 13.f), 0.38f);
		addButton(c, {x + w - 26.f, by, 26.f, 26.f}, [] { return std::string(">"); }, nullptr, [this, &m, pages] {
			m.page = (m.page + 1) % pages;
			m_dirty = true;
		}, 0.45f);
	}

	void buildHacks(Ctx c) {
		auto& m = Manager::get();
		float x = CX + 4.f, w = CW - 8.f;
		auto row = [&](int i, char const* name, std::function<bool()> get, std::function<void()> flip) {
			addToggle(c, {x, CTOP - 27.f - i * 26.f, w, 25.f}, name, std::move(get), std::move(flip));
		};
		row(0, "Protect Progress", [&m] { return m.protect; }, [&m] { m.protect = !m.protect; m.persist(); });
		row(1, "Speed In Level Only", [&m] { return m.speedInLevelOnly; },
			[&m] { m.speedInLevelOnly = !m.speedInLevelOnly; m.persist(); });
		row(2, "Block Input In Replay", [&m] { return m.blockInput; }, [&m] { m.blockInput = !m.blockInput; m.persist(); });
		row(3, "Auto Save Recording", [&m] { return m.autoSave; }, [&m] { m.autoSave = !m.autoSave; m.persist(); });
		row(4, "Auto Resume After Death", [&m] { return m.autoResume; }, [&m] { m.autoResume = !m.autoResume; m.persist(); });
		addStepper(c, {x, CTOP - 27.f - 5 * 26.f, w, 25.f}, "Resume Rewind (s)", [&m] { return fmt::format("{:.1f}", m.resumeRewind); },
			[&m] { m.resumeRewind = std::clamp(m.resumeRewind - 0.5f, 0.5f, 10.f); m.persist(); },
			[&m] { m.resumeRewind = std::clamp(m.resumeRewind + 0.5f, 0.5f, 10.f); m.persist(); },
			[&m] { m.resumeRewind = 2.f; m.persist(); });

		float bw = (w - 4.f) / 2.f;
		addButton(c, {x, 10.f, bw, 24.f}, [] { return std::string("Trim Last 1s"); }, nullptr,
			[&m] { m.trimLast(240); }, 0.36f);
		addButton(c, {x + bw + 4.f, 10.f, bw, 24.f}, [] { return std::string("Clear Macro"); }, nullptr, [&m] {
			m.stop();
			m.actions.clear();
			m.snaps.clear();
			m.restores.clear();
			m.cursor = m.snapCursor = m.restoreCursor = 0;
			m.note = "Macro cleared";
		}, 0.36f);
	}

	void buildAccuracy(Ctx c) {
		auto& m = Manager::get();
		float x = CX + 4.f, w = CW - 8.f;
		auto row = [&](int i, char const* name, std::function<bool()> get, std::function<void()> flip) {
			addToggle(c, {x, CTOP - 31.f - i * 33.f, w, 29.f}, name, std::move(get), std::move(flip));
		};
		row(0, "Position Fix", [&m] { return m.posFix; }, [&m] { m.posFix = !m.posFix; m.persist(); });
		row(1, "Sub-tick Inputs (CBF)", [&m] { return m.subTick; }, [&m] { m.subTick = !m.subTick; m.persist(); });
		row(2, "Practice Sync", [&m] { return m.practiceSync; }, [&m] { m.practiceSync = !m.practiceSync; m.persist(); });

		auto info = text(c, "", ccp(CX + CW / 2.f, CTOP - 118.f), 0.32f, {0.5f, 0.5f}, w - 6.f, CL_CREAM);
		auto info2 = text(c, "", ccp(CX + CW / 2.f, CTOP - 134.f), 0.32f, {0.5f, 0.5f}, w - 6.f, CL_CREAM);
		auto info3 = text(c, "", ccp(CX + CW / 2.f, CTOP - 150.f), 0.32f, {0.5f, 0.5f}, w - 6.f, CL_CREAM);
		auto info4 = text(c, "", ccp(CX + CW / 2.f, CTOP - 166.f), 0.32f, {0.5f, 0.5f}, w - 6.f, CL_CREAM);
		auto info5 = text(c, "", ccp(CX + CW / 2.f, CTOP - 182.f), 0.3f, {0.5f, 0.5f}, w - 6.f, CL_CREAM);
		Widget iw;
		iw.refresh = [info, info2, info3, info4, info5, &m, w]() {
			size_t split = 0;
			for (auto const& a : m.actions) if (a.sub > 0.0) ++split;
			setLabel(info, fmt::format("Sub-tick clicks: {} / {}", split, m.actions.size()), 0.32f, w - 6.f);
			setLabel(info2, fmt::format("Practice restores: {} | Snapshots: {}", m.restores.size(), m.snaps.size()), 0.32f, w - 6.f);
			setLabel(info5, fmt::format("Half-tick calls: {} / {} | last act f{} snap f{} now f{}", m.halfCalls,
				m.halfCalls + m.fullCalls, m.actions.empty() ? 0 : m.actions.back().frame,
				m.snaps.empty() ? 0 : m.snaps.back().frame, m.frame), 0.3f, w - 6.f);
			if (m.firstDriftFrame < 0) {
				setLabel(info3, "Replay drift: none so far", 0.32f, w - 6.f);
				setLabel(info4, "", 0.32f, w - 6.f);
			} else {
				setLabel(info3, fmt::format("First drift: frame {} ({:.2f}s) size {:.3f}", m.firstDriftFrame,
					m.firstDriftFrame / 240.0, m.firstDriftAmount), 0.32f, w - 6.f);
				setLabel(info4, fmt::format("Fixes: {} | max {:.2f} | last f{}", m.driftCount, m.maxDrift, m.lastDriftFrame),
					0.32f, w - 6.f);
			}
		};
		iw.refresh();
		c.list->push_back(std::move(iw));
	}

	void buildSettings(Ctx c) {
		auto& m = Manager::get();
		float x = CX + 4.f, w = CW - 8.f;
		addStepper(c, {x, CTOP - 32.f, w, 30.f}, "UI Scale", [&m] { return fmt::format("{:.2f}", m.uiScale); },
			[this, &m] { m.uiScale = std::clamp(m.uiScale - 0.05f, 0.5f, 1.2f); m.persist(); applyScale(); },
			[this, &m] { m.uiScale = std::clamp(m.uiScale + 0.05f, 0.5f, 1.2f); m.persist(); applyScale(); },
			[this, &m] { m.uiScale = 0.85f; m.persist(); applyScale(); });
		addStepper(c, {x, CTOP - 66.f, w, 30.f}, "UI Opacity", [&m] { return fmt::format("{:.2f}", m.uiOpacity); },
			[this, &m] { m.uiOpacity = std::clamp(m.uiOpacity - 0.05f, 0.2f, 1.f); m.persist(); applyOpacity(); },
			[this, &m] { m.uiOpacity = std::clamp(m.uiOpacity + 0.05f, 0.2f, 1.f); m.persist(); applyOpacity(); },
			[this, &m] { m.uiOpacity = 0.8f; m.persist(); applyOpacity(); });
		addStepper(c, {x, CTOP - 100.f, w, 30.f}, "Icon Opacity", [&m] { return fmt::format("{:.2f}", m.ballOpacity); },
			[this, &m] { m.ballOpacity = std::clamp(m.ballOpacity - 0.05f, 0.2f, 1.f); m.persist(); applyOpacity(); },
			[this, &m] { m.ballOpacity = std::clamp(m.ballOpacity + 0.05f, 0.2f, 1.f); m.persist(); applyOpacity(); },
			[this, &m] { m.ballOpacity = 0.95f; m.persist(); applyOpacity(); });
		addButton(c, {x, CTOP - 138.f, w, 30.f}, [] { return std::string("Reset UI Position"); }, nullptr, [this] {
			auto& mm = Manager::get();
			auto win = CCDirector::get()->getWinSize();
			m_rest = ccp(win.width / 2.f - PW * mm.uiScale / 2.f, win.height / 2.f - PH * mm.uiScale / 2.f);
			m_ball->setPosition(ccp(win.width - 36.f, win.height * 0.6f));
			clampPanel();
			savePositions();
		}, 0.42f);
		text(c, "ClaudeReplay " + Manager::version(), ccp(CX + CW / 2.f, CTOP - 164.f), 0.34f, {0.5f, 0.5f}, w - 6.f, CL_CREAM);
	}

	// =====================================================================
	// update / open / close / animation
	// =====================================================================
	void tick(float) {
		auto& m = Manager::get();
		if (m_dotState != m.state || m_dotResuming != m.resuming) redrawDot();
		if (!m.toast.empty()) {
#if __has_include(<Geode/ui/Notification.hpp>)
			Notification::create(m.toast, m.toastGo ? NotificationIcon::Success : NotificationIcon::Loading, 1.2f)->show();
#endif
			m.toast.clear();
		}
		m.applyAudio();
		if (m_dirty && m_drag == Drag::None) {
			m_dirty = false;
			if (m_open) buildTab();
		}
		if (m_open) {
			for (auto& w : m_chrome) if (w.refresh) w.refresh();
			for (auto& w : m_tab) if (w.refresh) w.refresh();
		}
	}

	static float easeOutBack(float t) {
		constexpr float c1 = 1.70158f, c3 = c1 + 1.f;
		float u = t - 1.f;
		return 1.f + c3 * u * u * u + c1 * u * u;
	}

	void startAnim(bool opening) {
		m_animOpening = opening;
		m_animStart = Clock::now();
		if (!m_animating) {
			m_animating = true;
			this->scheduleUpdate();
		}
		this->update(0.f);
	}

	void update(float) override {
		if (!m_animating) return;
		float dur = m_animOpening ? 0.26f : 0.16f;
		float t = std::chrono::duration<float>(Clock::now() - m_animStart).count() / dur;
		bool done = t >= 1.f;
		t = std::min(t, 1.f);
		float q = m_animOpening ? easeOutBack(t) : 1.f - t * t;
		float fade = m_animOpening ? std::min(1.f, t * 2.5f) : 1.f - t;
		m_animRel = 0.8f + 0.2f * q;
		syncXform();
		setFade(fade);
		if (done) {
			m_animating = false;
			this->unscheduleUpdate();
			m_animRel = 1.f;
			syncXform();
			if (!m_open) m_panel->setVisible(false);
			setFade(m_open ? 1.f : 1.f);
		}
	}

	void setOpen(bool v) {
		if (m_open == v) return;
		m_open = v;
		if (v) {
			Manager::get().refreshList();
			m_dirty = false;
			m_panel->setVisible(true);
			m_fade = 0.f;
			buildTab();
			startAnim(true);
		} else {
			startAnim(false);
		}
	}

	void popBall() {
		m_ball->stopAllActions();
		m_ball->setScale(1.f);
		m_ball->runAction(CCSequence::create(CCScaleTo::create(0.05f, 0.86f),
			CCEaseBackOut::create(CCScaleTo::create(0.2f, 1.f)), nullptr));
	}

	void savePositions() {
		auto mod = Mod::get();
		mod->setSavedValue("ball-x", (double)m_ball->getPositionX());
		mod->setSavedValue("ball-y", (double)m_ball->getPositionY());
		mod->setSavedValue("panel-x", (double)m_rest.x);
		mod->setSavedValue("panel-y", (double)m_rest.y);
	}

	// =====================================================================
	// touch
	// =====================================================================
	Widget* hit(CCPoint local) {
		for (auto* list : {&m_chrome, &m_tab}) {
			for (auto& w : *list) {
				if (w.tap && w.rect.containsPoint(local)) return &w;
			}
		}
		return nullptr;
	}

	bool onBall(CCPoint p) {
		auto b = m_ball->getPosition();
		float h = BALL_S / 2.f + 3.f;
		return std::fabs(p.x - b.x) <= h && std::fabs(p.y - b.y) <= h;
	}

	bool ccTouchBegan(CCTouch* t, CCEvent*) override {
		auto& m = Manager::get();
		auto p = t->getLocation();
		m_start = m_last = p;
		m_moved = 0.f;
		m_pressed = nullptr;

		if (m_open) {
			CCRect pr(m_rest.x, m_rest.y, PW * m.uiScale, PH * m.uiScale);
			if (pr.containsPoint(p)) {
				CCPoint local = (p - m_rest) * (1.f / m.uiScale);
				if (!m_animating) {
					if (auto w = hit(local)) {
						m_pressed = w;
						m_drag = Drag::Button;
						return true;
					}
				}
				m_drag = Drag::Panel;
				return true;
			}
		}
		if (onBall(p)) {
			m_drag = Drag::Ball;
			return true;
		}
		return false;  // pass the touch to the game
	}

	void ccTouchMoved(CCTouch* t, CCEvent*) override {
		auto p = t->getLocation();
		auto d = p - m_last;
		m_last = p;
		m_moved = ccpDistance(p, m_start);
		auto win = CCDirector::get()->getWinSize();

		if (m_drag == Drag::Ball) {
			if (m_moved > 6.f) {
				float h = BALL_S / 2.f;
				auto np = m_ball->getPosition() + d;
				np.x = std::clamp(np.x, h, win.width - h);
				np.y = std::clamp(np.y, h, win.height - h);
				m_ball->setPosition(np);
			}
		} else if (m_drag == Drag::Panel || (m_drag == Drag::Button && m_moved > 10.f)) {
			if (m_drag == Drag::Button) {
				m_pressed = nullptr;  // press turned into a drag
				m_drag = Drag::Panel;
			}
			m_rest = m_rest + d;
			clampPanel();
		}
	}

	void ccTouchEnded(CCTouch* t, CCEvent*) override {
		auto& m = Manager::get();
		auto p = t->getLocation();
		auto mode = m_drag;
		Widget* pressed = m_pressed;
		m_drag = Drag::None;
		m_pressed = nullptr;

		if (mode == Drag::Ball) {
			if (m_moved <= 6.f) {
				popBall();
				setOpen(!m_open);
			}
			savePositions();
		} else if (mode == Drag::Panel) {
			savePositions();
		} else if (mode == Drag::Button && pressed) {
			CCPoint local = (p - m_rest) * (1.f / m.uiScale);
			if (pressed->rect.containsPoint(local) && pressed->tap) {
				auto fn = pressed->tap;  // copy: the tap may trigger a rebuild
				fn();
			}
		}
		// structural rebuild happens here, safely after the press has finished
		if (m_dirty) {
			m_dirty = false;
			if (m_open) buildTab();
		} else if (m_open) {
			for (auto& w : m_chrome) if (w.refresh) w.refresh();
			for (auto& w : m_tab) if (w.refresh) w.refresh();
		}
	}

	void ccTouchCancelled(CCTouch*, CCEvent*) override {
		m_drag = Drag::None;
		m_pressed = nullptr;
	}

public:
	static Overlay* create() {
		auto r = new Overlay();
		if (r->init()) {
			r->autorelease();
			return r;
		}
		delete r;
		return nullptr;
	}
};
