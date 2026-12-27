#pragma once
#include <Geode/ui/Popup.hpp>

namespace bmi::ui {

class SensorProbePopup : public geode::Popup {
public:
    static SensorProbePopup* create();

protected:
    bool initProbe();
    void onExit() override;

    bool ccTouchBegan(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override;
    void ccTouchMoved(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override;
    void ccTouchEnded(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override;
    void ccTouchCancelled(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override;

private:
    enum class Phase : uint8_t {
        WaitingForTouch = 0,
        Running,
        Finished
    };

    void onTick(float dt);
    void onApplyClicked(cocos2d::CCObject*);
    void onRetryClicked(cocos2d::CCObject*);
    void onCancelClicked(cocos2d::CCObject*);
    void rebuildBottomButtons();
    void showFinishedResult();
    void updateFingerDot(const cocos2d::CCPoint& localPos);

    float m_w = 390.f;
    float m_h = 264.f;
    Phase m_phase = Phase::WaitingForTouch;

    cocos2d::CCRect         m_padRect{};
    bool                    m_touchActive  = false;
    cocos2d::CCSprite*      m_fingerDot    = nullptr;
    cocos2d::CCLabelBMFont* m_padStatusLbl = nullptr;
    cocos2d::CCNode*        m_progBg       = nullptr;
    cocos2d::CCLayerColor*  m_progFill     = nullptr;
    float                   m_progMaxW     = 0.f;
    cocos2d::CCMenu*        m_actionMenu   = nullptr;
};

} // namespace bmi::ui
