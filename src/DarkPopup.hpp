#pragma once

#include <Geode/Geode.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/ScrollLayer.hpp>

// Rounded rectangle with optional outline, drawn with CCDrawNode so corners are truly round.
// Origin is the bottom-left of its content rect; anchor is centered like a normal sprite.
class RoundRect : public cocos2d::CCDrawNode {
    float m_w = 0.f, m_h = 0.f, m_r = 0.f, m_ow = 0.f;
    cocos2d::ccColor3B m_fill = {0, 0, 0}, m_outline = {255, 255, 255};

    void redraw();

public:
    static RoundRect* create(float w, float h, cocos2d::ccColor3B fill, cocos2d::ccColor3B outline,
                             float radius, float outlineWidth);
    void setColor(cocos2d::ccColor3B const& c) { m_fill = c; redraw(); }
    void setOutline(cocos2d::ccColor3B const& c) { m_outline = c; redraw(); }
};

// Dark control panel, laid out like the reference screenshot:
//   title bar | sidebar tabs | "Macro Controls" box | Disable / Record / Play | option rows
class DarkPopup : public geode::Popup {
protected:
    static constexpr float W = 440.f;
    static constexpr float H = 270.f;
    static constexpr float CW = 320.f;   // content width
    static constexpr float CH = 220.f;   // content height

    cocos2d::CCNode* m_root = nullptr;
    std::vector<cocos2d::CCNode*> m_tabs;
    std::vector<RoundRect*> m_tabBg;

    cocos2d::CCLabelBMFont* m_status = nullptr;
    RoundRect* m_modeBg[3] = {nullptr, nullptr, nullptr};
    RoundRect* m_dot = nullptr;
    cocos2d::CCLabelBMFont* m_speedLabel = nullptr;
    geode::ScrollLayer* m_list = nullptr;

    bool init();

    cocos2d::CCNode* buildMainTab();
    cocos2d::CCNode* buildMacrosTab();
    cocos2d::CCNode* buildSettingsTab();

    void selectTab(size_t idx);
    void refresh();
    void rebuildList();

public:
    static DarkPopup* create();
};
