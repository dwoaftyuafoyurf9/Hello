#pragma once
#include "Manager.hpp"
#include <functional>

// Claude Code brand orange
static constexpr ccColor4F CLAUDE_ORANGE = {0.851f, 0.467f, 0.341f, 1.f};

static ccColor4F withAlpha(ccColor4F c, float a) { return {c.r, c.g, c.b, a}; }

static std::vector<CCPoint> roundRectPts(float w, float h, float r, int seg = 5) {
	std::vector<CCPoint> p;
	auto arc = [&](float cx, float cy, float a0) {
		for (int i = 0; i <= seg; ++i) {
			float a = a0 + (float)i / seg * 1.5707963f;
			p.push_back(ccp(cx + std::cos(a) * r, cy + std::sin(a) * r));
		}
	};
	arc(w - r, h - r, 0.f);
	arc(r, h - r, 1.5707963f);
	arc(r, r, 3.1415926f);
	arc(w - r, r, 4.7123889f);
	return p;
}

static CCDrawNode* makeRoundRect(float w, float h, float r, ccColor4F fill, ccColor4F border, float bw = 1.f) {
	auto n = CCDrawNode::create();
	auto pts = roundRectPts(w, h, r);
	n->drawPolygon(pts.data(), (unsigned)pts.size(), fill, bw, border);
	return n;
}

class Overlay : public CCLayer {
protected:
	static constexpr float PW = 250.f;  // panel width
	static constexpr float PH = 352.f;  // panel height
	static constexpr float BALL_R = 21.f;

	struct Btn {
		CCRect rect;  // panel-local
		std::function<void()> fn;
	};

	CCNode* m_ball = nullptr;
	CCNode* m_panel = nullptr;
	CCNode* m_content = nullptr;
	std::vector<Btn> m_btns;
	bool m_open = false;

	enum class Drag { None, Ball, Panel, Button };
	Drag m_drag = Drag::None;
	CCPoint m_start;
	CCPoint m_last;
	float m_moved = 0.f;
	int m_pressed = -1;

	bool init() override {
		if (!CCLayer::init()) return false;
		this->setTouchEnabled(true);
		this->setZOrder(100000);

		auto win = CCDirector::get()->getWinSize();

		// ---- floating ball ----
		m_ball = CCNode::create();
		auto glow = CCDrawNode::create();
		glow->drawDot(ccp(0, 0), BALL_R + 4.f, withAlpha(CLAUDE_ORANGE, 0.18f));
		glow->drawDot(ccp(0, 0), BALL_R, withAlpha(CLAUDE_ORANGE, 0.55f));
		m_ball->addChild(glow);
		// little "spark" in the middle, like the Claude asterisk
		auto star = CCDrawNode::create();
		for (int i = 0; i < 4; ++i) {
			float a = i * 0.7853982f;
			CCPoint d = ccp(std::cos(a) * 11.f, std::sin(a) * 11.f);
			star->drawSegment(ccp(-d.x, -d.y), d, 1.8f, ccc4f(1.f, 1.f, 1.f, 0.9f));
		}
		m_ball->addChild(star);
		m_ball->setPosition(ccp(win.width - 40.f, win.height * 0.55f));
		this->addChild(m_ball, 2);

		// ---- panel ----
		m_panel = CCNode::create();
		m_panel->setContentSize({PW, PH});
		m_panel->setAnchorPoint({0.f, 0.f});
		m_panel->setPosition(ccp(win.width / 2.f - PW / 2.f, win.height / 2.f - PH / 2.f));
		m_panel->addChild(makeRoundRect(PW, PH, 12.f, withAlpha(CLAUDE_ORANGE, 0.38f), withAlpha(CLAUDE_ORANGE, 0.9f), 1.5f), 0);
		m_content = CCNode::create();
		m_panel->addChild(m_content, 1);
		m_panel->setVisible(false);
		this->addChild(m_panel, 1);

		this->schedule(schedule_selector(Overlay::refreshTick), 0.2f);
		return true;
	}

	void registerWithTouchDispatcher() override {
		CCTouchDispatcher::get()->addTargetedDelegate(this, -600, true);
	}

	// ---------- UI building ----------
	void label(std::string const& text, CCPoint pos, float scale, ccColor3B col = {255, 255, 255},
		CCPoint anchor = {0.5f, 0.5f}) {
		auto l = CCLabelBMFont::create(text.c_str(), "bigFont.fnt");
		l->setScale(scale);
		l->setPosition(pos);
		l->setAnchorPoint(anchor);
		l->setColor(col);
		m_content->addChild(l, 3);
	}

	void button(CCRect r, std::string const& text, std::function<void()> fn, bool active = false, float scale = 0.4f) {
		auto fill = active ? withAlpha(CLAUDE_ORANGE, 0.95f) : ccc4f(0.f, 0.f, 0.f, 0.28f);
		auto bg = makeRoundRect(r.size.width, r.size.height, 5.f, fill, withAlpha(CLAUDE_ORANGE, 0.8f));
		bg->setPosition(r.origin);
		m_content->addChild(bg, 2);
		label(text, ccp(r.origin.x + r.size.width / 2.f, r.origin.y + r.size.height / 2.f), scale);
		m_btns.push_back({r, std::move(fn)});
	}

	void rebuild() {
		auto& m = Manager::get();
		m_content->removeAllChildren();
		m_btns.clear();

		// title bar
		label("ClaudeReplay", ccp(PW / 2.f, PH - 17.f), 0.5f);
		button({PW - 28.f, PH - 28.f, 20.f, 20.f}, "x", [this] { setOpen(false); }, false, 0.4f);

		// status
		ccColor3B sc = m.state == RState::Recording ? ccColor3B{255, 90, 90}
			: m.state == RState::Playing ? ccColor3B{120, 255, 140} : ccColor3B{255, 255, 255};
		label(fmt::format("{}  |  {} actions", m.stateName(), m.actions.size()), ccp(PW / 2.f, PH - 42.f), 0.36f, sc);
		label(fmt::format("Frame {}", m.frame), ccp(PW / 2.f, PH - 56.f), 0.3f, {255, 235, 225});

		// transport
		float y = PH - 90.f;
		float bw = 70.f;
		button({10.f, y, bw, 26.f}, "Record", [&m, this] {
			if (m.state == RState::Recording) m.stop(); else m.startRecording();
			rebuild();
		}, m.state == RState::Recording);
		button({10.f + bw + 5.f, y, bw, 26.f}, "Play", [&m, this] {
			if (m.state == RState::Playing) m.stop(); else m.startPlaying();
			rebuild();
		}, m.state == RState::Playing);
		button({10.f + (bw + 5.f) * 2, y, bw, 26.f}, "Stop", [&m, this] { m.stop(); rebuild(); });

		// speedhack
		label("Speedhack", ccp(12.f, PH - 106.f), 0.36f, {255, 255, 255}, {0.f, 0.5f});
		y = PH - 140.f;
		button({10.f, y, 26.f, 26.f}, "-", [&m, this] { m.setSpeed(m.speed - 0.1f); rebuild(); }, false, 0.5f);
		label(fmt::format("{:.2f}x", m.speed), ccp(PW / 2.f, y + 13.f), 0.5f);
		button({PW - 36.f, y, 26.f, 26.f}, "+", [&m, this] { m.setSpeed(m.speed + 0.1f); rebuild(); }, false, 0.5f);
		y -= 30.f;
		float presets[] = {0.25f, 0.5f, 1.f, 2.f};
		for (int i = 0; i < 4; ++i) {
			float v = presets[i];
			button({10.f + i * 58.f, y, 54.f, 22.f}, fmt::format("{:g}x", v),
				[&m, this, v] { m.setSpeed(v); rebuild(); }, std::abs(m.speed - v) < 0.001f, 0.34f);
		}

		// toggles
		y -= 34.f;
		button({10.f, y, PW - 20.f, 24.f}, fmt::format("Frame Fix: {}", m.frameFix ? "ON" : "OFF"),
			[&m, this] { m.frameFix = !m.frameFix; m.persist(); rebuild(); }, m.frameFix, 0.36f);
		y -= 28.f;
		button({10.f, y, PW / 2.f - 13.f, 24.f}, fmt::format("Pitch: {}", m.syncPitch ? "ON" : "OFF"),
			[&m, this] { m.syncPitch = !m.syncPitch; m.persist(); m.applySpeed(); rebuild(); }, m.syncPitch, 0.34f);
		button({PW / 2.f + 3.f, y, PW / 2.f - 13.f, 24.f}, fmt::format("Protect: {}", m.protect ? "ON" : "OFF"),
			[&m, this] { m.protect = !m.protect; m.persist(); rebuild(); }, m.protect, 0.32f);

		// macros
		y -= 28.f;
		label("Macros", ccp(12.f, y + 12.f), 0.36f, {255, 255, 255}, {0.f, 0.5f});
		y -= 22.f;
		button({10.f, y, 24.f, 24.f}, "<", [&m, this] {
			if (!m.macros.empty()) m.macroIndex = (m.macroIndex + (int)m.macros.size() - 1) % (int)m.macros.size();
			rebuild();
		});
		button({PW - 34.f, y, 24.f, 24.f}, ">", [&m, this] {
			if (!m.macros.empty()) m.macroIndex = (m.macroIndex + 1) % (int)m.macros.size();
			rebuild();
		});
		std::string cur = m.macros.empty() ? "(no macros)" : m.macros[m.macroIndex];
		if (cur.size() > 20) cur = cur.substr(0, 19) + "~";
		label(cur, ccp(PW / 2.f, y + 12.f), 0.34f);

		y -= 30.f;
		float w3 = (PW - 30.f) / 3.f;
		button({10.f, y, w3, 24.f}, "Save", [&m, this] { m.save(m.defaultName()); m.refreshList(); rebuild(); }, false, 0.36f);
		button({15.f + w3, y, w3, 24.f}, "Load", [&m, this] {
			if (!m.macros.empty()) m.load(m.macros[m.macroIndex]);
			rebuild();
		}, false, 0.36f);
		button({20.f + w3 * 2, y, w3, 24.f}, "Delete", [&m, this] {
			if (!m.macros.empty()) m.remove(m.macros[m.macroIndex]);
			m.refreshList();
			rebuild();
		}, false, 0.32f);

		// note
		std::string note = m.note;
		if (note.size() > 34) note = note.substr(0, 33) + "~";
		label(note, ccp(PW / 2.f, 12.f), 0.3f, {255, 240, 230});
	}

	void refreshTick(float) {
		if (m_open) rebuild();
	}

	void setOpen(bool v) {
		m_open = v;
		m_panel->setVisible(v);
		if (v) {
			Manager::get().refreshList();
			rebuild();
		}
	}

	// ---------- touch handling ----------
	static bool inRect(CCRect r, CCPoint p) { return r.containsPoint(p); }

	bool ccTouchBegan(CCTouch* t, CCEvent*) override {
		auto p = t->getLocation();
		m_start = m_last = p;
		m_moved = 0.f;
		m_pressed = -1;

		if (m_open) {
			CCRect pr(m_panel->getPositionX(), m_panel->getPositionY(), PW, PH);
			if (pr.containsPoint(p)) {
				CCPoint local = p - m_panel->getPosition();
				for (size_t i = 0; i < m_btns.size(); ++i) {
					if (m_btns[i].rect.containsPoint(local)) {
						m_pressed = (int)i;
						m_drag = Drag::Button;
						return true;
					}
				}
				m_drag = Drag::Panel;  // anywhere else drags the panel
				return true;
			}
		}
		if (ccpDistance(p, m_ball->getPosition()) <= BALL_R + 4.f) {
			m_drag = Drag::Ball;
			return true;
		}
		return false;  // let the game receive it
	}

	void ccTouchMoved(CCTouch* t, CCEvent*) override {
		auto p = t->getLocation();
		auto d = p - m_last;
		m_last = p;
		m_moved = ccpDistance(p, m_start);
		auto win = CCDirector::get()->getWinSize();

		if (m_drag == Drag::Ball && m_moved > 6.f) {
			auto np = m_ball->getPosition() + d;
			np.x = std::clamp(np.x, BALL_R, win.width - BALL_R);
			np.y = std::clamp(np.y, BALL_R, win.height - BALL_R);
			m_ball->setPosition(np);
		} else if (m_drag == Drag::Panel || (m_drag == Drag::Button && m_moved > 10.f)) {
			if (m_drag == Drag::Button) m_pressed = -1;  // cancelled click, turn into drag
			auto np = m_panel->getPosition() + d;
			np.x = std::clamp(np.x, 0.f, win.width - PW);
			np.y = std::clamp(np.y, 0.f, win.height - PH);
			m_panel->setPosition(np);
			if (m_drag == Drag::Button) m_drag = Drag::Panel;
		}
	}

	void ccTouchEnded(CCTouch* t, CCEvent*) override {
		auto p = t->getLocation();
		if (m_drag == Drag::Ball && m_moved <= 6.f) {
			setOpen(!m_open);
		} else if (m_drag == Drag::Button && m_pressed >= 0 && m_pressed < (int)m_btns.size()) {
			CCPoint local = p - m_panel->getPosition();
			if (m_btns[m_pressed].rect.containsPoint(local)) {
				auto fn = m_btns[m_pressed].fn;  // copy: rebuild() clears m_btns
				fn();
			}
		}
		m_drag = Drag::None;
		m_pressed = -1;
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
