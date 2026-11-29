#pragma once
#include <Geode/Geode.hpp>

namespace BotUI {
    // Adds the floating ball to a scene (called whenever the scene changes).
    void attachBall(cocos2d::CCScene* scene);
    // Opens/closes the Claude Replay panel on the running scene.
    void toggleMenu();
}
