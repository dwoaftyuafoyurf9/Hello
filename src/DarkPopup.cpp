#include "DarkPopup.hpp"

#include "State.hpp"

#include <Geode/ui/Notification.hpp>
#include <algorithm>
#include <cmath>

using namespace geode::prelude;

RoundRect* RoundRect::create(float w, float h, ccColor3B fill, ccColor3B outline, float radius, float ow) {
    auto ret = new RoundRect();
    if (ret->init()) {
        ret->autorelease();
        ret->m_w = w;
        ret->m_h = h;
        ret->m_r = std::min({radius, w / 2.f, h / 2.f});
        ret->m_ow = ow;
        ret->m_fill = fill;
        ret->m_outline = outline;
        ret->setContentSize({w, h});
        ret->setAnchorPoint({0.5f, 0.5f});
        ret->ignoreAnchorPointForPosition(false);
        ret->redraw();
        return ret;
    }
    delete ret;
    return nullptr;
}

void RoundRect::redraw() {
    this->clear();
    constexpr int seg = 8;
    std::vector<CCPoint> pts;
    pts.reserve(4 * (seg + 1));
    // corner centres in CCW order starting bottom-right; each sweeps 90 degrees
    CCPoint centres[4] = {{m_w - m_r, m_r}, {m_w - m_r, m_h - m_r}, {m_r, m_h - m_r}, {m_r, m_r}};
    for (int corner = 0; corner < 4; ++corner) {
        float start = -90.f + corner * 90.f;
        for (int i = 0; i <= seg; ++i) {
            float a = (start + 90.f * i / seg) * 3.14159265f / 180.f;
            pts.push_back({centres[corner].x + m_r * std::cos(a), centres[corner].y + m_r * std::sin(a)});
        }
    }
    ccColor4F fill = {m_fill.r / 255.f, m_fill.g / 255.f, m_fill.b / 255.f, 1.f};
    ccColor4F line = {m_outline.r / 255.f, m_outline.g / 255.f, m_outline.b / 255.f, 1.f};
    this->drawPolygon(pts.data(), static_cast<unsigned int>(pts.size()), fill, m_ow, line);
}

namespace {

// ---- palette (black / dark) ---------------------------------------------------------------
constexpr ccColor3B kPanel   = {10, 10, 13};
constexpr ccColor3B kInset   = {20, 20, 26};
constexpr ccColor3B kRow     = {28, 28, 36};
constexpr ccColor3B kButton  = {42, 42, 54};
constexpr ccColor3B kAccent  = {124, 92, 255};
constexpr ccColor3B kRec     = {200, 48, 64};
constexpr ccColor3B kPlay    = {38, 168, 92};
constexpr ccColor3B kOff     = {96, 96, 108};
constexpr ccColor3B kWhite   = {255, 255, 255};
constexpr ccColor3B kLine    = {58, 58, 72};      // thin outlines on inner widgets
constexpr ccColor3B kHeader  = {18, 18, 25};
constexpr ccColor3B kTabOn   = {30, 74, 52};     // same green selection as the reference

// Rounded dark widget. Very thin boxes (separators) become flat pills without an outline.
RoundRect* box(float w, float h, ccColor3B fill, ccColor3B outline = kLine, float radius = 8.f, float ow = 1.f) {
    if (h <= 3.f) return RoundRect::create(w, h, fill, fill, h / 2.f, 0.f);
    return RoundRect::create(w, h, fill, outline, radius, ow);
}

CCLabelBMFont* text(char const* str, float scale, ccColor3B color = {255, 255, 255}, char const* font = "bigFont.fnt") {
    auto l = CCLabelBMFont::create(str, font);
    l->setScale(scale);
    l->setColor(color);
    return l;
}

// A flat dark button. Returns the item; `bgOut` receives the background so callers can recolor it.
CCMenuItemSpriteExtra* flatButton(char const* label, float w, float h, ccColor3B color,
                                  std::function<void()> cb, RoundRect** bgOut = nullptr) {
    auto bg = box(w, h, color, {96, 96, 118}, 9.f, 1.f);
    auto l = CCLabelBMFont::create(label, "bigFont.fnt");
    l->limitLabelWidth(w - 12.f, 0.55f, 0.1f);
    l->setPosition({w / 2.f, h / 2.f + 1.f});
    bg->addChild(l);
    if (bgOut) *bgOut = bg;
    return CCMenuItemExt::createSpriteExtra(bg, [cb = std::move(cb)](CCMenuItemSpriteExtra*) { cb(); });
}

CCNode* rowBg(CCNode* parent, float y, float h = 32.f) {
    auto bg = box(320.f, h, kRow);
    bg->setAnchorPoint({0.f, 0.f});
    bg->setPosition({0.f, y});
    parent->addChild(bg);
    return bg;
}

CCMenuItemToggler* checkbox(bool initial, std::function<void(bool)> cb) {
    auto on = CCSprite::createWithSpriteFrameName("GJ_checkOn_001.png");
    auto off = CCSprite::createWithSpriteFrameName("GJ_checkOff_001.png");
    on->setScale(0.75f);
    off->setScale(0.75f);
    auto t = CCMenuItemExt::createToggler(on, off, [cb = std::move(cb)](CCMenuItemToggler* self) {
        // GD flips the visual state AFTER the callback, so isToggled() is the OLD value here
        cb(!self->isToggled());
    });
    t->toggle(initial);
    return t;
}

void toast(std::string const& msg, NotificationIcon icon) {
    Notification::create(msg, icon, 2.f)->show();
}

} // namespace

DarkPopup* DarkPopup::create() {
    auto ret = new DarkPopup();
    if (ret->init()) {
        ret->autorelease();
        return ret;
    }
    delete ret;
    return nullptr;
}

bool DarkPopup::init() {
    if (!Popup::init(W, H)) return false;

    // replace GD's brown frame with our own black panel
    if (m_bgSprite) m_bgSprite->setVisible(false);

    m_root = CCNode::create();
    m_root->setContentSize({W, H});
    m_root->setAnchorPoint({0.5f, 0.5f});
    m_root->ignoreAnchorPointForPosition(false);
    m_mainLayer->addChildAtPosition(m_root, Anchor::Center);

    // window: white outline, round corners
    auto window = box(W, H, kPanel, kWhite, 18.f, 2.f);
    window->setAnchorPoint({0.f, 0.f});
    m_root->addChild(window);

    // inner accent hairline for depth
    auto inner = box(W - 10.f, H - 10.f, kPanel, {44, 36, 92}, 14.f, 1.f);
    inner->setAnchorPoint({0.f, 0.f});
    inner->setPosition({5.f, 5.f});
    m_root->addChild(inner);

    // header band
    auto band = box(W - 24.f, 28.f, kHeader, {52, 52, 68}, 10.f, 1.f);
    band->setAnchorPoint({0.f, 0.f});
    band->setPosition({12.f, H - 40.f});
    m_root->addChild(band);

    // title
    auto title = text("Teto's Replay", 0.6f, kAccent, "goldFont.fnt");
    title->setAnchorPoint({0.f, 0.5f});
    title->setPosition({24.f, H - 25.f});
    m_root->addChild(title);
    auto ver = text("v1.0.0", 0.35f, kOff);
    ver->setAnchorPoint({0.f, 0.5f});
    ver->setPosition({title->getPositionX() + title->getScaledContentWidth() + 8.f, H - 26.f});
    m_root->addChild(ver);

    // live mode indicator in the header (grey = off, red = recording, green = playing)
    m_dot = box(12.f, 12.f, kOff, kWhite, 6.f, 1.f);
    m_dot->setPosition({W - 30.f, H - 26.f});
    m_root->addChild(m_dot);

    // sidebar
    auto side = box(92.f, CH, kInset, kLine, 12.f, 1.f);
    side->setAnchorPoint({0.f, 0.f});
    side->setPosition({10.f, 10.f});
    m_root->addChild(side);

    auto sideMenu = CCMenu::create();
    sideMenu->setPosition({0.f, 0.f});
    m_root->addChild(sideMenu);

    char const* names[3] = {"Main", "Macros", "Settings"};
    for (size_t i = 0; i < 3; ++i) {
        RoundRect* bg = nullptr;
        auto btn = flatButton(names[i], 80.f, 30.f, kButton, [this, i] { selectTab(i); }, &bg);
        btn->setPosition({56.f, CH - 22.f - i * 36.f + 10.f});
        sideMenu->addChild(btn);
        m_tabBg.push_back(bg);
    }

    // tabs
    float cx = 112.f, cy = 10.f;
    m_tabs = {buildMainTab(), buildMacrosTab(), buildSettingsTab()};
    for (auto* t : m_tabs) {
        t->setPosition({cx, cy});
        m_root->addChild(t);
    }

    selectTab(0);
    refresh();
    return true;
}

CCNode* DarkPopup::buildMainTab() {
    auto& s = dr::State::get();
    auto tab = CCNode::create();
    tab->setContentSize({CW, CH});

    // "Macro Controls" box
    auto head = text("Macro Controls", 0.4f, kAccent, "goldFont.fnt");
    head->setAnchorPoint({0.f, 0.5f});
    head->setPosition({2.f, CH - 6.f});
    tab->addChild(head);

    auto statusBg = box(CW, 28.f, kInset);
    statusBg->setAnchorPoint({0.f, 0.f});
    statusBg->setPosition({0.f, CH - 40.f});
    tab->addChild(statusBg);
    m_status = text("", 0.4f, {200, 200, 210});
    m_status->setPosition({CW / 2.f, CH - 26.f});
    tab->addChild(m_status);

    auto menu = CCMenu::create();
    menu->setPosition({0.f, 0.f});
    tab->addChild(menu);

    // Disable / Record / Play
    char const* labels[3] = {"Disable", "Record", "Play"};
    dr::Mode modes[3] = {dr::Mode::Disabled, dr::Mode::Record, dr::Mode::Play};
    for (int i = 0; i < 3; ++i) {
        auto btn = flatButton(labels[i], 100.f, 34.f, kButton, [this, m = modes[i]] {
            auto& st = dr::State::get();
            if (m == dr::Mode::Play && st.macro.empty()) {
                toast("Load a macro first (Macros tab)", NotificationIcon::Error);
                return;
            }
            st.setMode(m);
            if (m != dr::Mode::Disabled) {
                toast("Armed - restart the level to begin", NotificationIcon::Info);
            }
            refresh();
        }, &m_modeBg[i]);
        btn->setPosition({50.f + i * 110.f, CH - 74.f});
        menu->addChild(btn);
    }

    // option rows
    float y = CH - 74.f - 17.f - 8.f - 32.f;   // top row's bottom edge

    // Noclip
    rowBg(tab, y);
    auto l1 = text("Noclip", 0.5f);
    l1->setAnchorPoint({0.f, 0.5f});
    l1->setPosition({12.f, y + 16.f});
    tab->addChild(l1);
    auto c1 = checkbox(s.noclip, [](bool v) { auto& st = dr::State::get(); st.noclip = v; st.saveSettings(); });
    c1->setPosition({CW - 24.f, y + 16.f});
    menu->addChild(c1);

    // Speedhack
    y -= 36.f;
    rowBg(tab, y);
    auto l2 = text("Speedhack", 0.5f);
    l2->setAnchorPoint({0.f, 0.5f});
    l2->setPosition({12.f, y + 16.f});
    tab->addChild(l2);

    auto valBg = box(64.f, 22.f, kInset);
    valBg->setPosition({CW - 100.f, y + 16.f});
    tab->addChild(valBg);
    m_speedLabel = text("1.00", 0.45f);
    m_speedLabel->setPosition({CW - 100.f, y + 17.f});
    tab->addChild(m_speedLabel);

    auto stepSpeed = [this](double delta) {
        auto& st = dr::State::get();
        st.speed = std::clamp(std::round((st.speed + delta) * 100.0) / 100.0, 0.1, 10.0);
        st.saveSettings();
        refresh();
    };
    auto left = CCSprite::createWithSpriteFrameName("edit_leftBtn_001.png");
    left->setScale(0.7f);
    auto lb = CCMenuItemExt::createSpriteExtra(left, [stepSpeed](CCMenuItemSpriteExtra*) { stepSpeed(-0.1); });
    lb->setPosition({CW - 146.f, y + 16.f});
    menu->addChild(lb);
    auto right = CCSprite::createWithSpriteFrameName("edit_rightBtn_001.png");
    right->setScale(0.7f);
    auto rb = CCMenuItemExt::createSpriteExtra(right, [stepSpeed](CCMenuItemSpriteExtra*) { stepSpeed(0.1); });
    rb->setPosition({CW - 54.f, y + 16.f});
    menu->addChild(rb);

    // Safe mode
    y -= 36.f;
    rowBg(tab, y);
    auto l3 = text("Safe Mode", 0.5f);
    l3->setAnchorPoint({0.f, 0.5f});
    l3->setPosition({12.f, y + 16.f});
    tab->addChild(l3);
    auto c3 = checkbox(s.safeMode, [](bool v) { auto& st = dr::State::get(); st.safeMode = v; st.saveSettings(); });
    c3->setPosition({CW - 24.f, y + 16.f});
    menu->addChild(c3);

    // HUD
    y -= 36.f;
    rowBg(tab, y);
    auto l4 = text("Show HUD", 0.5f);
    l4->setAnchorPoint({0.f, 0.5f});
    l4->setPosition({12.f, y + 16.f});
    tab->addChild(l4);
    auto c4 = checkbox(s.showHud, [](bool v) { auto& st = dr::State::get(); st.showHud = v; st.saveSettings(); });
    c4->setPosition({CW - 24.f, y + 16.f});
    menu->addChild(c4);

    return tab;
}

CCNode* DarkPopup::buildMacrosTab() {
    auto tab = CCNode::create();
    tab->setContentSize({CW, CH});

    auto head = text("Saved Macros", 0.4f, kAccent, "goldFont.fnt");
    head->setAnchorPoint({0.f, 0.5f});
    head->setPosition({2.f, CH - 6.f});
    tab->addChild(head);

    auto menu = CCMenu::create();
    menu->setPosition({0.f, 0.f});
    tab->addChild(menu);

    auto save = flatButton("Save Current", 130.f, 28.f, kButton, [this] {
        std::string out;
        if (dr::State::get().saveMacro(out)) {
            toast("Macro saved", NotificationIcon::Success);
            rebuildList();
        } else {
            toast(out, NotificationIcon::Error);
        }
    });
    save->setPosition({CW - 66.f, CH - 6.f});
    menu->addChild(save);

    auto listBg = box(CW, CH - 36.f, kInset);
    listBg->setAnchorPoint({0.f, 0.f});
    tab->addChild(listBg);

    m_list = ScrollLayer::create({CW - 8.f, CH - 44.f});
    m_list->setPosition({4.f, 4.f});
    m_list->m_contentLayer->setLayout(ScrollLayer::createDefaultListLayout());
    tab->addChild(m_list);

    rebuildList();
    return tab;
}

void DarkPopup::rebuildList() {
    if (!m_list) return;
    m_list->m_contentLayer->removeAllChildren();

    auto files = dr::State::listMacros();
    if (files.empty()) {
        auto none = text("No macros yet. Record one!", 0.4f, kOff);
        auto holder = CCNode::create();
        holder->setContentSize({CW - 8.f, 30.f});
        none->setPosition({(CW - 8.f) / 2.f, 15.f});
        holder->addChild(none);
        m_list->m_contentLayer->addChild(holder);
    }

    Ref<DarkPopup> self(this);
    for (auto const& fileName : files) {
        std::string shown = fileName.size() > 4 ? fileName.substr(0, fileName.size() - 4) : fileName;
        auto row = CCNode::create();
        row->setContentSize({CW - 8.f, 30.f});
        auto bg = box(CW - 8.f, 28.f, kRow);
        bg->setAnchorPoint({0.f, 0.f});
        bg->setPosition({0.f, 1.f});
        row->addChild(bg);

        auto name = text(shown.c_str(), 0.4f);
        name->limitLabelWidth(150.f, 0.4f, 0.1f);
        name->setAnchorPoint({0.f, 0.5f});
        name->setPosition({8.f, 15.f});
        row->addChild(name);

        auto menu = CCMenu::create();
        menu->setPosition({0.f, 0.f});
        row->addChild(menu);

        auto load = flatButton("Load", 52.f, 22.f, kPlay, [self, fileName, shown] {
            std::string err;
            if (dr::State::get().loadMacro(fileName, err)) {
                toast("Loaded " + shown, NotificationIcon::Success);
                self->refresh();
            } else {
                toast(err, NotificationIcon::Error);
            }
        });
        load->setPosition({CW - 8.f - 70.f, 15.f});
        menu->addChild(load);

        auto del = flatButton("Del", 40.f, 22.f, kRec, [self, fileName, shown] {
            createQuickPopup("Delete macro", "Delete <cy>" + shown + "</c>?",
                             "Cancel", "Delete", [self, fileName](auto*, bool yes) {
                                 if (!yes) return;
                                 dr::State::deleteMacro(fileName);
                                 self->rebuildList();
                             });
        });
        del->setPosition({CW - 8.f - 22.f, 15.f});
        menu->addChild(del);

        m_list->m_contentLayer->addChild(row);
    }
    m_list->m_contentLayer->updateLayout();
    m_list->scrollToTop();
}

CCNode* DarkPopup::buildSettingsTab() {
    auto& s = dr::State::get();
    auto tab = CCNode::create();
    tab->setContentSize({CW, CH});

    auto head = text("Playback Settings", 0.4f, kAccent, "goldFont.fnt");
    head->setAnchorPoint({0.f, 0.5f});
    head->setPosition({2.f, CH - 6.f});
    tab->addChild(head);

    auto menu = CCMenu::create();
    menu->setPosition({0.f, 0.f});
    tab->addChild(menu);

    float y = CH - 44.f;
    rowBg(tab, y);
    auto l1 = text("Correct drift on press", 0.45f);
    l1->setAnchorPoint({0.f, 0.5f});
    l1->setPosition({12.f, y + 16.f});
    tab->addChild(l1);
    auto c1 = checkbox(s.correctDrift, [](bool v) { auto& st = dr::State::get(); st.correctDrift = v; st.saveSettings(); });
    c1->setPosition({CW - 24.f, y + 16.f});
    menu->addChild(c1);

    y -= 36.f;
    rowBg(tab, y);
    auto l2 = text("Block input while playing", 0.45f);
    l2->setAnchorPoint({0.f, 0.5f});
    l2->setPosition({12.f, y + 16.f});
    tab->addChild(l2);
    auto c2 = checkbox(s.blockInput, [](bool v) { auto& st = dr::State::get(); st.blockInput = v; st.saveSettings(); });
    c2->setPosition({CW - 24.f, y + 16.f});
    menu->addChild(c2);

    auto info = text(
        "Frames are PHYSICS STEPS, not seconds,\n"
        "so Speedhack cannot shift a macro.\n"
        "The full frame count is stored in the\n"
        "file and positions are checked every\n"
        "120 steps; DESYNC shows on the HUD.",
        0.34f, kOff);
    info->setAnchorPoint({0.f, 1.f});
    info->setPosition({4.f, y - 14.f});
    tab->addChild(info);

    return tab;
}

void DarkPopup::selectTab(size_t idx) {
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        m_tabs[i]->setVisible(i == idx);
        m_tabBg[i]->setColor(i == idx ? kTabOn : kButton);
        m_tabBg[i]->setOutline(i == idx ? kWhite : ccColor3B{96, 96, 118});
    }
    // hidden tabs must not eat touches: toggle their menus
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        for (auto* child : CCArrayExt<CCNode*>(m_tabs[i]->getChildren())) {
            if (auto* menu = typeinfo_cast<CCMenu*>(child)) menu->setEnabled(i == idx);
        }
    }
}

void DarkPopup::refresh() {
    auto& s = dr::State::get();
    if (m_status) m_status->setString(s.statusLine().c_str());
    if (m_status) m_status->limitLabelWidth(CW - 16.f, 0.4f, 0.1f);

    dr::Mode modes[3] = {dr::Mode::Disabled, dr::Mode::Record, dr::Mode::Play};
    ccColor3B active[3] = {kOff, kRec, kPlay};
    for (int i = 0; i < 3; ++i) {
        if (!m_modeBg[i]) continue;
        bool on = s.mode == modes[i];
        m_modeBg[i]->setColor(on ? active[i] : kButton);
        m_modeBg[i]->setOutline(on ? kWhite : ccColor3B{96, 96, 118});
    }
    if (m_dot) m_dot->setColor(s.mode == dr::Mode::Record ? kRec : s.mode == dr::Mode::Play ? kPlay : kOff);
    if (m_speedLabel) m_speedLabel->setString(fmt::format("{:.2f}", s.speed).c_str());
}
