#include "DarkPopup.hpp"

#include "State.hpp"

#include <Geode/ui/Notification.hpp>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>

using namespace geode::prelude;

// ------------------------------------------------------------------------------------------
// RoundRect
// ------------------------------------------------------------------------------------------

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
    ccColor4F line = {m_outline.r / 255.f, m_outline.g / 255.f, m_outline.b / 255.f, m_ow > 0.f ? 1.f : 0.f};
    this->drawPolygon(pts.data(), static_cast<unsigned int>(pts.size()), fill, m_ow, line);
}

namespace {

// ---- palette (black / dark) ---------------------------------------------------------------
constexpr ccColor3B kPanel  = {10, 10, 13};
constexpr ccColor3B kInset  = {20, 20, 26};
constexpr ccColor3B kRow    = {28, 28, 36};
constexpr ccColor3B kButton = {42, 42, 54};
constexpr ccColor3B kAccent = {124, 92, 255};
constexpr ccColor3B kRec    = {200, 48, 64};
constexpr ccColor3B kPlay   = {38, 168, 92};
constexpr ccColor3B kOff    = {96, 96, 108};
constexpr ccColor3B kWhite  = {255, 255, 255};
constexpr ccColor3B kTabOn  = {30, 74, 52};
constexpr ccColor3B kOnGreen = {60, 220, 110};   // outline when a feature is ON
constexpr float kRowW = 320.f;   // same as DarkPopup::CW

// Plain rounded dark widget (no outline - only the window itself has the white outline).
RoundRect* box(float w, float h, ccColor3B fill, float radius = 8.f) {
    return RoundRect::create(w, h, fill, fill, radius, 0.f);
}

CCLabelBMFont* text(char const* str, float scale, ccColor3B color = {255, 255, 255}, char const* font = "bigFont.fnt") {
    auto l = CCLabelBMFont::create(str, font);
    l->setScale(scale);
    l->setColor(color);
    return l;
}

CCMenuItemSpriteExtra* flatButton(char const* label, float w, float h, ccColor3B color,
                                  std::function<void()> cb, RoundRect** bgOut = nullptr) {
    auto bg = box(w, h, color, 9.f);
    auto l = CCLabelBMFont::create(label, "bigFont.fnt");
    l->limitLabelWidth(w - 12.f, 0.55f, 0.1f);
    l->setPosition({w / 2.f, h / 2.f + 1.f});
    bg->addChild(l);
    if (bgOut) *bgOut = bg;
    return CCMenuItemExt::createSpriteExtra(bg, [cb = std::move(cb)](CCMenuItemSpriteExtra*) { cb(); });
}

// full-width option row, bottom edge at y
RoundRect* rowBg(CCNode* parent, float y, float h = 32.f) {
    auto bg = box(kRowW, h, kRow, 9.f);
    bg->setAnchorPoint({0.f, 0.f});
    bg->setPosition({0.f, y});
    parent->addChild(bg);
    return bg;
}

// green outline = feature on, plain row = off
void markOn(RoundRect* row, bool on) {
    row->setOutline(kOnGreen, on ? 2.f : 0.f);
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

// ScrollLayer is centre-anchored by default, which shifts everything by half its size.
// Pin it to its bottom-left corner so setPosition() means "bottom-left", like our other nodes.
ScrollLayer* makeScroll(CCSize size) {
    auto s = ScrollLayer::create(size);
    s->ignoreAnchorPointForPosition(false);
    s->setAnchorPoint({0.f, 0.f});
    s->setPosition({0.f, 0.f});
    return s;
}

template <class P>
std::string importFromPath(P const& path) {
    auto bytes = file::readBinary(path);
    if (!bytes) return "Could not read that file";
    std::string out;
    if (!dr::State::get().importMacroBytes(bytes.unwrap(), out)) return out;
    return "";
}

template <class V>
std::string importPicked(V const& v) {
    if constexpr (requires { v.has_value(); }) {
        if (!v.has_value()) return "cancelled";
        return importFromPath(*v);
    } else {
        return importFromPath(v);
    }
}

template <class R>
std::string importResult(R& r) {
    if constexpr (requires { r.isErr(); }) {
        if (r.isErr()) return "Could not open the file picker";
        return importPicked(r.unwrap());
    } else {
        return importPicked(r);
    }
}

void toast(std::string const& msg, NotificationIcon icon) {
    Notification::create(msg, icon, 2.f)->show();
}

// "Stereo_Madness_1764930000.teto" -> {"Stereo Madness", "05 Dec 12:20"}
std::pair<std::string, std::string> prettyName(std::string name) {
    if (auto slash = name.find_last_of('/'); slash != std::string::npos) name.erase(0, slash + 1);
    for (std::string ext : {".teto", ".drm"}) {
        if (name.size() > ext.size() && name.compare(name.size() - ext.size(), ext.size(), ext) == 0) {
            name.resize(name.size() - ext.size());
            break;
        }
    }
    std::string date;
    auto us = name.find_last_of('_');
    if (us != std::string::npos && us + 1 < name.size() &&
        std::all_of(name.begin() + us + 1, name.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        std::time_t t = static_cast<std::time_t>(std::strtoll(name.c_str() + us + 1, nullptr, 10));
        char buf[32] = {};
        if (auto* tm = std::localtime(&t)) std::strftime(buf, sizeof buf, "%d %b %H:%M", tm);
        date = buf;
        name.resize(us);
    }
    std::replace(name.begin(), name.end(), '_', ' ');
    if (name.empty()) name = "macro";
    return {name, date};
}

} // namespace

// ------------------------------------------------------------------------------------------
// popup
// ------------------------------------------------------------------------------------------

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

    // the window: white outline + round corners, nothing else
    auto window = RoundRect::create(W, H, kPanel, kWhite, 18.f, 2.f);
    window->setAnchorPoint({0.f, 0.f});
    m_root->addChild(window);

    auto title = text("Teto's Replay", 0.6f, kWhite);
    title->setAnchorPoint({0.f, 0.5f});
    title->setPosition({22.f, H - 24.f});
    m_root->addChild(title);

    // sidebar (all inside the rounded corners: 14px margin from the window edge)
    auto side = box(90.f, CH, kInset, 12.f);
    side->setAnchorPoint({0.f, 0.f});
    side->setPosition({14.f, 16.f});
    m_root->addChild(side);

    auto sideMenu = CCMenu::create();
    sideMenu->setPosition({0.f, 0.f});
    m_root->addChild(sideMenu);

    char const* names[3] = {"Main", "Macros", "Settings"};
    for (size_t i = 0; i < 3; ++i) {
        RoundRect* bg = nullptr;
        auto btn = flatButton(names[i], 78.f, 30.f, kButton, [this, i] { selectTab(i); }, &bg);
        btn->setPosition({14.f + 45.f, 16.f + CH - 22.f - i * 36.f});
        sideMenu->addChild(btn);
        m_tabBg.push_back(bg);
    }

    m_holder = CCNode::create();
    m_holder->setContentSize({CW, CH});
    m_holder->setPosition({114.f, 16.f});
    m_root->addChild(m_holder);

    selectTab(0);
    return true;
}

void DarkPopup::selectTab(size_t idx) {
    m_tab = idx;
    // only one tab exists at a time, so hidden tabs can never steal touches
    m_holder->removeAllChildren();
    m_status = nullptr;
    m_speedInput = nullptr;
    m_list = nullptr;
    for (auto& b : m_modeBg) b = nullptr;

    CCNode* tab = idx == 0 ? buildMainTab() : idx == 1 ? buildMacrosTab() : buildSettingsTab();
    m_holder->addChild(tab);

    for (size_t i = 0; i < m_tabBg.size(); ++i) m_tabBg[i]->setColor(i == idx ? kTabOn : kButton);
    refresh();
}

// ------------------------------------------------------------------------------------------
// Main tab (scrollable)
// ------------------------------------------------------------------------------------------

CCNode* DarkPopup::buildMainTab() {
    auto& s = dr::State::get();

    constexpr float T = 320.f;   // total content height; taller than CH so it scrolls
    auto scroll = makeScroll({CW, CH});
    auto content = scroll->m_contentLayer;
    content->setContentSize({CW, T});

    auto Y = [](float fromTop) { return T - fromTop; };

    auto head = text("Macro Controls", 0.4f, kWhite);
    head->setAnchorPoint({0.f, 0.5f});
    head->setPosition({4.f, Y(9.f)});
    content->addChild(head);

    auto statusBg = box(CW, 28.f, kInset, 9.f);
    statusBg->setAnchorPoint({0.f, 0.f});
    statusBg->setPosition({0.f, Y(18.f + 28.f)});
    content->addChild(statusBg);
    m_status = text("", 0.4f, {200, 200, 210});
    m_status->setPosition({CW / 2.f, Y(18.f + 14.f)});
    content->addChild(m_status);

    auto menu = CCMenu::create();
    menu->setPosition({0.f, 0.f});
    content->addChild(menu);

    // Disable / Record / Play   (3 * 100 + 2 * 10 = 320 = CW)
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
            if (m != dr::Mode::Disabled) toast("Armed - restart the level to begin", NotificationIcon::Info);
            refresh();
        }, &m_modeBg[i]);
        btn->setPosition({50.f + i * 110.f, Y(56.f + 17.f)});
        menu->addChild(btn);
    }

    // option rows: 32px high, 4px gap, first row top at 100
    auto rowY = [&](int i) { return Y(100.f + 32.f + i * 36.f); };   // bottom edge

    // Noclip
    Ref<RoundRect> noclipRow = rowBg(content, rowY(0));
    markOn(noclipRow, s.noclip);
    auto l1 = text("Noclip", 0.5f);
    l1->setAnchorPoint({0.f, 0.5f});
    l1->setPosition({12.f, rowY(0) + 16.f});
    content->addChild(l1);
    auto c1 = checkbox(s.noclip, [noclipRow](bool v) { auto& st = dr::State::get(); st.noclip = v; st.saveSettings(); markOn(noclipRow, v); });
    c1->setPosition({CW - 24.f, rowY(0) + 16.f});
    menu->addChild(c1);

    // Speedhack: [<]  [ typed value ]  [>]
    rowBg(content, rowY(1));
    auto l2 = text("Speedhack", 0.5f);
    l2->setAnchorPoint({0.f, 0.5f});
    l2->setPosition({12.f, rowY(1) + 16.f});
    content->addChild(l2);

    m_speedInput = TextInput::create(80.f, "1", "bigFont.fnt");
    m_speedInput->setFilter("0123456789.");
    m_speedInput->setMaxCharCount(6);
    m_speedInput->setScale(0.8f);
    m_speedInput->setString(fmt::format("{:g}", s.speed), false);
    m_speedInput->setCallback([](std::string const& str) {
        char* end = nullptr;
        double v = std::strtod(str.c_str(), &end);
        if (end == str.c_str() || !(v > 0.0)) return;   // empty / "." / "0" -> keep the old speed
        auto& st = dr::State::get();
        st.speed = std::clamp(v, 0.01, 20.0);
        st.saveSettings();
    });
    m_speedInput->setPosition({CW - 100.f, rowY(1) + 16.f});
    content->addChild(m_speedInput);

    auto stepSpeed = [this](double delta) {
        auto& st = dr::State::get();
        st.speed = std::clamp(std::round((st.speed + delta) * 100.0) / 100.0, 0.01, 20.0);
        st.saveSettings();
        if (m_speedInput) m_speedInput->setString(fmt::format("{:g}", st.speed), false);
    };
    auto left = CCSprite::createWithSpriteFrameName("edit_leftBtn_001.png");
    left->setScale(0.7f);
    auto lb = CCMenuItemExt::createSpriteExtra(left, [stepSpeed](CCMenuItemSpriteExtra*) { stepSpeed(-0.1); });
    lb->setPosition({CW - 156.f, rowY(1) + 16.f});
    menu->addChild(lb);
    auto right = CCSprite::createWithSpriteFrameName("edit_rightBtn_001.png");
    right->setScale(0.7f);
    auto rb = CCMenuItemExt::createSpriteExtra(right, [stepSpeed](CCMenuItemSpriteExtra*) { stepSpeed(0.1); });
    rb->setPosition({CW - 44.f, rowY(1) + 16.f});
    menu->addChild(rb);

    // Safe mode
    Ref<RoundRect> safeRow = rowBg(content, rowY(2));
    markOn(safeRow, s.safeMode);
    auto l3 = text("Safe Mode", 0.5f);
    l3->setAnchorPoint({0.f, 0.5f});
    l3->setPosition({12.f, rowY(2) + 16.f});
    content->addChild(l3);
    auto c3 = checkbox(s.safeMode, [safeRow](bool v) { auto& st = dr::State::get(); st.safeMode = v; st.saveSettings(); markOn(safeRow, v); });
    c3->setPosition({CW - 24.f, rowY(2) + 16.f});
    menu->addChild(c3);

    // HUD
    rowBg(content, rowY(3));
    auto l4 = text("Show HUD", 0.5f);
    l4->setAnchorPoint({0.f, 0.5f});
    l4->setPosition({12.f, rowY(3) + 16.f});
    content->addChild(l4);
    auto c4 = checkbox(s.showHud, [](bool v) { auto& st = dr::State::get(); st.showHud = v; st.saveSettings(); });
    c4->setPosition({CW - 24.f, rowY(3) + 16.f});
    menu->addChild(c4);

    // Show Hitboxes
    rowBg(content, rowY(4));
    auto l5 = text("Show Hitboxes", 0.5f);
    l5->setAnchorPoint({0.f, 0.5f});
    l5->setPosition({12.f, rowY(4) + 16.f});
    content->addChild(l5);
    auto c5 = checkbox(s.showHitboxes, [](bool v) { auto& st = dr::State::get(); st.showHitboxes = v; st.saveSettings(); });
    c5->setPosition({CW - 24.f, rowY(4) + 16.f});
    menu->addChild(c5);

    // Auto Frame Windows: measures every input's window the first time a macro is played
    rowBg(content, rowY(5));
    auto l6 = text("Auto Frame Windows", 0.5f);
    l6->setAnchorPoint({0.f, 0.5f});
    l6->setPosition({12.f, rowY(5) + 16.f});
    content->addChild(l6);
    auto c6 = checkbox(s.frameWindows, [](bool v) {
        auto& st = dr::State::get();
        st.frameWindows = v;
        st.saveSettings();
        if (v) toast("Applies on the next level restart in Play mode", NotificationIcon::Info);
    });
    c6->setPosition({CW - 24.f, rowY(5) + 16.f});
    menu->addChild(c6);

    scroll->scrollToTop();
    return scroll;
}

// ------------------------------------------------------------------------------------------
// Macros tab (scrollable list)
// ------------------------------------------------------------------------------------------

CCNode* DarkPopup::buildMacrosTab() {
    auto tab = CCNode::create();
    tab->setContentSize({CW, CH});

    auto head = text("Saved Macros", 0.4f, kWhite);
    head->setAnchorPoint({0.f, 0.5f});
    head->setPosition({4.f, CH - 14.f});
    tab->addChild(head);

    auto menu = CCMenu::create();
    menu->setPosition({0.f, 0.f});
    tab->addChild(menu);

    auto open = flatButton("Open File", 82.f, 26.f, kButton, [this] { openFromFile(); });
    open->setPosition({CW - 100.f - 6.f - 41.f, CH - 14.f});
    menu->addChild(open);

    auto save = flatButton("Save Current", 100.f, 26.f, kButton, [this] {
        std::string out;
        if (dr::State::get().saveMacro(out)) {
            toast("Macro saved", NotificationIcon::Success);
            rebuildList();
        } else {
            toast(out, NotificationIcon::Error);
        }
    });
    save->setPosition({CW - 50.f, CH - 14.f});
    menu->addChild(save);

    float listH = CH - 34.f;
    auto listBg = box(CW, listH, kInset, 10.f);
    listBg->setAnchorPoint({0.f, 0.f});
    tab->addChild(listBg);

    m_list = makeScroll({CW - 8.f, listH - 8.f});
    m_list->setPosition({4.f, 4.f});
    tab->addChild(m_list);

    rebuildList();
    return tab;
}

void DarkPopup::openFromFile() {
    m_pick.spawn(file::pick(file::PickMode::OpenFile, {}), [this](file::PickResult result) {
        auto msg = importResult(result);
        if (msg == "cancelled") return;
        if (msg.empty()) {
            toast("Macro imported and loaded", NotificationIcon::Success);
            rebuildList();
            refresh();
        } else {
            toast(msg, NotificationIcon::Error);
        }
    });
}

void DarkPopup::rebuildList() {
    if (!m_list) return;
    auto content = m_list->m_contentLayer;
    content->removeAllChildren();

    constexpr float rowH = 34.f;
    float viewW = CW - 8.f;
    float viewH = CH - 34.f - 8.f;

    auto files = dr::State::listMacros();
    float total = std::max(viewH, rowH * static_cast<float>(files.size()));
    content->setContentSize({viewW, total});

    if (files.empty()) {
        auto none = text("No macros yet. Record one!", 0.4f, kOff);
        none->setPosition({viewW / 2.f, total - viewH / 2.f});
        content->addChild(none);
    }

    Ref<DarkPopup> self(this);
    for (size_t i = 0; i < files.size(); ++i) {
        auto const fileName = files[i];
        auto pretty = prettyName(fileName);
        std::string const shown = pretty.first;
        std::string const date = pretty.second;
        float y = total - (i + 1) * rowH;   // row bottom edge

        auto row = CCNode::create();
        row->setContentSize({viewW, rowH});
        row->setPosition({0.f, y});
        content->addChild(row);

        auto bg = box(viewW, rowH - 4.f, kRow, 9.f);
        bg->setAnchorPoint({0.f, 0.f});
        bg->setPosition({0.f, 2.f});
        row->addChild(bg);

        auto name = text(shown.c_str(), 0.42f);
        name->limitLabelWidth(150.f, 0.42f, 0.1f);
        name->setAnchorPoint({0.f, 0.5f});
        name->setPosition({10.f, rowH / 2.f + 5.f});
        row->addChild(name);

        auto when = text(date.c_str(), 0.28f, kOff);
        when->setAnchorPoint({0.f, 0.5f});
        when->setPosition({10.f, rowH / 2.f - 8.f});
        row->addChild(when);

        auto menu = CCMenu::create();
        menu->setPosition({0.f, 0.f});
        row->addChild(menu);

        auto load = flatButton("Load", 50.f, 22.f, kPlay, [self, fileName, shown] {
            std::string err;
            if (dr::State::get().loadMacro(fileName, err)) {
                toast("Loaded " + shown, NotificationIcon::Success);
                self->refresh();
            } else {
                toast(err, NotificationIcon::Error);
            }
        });
        load->setPosition({viewW - 70.f, rowH / 2.f});
        menu->addChild(load);

        auto del = flatButton("Del", 38.f, 22.f, kRec, [self, fileName, shown] {
            createQuickPopup("Delete macro", "Delete <cy>" + shown + "</c>?", "Cancel", "Delete",
                             [self, fileName](auto*, bool yes) {
                                 if (!yes) return;
                                 dr::State::deleteMacro(fileName);
                                 self->rebuildList();
                             });
        });
        del->setPosition({viewW - 23.f, rowH / 2.f});
        menu->addChild(del);
    }

    m_list->scrollToTop();
}

// ------------------------------------------------------------------------------------------
// Settings tab
// ------------------------------------------------------------------------------------------

CCNode* DarkPopup::buildSettingsTab() {
    auto& s = dr::State::get();
    auto tab = CCNode::create();
    tab->setContentSize({CW, CH});

    auto head = text("Playback Settings", 0.4f, kWhite);
    head->setAnchorPoint({0.f, 0.5f});
    head->setPosition({4.f, CH - 10.f});
    tab->addChild(head);

    auto menu = CCMenu::create();
    menu->setPosition({0.f, 0.f});
    tab->addChild(menu);

    float y = CH - 24.f - 32.f;   // bottom edge of first row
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

    y -= 36.f;
    auto reanalyze = flatButton("Re-measure frame windows", 200.f, 26.f, kButton, [] {
        auto& st = dr::State::get();
        if (st.macro.empty()) {
            toast("Load a macro first", NotificationIcon::Error);
            return;
        }
        st.macro.windowsAnalyzed = false;
        st.anGaveUp = false;
        for (auto& in : st.macro.inputs) in.window = 0;
        std::string err;
        st.saveCurrent(err);
        toast("Will re-measure on the next Play (Auto Frame Windows must be on)", NotificationIcon::Info);
    });
    reanalyze->setPosition({CW / 2.f, y + 16.f});
    menu->addChild(reanalyze);
    y -= 12.f;

    auto info = text(
        "Frames are physics steps, so Speedhack\n"
        "cannot shift a macro. Positions are checked\n"
        "every 120 steps; DESYNC shows on the HUD.",
        0.3f, kOff);
    info->setAnchorPoint({0.f, 1.f});
    info->setPosition({4.f, y - 6.f});
    tab->addChild(info);

    return tab;
}

// ------------------------------------------------------------------------------------------

void DarkPopup::refresh() {
    auto& s = dr::State::get();
    if (m_status) {
        m_status->setString(s.statusLine().c_str());
        m_status->limitLabelWidth(CW - 16.f, 0.4f, 0.1f);
    }

    dr::Mode modes[3] = {dr::Mode::Disabled, dr::Mode::Record, dr::Mode::Play};
    ccColor3B active[3] = {kOff, kRec, kPlay};
    for (int i = 0; i < 3; ++i) {
        if (m_modeBg[i]) m_modeBg[i]->setColor(s.mode == modes[i] ? active[i] : kButton);
    }
}
