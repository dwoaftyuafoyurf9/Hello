#pragma once
#include "Manager.hpp"
#include <functional>

using Scale9 = cocos2d::extension::CCScale9Sprite;

// Claude Code palette: the orange family and cream. Nothing else is used anywhere.
static constexpr ccColor3B C_FRAME = {217, 119, 87};  // panel
static constexpr ccColor3B C_WELL = {150, 72, 50};    // recessed areas
static constexpr ccColor3B C_BTN = {190, 98, 68};     // buttons
static constexpr ccColor3B C_ON = {248, 156, 110};    // pressed / selected / active
static constexpr ccColor3B C_TEXT = {255, 238, 226};  // text

class Overlay : public CCLayer {
protected:
	static constexpr float PW = 260.f;
	static constexpr float PH = 282.f;
	static constexpr float BALL = 40.f;

	struct Btn {
		CCRect r;                       // panel-local
		std::function<void()> tap;      // may be empty
		std::function<void()> refresh;  // updates visuals in place
	};

	CCNode* m_ball = nullptr;
	CCNode* m_panel = nullptr;
	CCNode* m_content = nullptr;
	std::vector<Btn> m_btns;
	bool m_open = false;
	bool m_dirty = false;
	bool m_confirmDel = false;
	size_t m_macroCount = 0;
	RState m_ballState = RState::Idle;

	enum class Drag { None, Ball, Panel, Button };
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
		m_panel->setVisible(false);
		this->addChild(m_panel, 1);

		this->schedule(schedule_selector(Overlay::tick), 0.1f);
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

	// =====================================================================
	// layout
	// =====================================================================
	void build() {
		if (m_content) m_content->removeFromParent();
		m_btns.clear();
		m_content = CCNode::create();
		m_panel->addChild(m_content);
		auto& m = Manager::get();
		m.refreshList();
		m_macroCount = m.macros.size();

		box({0, 0, PW, PH}, C_FRAME, 185, 0);

		// header
		if (auto logo = CCSprite::create("logo.png"_spr)) {
			logo->setScale(26.f / logo->getContentSize().width);
			logo->setPosition(ccp(24.f, PH - 22.f));
			m_content->addChild(logo, 5);
		}
		auto title = label("ClaudeReplay", ccp(44.f, PH - 22.f), 0.55f, {0.f, 0.5f});
		float tw = title->getContentSize().width * title->getScale();
		label(Manager::version(), ccp(44.f + tw + 6.f, PH - 24.f), 0.3f, {0.f, 0.5f});
		box({8, PH - 42.f, PW - 16.f, 2.f}, C_TEXT, 90, 2);
		button({PW - 34.f, PH - 36.f, 26.f, 26.f}, [] { return std::string("X"); }, nullptr, [this] { setOpen(false); }, 0.45f);

		// status
		box({10, 196, PW - 20, 36}, C_WELL, 175, 2);
		auto s1 = label("", ccp(PW / 2.f, 221.f), 0.4f, {0.5f, 0.5f}, PW - 30.f);
		auto s2 = label("", ccp(PW / 2.f, 205.f), 0.3f, {0.5f, 0.5f}, PW - 30.f);
		{
			Btn b;
			b.refresh = [s1, s2, &m]() {
				setText(s1, fmt::format("{} | {} inputs", m.stateName(), m.actions.size()), 0.4f, PW - 30.f);
				setText(s2, m.note, 0.3f, PW - 30.f);
			};
			b.refresh();
			m_btns.push_back(std::move(b));
		}

		// record / play / stop
		float bw = (PW - 20.f - 8.f) / 3.f;
		button({10, 160, bw, 30}, [&m] { return std::string(m.state == RState::Recording ? "Stop Rec" : "Record"); },
			[&m] { return m.state == RState::Recording; }, [this, &m] {
				if (m.state == RState::Recording) m.stop(); else m.startRecording();
				m_confirmDel = false;
			});
		button({10 + bw + 4.f, 160, bw, 30}, [&m] { return std::string(m.state == RState::Playing ? "Stop Play" : "Play"); },
			[&m] { return m.state == RState::Playing; }, [this, &m] {
				if (m.state == RState::Playing) m.stop(); else m.startPlaying();
				m_confirmDel = false;
			});
		button({10 + (bw + 4.f) * 2, 160, bw, 30}, [] { return std::string("Stop"); }, nullptr, [this, &m] {
			m.stop();
			m_confirmDel = false;
		});

		// speedhack
		box({10, 128, PW - 20, 28}, C_WELL, 175, 2);
		label("Speed", ccp(18.f, 142.f), 0.4f, {0.f, 0.5f});
		button({98, 130, 26, 24}, [] { return std::string("-"); }, nullptr, [&m] { m.setSpeed(m.speed - 0.1f); }, 0.5f);
		auto sv = label("1.00", ccp(147.f, 142.f), 0.4f, {0.5f, 0.5f}, 40.f);
		{
			Btn b;
			b.refresh = [sv, &m]() { setText(sv, fmt::format("{:.2f}", m.speed), 0.4f, 40.f); };
			b.refresh();
			m_btns.push_back(std::move(b));
		}
		button({172, 130, 26, 24}, [] { return std::string("+"); }, nullptr, [&m] { m.setSpeed(m.speed + 0.1f); }, 0.5f);
		button({204, 130, 40, 24}, [] { return std::string("1x"); }, nullptr, [&m] { m.setSpeed(1.f); }, 0.38f);

		// saved macros
		box({10, 40, PW - 20, 84}, C_WELL, 150, 2);
		int pages = std::max(1, ((int)m.macros.size() + 2) / 3);
		if (m.macros.empty()) {
			label("No saved macros yet", ccp(PW / 2.f, 82.f), 0.38f, {0.5f, 0.5f}, PW - 40.f);
		}
		for (int i = 0; i < 3; ++i) {
			int idx = m.page * 3 + i;
			if (idx >= (int)m.macros.size()) break;
			std::string name = m.macros[idx];
			button({14, 96.f - i * 27.f, PW - 28.f, 24}, [name] { return name; }, [&m, name] { return m.selected == name; },
				[this, &m, name] {
					m.selected = name;
					m_confirmDel = false;
				}, 0.38f);
		}

		// bottom bar
		button({10, 8, 62, 26}, [] { return std::string("Load"); }, nullptr, [this, &m] {
			if (m.selected.empty()) m.note = "Select a macro first";
			else m.load(m.selected);
			m_confirmDel = false;
		}, 0.4f);
		button({76, 8, 62, 26}, [this] { return std::string(m_confirmDel ? "Sure?" : "Delete"); },
			[this] { return m_confirmDel; }, [this, &m] {
				if (m.selected.empty()) {
					m.note = "Select a macro first";
				} else if (!m_confirmDel) {
					m_confirmDel = true;
				} else {
					m.remove(m.selected);
					m.selected.clear();
					m_confirmDel = false;
					m_dirty = true;
				}
			}, 0.36f);
		button({168, 8, 26, 26}, [] { return std::string("<"); }, nullptr, [this, &m, pages] {
			m.page = (m.page + pages - 1) % pages;
			m_confirmDel = false;
			m_dirty = true;
		}, 0.45f);
		label(fmt::format("{}/{}", m.page + 1, pages), ccp(211.f, 21.f), 0.34f);
		button({224, 8, 26, 26}, [] { return std::string(">"); }, nullptr, [this, &m, pages] {
			m.page = (m.page + 1) % pages;
			m_confirmDel = false;
			m_dirty = true;
		}, 0.45f);
	}

	// =====================================================================
	// updates / open / close
	// =====================================================================
	void tick(float) {
		auto& m = Manager::get();

		// the icon breathes while recording or playing (no colour change)
		if (m_ballState != m.state) {
			m_ballState = m.state;
			m_ball->stopAllActions();
			m_ball->setScale(1.f);
			if (m.state != RState::Idle) {
				m_ball->runAction(CCRepeatForever::create(CCSequence::create(
					CCEaseSineInOut::create(CCScaleTo::create(0.45f, 1.15f)),
					CCEaseSineInOut::create(CCScaleTo::create(0.45f, 1.f)), nullptr)));
			}
		}

		m.applyAudio();

		if (!m_open) return;
		if (m.macros.size() != m_macroCount) m_dirty = true;  // e.g. a recording was just saved
		if (m_dirty && m_drag == Drag::None) {
			m_dirty = false;
			build();
		}
		for (auto& b : m_btns) if (b.refresh) b.refresh();
	}

	void setOpen(bool v) {
		if (m_open == v) return;
		m_open = v;
		m_panel->stopAllActions();
		if (v) {
			m_confirmDel = false;
			m_dirty = false;
			build();
			m_panel->setVisible(true);
			m_panel->setScale(0.82f);
			m_panel->runAction(CCEaseBackOut::create(CCScaleTo::create(0.24f, 1.f)));
		} else {
			m_panel->runAction(CCSequence::create(CCEaseSineIn::create(CCScaleTo::create(0.14f, 0.86f)),
				CCHide::create(), nullptr));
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
		mod->setSavedValue("panel-x", (double)m_panel->getPositionX());
		mod->setSavedValue("panel-y", (double)m_panel->getPositionY());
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
		auto p = t->getLocation();
		m_start = m_last = p;
		m_moved = 0.f;
		m_pressed = -1;

		if (m_open) {
			auto l = toLocal(p);
			if (l.x >= 0 && l.y >= 0 && l.x <= PW && l.y <= PH) {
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
			m_drag = Drag::Ball;
			return true;
		}
		return false;  // let the game have it
	}

	void ccTouchMoved(CCTouch* t, CCEvent*) override {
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
			m_panel->setPosition(m_panel->getPosition() + d);
			clampPanel();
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
				if (Manager::get().state == RState::Idle) {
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
			if (m_dirty) {
				m_dirty = false;
				build();
			} else {
				for (auto& b : m_btns) if (b.refresh) b.refresh();
			}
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
