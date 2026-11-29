#include "BotMenu.hpp"
#include "Bot.hpp"
#include "Theme.hpp"

#include <algorithm>
#include <cmath>
#include <map>

using namespace geode::prelude;

namespace {

enum Id { ID_NOCLIP = 1, ID_SPEED, ID_TPS, ID_RESPAWN, ID_SAFE, ID_FRAME, ID_AUTOSAVE, ID_BALL, ID_BALL_OPACITY };

bool* flagFor(int id) {
    auto& b = Bot::get();
    switch (id) {
        case ID_NOCLIP:   return &b.noclip;
        case ID_SPEED:    return &b.speedEnabled;
        case ID_TPS:      return &b.tpsEnabled;
        case ID_RESPAWN:  return &b.respawnDelayEnabled;
        case ID_SAFE:     return &b.safeMode;
        case ID_FRAME:    return &b.frameCounter;
        case ID_AUTOSAVE: return &b.autoSave;
        case ID_BALL:     return &b.ballInLevel;
        default:          return nullptr;
    }
}

std::string valueText(int id) {
    auto& b = Bot::get();
    switch (id) {
        case ID_SPEED:        return fmt::format("{:.1f}", b.speed);
        case ID_TPS:          return fmt::format("{}", static_cast<int>(b.tps));
        case ID_RESPAWN:      return fmt::format("{}", b.respawnDelayMs);
        case ID_BALL_OPACITY: return fmt::format("{}", b.ballOpacity);
        default:              return "";
    }
}

CCScale9Sprite* makeBox(CCSize size, ccColor3B color, GLubyte opacity) {
    auto* box = CCScale9Sprite::create("square02_001.png", {0.f, 0.f, 80.f, 80.f});
    box->setContentSize(size);
    box->setColor(color);
    box->setOpacity(opacity);
    return box;
}

void fitLabel(CCLabelBMFont* label, float maxWidth, float scale) {
    label->setScale(scale);
    float w = label->getContentSize().width * scale;
    if (w > maxWidth && w > 0.f) label->setScale(scale * maxWidth / w);
}

CCLabelBMFont* makeLabel(std::string const& text, float scale, ccColor3B color = theme::CREAM) {
    auto* label = CCLabelBMFont::create(text.c_str(), "bigFont.fnt");
    label->setColor(color);
    label->setScale(scale);
    return label;
}

CCMenuItemSpriteExtra* makeButton(
    char const* text, float w, float h, ccColor3B color,
    CCObject* target, SEL_MenuHandler cb, int tag = 0, CCScale9Sprite** bgOut = nullptr
) {
    auto* node = CCNode::create();
    node->setContentSize({w, h});

    auto* bg = makeBox({w, h}, color, 235);
    bg->setPosition({w / 2, h / 2});
    node->addChild(bg);

    auto* label = makeLabel(text, 0.45f);
    fitLabel(label, w - 10.f, 0.45f);
    label->setPosition({w / 2, h / 2});
    node->addChild(label);

    auto* btn = CCMenuItemSpriteExtra::create(node, nullptr, target, cb);
    btn->setTag(tag);
    if (bgOut) *bgOut = bg;
    return btn;
}

// ---------------------------------------------------------------------------
// The panel
// ---------------------------------------------------------------------------
class BotMenu : public CCLayer {
public:
    enum Tab { TabMain = 0, TabMacros, TabHacks, TabExtras, TabSettings };

    static inline BotMenu* s_instance = nullptr;

    static BotMenu* create() {
        auto* ret = new BotMenu();
        if (ret->init()) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    ~BotMenu() override {
        if (s_instance == this) s_instance = nullptr;
    }

    void close() {
        s_instance = nullptr;
        this->removeFromParent();
    }

    void requestRebuild() {
        this->scheduleOnce(schedule_selector(BotMenu::onRebuildTick), 0.f);
    }

private:
    CCNode* m_panel = nullptr;
    CCNode* m_content = nullptr;
    CCMenu* m_menu = nullptr;
    CCMenu* m_tabMenu = nullptr;
    Tab m_tab = TabMain;
    std::vector<CCScale9Sprite*> m_tabBgs;
    std::map<int, CCLabelBMFont*> m_valueLabels;
    std::vector<std::string> m_macroNames;
    int m_macroPage = 0;
    int m_pendingDelete = -1;

    static constexpr float W = 440.f;
    static constexpr float H = 270.f;

    bool init() override {
        if (!CCLayer::init()) return false;
        s_instance = this;
        this->setTouchEnabled(true);

        auto winSize = CCDirector::get()->getWinSize();

        m_panel = CCNode::create();
        m_panel->setContentSize({W, H});
        m_panel->setAnchorPoint({0.5f, 0.5f});
        m_panel->setPosition({winSize.width / 2, winSize.height / 2});
        this->addChild(m_panel);

        // Transparent Claude-orange frame.
        auto* frame = CCScale9Sprite::create("GJ_square01.png", {0.f, 0.f, 80.f, 80.f});
        frame->setContentSize({W, H});
        frame->setColor(theme::ORANGE);
        frame->setOpacity(theme::PANEL_ALPHA);
        frame->setPosition({W / 2, H / 2});
        m_panel->addChild(frame, 0);

        // Header: icon + title.
        if (auto* icon = CCSprite::create("icon.png"_spr)) {
            float s = 26.f / std::max(icon->getContentSize().width, icon->getContentSize().height);
            icon->setScale(s);
            icon->setPosition({30.f, H - 26.f});
            m_panel->addChild(icon, 1);
        }
        auto* title = makeLabel("Claude Replay", 0.55f, theme::CREAM);
        title->setAnchorPoint({0.f, 0.5f});
        title->setPosition({50.f, H - 26.f});
        m_panel->addChild(title, 1);

        auto* version = makeLabel("v1.0.0", 0.3f, theme::ORANGE_LIGHT);
        version->setAnchorPoint({0.f, 0.5f});
        version->setPosition({50.f + title->getContentSize().width * 0.55f + 8.f, H - 28.f});
        m_panel->addChild(version, 1);

        auto* divider = makeBox({W - 30.f, 3.f}, theme::ORANGE_LIGHT, 140);
        divider->setPosition({W / 2, H - 46.f});
        m_panel->addChild(divider, 1);

        // Sidebar
        auto* side = makeBox({108.f, 196.f}, theme::ORANGE_DARK, 120);
        side->setPosition({69.f, 118.f});
        m_panel->addChild(side, 1);

        m_tabMenu = CCMenu::create();
        m_tabMenu->setPosition({0.f, 0.f});
        m_tabMenu->setTouchPriority(-603);
        m_panel->addChild(m_tabMenu, 3);

        char const* tabNames[] = {"Main", "Macros", "Hacks", "Extras", "Settings"};
        for (int i = 0; i < 5; i++) {
            CCScale9Sprite* bg = nullptr;
            auto* btn = makeButton(tabNames[i], 94.f, 28.f, theme::ORANGE_DARK, this,
                menu_selector(BotMenu::onTab), i, &bg);
            btn->setPosition({69.f, 196.f - i * 33.f});
            m_tabMenu->addChild(btn);
            m_tabBgs.push_back(bg);
        }
        updateTabColors();

        // Close
        auto* closeSpr = CCSprite::createWithSpriteFrameName("GJ_closeBtn_001.png");
        closeSpr->setScale(0.7f);
        auto* closeBtn = CCMenuItemSpriteExtra::create(closeSpr, nullptr, this, menu_selector(BotMenu::onClose));
        closeBtn->setPosition({W - 22.f, H - 24.f});
        m_tabMenu->addChild(closeBtn);

        m_content = CCNode::create();
        m_panel->addChild(m_content, 2);
        rebuildContent();

        m_panel->setScale(0.7f);
        m_panel->runAction(CCEaseBackOut::create(CCScaleTo::create(0.2f, 1.f)));
        return true;
    }

    // Let touches through everywhere except the panel itself (no dimming, no modal).
    void registerWithTouchDispatcher() override {
        CCTouchDispatcher::get()->addTargetedDelegate(this, -600, true);
    }

    bool ccTouchBegan(CCTouch* touch, CCEvent*) override {
        auto p = m_panel->getParent()->convertToNodeSpace(touch->getLocation());
        return m_panel->boundingBox().containsPoint(p);
    }

    void updateTabColors() {
        for (size_t i = 0; i < m_tabBgs.size(); i++) {
            m_tabBgs[i]->setColor(static_cast<int>(i) == m_tab ? theme::ORANGE : theme::ORANGE_DARK);
        }
    }

    // ---------------- row helpers ----------------
    void addRowBg(float y) {
        auto* bg = makeBox({295.f, 28.f}, theme::ORANGE_DARK, 110);
        bg->setPosition({277.5f, y});
        m_content->addChild(bg, 0);
    }

    void addRowLabel(float y, char const* text) {
        auto* label = makeLabel(text, 0.42f);
        label->setAnchorPoint({0.f, 0.5f});
        fitLabel(label, 112.f, 0.42f);
        label->setPosition({140.f, y});
        m_content->addChild(label, 1);
    }

    void addToggle(float y, int id) {
        auto* off = CCSprite::createWithSpriteFrameName("GJ_checkOff_001.png");
        off->setColor(theme::CREAM);
        auto* on = CCSprite::createWithSpriteFrameName("GJ_checkOn_001.png");
        on->setColor(theme::ORANGE);
        auto* toggler = CCMenuItemToggler::create(off, on, this, menu_selector(BotMenu::onToggle));
        toggler->setScale(0.65f);
        toggler->setTag(id);
        toggler->toggle(*flagFor(id));
        toggler->setPosition({398.f, y});
        m_menu->addChild(toggler);
    }

    void addToggleRow(float y, char const* name, int id) {
        addRowBg(y);
        addRowLabel(y, name);
        addToggle(y, id);
    }

    void addValueRow(float y, char const* name, int id, bool withToggle) {
        addRowBg(y);
        addRowLabel(y, name);

        auto addArrow = [&](char const* frame, int tag, float x) {
            auto* spr = CCSprite::createWithSpriteFrameName(frame);
            spr->setScale(0.55f);
            spr->setColor(theme::ORANGE_LIGHT);
            auto* btn = CCMenuItemSpriteExtra::create(spr, nullptr, this, menu_selector(BotMenu::onArrow));
            btn->setTag(tag);
            btn->setPosition({x, y});
            m_menu->addChild(btn);
        };
        addArrow("edit_leftBtn_001.png", id * 2, 262.f);
        addArrow("edit_rightBtn_001.png", id * 2 + 1, 350.f);

        auto* valueBg = makeBox({58.f, 20.f}, theme::VALUE_BG, 150);
        valueBg->setPosition({306.f, y});
        m_content->addChild(valueBg, 1);

        auto* value = makeLabel(valueText(id), 0.38f);
        fitLabel(value, 52.f, 0.38f);
        value->setPosition({306.f, y});
        m_content->addChild(value, 2);
        m_valueLabels[id] = value;

        if (withToggle) addToggle(y, id);
    }

    void addNote(float y, std::string const& text) {
        auto* note = makeLabel(text, 0.28f, theme::ORANGE_LIGHT);
        note->setPosition({277.5f, y});
        fitLabel(note, 290.f, 0.28f);
        m_content->addChild(note, 1);
    }

    // ---------------- tabs ----------------
    void rebuildContent() {
        m_content->removeAllChildren();
        m_valueLabels.clear();

        m_menu = CCMenu::create();
        m_menu->setPosition({0.f, 0.f});
        m_menu->setTouchPriority(-603);
        m_content->addChild(m_menu, 5);

        switch (m_tab) {
            case TabMain:     buildMain(); break;
            case TabMacros:   buildMacros(); break;
            case TabHacks:    buildHacks(); break;
            case TabExtras:   buildExtras(); break;
            case TabSettings: buildSettings(); break;
        }
    }

    void buildMain() {
        auto& b = Bot::get();

        auto* status = makeBox({295.f, 28.f}, theme::ORANGE_DARK, 120);
        status->setPosition({277.5f, 205.f});
        m_content->addChild(status, 0);

        auto* st = makeLabel(b.macroInfo(), 0.4f);
        st->setAnchorPoint({0.f, 0.5f});
        fitLabel(st, 275.f, 0.4f);
        st->setPosition({140.f, 205.f});
        m_content->addChild(st, 1);

        char const* names[] = {"Disable", "Record", "Play"};
        for (int i = 0; i < 3; i++) {
            bool active = static_cast<int>(b.mode) == i;
            auto* btn = makeButton(names[i], 92.f, 30.f,
                active ? theme::ORANGE : theme::ORANGE_DARK, this,
                menu_selector(BotMenu::onMode), i);
            btn->setPosition({178.f + i * 99.f, 168.f});
            m_menu->addChild(btn);
        }

        addToggleRow(128.f, "Noclip", ID_NOCLIP);
        addValueRow(94.f, "TPS Bypass", ID_TPS, true);
        addValueRow(60.f, "Speedhack", ID_SPEED, true);
    }

    void buildHacks() {
        addToggleRow(205.f, "Noclip", ID_NOCLIP);
        addValueRow(171.f, "Speedhack", ID_SPEED, true);
        addValueRow(137.f, "TPS Bypass", ID_TPS, true);
        addValueRow(103.f, "Respawn Delay", ID_RESPAWN, true);
        addToggleRow(69.f, "Safe Mode", ID_SAFE);
        addNote(38.f, "Safe Mode keeps cheated runs from saving progress or completions.");
    }

    void buildExtras() {
        addToggleRow(205.f, "Frame Counter", ID_FRAME);
        addToggleRow(171.f, "Auto-Save Macros", ID_AUTOSAVE);

        auto* folder = makeButton("Macro Folder", 138.f, 28.f, theme::ORANGE_DARK, this,
            menu_selector(BotMenu::onMacroFolder));
        folder->setPosition({206.f, 128.f});
        m_menu->addChild(folder);

        auto* clear = makeButton("Clear Macro", 138.f, 28.f, theme::ORANGE_DARK, this,
            menu_selector(BotMenu::onClearMacro));
        clear->setPosition({349.f, 128.f});
        m_menu->addChild(clear);

        addNote(90.f, "Macros are saved as .ccb files in the mod's save folder.");
    }

    void buildSettings() {
        addToggleRow(205.f, "Ball In Levels", ID_BALL);
        addValueRow(171.f, "Ball Opacity", ID_BALL_OPACITY, false);

        auto* reset = makeButton("Reset Settings", 160.f, 28.f, theme::ORANGE_DARK, this,
            menu_selector(BotMenu::onResetSettings));
        reset->setPosition({277.5f, 126.f});
        m_menu->addChild(reset);

        addNote(40.f, "Claude Replay v1.0.0");
    }

    void buildMacros() {
        m_macroNames = Bot::get().listMacros();
        constexpr int perPage = 4;
        int n = static_cast<int>(m_macroNames.size());
        int pages = std::max(1, (n + perPage - 1) / perPage);
        m_macroPage = std::clamp(m_macroPage, 0, pages - 1);

        if (n == 0) {
            auto* none = makeLabel("No macros saved yet", 0.42f, theme::ORANGE_LIGHT);
            none->setPosition({277.5f, 150.f});
            m_content->addChild(none, 1);
        }

        for (int i = 0; i < perPage; i++) {
            int idx = m_macroPage * perPage + i;
            if (idx >= n) break;
            float y = 205.f - i * 34.f;
            addRowBg(y);

            auto* name = makeLabel(m_macroNames[idx], 0.4f);
            name->setAnchorPoint({0.f, 0.5f});
            fitLabel(name, 150.f, 0.4f);
            name->setPosition({140.f, y});
            m_content->addChild(name, 1);

            auto* load = makeButton("Load", 56.f, 22.f, theme::ORANGE, this,
                menu_selector(BotMenu::onLoadMacro), idx);
            load->setPosition({334.f, y});
            m_menu->addChild(load);

            bool pending = (m_pendingDelete == idx);
            auto* del = makeButton(pending ? "?" : "X", 28.f, 22.f,
                pending ? theme::ORANGE_LIGHT : theme::ORANGE_DARK, this,
                menu_selector(BotMenu::onDeleteMacro), idx);
            del->setPosition({398.f, y});
            m_menu->addChild(del);
        }

        if (pages > 1) {
            auto addArrow = [&](char const* frame, int tag, float x) {
                auto* spr = CCSprite::createWithSpriteFrameName(frame);
                spr->setScale(0.55f);
                spr->setColor(theme::ORANGE_LIGHT);
                auto* btn = CCMenuItemSpriteExtra::create(spr, nullptr, this, menu_selector(BotMenu::onPage));
                btn->setTag(tag);
                btn->setPosition({x, 76.f});
                m_menu->addChild(btn);
            };
            addArrow("edit_leftBtn_001.png", 0, 235.f);
            addArrow("edit_rightBtn_001.png", 1, 320.f);

            auto* page = makeLabel(fmt::format("{}/{}", m_macroPage + 1, pages), 0.4f);
            page->setPosition({277.5f, 76.f});
            m_content->addChild(page, 1);
        }

        auto* save = makeButton("Save Current", 150.f, 28.f, theme::ORANGE, this,
            menu_selector(BotMenu::onSaveCurrent));
        save->setPosition({277.5f, 40.f});
        m_menu->addChild(save);
    }

    // ---------------- callbacks ----------------
    void onRebuildTick(float) { rebuildContent(); }

    void onClose(CCObject*) { close(); }

    void onTab(CCObject* sender) {
        m_tab = static_cast<Tab>(static_cast<CCNode*>(sender)->getTag());
        m_pendingDelete = -1;
        updateTabColors();
        requestRebuild();
    }

    void onMode(CCObject* sender) {
        auto& b = Bot::get();
        auto mode = static_cast<BotMode>(static_cast<CCNode*>(sender)->getTag());

        if (mode == BotMode::Play && b.actions.empty()) {
            FLAlertLayer::create("No macro", "Record or load a macro first.", "OK")->show();
            return;
        }
        if (mode == b.mode) mode = BotMode::Disabled; // pressing the active mode turns it off

        b.setMode(mode);
        requestRebuild();
    }

    void onToggle(CCObject* sender) {
        auto* toggler = static_cast<CCMenuItemToggler*>(sender);
        int id = toggler->getTag();
        if (auto* flag = flagFor(id)) {
            *flag = !toggler->isToggled(); // callback fires before the visual flip
            if (id == ID_SPEED) Bot::get().applySpeed();
            Bot::get().saveSettings();
        }
    }

    void onArrow(CCObject* sender) {
        int tag = static_cast<CCNode*>(sender)->getTag();
        int id = tag / 2;
        float dir = (tag % 2) ? 1.f : -1.f;
        auto& b = Bot::get();

        switch (id) {
            case ID_SPEED:
                b.speed = std::clamp(std::round((b.speed + dir * 0.1f) * 10.f) / 10.f, 0.1f, 20.f);
                b.applySpeed();
                break;
            case ID_TPS:
                b.tps = std::clamp(b.tps + dir * 30.f, 30.f, 10000.f);
                break;
            case ID_RESPAWN:
                b.respawnDelayMs = std::clamp(b.respawnDelayMs + static_cast<int>(dir) * 100, 0, 3000);
                break;
            case ID_BALL_OPACITY:
                b.ballOpacity = std::clamp(b.ballOpacity + static_cast<int>(dir) * 15, 30, 255);
                break;
            default: return;
        }
        b.saveSettings();

        if (auto it = m_valueLabels.find(id); it != m_valueLabels.end()) {
            it->second->setString(valueText(id).c_str());
            fitLabel(it->second, 52.f, 0.38f);
        }
    }

    void onPage(CCObject* sender) {
        m_macroPage += (static_cast<CCNode*>(sender)->getTag() == 1) ? 1 : -1;
        m_pendingDelete = -1;
        requestRebuild();
    }

    void onLoadMacro(CCObject* sender) {
        int idx = static_cast<CCNode*>(sender)->getTag();
        if (idx < 0 || idx >= static_cast<int>(m_macroNames.size())) return;
        auto& name = m_macroNames[idx];
        if (Bot::get().loadMacro(name)) {
            Notification::create("Loaded " + name, NotificationIcon::Success)->show();
        } else {
            Notification::create("Couldn't load " + name, NotificationIcon::Error)->show();
        }
    }

    // Two taps to delete: first arms it ("?"), second confirms.
    void onDeleteMacro(CCObject* sender) {
        int idx = static_cast<CCNode*>(sender)->getTag();
        if (idx < 0 || idx >= static_cast<int>(m_macroNames.size())) return;

        if (m_pendingDelete != idx) {
            m_pendingDelete = idx;
            Notification::create("Tap again to delete", NotificationIcon::Warning)->show();
        } else {
            Bot::get().deleteMacro(m_macroNames[idx]);
            m_pendingDelete = -1;
            Notification::create("Macro deleted", NotificationIcon::Success)->show();
        }
        requestRebuild();
    }

    void onSaveCurrent(CCObject*) {
        auto name = Bot::get().saveAuto();
        if (name.empty()) {
            Notification::create("Nothing to save", NotificationIcon::Error)->show();
        } else {
            Notification::create("Saved " + name, NotificationIcon::Success)->show();
            requestRebuild();
        }
    }

    void onMacroFolder(CCObject*) {
        FLAlertLayer::create("Macro Folder",
            geode::utils::string::pathToString(Bot::get().macroDir()), "OK")->show();
    }

    void onClearMacro(CCObject*) {
        auto& b = Bot::get();
        b.actions.clear();
        b.macroName.clear();
        b.cursor = 0;
        if (b.mode == BotMode::Play) b.mode = BotMode::Disabled;
        Notification::create("Macro cleared", NotificationIcon::Success)->show();
    }

    void onResetSettings(CCObject*) {
        Bot::get().resetSettings();
        requestRebuild();
    }
};

// ---------------------------------------------------------------------------
// The floating ball (resources/icon.png)
// ---------------------------------------------------------------------------
class FloatingBall : public CCLayer {
    CCSprite* m_sprite = nullptr;
    CCPoint m_touchStart;
    CCPoint m_spriteStart;
    bool m_moved = false;

    static inline CCPoint s_pos = {0.f, 0.f};
    static inline bool s_hasPos = false;

public:
    static FloatingBall* create() {
        auto* ret = new FloatingBall();
        if (ret->init()) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    bool init() override {
        if (!CCLayer::init()) return false;
        this->setTouchEnabled(true);

        auto winSize = CCDirector::get()->getWinSize();

        m_sprite = CCSprite::create("icon.png"_spr);
        if (!m_sprite) m_sprite = CCSprite::createWithSpriteFrameName("GJ_button_01.png");
        m_sprite->setScale(44.f / std::max(m_sprite->getContentSize().width, m_sprite->getContentSize().height));

        if (!s_hasPos) {
            s_pos = CCPoint(34.f, winSize.height / 2 + 40.f);
            s_hasPos = true;
        }
        m_sprite->setPosition(s_pos);
        this->addChild(m_sprite);

        this->scheduleUpdate();
        return true;
    }

    void update(float) override {
        auto& bot = Bot::get();
        bool inLevel = GameManager::get()->m_playLayer != nullptr;
        m_sprite->setVisible(bot.ballInLevel || !inLevel);
        m_sprite->setOpacity(static_cast<GLubyte>(bot.ballOpacity));
    }

    void registerWithTouchDispatcher() override {
        CCTouchDispatcher::get()->addTargetedDelegate(this, -900, true);
    }

    bool ccTouchBegan(CCTouch* touch, CCEvent*) override {
        if (!m_sprite->isVisible()) return false;
        auto p = this->convertToNodeSpace(touch->getLocation());
        auto r = m_sprite->boundingBox();
        CCRect hit(r.origin.x - 8.f, r.origin.y - 8.f, r.size.width + 16.f, r.size.height + 16.f);
        if (!hit.containsPoint(p)) return false;

        m_touchStart = touch->getLocation();
        m_spriteStart = m_sprite->getPosition();
        m_moved = false;
        return true;
    }

    void ccTouchMoved(CCTouch* touch, CCEvent*) override {
        auto delta = touch->getLocation() - m_touchStart;
        if (ccpLength(delta) > 8.f) m_moved = true;
        if (!m_moved) return;

        auto winSize = CCDirector::get()->getWinSize();
        CCPoint pos = m_spriteStart + delta;
        pos.x = std::clamp(pos.x, 22.f, winSize.width - 22.f);
        pos.y = std::clamp(pos.y, 22.f, winSize.height - 22.f);
        m_sprite->setPosition(pos);
        s_pos = pos;
    }

    void ccTouchEnded(CCTouch*, CCEvent*) override {
        if (!m_moved) BotUI::toggleMenu();
    }

    void ccTouchCancelled(CCTouch*, CCEvent*) override {}
};

} // namespace

// ---------------------------------------------------------------------------
void BotUI::attachBall(CCScene* scene) {
    if (!scene) return;
    if (scene->getChildByID("claude-ball"_spr)) return;
    auto* ball = FloatingBall::create();
    if (!ball) return;
    ball->setID("claude-ball"_spr);
    scene->addChild(ball, 99999);
}

void BotUI::toggleMenu() {
    if (BotMenu::s_instance) {
        BotMenu::s_instance->close();
        return;
    }
    auto* scene = CCDirector::get()->getRunningScene();
    if (!scene) return;
    auto* menu = BotMenu::create();
    if (!menu) return;
    scene->addChild(menu, 99998);
}
