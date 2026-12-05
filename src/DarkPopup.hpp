#pragma once

#include <Geode/Geode.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/ScrollLayer.hpp>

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
    std::vector<cocos2d::extension::CCScale9Sprite*> m_tabBg;

    cocos2d::CCLabelBMFont* m_status = nullptr;
    cocos2d::extension::CCScale9Sprite* m_modeBg[3] = {nullptr, nullptr, nullptr};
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
