#pragma once
#include <Geode/Geode.hpp>

// Claude Code palette: warm orange on dark, cream text.
namespace theme {
    inline const cocos2d::ccColor3B ORANGE       = cocos2d::ccc3(217, 119, 87);   // Claude orange
    inline const cocos2d::ccColor3B ORANGE_LIGHT = cocos2d::ccc3(240, 165, 135);
    inline const cocos2d::ccColor3B ORANGE_DARK  = cocos2d::ccc3(120, 58, 40);
    inline const cocos2d::ccColor3B VALUE_BG     = cocos2d::ccc3(60, 28, 18);
    inline const cocos2d::ccColor3B CREAM        = cocos2d::ccc3(250, 244, 236);

    // Panel is see-through, but every element stays in the palette.
    constexpr GLubyte PANEL_ALPHA = 125;
}
