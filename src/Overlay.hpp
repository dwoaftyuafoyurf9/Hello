#pragma once
#include "Manager.hpp"
#include <Geode/ui/TextInput.hpp>
#include <functional>
#include <memory>

// the red theme
namespace theme {
	static constexpr ccColor3B SHADOW = {12, 2, 4};
	static constexpr ccColor3B EDGE = {232, 48, 62};    // outline, selected
	static constexpr ccColor3B PANEL = {34, 9, 13};     // window
	static constexpr ccColor3B SIDE = {60, 12, 18};     // sidebar
	static constexpr ccColor3B CARD = {56, 17, 23};     // groups
	static constexpr ccColor3B BTN = {116, 26, 36};     // buttons
	static constexpr ccColor3B ON = {222, 42, 56};      // active button
	static constexpr ccColor3B TEXT = {255, 242, 242};
	static constexpr ccColor3B MUTED = {214, 150, 156};
}

class Overlay : public CCLayer {
protected:
	static constexpr float PW = 420.f;  // window
	static constexpr float PH = 250.f;
	static constexpr float SW = 100.f;  // sidebar
	static constexpr float X0 = 108.f;  // content left / right
	static constexpr float X1 = 412.f;
	static constexpr float BALL = 40.f;
	static constexpr float HH = 30.f;   // frame bar height

	struct Btn {
		CCRect r;                          // local to its window
		CCNode* node = nullptr;            // scales when pressed
		std::function<void()> tap;         // may be empty
		std::function<void()> refresh;     // updates visuals in place
	};
	struct Field {
		CCRect r;
		TextInput* input;
	};

	CCNode* m_ball = nullptr;
	CCNode* m_panel = nullptr;
	CCNode* m_frame = nullptr;     // window background, sidebar, header
	CCNode* m_page = nullptr;      // the selected section
	CCNode* m_target = nullptr;    // where new widgets are added
	CCNode* m_marker = nullptr;    // sliding highlight in the sidebar
	CCNode* m_bar = nullptr;       // on-screen frame bar
	CCNode* m_barContent = nullptr;
	std::vector<Btn> m_frameBtns, m_pageBtns, m_barBtns;
	std::vector<Btn>* m_list = nullptr;
	std::vector<Field> m_fields;
	TextInput* m_focus = nullptr;
	CCRect m_hueRect;
	CCPoint m_home;
	bool m_lifted = false;
	int m_tab = 0;                 // 0 count, 1 frames, 2 marks
	int m_slide = 1;               // which side the next page slides in from
	bool m_confirmClear = false;
	bool m_open = false;
	bool m_dirty = false;
	bool m_ballActive = false;
	bool m_clickSent = false;
	int m_barState = -1;           // 0 running, 1 paused
	float m_barW = 120.f;

	enum class Drag { None, Ball, Panel, Button, Bar, BarButton, Hue, Tap };
	Drag m_drag = Drag::None;
	CCTouch* m_uiTouch = nullptr;     // the finger using the mod's controls
	CCTouch* m_clickTouch = nullptr;  // the finger clicking in the level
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
			dot->drawDot(ccp(0, 0), BALL / 2.f, color(theme::EDGE));
			dot->drawDot(ccp(0, 0), BALL / 2.f - 3.f, color(theme::PANEL));
			m_ball->addChild(dot);
		}
		float h = BALL / 2.f;
		float bx = (float)mod->getSavedValue<double>("ball-x", win.width - 36.0);
		float by = (float)mod->getSavedValue<double>("ball-y", win.height * 0.6);
		m_ball->setPosition(ccp(std::clamp(bx, h, win.width - h), std::clamp(by, h, win.height - h)));
		this->addChild(m_ball, 3);

		// ---- window (anchored at its centre so it scales around the middle) ----
		m_panel = CCNode::create();
		m_panel->setContentSize({PW, PH});
		m_panel->ignoreAnchorPointForPosition(false);
		m_panel->setAnchorPoint({0.5f, 0.5f});
		float px = (float)mod->getSavedValue<double>("panel-x", win.width / 2.0);
		float py = (float)mod->getSavedValue<double>("panel-y", win.height / 2.0);
		m_panel->setPosition(ccp(px, py));
		clampNode(m_panel, PW, PH);
		m_home = m_panel->getPosition();
		m_panel->setVisible(false);
		this->addChild(m_panel, 2);

		// ---- frame bar ----
		m_bar = CCNode::create();
		float hx = (float)mod->getSavedValue<double>("bar-x", win.width / 2.0);
		float hy = (float)mod->getSavedValue<double>("bar-y", win.height - 44.0);
		m_bar->setPosition(ccp(hx, hy));
		m_bar->setVisible(false);
		this->addChild(m_bar, 1);

		this->schedule(schedule_selector(Overlay::tick), 0.1f);
		this->schedule(schedule_selector(Overlay::everyFrame));
		return true;
	}

	void registerWithTouchDispatcher() override {
		CCTouchDispatcher::get()->addTargetedDelegate(this, -600, true);
	}

	// =====================================================================
	// building blocks
	// =====================================================================
	static ccColor4F color(ccColor3B c, float a = 1.f) {
		return ccc4f(c.r / 255.f, c.g / 255.f, c.b / 255.f, a);
	}

	static void roundRect(CCDrawNode* d, CCRect r, float rad, ccColor3B c, float alpha = 1.f, float border = 0.f,
		ccColor3B edge = theme::EDGE) {
		rad = std::min(rad, std::min(r.size.width, r.size.height) / 2.f);
		float x0 = r.origin.x, y0 = r.origin.y, x1 = x0 + r.size.width, y1 = y0 + r.size.height;
		CCPoint centre[4] = {ccp(x1 - rad, y1 - rad), ccp(x0 + rad, y1 - rad), ccp(x0 + rad, y0 + rad), ccp(x1 - rad, y0 + rad)};
		std::vector<CCPoint> v;
		for (int k = 0; k < 4; ++k) {
			for (int i = 0; i <= 5; ++i) {
				float a = 1.5707963f * (k + i / 5.f);
				auto p = ccp(centre[k].x + rad * std::cos(a), centre[k].y + rad * std::sin(a));
				// repeated points confuse CCDrawNode's edge smoothing
				if (v.empty() || ccpDistance(v.back(), p) > 0.01f) v.push_back(p);
			}
		}
		if (v.size() > 1 && ccpDistance(v.back(), v.front()) <= 0.01f) v.pop_back();
		d->drawPolygon(v.data(), (unsigned)v.size(), color(c, alpha), border, color(edge, border > 0.f ? 1.f : 0.f));
	}

	CCDrawNode* shape(CCRect r, float rad, ccColor3B c, int z = 1, float alpha = 1.f, float border = 0.f) {
		auto d = CCDrawNode::create();
		roundRect(d, r, rad, c, alpha, border);
		m_target->addChild(d, z);
		return d;
	}

	static void setText(CCLabelBMFont* l, std::string const& s, float base, float maxW) {
		if (std::string(l->getString()) != s) l->setString(s.c_str());
		l->setScale(base);
		float w = l->getContentSize().width * base;
		if (maxW > 0.f && w > maxW) l->setScale(base * maxW / w);
	}

	CCLabelBMFont* label(std::string const& s, CCPoint pos, float scale, ccColor3B c = theme::TEXT,
		CCPoint anchor = {0.5f, 0.5f}, float maxW = 0.f) {
		auto l = CCLabelBMFont::create(s.c_str(), "bigFont.fnt");
		l->setAnchorPoint(anchor);
		l->setPosition(pos);
		l->setColor(c);
		setText(l, s, scale, maxW);
		m_target->addChild(l, 5);
		return l;
	}

	// a label whose text is recalculated every frame
	CCLabelBMFont* live(CCPoint pos, float scale, ccColor3B c, float maxW, std::function<std::string()> txt,
		CCPoint anchor = {0.5f, 0.5f}) {
		auto l = label(txt(), pos, scale, c, anchor, maxW);
		Btn b;
		b.refresh = [l, txt, scale, maxW] { setText(l, txt(), scale, maxW); };
		m_list->push_back(std::move(b));
		return l;
	}

	void button(CCRect r, std::function<std::string()> txt, std::function<bool()> active, std::function<void()> tap,
		float fs = 0.4f, float rad = 6.f) {
		float w = r.size.width, h = r.size.height;
		auto node = CCNode::create();
		node->setPosition(ccp(r.origin.x + w / 2.f, r.origin.y + h / 2.f));
		m_target->addChild(node, 3);
		auto bg = CCDrawNode::create();
		node->addChild(bg, 0);
		auto l = CCLabelBMFont::create(txt().c_str(), "bigFont.fnt");
		l->setColor(theme::TEXT);
		setText(l, txt(), fs, w - 8.f);
		node->addChild(l, 1);
		auto state = std::make_shared<int>(-1);
		Btn b;
		b.r = r;
		b.node = node;
		b.tap = std::move(tap);
		b.refresh = [=] {
			int a = active && active() ? 1 : 0;
			if (a != *state) {
				*state = a;
				bg->clear();
				CCRect local(-w / 2.f, -h / 2.f, w, h);
				roundRect(bg, local, rad, a ? theme::TEXT : theme::EDGE);
				roundRect(bg, CCRect(local.origin.x + 1.f, local.origin.y + 1.f, w - 2.f, h - 2.f), rad - 1.f,
					a ? theme::ON : theme::BTN);
			}
			setText(l, txt(), fs, w - 8.f);
		};
		b.refresh();
		m_list->push_back(std::move(b));
	}

	// a number box you can type into; the text is kept in `store`
	TextInput* field(CCRect r, char const* placeholder, std::string& store, int maxChars, char const* allowed) {
		constexpr float S = 0.8f;
		auto in = TextInput::create(r.size.width / S, placeholder, "bigFont.fnt");
		in->setFilter(allowed);
		in->setMaxCharCount(maxChars);
		if constexpr (requires { in->setNumericMode(true); }) in->setNumericMode(true);
		in->setString(store, false);
		in->setCallback([&store](std::string const& s) { store = s; });
		in->setScale(S);
		in->setPosition(ccp(r.origin.x + r.size.width / 2.f, r.origin.y + r.size.height / 2.f));
		m_target->addChild(in, 6);
		m_fields.push_back({r, in});
		return in;
	}

	// a group of widgets that slides into the page
	void group(int index) {
		auto g = CCNode::create();
		g->setPosition(ccp(26.f * m_slide, 0.f));
		g->runAction(CCSequence::create(CCDelayTime::create(0.035f * index),
			CCEaseBackOut::create(CCMoveTo::create(0.2f, ccp(0.f, 0.f))), nullptr));
		m_page->addChild(g);
		m_target = g;
	}

	// typed text -> frame number, or -1 when the box is empty
	static int parse(std::string const& s) {
		int v = -1;
		for (char c : s) {
			if (c < '0' || c > '9' || v > 9999999) continue;
			v = std::max(v, 0) * 10 + (c - '0');
		}
		return v;
	}

	static ccColor3B hueColor(float h) {
		h = std::clamp(h, 0.f, 0.999f) * 6.f;
		int i = static_cast<int>(h);
		float f = h - i;
		GLubyte up = static_cast<GLubyte>(255 * f), down = static_cast<GLubyte>(255 * (1.f - f));
		switch (i) {
			case 0: return {255, up, 0};
			case 1: return {down, 255, 0};
			case 2: return {0, 255, up};
			case 3: return {0, down, 255};
			case 4: return {up, 0, 255};
			default: return {255, 0, down};
		}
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
		m_panel->setPosition(ccp(m_home.x, std::max(m_home.y, win.height - 36.f - (fy - PH / 2.f))));
		m_lifted = true;
#endif
	}

	void restorePanel() {
		if (!m_lifted || m_focus) return;
		m_lifted = false;
		m_panel->setPosition(m_home);
	}

	// =====================================================================
	// window layout
	// =====================================================================
	static constexpr float tabY(int i) { return 156.f - 38.f * i; }

	void clearWindow() {
		blurAll();
		if (m_frame) m_frame->removeFromParent();
		m_frame = m_page = m_target = m_marker = nullptr;
		m_frameBtns.clear();
		m_pageBtns.clear();
		m_fields.clear();
		m_hueRect = CCRect();
	}

	void switchTab(int tab) {
		if (m_tab == tab) return;
		m_slide = tab > m_tab ? 1 : -1;
		m_tab = tab;
		m_confirmClear = false;
		m_dirty = true;
		if (m_marker) {
			m_marker->stopAllActions();
			m_marker->runAction(CCEaseBackOut::create(CCMoveTo::create(0.22f, ccp(0.f, tabY(tab)))));
		}
	}

	void buildWindow() {
		clearWindow();
		auto& m = Manager::get();
		m_frame = CCNode::create();
		m_panel->addChild(m_frame);
		m_target = m_frame;
		m_list = &m_frameBtns;

		// see-through window: you can still watch the level behind it
		shape({4, -5, PW, PH}, 14.f, theme::SHADOW, -3, 0.3f);
		shape({0, 0, PW, PH}, 13.f, theme::PANEL, -1, 0.78f, 1.5f);
		shape({5, 5, SW - 7, PH - 10}, 10.f, theme::SIDE, 0, 0.7f);

		// sidebar
		if (auto logo = CCSprite::create("logo.png"_spr)) {
			logo->setScale(28.f / logo->getContentSize().width);
			logo->setPosition(ccp(SW / 2.f + 1.f, PH - 26.f));
			m_frame->addChild(logo, 5);
			label("COUNTING", ccp(SW / 2.f + 1.f, PH - 48.f), 0.3f, theme::TEXT, {0.5f, 0.5f}, SW - 16.f);
		} else {
			label("TETO'S", ccp(SW / 2.f + 1.f, PH - 22.f), 0.45f, theme::TEXT, {0.5f, 0.5f}, SW - 16.f);
			label("COUNTING", ccp(SW / 2.f + 1.f, PH - 40.f), 0.35f, theme::EDGE, {0.5f, 0.5f}, SW - 16.f);
		}
		m_marker = CCNode::create();
		m_marker->setPosition(ccp(0.f, tabY(m_tab)));
		auto hl = CCDrawNode::create();
		roundRect(hl, {10, 0, SW - 17, 32}, 8.f, theme::ON);
		roundRect(hl, {13, 8, 3, 16}, 1.5f, theme::TEXT);
		m_marker->addChild(hl);
		m_frame->addChild(m_marker, 1);
		static char const* names[3] = {"Count", "Frames", "Marks"};
		for (int i = 0; i < 3; ++i) {
			auto node = CCNode::create();
			node->setPosition(ccp(SW / 2.f + 1.f, tabY(i) + 16.f));
			auto l = CCLabelBMFont::create(names[i], "bigFont.fnt");
			l->setColor(theme::TEXT);
			setText(l, names[i], 0.42f, SW - 30.f);
			node->addChild(l);
			m_frame->addChild(node, 5);
			Btn b;
			b.r = {10, tabY(i), SW - 17, 32};
			b.node = node;
			b.tap = [this, i] { switchTab(i); };
			m_frameBtns.push_back(std::move(b));
		}
		label(Manager::version(), ccp(SW / 2.f + 1.f, 18.f), 0.25f, theme::MUTED, {0.5f, 0.5f}, SW - 20.f);

		// header
		live(ccp(X0 + 2.f, PH - 20.f), 0.55f, theme::TEXT, 110.f,
			[this] { return std::string(names[m_tab]); }, {0.f, 0.5f});
		live(ccp(X1 - 34.f, PH - 20.f), 0.38f, theme::MUTED, 140.f, [&m] {
			return m.inLevel ? fmt::format("Frame {}", m.curFrame()) : std::string("No level");
		}, {1.f, 0.5f});
		button({X1 - 26.f, PH - 33.f, 26.f, 26.f}, [] { return std::string("X"); }, nullptr, [this] { setOpen(false); }, 0.45f, 8.f);
		shape({X0, PH - 41.f, X1 - X0, 2.f}, 1.f, theme::EDGE, 1);

		buildPage();
	}

	void buildPage() {
		blurAll();
		if (m_page) m_page->removeFromParent();
		m_pageBtns.clear();
		m_fields.clear();
		m_hueRect = CCRect();
		m_page = CCNode::create();
		m_frame->addChild(m_page, 4);
		m_list = &m_pageBtns;
		if (m_tab == 0) pageCount();
		else if (m_tab == 1) pageFrames();
		else pageMarks();
	}

	// ---- Count: the main section ----
	void pageCount() {
		auto& m = Manager::get();

		group(0);
		shape({X0, 126, X1 - X0, 78}, 10.f, theme::CARD, 1, 0.6f);
		float mid = (X0 + X1) / 2.f;
		live(ccp(mid, 180.f), 1.1f, theme::TEXT, 280.f,
			[&m] { return m.inLevel ? std::to_string(m.curFrame()) : std::string("--"); });
		auto status = live(ccp(mid, 154.f), 0.35f, theme::EDGE, 280.f, [&m] {
			if (!m.inLevel) return std::string("NOT IN A LEVEL");
			if (m.busy()) return fmt::format("MOVING {}%", m.progress());
			return std::string(m.frozen ? "PAUSED" : "RUNNING");
		});
		// the status text breathes, so you can see the page is live
		status->runAction(CCRepeatForever::create(CCSequence::create(CCEaseSineInOut::create(CCFadeTo::create(0.8f, 150)),
			CCEaseSineInOut::create(CCFadeTo::create(0.8f, 255)), nullptr)));
		{
			auto nl = label("", ccp(mid, 137.f), 0.3f, theme::MUTED, {0.5f, 0.5f}, 290.f);
			auto last = std::make_shared<std::string>("\x01");
			Btn b;
			b.refresh = [nl, last, &m] {  // a new message fades in
				if (*last == m.note) return;
				*last = m.note;
				setText(nl, m.note, 0.3f, 290.f);
				nl->stopAllActions();
				nl->setOpacity(60);
				nl->runAction(CCFadeTo::create(0.3f, 255));
			};
			m_pageBtns.push_back(std::move(b));
		}

		group(1);
		button({X0, 86, 86, 34}, [] { return std::string("< Back"); }, nullptr, [&m] { m.stepBack(); });
		button({X0 + 92, 86, 120, 34}, [&m] { return std::string(m.frozen ? "Resume" : "Pause"); },
			[&m] { return m.frozen; }, [&m] { m.toggleFreeze(); }, 0.5f);
		button({X0 + 218, 86, 86, 34}, [] { return std::string("Fwd >"); }, nullptr, [&m] { m.stepFwd(); });

		group(2);
		button({X0, 47, 98, 32}, [] { return std::string("Click"); }, nullptr, [&m] { m.click(); });
		button({X0 + 103, 47, 98, 32}, [&m] { return std::string(m.holding() && m.frozen ? "Holding" : "Hold"); },
			[&m] { return m.frozen && m.holding(); }, [&m] { m.toggleHold(); });
		button({X0 + 206, 47, 98, 32}, [] { return std::string("Undo Click"); }, nullptr, [&m] { m.undoClick(); });

		group(3);
		shape({X0, 8, 148, 32}, 8.f, theme::CARD, 1, 0.6f);
		button({X0 + 4, 12, 28, 24}, [] { return std::string("-"); }, nullptr, [&m] { m.changeStep(-1); }, 0.5f);
		live(ccp(X0 + 74.f, 24.f), 0.35f, theme::TEXT, 76.f, [&m] { return fmt::format("Step {}", m.stepSize()); });
		button({X0 + 116, 12, 28, 24}, [] { return std::string("+"); }, nullptr, [&m] { m.changeStep(1); }, 0.5f);
		button({X0 + 156, 8, 148, 32}, [&m] { return std::string(m.showBar ? "Frame Bar: On" : "Frame Bar: Off"); },
			[&m] { return m.showBar; }, [&m] {
				m.showBar = !m.showBar;
				m.saveOptions();
			}, 0.35f);
	}

	// ---- Frames: travelling and options ----
	void pageFrames() {
		auto& m = Manager::get();

		group(0);
		shape({X0, 170, X1 - X0, 34}, 8.f, theme::CARD, 1, 0.6f);
		label("Go to", ccp(X0 + 10.f, 187.f), 0.4f, theme::TEXT, {0.f, 0.5f}, 56.f);
		field({X0 + 72, 175, 150, 24}, "frame", m.gotoText, 7, "0123456789");
		button({X0 + 232, 174, 68, 26}, [] { return std::string("Go"); }, nullptr, [&m] {
			int f = parse(m.gotoText);
			if (f < 0) m.note = "Type a frame number first";
			else m.goTo(f);
		});

		group(1);
		label("Step size", ccp(X0 + 2.f, 156.f), 0.3f, theme::MUTED, {0.f, 0.5f});
		for (int i = 0; i < 8; ++i) {
			button({X0 + i * 38.3f, 118, 35.5f, 28}, [i] { return std::to_string(Manager::kSteps[i]); },
				[&m, i] { return m.stepIdx == i; }, [&m, i] {
					m.stepIdx = i;
					m.saveOptions();
				}, 0.35f);
		}

		group(2);
		label("Going back", ccp(X0 + 2.f, 104.f), 0.3f, theme::MUTED, {0.f, 0.5f});
		button({X0, 66, 149, 28}, [] { return std::string("Accurate"); }, [&m] { return !m.fastRewind; },
			[&m] { m.setFast(false); });
		button({X0 + 155, 66, 149, 28}, [] { return std::string("Fast"); }, [&m] { return m.fastRewind; },
			[&m] { m.setFast(true); });
		live(ccp((X0 + X1) / 2.f, 53.f), 0.25f, theme::MUTED, 296.f, [&m] {
			auto pl = PlayLayer::get();
			if (pl && m.inLevel && !Manager::canRestart(pl)) return std::string("Practice and platformer always use Fast");
			return std::string(m.fastRewind ? "Loads checkpoints. Quicker, can drift"
											: "Restarts and replays your clicks");
		});

		group(3);
		button({X0, 10, 98, 30}, [&m] { return std::string(m.clickSteps ? "Click Step: On" : "Click Step: Off"); },
			[&m] { return m.clickSteps; }, [&m] {
				m.clickSteps = !m.clickSteps;
				m.saveOptions();
			}, 0.3f);
		button({X0 + 103, 10, 98, 30}, [&m] { return std::string(m.tapBack ? "Tap=Back: On" : "Tap=Back: Off"); },
			[&m] { return m.tapBack; }, [&m] {
				m.tapBack = !m.tapBack;
				m.saveOptions();
			}, 0.3f);
		button({X0 + 206, 10, 98, 30}, [&m] { return std::string(m.marksWhenReached ? "Marks: Reached" : "Marks: Always"); },
			[&m] { return m.marksWhenReached; }, [&m] {
				m.marksWhenReached = !m.marksWhenReached;
				m.marksDirty = true;
				m.saveOptions();
			}, 0.3f);
	}

	// ---- Marks ----
	void pageMarks() {
		auto& m = Manager::get();

		group(0);
		shape({X0, 174, X1 - X0, 30}, 8.f, theme::CARD, 1, 0.6f);
		label("Frame", ccp(X0 + 10.f, 189.f), 0.38f, theme::TEXT, {0.f, 0.5f}, 56.f);
		auto frameBox = field({X0 + 72, 177, 140, 24}, "current", m.markFrameText, 7, "0123456789");
		// empties the box, which means "the frame I am on"
		button({X0 + 222, 177, 78, 24}, [] { return std::string("Current"); }, nullptr, [&m, frameBox] {
			m.markFrameText.clear();
			frameBox->setString("", false);
		}, 0.32f);

		group(1);
		shape({X0, 138, X1 - X0, 30}, 8.f, theme::CARD, 1, 0.6f);
		label("Number", ccp(X0 + 10.f, 153.f), 0.38f, theme::TEXT, {0.f, 0.5f}, 56.f);
		field({X0 + 72, 141, 140, 24}, "auto", m.markNumText, 6, "0123456789.");
		{  // preview of the mark
			auto d = CCDrawNode::create();
			m_target->addChild(d, 4);
			auto l = label("", ccp(X1 - 32.f, 153.f), 0.42f, m.markColor, {1.f, 0.5f}, 56.f);
			Btn b;
			b.refresh = [d, l, &m] {
				d->clear();
				Manager::drawRing(d, ccp(X1 - 17.f, 153.f), m.markColor);
				l->setColor(m.markColor);
				setText(l, m.markNumText.empty() ? Manager::nextLabel(m.marks) : m.markNumText, 0.42f, 56.f);
			};
			b.refresh();
			m_pageBtns.push_back(std::move(b));
		}

		group(2);
		static ccColor3B const presets[10] = {{255, 40, 30}, {255, 140, 20}, {255, 225, 30}, {190, 240, 20}, {40, 220, 80},
			{30, 220, 235}, {60, 120, 255}, {170, 80, 255}, {255, 90, 180}, {255, 255, 255}};
		for (int i = 0; i < 10; ++i) {
			float x = X0 + i * 30.7f;
			auto d = CCDrawNode::create();
			m_target->addChild(d, 3);
			auto state = std::make_shared<int>(-1);
			ccColor3B c = presets[i];
			Btn b;
			b.r = {x, 105, 28, 28};
			b.tap = [&m, c] {
				m.setMarkColor(c, parse(m.markFrameText));
				m.commitColor();
			};
			b.refresh = [d, state, c, x, &m] {
				int a = m.markColor.r == c.r && m.markColor.g == c.g && m.markColor.b == c.b;
				if (a == *state) return;
				*state = a;
				d->clear();
				if (a) roundRect(d, {x, 105, 28, 28}, 8.f, theme::TEXT);
				roundRect(d, {x + 3.f, 108, 22, 22}, 6.f, c);
			};
			b.refresh();
			m_pageBtns.push_back(std::move(b));
		}
		// slide along the rainbow for any other colour
		m_hueRect = CCRect(X0, 82, X1 - X0, 17);
		for (int i = 0; i < 48; ++i) {
			float w = (X1 - X0) / 48.f;
			shape({X0 + i * w, 84, w + 0.5f, 13}, 0.f, hueColor((i + 0.5f) / 48.f));
		}

		group(3);
		button({X0, 45, 200, 30}, [] { return std::string("Add / Update Mark"); }, nullptr, [this, &m] {
			m_confirmClear = false;
			m.addMark(parse(m.markFrameText), m.markNumText);
		}, 0.38f);
		button({X0 + 206, 45, 98, 30}, [] { return std::string("Delete"); }, nullptr, [this, &m] {
			m_confirmClear = false;
			m.removeMark(parse(m.markFrameText));
		});

		group(4);
		button({X0, 9, 98, 30}, [] { return std::string("< Prev"); }, nullptr, [&m] { m.jumpMark(-1); }, 0.38f);
		button({X0 + 103, 9, 98, 30}, [] { return std::string("Next >"); }, nullptr, [&m] { m.jumpMark(1); }, 0.38f);
		button({X0 + 206, 9, 98, 30}, [this] { return std::string(m_confirmClear ? "Sure?" : "Clear All"); },
			[this] { return m_confirmClear; }, [this, &m] {
				if (m_confirmClear) m.clearMarks();
				m_confirmClear = !m_confirmClear;
			}, 0.38f);
	}

	// =====================================================================
	// on-screen frame bar: shows the frame, and controls while paused
	// =====================================================================
	void buildBar(bool paused) {
		if (m_barContent) m_barContent->removeFromParent();
		m_barBtns.clear();
		m_barContent = CCNode::create();
		m_bar->addChild(m_barContent);
		m_target = m_barContent;
		m_list = &m_barBtns;
		auto& m = Manager::get();
		m_barW = paused ? 246.f : 124.f;
		float l = -m_barW / 2.f;
		shape({l, -HH / 2.f, m_barW, HH}, 10.f, theme::PANEL, 0, 0.72f, 1.5f);
		if (!paused) {
			live(ccp(0.f, 0.f), 0.45f, theme::TEXT, m_barW - 12.f,
				[&m] { return fmt::format("Frame {}", m.curFrame()); });
		} else {
			button({l + 4, -12, 34, 24}, [] { return std::string("<"); }, nullptr, [&m] { m.stepBack(); }, 0.5f);
			live(ccp(l + 91.f, 5.f), 0.4f, theme::TEXT, 100.f,
				[&m] { return fmt::format("Frame {}", m.curFrame()); });
			live(ccp(l + 91.f, -8.f), 0.22f, theme::EDGE, 100.f, [&m] {
				return m.busy() ? fmt::format("MOVING {}%", m.progress()) : std::string("PAUSED");
			});
			button({l + 144, -12, 34, 24}, [] { return std::string(">"); }, nullptr, [&m] { m.stepFwd(); }, 0.5f);
			button({l + 182, -12, 60, 24}, [] { return std::string("Undo"); }, nullptr, [&m] { m.undoClick(); }, 0.35f);
		}
		m_target = nullptr;
	}

	void updateBar() {
		auto& m = Manager::get();
		bool show = m.inLevel && PlayLayer::get() && m.showBar && !m_open;
		m_bar->setVisible(show);
		if (!show) {
			if (m_open || !m.inLevel) m_barState = -1;
			return;
		}
		int state = m.frozen && !Manager::menuOpen() ? 1 : 0;
		if (state != m_barState) {
			m_barState = state;
			buildBar(state == 1);
			clampNode(m_bar, m_barW, HH);
			m_bar->stopAllActions();
			m_bar->setScale(0.8f);
			m_bar->runAction(CCEaseBackOut::create(CCScaleTo::create(0.22f, 1.f)));
		}
		for (auto& b : m_barBtns) if (b.refresh) b.refresh();
	}

	// =====================================================================
	// updates / open / close
	// =====================================================================
	void refreshWindow() {
		if (!m_open || !m_frame) return;
		if (m_dirty && m_drag == Drag::None) {
			m_dirty = false;
			buildPage();
		}
		m_list = &m_pageBtns;
		for (auto& b : m_frameBtns) if (b.refresh) b.refresh();
		for (auto& b : m_pageBtns) if (b.refresh) b.refresh();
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
	}

	void everyFrame(float) {
		Manager::get().frameUpdate();
		updateBar();
		refreshWindow();
	}

	void setOpen(bool v) {
		if (m_open == v) return;
		m_open = v;
		m_panel->stopAllActions();
		blurAll();
		m_confirmClear = false;
		if (v) {
			m_dirty = false;
			m_lifted = false;
			m_panel->setPosition(m_home);
			buildWindow();
			m_panel->setVisible(true);
			m_panel->setScale(0.7f);
			m_panel->runAction(CCEaseBackOut::create(CCScaleTo::create(0.28f, 1.f)));
		} else {
			Manager::get().saveOptions();
			// the content is removed afterwards so hidden text boxes cannot take touches
			m_panel->runAction(CCSequence::create(CCEaseSineIn::create(CCScaleTo::create(0.14f, 0.75f)),
				CCHide::create(), CCCallFunc::create(this, callfunc_selector(Overlay::clearWindow)), nullptr));
		}
	}

	// may leave the screen, but a strip of it always stays so you can drag it back
	static void clampNode(CCNode* n, float w, float h) {
		auto win = CCDirector::get()->getWinSize();
		float keep = 36.f;
		auto p = n->getPosition();
		p.x = std::clamp(p.x, keep - w / 2.f, win.width + w / 2.f - keep);
		p.y = std::clamp(p.y, keep - h / 2.f, win.height + h / 2.f - keep);
		n->setPosition(p);
	}

	void savePositions() {
		auto mod = Mod::get();
		mod->setSavedValue("ball-x", (double)m_ball->getPositionX());
		mod->setSavedValue("ball-y", (double)m_ball->getPositionY());
		mod->setSavedValue("panel-x", (double)m_home.x);
		mod->setSavedValue("panel-y", (double)m_home.y);
		mod->setSavedValue("bar-x", (double)m_bar->getPositionX());
		mod->setSavedValue("bar-y", (double)m_bar->getPositionY());
	}

	// =====================================================================
	// touch
	// =====================================================================
	CCPoint toLocal(CCPoint p) {
		float s = std::max(0.1f, m_panel->getScale());
		auto c = m_panel->getPosition();
		return ccp((p.x - c.x) / s + PW / 2.f, (p.y - c.y) / s + PH / 2.f);
	}

	CCPoint toBar(CCPoint p) { return p - m_bar->getPosition(); }

	bool onBall(CCPoint p) {
		auto b = m_ball->getPosition();
		float h = BALL / 2.f + 3.f;
		return std::fabs(p.x - b.x) <= h && std::fabs(p.y - b.y) <= h;
	}

	static void squish(CCNode* n, bool down) {
		if (!n) return;
		n->stopAllActions();
		if (down) n->runAction(CCScaleTo::create(0.06f, 0.9f));
		else n->runAction(CCEaseBackOut::create(CCScaleTo::create(0.22f, 1.f)));
	}

	// the list the held button belongs to: frame, page or bar
	std::vector<Btn>* m_pressedList = nullptr;

	bool hit(std::vector<Btn>& list, CCPoint l) {
		for (size_t i = 0; i < list.size(); ++i) {
			if (list[i].tap && list[i].r.containsPoint(l)) {
				m_pressed = (int)i;
				m_pressedList = &list;
				squish(list[i].node, true);
				return true;
			}
		}
		return false;
	}

	void pickHue(CCPoint l) {
		auto& m = Manager::get();
		float h = (l.x - m_hueRect.origin.x) / std::max(1.f, m_hueRect.size.width);
		m.setMarkColor(hueColor(h), parse(m.markFrameText));
	}

	bool claim(CCTouch* t, Drag d) {
		m_uiTouch = t;
		m_drag = d;
		return true;
	}

	// may a tap on the level be turned into a click of our own?
	bool wantsLevelTap(CCPoint p) {
		auto& m = Manager::get();
		auto pl = PlayLayer::get();
		if (!pl || !m.inLevel || !m.frozen || Manager::menuOpen()) return false;
		if constexpr (requires { (bool)pl->m_hasCompletedLevel; }) {
			if (pl->m_hasCompletedLevel) return false;  // the end screen has its own buttons
		}
		auto win = CCDirector::get()->getWinSize();
		if (p.x > win.width - 55.f && p.y > win.height - 55.f) return false;  // GD's pause button
		if (m.tapBack) return true;
		// platformer, two player and practice keep GD's own buttons; their clicks are picked up too
		if (pl->m_isPlatformer) return false;
		if constexpr (requires { (bool)pl->m_levelSettings->m_twoPlayerMode; }) {
			if (pl->m_levelSettings && pl->m_levelSettings->m_twoPlayerMode) return false;
		}
		if constexpr (requires { (bool)pl->m_isPracticeMode; }) {
			if (pl->m_isPracticeMode && p.y < 70.f && std::fabs(p.x - win.width / 2.f) < 90.f) return false;
		}
		return true;
	}

	bool ccTouchBegan(CCTouch* t, CCEvent*) override {
		auto p = t->getLocation();
		auto l = toLocal(p);
		auto b = toBar(p);
		bool inPanel = m_open && l.x >= 0 && l.y >= 0 && l.x <= PW && l.y <= PH;
		bool inBar = !m_open && m_bar->isVisible() && m_barState == 1 && std::fabs(b.x) <= m_barW / 2.f && std::fabs(b.y) <= HH / 2.f;

		if (inPanel || inBar || onBall(p)) {
			if (m_drag != Drag::None) return true;  // already using another control
			m_start = m_last = p;
			m_moved = 0.f;
			m_pressed = -1;
			if (inPanel) {
				for (auto const& f : m_fields) {
					if (f.r.containsPoint(l)) {
						focusField(f);
						return claim(t, Drag::Tap);
					}
				}
				blurAll();
				if (m_hueRect.size.width > 0 && m_hueRect.containsPoint(l)) {
					pickHue(l);
					return claim(t, Drag::Hue);
				}
				if (hit(m_frameBtns, l) || hit(m_pageBtns, l)) return claim(t, Drag::Button);
				return claim(t, Drag::Panel);
			}
			blurAll();
			if (onBall(p)) return claim(t, Drag::Ball);
			if (hit(m_barBtns, b)) return claim(t, Drag::BarButton);
			return claim(t, Drag::Bar);
		}
		// tapping outside while typing only closes the keyboard
		if (m_focus) {
			blurAll();
			restorePanel();
			return true;
		}
		// paused: a tap on the level is a click (or "back")
		if (!m_clickTouch && wantsLevelTap(p)) {
			m_clickTouch = t;
			auto& m = Manager::get();
			m_clickSent = false;
			if (m.tapBack) m.stepBack();
			else m_clickSent = m.press();
			return true;
		}
		return false;  // let the game have it
	}

	void ccTouchMoved(CCTouch* t, CCEvent*) override {
		if (t != m_uiTouch) return;
		auto p = t->getLocation();
		auto d = p - m_last;
		m_last = p;
		m_moved = ccpDistance(p, m_start);
		auto win = CCDirector::get()->getWinSize();

		if (m_drag == Drag::Ball) {
			if (m_moved > 6.f) {
				float h = BALL / 2.f, keep = 14.f;
				auto np = m_ball->getPosition() + d;
				np.x = std::clamp(np.x, keep - h, win.width + h - keep);
				np.y = std::clamp(np.y, keep - h, win.height + h - keep);
				m_ball->setPosition(np);
			}
		} else if (m_drag == Drag::Hue) {
			pickHue(toLocal(p));
		} else if (m_drag == Drag::Panel || (m_drag == Drag::Button && m_moved > 10.f)) {
			releasePressed();
			m_drag = Drag::Panel;
			m_lifted = false;
			m_panel->setPosition(m_panel->getPosition() + d);
			clampNode(m_panel, PW, PH);
			m_home = m_panel->getPosition();
		} else if (m_drag == Drag::Bar || (m_drag == Drag::BarButton && m_moved > 10.f)) {
			releasePressed();
			m_drag = Drag::Bar;
			m_bar->setPosition(m_bar->getPosition() + d);
			clampNode(m_bar, m_barW, HH);
		}
	}

	void releasePressed() {
		if (m_pressedList && m_pressed >= 0 && m_pressed < (int)m_pressedList->size())
			squish((*m_pressedList)[m_pressed].node, false);
		m_pressed = -1;
		m_pressedList = nullptr;
	}

	void ccTouchEnded(CCTouch* t, CCEvent*) override {
		if (t == m_clickTouch) {
			m_clickTouch = nullptr;
			if (m_clickSent) Manager::get().release();
			return;
		}
		if (t != m_uiTouch) return;
		auto p = t->getLocation();
		auto mode = m_drag;
		std::function<void()> run;

		if ((mode == Drag::Button || mode == Drag::BarButton) && m_pressedList && m_pressed >= 0 &&
			m_pressed < (int)m_pressedList->size()) {
			auto& b = (*m_pressedList)[m_pressed];
			auto local = mode == Drag::Button ? toLocal(p) : toBar(p);
			if (b.r.containsPoint(local)) run = b.tap;  // copy: the tap may rebuild things
		}
		releasePressed();
		m_drag = Drag::None;
		m_uiTouch = nullptr;

		if (mode == Drag::Ball) {
			if (m_moved <= 6.f) {
				if (!m_ballActive) squish(m_ball, false);
				setOpen(!m_open);
			}
			savePositions();
		} else if (mode == Drag::Panel || mode == Drag::Bar) {
			savePositions();
		} else if (mode == Drag::Hue) {
			Manager::get().commitColor();
		}
		if (run) run();
		restorePanel();
		refreshWindow();
	}

	void ccTouchCancelled(CCTouch* t, CCEvent*) override {
		if (t == m_clickTouch) {
			m_clickTouch = nullptr;
			if (m_clickSent) Manager::get().release();
		} else if (t == m_uiTouch) {
			releasePressed();
			m_drag = Drag::None;
			m_uiTouch = nullptr;
		}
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
