#pragma once
#include "Manager.hpp"
#include <Geode/ui/TextInput.hpp>
#include <functional>

using Scale9 = cocos2d::extension::CCScale9Sprite;

// panel palette: the orange family and cream (mark colours live in Manager)
static constexpr ccColor3B C_FRAME = {217, 119, 87};  // panel
static constexpr ccColor3B C_WELL = {150, 72, 50};    // recessed areas
static constexpr ccColor3B C_BTN = {190, 98, 68};     // buttons
static constexpr ccColor3B C_ON = {248, 156, 110};    // pressed / selected / active
static constexpr ccColor3B C_TEXT = {255, 238, 226};  // text

class Overlay : public CCLayer {
protected:
	static constexpr float PW = 260.f;
	static constexpr float PH = 290.f;
	static constexpr float BALL = 40.f;

	struct Btn {
		CCRect r;                       // panel-local
		std::function<void()> tap;      // may be empty
		std::function<void()> refresh;  // updates visuals in place
	};
	struct Field {
		CCRect r;  // panel-local
		TextInput* input;
	};

	CCNode* m_ball = nullptr;
	CCNode* m_panel = nullptr;
	CCNode* m_content = nullptr;
	std::vector<Btn> m_btns;
	std::vector<Field> m_fields;
	TextInput* m_focus = nullptr;
	CCPoint m_home;          // where the panel sits when the keyboard is closed
	bool m_lifted = false;   // panel moved up to stay above a phone keyboard
	int m_tab = 0;           // 0 = frames, 1 = marks
	bool m_confirmClear = false;
	bool m_open = false;
	bool m_dirty = false;
	bool m_ballActive = false;
	CCLabelBMFont* m_hud = nullptr;

	enum class Drag { None, Ball, Panel, Button, Tap };
	Drag m_drag = Drag::None;
	CCPoint m_start, m_last;
	float m_moved = 0.f;
	int m_pressed = -1;

	// =====================================================================
	bool init() override {
		if (!CCLayer::init()) return false;
		this->setTouchEnabled(true);
		auto win = CCDirector::get()->getWinSize();
		auto mod = Mod::get();

		// ---- floating icon ----
		m_ball = CCNode::create();
		if (auto logo = CCSprite::create("logo.png"_spr)) {
			logo->setScale(BALL / logo->getContentSize().width);
			m_ball->addChild(logo);
		} else {
			auto dot = CCDrawNode::create();
			dot->drawDot(ccp(0, 0), BALL / 2.f, ccc4f(0.85f, 0.47f, 0.34f, 0.9f));
			m_ball->addChild(dot);
		}
		float h = BALL / 2.f;
		float bx = (float)mod->getSavedValue<double>("ball-x", win.width - 36.0);
		float by = (float)mod->getSavedValue<double>("ball-y", win.height * 0.6);
		m_ball->setPosition(ccp(std::clamp(bx, h, win.width - h), std::clamp(by, h, win.height - h)));
		this->addChild(m_ball, 2);

		// ---- panel (anchored at its centre so it scales around the middle) ----
		m_panel = CCNode::create();
		m_panel->setContentSize({PW, PH});
		m_panel->ignoreAnchorPointForPosition(false);
		m_panel->setAnchorPoint({0.5f, 0.5f});
		float px = (float)mod->getSavedValue<double>("panel-x", win.width / 2.0);
		float py = (float)mod->getSavedValue<double>("panel-y", win.height / 2.0);
		m_panel->setPosition(ccp(px, py));
		clampPanel();
		m_home = m_panel->getPosition();
		m_panel->setVisible(false);
		this->addChild(m_panel, 1);

		m_hud = CCLabelBMFont::create("Frame 0", "bigFont.fnt");
		m_hud->setColor(C_TEXT);
		m_hud->setOpacity(210);
		m_hud->setPosition(ccp(win.width / 2.f, win.height - 16.f));
		m_hud->setVisible(false);
		this->addChild(m_hud, 0);

		this->schedule(schedule_selector(Overlay::tick), 0.1f);
		this->schedule(schedule_selector(Overlay::hud));
		return true;
	}

	void registerWithTouchDispatcher() override {
		CCTouchDispatcher::get()->addTargetedDelegate(this, -600, true);
	}

	// =====================================================================
	// building blocks
	// =====================================================================
	Scale9* box(CCRect r, ccColor3B col, GLubyte op, int z = 1) {
		auto s = Scale9::create("square02_001.png");
		if (!s) return nullptr;
		s->setContentSize(r.size);
		s->setAnchorPoint({0.f, 0.f});
		s->setPosition(r.origin);
		s->setColor(col);
		s->setOpacity(op);
		m_content->addChild(s, z);
		return s;
	}

	static void setText(CCLabelBMFont* l, std::string const& s, float base, float maxW) {
		if (std::string(l->getString()) != s) l->setString(s.c_str());
		l->setScale(base);
		float w = l->getContentSize().width * base;
		if (maxW > 0.f && w > maxW) l->setScale(base * maxW / w);
	}

	CCLabelBMFont* label(std::string const& s, CCPoint pos, float scale, CCPoint anchor = {0.5f, 0.5f}, float maxW = 0.f) {
		auto l = CCLabelBMFont::create(s.c_str(), "bigFont.fnt");
		l->setAnchorPoint(anchor);
		l->setPosition(pos);
		l->setColor(C_TEXT);
		setText(l, s, scale, maxW);
		m_content->addChild(l, 5);
		return l;
	}

	void button(CCRect r, std::function<std::string()> txt, std::function<bool()> active, std::function<void()> tap,
		float fs = 0.42f) {
		auto off = box(r, C_BTN, 200, 2);
		auto on = box(r, C_ON, 255, 3);
		float maxW = r.size.width - 8.f;
		auto l = label(txt(), ccp(r.origin.x + r.size.width / 2.f, r.origin.y + r.size.height / 2.f), fs, {0.5f, 0.5f}, maxW);
		Btn b;
		b.r = r;
		b.tap = std::move(tap);
		b.refresh = [=]() {
			bool a = active ? active() : false;
			if (on) on->setVisible(a);
			if (off) off->setVisible(!a);
			setText(l, txt(), fs, maxW);
		};
		b.refresh();
		m_btns.push_back(std::move(b));
	}

	// a number box you can type into; the text is kept in `store`
	TextInput* field(CCRect r, char const* placeholder, std::string& store, int maxChars) {
		constexpr float S = 0.8f;
		auto in = TextInput::create(r.size.width / S, placeholder, "bigFont.fnt");
		in->setFilter("0123456789");
		in->setMaxCharCount(maxChars);
		if constexpr (requires { in->setNumericMode(true); }) in->setNumericMode(true);
		in->setString(store, false);
		in->setCallback([&store](std::string const& s) { store = s; });
		in->setScale(S);
		in->setPosition(ccp(r.origin.x + r.size.width / 2.f, r.origin.y + r.size.height / 2.f));
		m_content->addChild(in, 6);
		m_fields.push_back({r, in});
		return in;
	}

	// a row background with a name on the left
	void row(float y, char const* name) {
		box({10, y, PW - 20, 28}, C_WELL, 175, 2);
		label(name, ccp(18.f, y + 14.f), 0.4f, {0.f, 0.5f}, 52.f);
	}

	// typed text -> number, or -1 when the box is empty
	static int parse(std::string const& s) {
		int v = -1;
		for (char c : s) {
			if (c < '0' || c > '9' || v > 9999999) continue;
			v = std::max(v, 0) * 10 + (c - '0');
		}
		return v;
	}

	// =====================================================================
	// keyboard
	// =====================================================================
	template <class T>
	static void blur(T* in) {
		if constexpr (requires { in->unfocus(); }) in->unfocus();
		else if constexpr (requires { in->defocus(); }) in->defocus();
	}

	void blurAll() {
		if (m_focus) blur(m_focus);
		m_focus = nullptr;
	}

	void focusField(Field const& f) {
		if (m_focus && m_focus != f.input) blur(m_focus);
		m_focus = f.input;
		f.input->focus();
#ifdef GEODE_IS_MOBILE
		// move the box near the top of the screen so the keyboard does not hide it
		auto win = CCDirector::get()->getWinSize();
		float fy = f.r.origin.y + f.r.size.height / 2.f;
		m_panel->setPositionY(std::max(m_home.y, win.height - 36.f - (fy - PH / 2.f)));
		m_lifted = true;
#endif
	}

	void restorePanel() {
		if (!m_lifted || m_focus) return;
		m_lifted = false;
		m_panel->setPosition(m_home);
	}

	// =====================================================================
	// layout
	// =====================================================================
	void clearContent() {
		blurAll();
		if (m_content) m_content->removeFromParent();
		m_content = nullptr;
		m_btns.clear();
		m_fields.clear();
	}

	void switchTab(int tab) {
		if (m_tab == tab) return;
		m_tab = tab;
		m_confirmClear = false;
		m_dirty = true;
	}

	void build() {
		clearContent();
		m_content = CCNode::create();
		m_panel->addChild(m_content);
		auto& m = Manager::get();

		box({0, 0, PW, PH}, C_FRAME, 215, 0);

		// header
		if (auto logo = CCSprite::create("logo.png"_spr)) {
			logo->setScale(26.f / logo->getContentSize().width);
			logo->setPosition(ccp(24.f, PH - 22.f));
			m_content->addChild(logo, 5);
		}
		auto title = label("Teto's Counting", ccp(44.f, PH - 22.f), 0.5f, {0.f, 0.5f}, 150.f);
		float tw = title->getContentSize().width * title->getScale();
		label(Manager::version(), ccp(44.f + tw + 6.f, PH - 24.f), 0.3f, {0.f, 0.5f}, 32.f);
		box({8, PH - 42.f, PW - 16.f, 2.f}, C_TEXT, 90, 2);
		button({PW - 34.f, PH - 36.f, 26.f, 26.f}, [] { return std::string("X"); }, nullptr, [this] { setOpen(false); }, 0.45f);

		// tabs
		button({10, 220, 118, 24}, [] { return std::string("Frames"); },
			[this] { return m_tab == 0; }, [this] { switchTab(0); });
		button({132, 220, 118, 24}, [] { return std::string("Marks"); },
			[this] { return m_tab == 1; }, [this] { switchTab(1); });

		// status
		box({10, 182, PW - 20, 32}, C_WELL, 175, 2);
		auto s1 = label("", ccp(PW / 2.f, 206.f), 0.4f, {0.5f, 0.5f}, PW - 30.f);
		auto s2 = label("", ccp(PW / 2.f, 190.f), 0.3f, {0.5f, 0.5f}, PW - 30.f);
		{
			Btn b;
			b.refresh = [s1, s2, &m]() {
				std::string a = m.inLevel ? fmt::format("Frame {} | {}", m.curFrame(), m.frozen ? "Paused" : "Running")
										  : std::string("Not in a level");
				setText(s1, a, 0.4f, PW - 30.f);
				setText(s2, m.note, 0.3f, PW - 30.f);
			};
			b.refresh();
			m_btns.push_back(std::move(b));
		}

		if (m_tab == 0) buildFrames();
		else buildMarks();
	}

	void buildFrames() {
		auto& m = Manager::get();

		button({10, 148, 118, 28}, [&m] { return std::string(m.frozen ? "Resume" : "Pause"); },
			[&m] { return m.frozen; }, [&m] { m.toggleFreeze(); });
		button({132, 148, 118, 28}, [&m] { return std::string(m.history ? "History: On" : "History: Off"); },
			[&m] { return m.history; }, [&m] { m.toggleHistory(); }, 0.38f);

		// back / forward by the step size
		button({10, 114, 118, 28}, [] { return std::string("< Back"); }, nullptr, [&m] { m.stepBack(); });
		button({132, 114, 118, 28}, [] { return std::string("Fwd >"); }, nullptr, [&m] { m.stepFwd(); });

		// step size
		row(80, "Step");
		button({66, 82, 24, 24}, [] { return std::string("-"); }, nullptr, [&m] { m.changeStep(-1); }, 0.5f);
		auto v = label("", ccp(128.f, 94.f), 0.4f);
		{
			Btn b;
			b.refresh = [v, &m]() { setText(v, fmt::format("{}f", m.stepSize()), 0.4f, 60.f); };
			b.refresh();
			m_btns.push_back(std::move(b));
		}
		button({166, 82, 24, 24}, [] { return std::string("+"); }, nullptr, [&m] { m.changeStep(1); }, 0.5f);

		// type a frame and go there
		row(46, "Go to");
		field({66, 48, 110, 24}, "frame", m.gotoText, 7);
		button({184, 48, 62, 24}, [] { return std::string("Go"); }, nullptr, [&m] {
			int f = parse(m.gotoText);
			if (f < 0) m.note = "Type a frame number first";
			else m.goTo(f);
		});

		button({10, 10, 240, 28}, [&m] { return std::string(m.tapBack ? "Tap Back: On" : "Tap Back: Off"); },
			[&m] { return m.tapBack; }, [&m] { m.tapBack = !m.tapBack; }, 0.38f);
	}

	void buildMarks() {
		auto& m = Manager::get();

		row(148, "Frame");
		field({66, 150, 110, 24}, "current", m.markFrameText, 7);
		// empties the box, which means "mark the frame I am on"
		button({184, 150, 62, 24}, [] { return std::string("Current"); }, nullptr, [this, &m] {
			m.markFrameText.clear();
			m_dirty = true;
		}, 0.32f);

		row(114, "Number");
		field({66, 116, 110, 24}, "auto", m.markNumText, 4);

		// colour swatches; the selected one gets a cream border
		for (int i = 0; i < 8; ++i) {
			float x = 11.f + 30.f * i;
			auto border = box({x, 80, 28, 28}, C_TEXT, 255, 2);
			box({x + 3.f, 83, 22, 22}, Manager::markColorAt(i), 255, 3);
			Btn b;
			b.r = {x, 80, 28, 28};
			b.tap = [&m, i] { m.markColor = i; };
			b.refresh = [border, &m, i] { if (border) border->setVisible(m.markColor == i); };
			b.refresh();
			m_btns.push_back(std::move(b));
		}

		button({10, 46, 118, 28}, [] { return std::string("Add Mark"); }, nullptr, [this, &m] {
			m_confirmClear = false;
			m.addMark(parse(m.markFrameText), parse(m.markNumText));
		});
		button({132, 46, 118, 28}, [] { return std::string("Delete"); }, nullptr, [this, &m] {
			m_confirmClear = false;
			m.removeMark(parse(m.markFrameText));
		});

		button({10, 10, 76, 28}, [] { return std::string("< Mark"); }, nullptr, [&m] { m.jumpMark(-1); }, 0.38f);
		button({92, 10, 76, 28}, [] { return std::string("Mark >"); }, nullptr, [&m] { m.jumpMark(1); }, 0.38f);
		button({174, 10, 76, 28}, [this] { return std::string(m_confirmClear ? "Sure?" : "Clear All"); },
			[this] { return m_confirmClear; }, [this, &m] {
				if (m_confirmClear) m.clearMarks();
				m_confirmClear = !m_confirmClear;
			}, 0.38f);
	}

	// =====================================================================
	// updates / open / close
	// =====================================================================
	void refreshAll() {
		if (m_dirty) {
			m_dirty = false;
			build();
		} else {
			for (auto& b : m_btns) if (b.refresh) b.refresh();
		}
	}

	void tick(float) {
		auto& m = Manager::get();

		// the icon breathes while a level is paused
		bool act = m.frozen && m.inLevel;
		if (act != m_ballActive) {
			m_ballActive = act;
			m_ball->stopAllActions();
			m_ball->setScale(1.f);
			if (act) {
				m_ball->runAction(CCRepeatForever::create(CCSequence::create(
					CCEaseSineInOut::create(CCScaleTo::create(0.45f, 1.15f)),
					CCEaseSineInOut::create(CCScaleTo::create(0.45f, 1.f)), nullptr)));
			}
		}

		m.maintain();

		if (m_open && m_drag == Drag::None) refreshAll();
	}

	// every frame: frame counter at the top of the screen, and the marks
	void hud(float) {
		auto& m = Manager::get();
		auto pl = PlayLayer::get();
		bool show = m.inLevel && pl;
		m_hud->setVisible(show);
		if (!show) return;
		setText(m_hud, fmt::format("Frame {}{}", m.curFrame(), m.frozen ? " (paused)" : ""), 0.55f, 0.f);
		m.drawMarks(pl);
	}

	void setOpen(bool v) {
		if (m_open == v) return;
		m_open = v;
		m_panel->stopAllActions();
		blurAll();
		m_confirmClear = false;
		if (v) {
			m_dirty = false;
			build();
			m_lifted = false;
			m_panel->setPosition(m_home);
			m_panel->setVisible(true);
			m_panel->setScale(0.82f);
			m_panel->runAction(CCEaseBackOut::create(CCScaleTo::create(0.24f, 1.f)));
		} else {
			// the content is removed afterwards so hidden text boxes cannot take touches
			m_panel->runAction(CCSequence::create(CCEaseSineIn::create(CCScaleTo::create(0.14f, 0.86f)),
				CCHide::create(), CCCallFunc::create(this, callfunc_selector(Overlay::clearContent)), nullptr));
		}
	}

	void clampPanel() {
		auto win = CCDirector::get()->getWinSize();
		float hw = PW / 2.f, hh = PH / 2.f;
		auto p = m_panel->getPosition();
		p.x = std::clamp(p.x, std::min(hw, win.width / 2.f), std::max(hw, win.width - hw));
		p.y = std::clamp(p.y, std::min(hh, win.height / 2.f), std::max(hh, win.height - hh));
		m_panel->setPosition(p);
	}

	void savePositions() {
		auto mod = Mod::get();
		mod->setSavedValue("ball-x", (double)m_ball->getPositionX());
		mod->setSavedValue("ball-y", (double)m_ball->getPositionY());
		mod->setSavedValue("panel-x", (double)m_home.x);
		mod->setSavedValue("panel-y", (double)m_home.y);
	}

	// =====================================================================
	// touch
	// =====================================================================
	CCPoint toLocal(CCPoint p) {
		float s = std::max(0.1f, m_panel->getScale());
		auto c = m_panel->getPosition();
		return ccp((p.x - c.x) / s + PW / 2.f, (p.y - c.y) / s + PH / 2.f);
	}

	bool onBall(CCPoint p) {
		auto b = m_ball->getPosition();
		float h = BALL / 2.f + 3.f;
		return std::fabs(p.x - b.x) <= h && std::fabs(p.y - b.y) <= h;
	}

	bool ccTouchBegan(CCTouch* t, CCEvent*) override {
		// one finger drives the panel; others go to the game (hold to jump while stepping)
		if (m_drag != Drag::None) return false;
		auto p = t->getLocation();
		m_start = m_last = p;
		m_moved = 0.f;
		m_pressed = -1;

		if (m_open) {
			auto l = toLocal(p);
			if (l.x >= 0 && l.y >= 0 && l.x <= PW && l.y <= PH) {
				for (auto const& f : m_fields) {
					if (f.r.containsPoint(l)) {
						focusField(f);
						m_drag = Drag::Tap;
						return true;
					}
				}
				blurAll();
				for (size_t i = 0; i < m_btns.size(); ++i) {
					if (m_btns[i].tap && m_btns[i].r.containsPoint(l)) {
						m_pressed = (int)i;
						m_drag = Drag::Button;
						return true;
					}
				}
				m_drag = Drag::Panel;
				return true;
			}
		}
		if (onBall(p)) {
			blurAll();
			m_drag = Drag::Ball;
			return true;
		}
		// tapping outside while typing only closes the keyboard
		if (m_focus) {
			blurAll();
			restorePanel();
			m_drag = Drag::Tap;
			return true;
		}

		// paused with "Tap Back": every tap on the level rewinds by the step size
		auto& m = Manager::get();
		if (m.tapBack && m.frozen && m.inLevel && !Manager::menuOpen()) {
			m.stepBack();
			m_drag = Drag::Tap;
			return true;
		}
		return false;  // let the game have it
	}

	void ccTouchMoved(CCTouch* t, CCEvent*) override {
		if (m_drag == Drag::Tap) return;
		auto p = t->getLocation();
		auto d = p - m_last;
		m_last = p;
		m_moved = ccpDistance(p, m_start);
		auto win = CCDirector::get()->getWinSize();

		if (m_drag == Drag::Ball) {
			if (m_moved > 6.f) {
				float h = BALL / 2.f;
				auto np = m_ball->getPosition() + d;
				np.x = std::clamp(np.x, h, win.width - h);
				np.y = std::clamp(np.y, h, win.height - h);
				m_ball->setPosition(np);
			}
		} else if (m_drag == Drag::Panel || (m_drag == Drag::Button && m_moved > 10.f)) {
			m_pressed = -1;
			m_drag = Drag::Panel;
			m_lifted = false;
			m_panel->setPosition(m_panel->getPosition() + d);
			clampPanel();
			m_home = m_panel->getPosition();
		}
	}

	void ccTouchEnded(CCTouch* t, CCEvent*) override {
		auto p = t->getLocation();
		auto mode = m_drag;
		int pressed = m_pressed;
		m_drag = Drag::None;
		m_pressed = -1;

		if (mode == Drag::Ball) {
			if (m_moved <= 6.f) {
				if (!m_ballActive) {
					m_ball->stopAllActions();
					m_ball->setScale(1.f);
					m_ball->runAction(CCSequence::create(CCScaleTo::create(0.05f, 0.86f),
						CCEaseBackOut::create(CCScaleTo::create(0.2f, 1.f)), nullptr));
				}
				setOpen(!m_open);
			}
			savePositions();
		} else if (mode == Drag::Panel) {
			savePositions();
		} else if (mode == Drag::Button && pressed >= 0 && pressed < (int)m_btns.size()) {
			if (m_btns[pressed].r.containsPoint(toLocal(p)) && m_btns[pressed].tap) {
				auto fn = m_btns[pressed].tap;  // copy: the tap may rebuild the panel
				fn();
			}
		}
		if (m_open) {
			restorePanel();
			refreshAll();
		}
	}

	void ccTouchCancelled(CCTouch*, CCEvent*) override {
		m_drag = Drag::None;
		m_pressed = -1;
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
