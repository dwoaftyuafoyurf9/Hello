#pragma once

#include <Geode/Geode.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/ScrollLayer.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/file.hpp>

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
    // width 0 = no outline
    void setOutline(cocos2d::ccColor3B const& c, float width) { m_outline = c; m_ow = width; redraw(); }
};

// Dark control panel: sidebar tabs on the left, one tab's content on the right.
class DarkPopup : public geode::Popup {
protected:
    static constexpr float W = 450.f;
    static constexpr float H = 270.f;
    static constexpr float CW = 320.f;   // content width
    static constexpr float CH = 206.f;   // content height

    cocos2d::CCNode* m_root = nullptr;
    cocos2d::CCNode* m_holder = nullptr;   // the current tab lives in here
    std::vector<RoundRect*> m_tabBg;
    size_t m_tab = 0;

    // widgets of the CURRENT tab only (reset to nullptr whenever the tab changes)
    cocos2d::CCLabelBMFont* m_status = nullptr;
    RoundRect* m_modeBg[3] = {nullptr, nullptr, nullptr};
    geode::TextInput* m_speedInput = nullptr;
    geode::ScrollLayer* m_list = nullptr;
    // file picker; destroying the popup cancels a pending pick, so the callback can never outlive us
    geode::async::TaskHolder<geode::utils::file::PickResult> m_pick;

    bool init();

    cocos2d::CCNode* buildMainTab();
    cocos2d::CCNode* buildMacrosTab();
    cocos2d::CCNode* buildSettingsTab();

    void selectTab(size_t idx);
    void refresh();
    void rebuildList();
    void openFromFile();

public:
    static DarkPopup* create();
};
