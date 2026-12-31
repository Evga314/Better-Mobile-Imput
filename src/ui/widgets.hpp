#pragma once
#include "i18n.hpp"
#include "../core/status.hpp"
#include <Geode/Geode.hpp>
#include <Geode/ui/Notification.hpp>
#include <Geode/ui/TextInput.hpp>
#include <string>

namespace bmi::ui {

// Clean single-border 9-slice panel (avoids 9-slice corner inversion on compact sizes)
cocos2d::extension::CCScale9Sprite* makeCleanPanel(
    const char* spriteName,
    cocos2d::CCSize size,
    cocos2d::ccColor3B color = {0, 0, 0},
    GLubyte opacity = 95,
    float innerScale = 0.5f
);

// Clean native GD button with centered text scaled to fit
CCMenuItemSpriteExtra* makeCleanGdBtn(
    const std::string& text,
    float width,
    float height,
    const char* bgSprite,
    cocos2d::CCObject* target,
    cocos2d::SEL_MenuHandler selector,
    float fontScale = 0.42f,
    bool useHeaderFont = false,
    cocos2d::ccColor3B bgTint = {255, 255, 255}
);

// GD Settings-style chunky rounded tab button (white GJ_square07 border + cyan/slate fill)
CCMenuItemSpriteExtra* makeGdSettingsTabBtn(
    const std::string& text,
    float width,
    float height,
    bool active,
    cocos2d::CCObject* target,
    cocos2d::SEL_MenuHandler selector,
    float fontScale = 0.39f
);

// Standard native Geometry Dash circular blue 'i' button (GJ_infoIcon_001.png)
CCMenuItemSpriteExtra* makeGdInfoBtn(
    float targetSize,
    cocos2d::CCObject* target,
    cocos2d::SEL_MenuHandler selector
);

// Creates a status indicator star colored by two-layer Capability + RuntimeState
cocos2d::ccColor3B statusDotColor(const bmi::core::SubsystemStatus& st);
cocos2d::CCSprite* makeStatusDot(const bmi::core::SubsystemStatus& st, float scale = 0.58f);
void               updateStatusDot(cocos2d::CCSprite* dot, const bmi::core::SubsystemStatus& st);

// Pixel-accurate UTF-8 word wrapping using the actual bitmap font metrics
std::string wrapTextToWidth(const std::string& text, const std::string& fontFile, float fontScale, float maxWidth);

// Creates a wrapped body label fitted to maxWidth (returns node with accurate contentSize)
cocos2d::CCLabelBMFont* makeWrappedBodyLabel(
    const std::string& text,
    float fontScale,
    float maxWidth,
    cocos2d::ccColor3B color = {255, 255, 255},
    cocos2d::CCTextAlignment align = cocos2d::kCCTextAlignmentLeft
);

// Safely tints digits inside a Geode TextInput (red on invalid, white on valid)
void setTextInputDigitsColor(geode::TextInput* input, cocos2d::ccColor3B color);

// Displays a toast notification with full EN/RU font support (native Notification on EN, Cyrillic toast on RU)
void showBmiToast(
    const std::string& text,
    geode::NotificationIcon icon = geode::NotificationIcon::Info,
    float durationSec = 2.5f
);

// Lightweight CCMenu subclass for menus placed inside geode::ScrollLayer:
// - Ignores touches outside the visible ScrollLayer viewport.
// - If the user drags vertically (> 7 pt) starting on any button/toggle/info icon,
//   cleanly cancels the button press and hands the drag gesture to the parent ScrollLayer.
class ScrollFriendlyMenu : public cocos2d::CCMenu {
public:
    static ScrollFriendlyMenu* create();

    bool ccTouchBegan(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override;
    void ccTouchMoved(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override;
    void ccTouchEnded(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override;
    void ccTouchCancelled(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override;

private:
    cocos2d::CCPoint m_touchStartWorld{0.f, 0.f};
    bool             m_handedToScroll = false;
    bool             m_scrollActive   = false;
};

// Prevents geode::TextInput inside a ScrollLayer from opening the keyboard when the user
// starts a vertical scroll gesture on the field; opens focus only on a clean tap.
void attachScrollFriendlyInputGuard(cocos2d::CCNode* parent, geode::TextInput* input, bool enabled = true);

} // namespace bmi::ui
