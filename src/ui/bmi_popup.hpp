#pragma once
#include "i18n.hpp"
#include "../bench/wave_runner.hpp"
#include "../core/status.hpp"
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/ScrollLayer.hpp>
#include <Geode/ui/TextInput.hpp>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace bmi::ui {

class BmiPopup : public geode::Popup {
public:
    static BmiPopup* create(int initialTab = 0);

protected:
    bool initBmi(int initialTab);
    void onExit() override;

private:
    struct LiveDotBinding {
        cocos2d::CCSprite*     dot = nullptr;
        bmi::core::SubsystemId id  = bmi::core::SubsystemId::Count;
    };

    void rebuildAll(bool preserveScroll);
    void buildTabBar();
    void buildTabContent(bool preserveScroll);

    void buildInputTab(std::vector<cocos2d::CCNode*>& rows, float rowW);
    void buildFramesTab(std::vector<cocos2d::CCNode*>& rows, float rowW);
    void buildCbfTab(std::vector<cocos2d::CCNode*>& rows, float rowW);
    void buildTestsTab(std::vector<cocos2d::CCNode*>& rows, float rowW);
    void buildTestsSubNav(std::vector<cocos2d::CCNode*>& rows, float rowW);
    void buildWaveSubTab(std::vector<cocos2d::CCNode*>& rows, float rowW);
    void buildLiveSubTab(std::vector<cocos2d::CCNode*>& rows, float rowW);
    void buildSensorSubTab(std::vector<cocos2d::CCNode*>& rows, float rowW);
    void buildHelpSubTab(std::vector<cocos2d::CCNode*>& rows, float rowW);
    cocos2d::CCNode* makeReportExportRow(float rowW);
    void buildOtherTab(std::vector<cocos2d::CCNode*>& rows, float rowW);

    cocos2d::CCNode* makeSectionHeader(StrKey titleKey, StrKey helpKey, float rowW);
    cocos2d::CCNode* makeInfoNote(const std::string& text, float rowW, cocos2d::ccColor3B color = {185, 200, 225});
    cocos2d::CCNode* makeToggleRow(
        StrKey labelKey,
        const char* settingId,
        bool value,
        bool enabled,
        StrKey helpKey,
        std::optional<bmi::core::SubsystemId> subId,
        float rowW,
        bool rebuildOnToggle = false
    );
    cocos2d::CCNode* makeNumericRow(
        StrKey labelKey,
        StrKey rangeKey,
        const std::string& initialText,
        bool enabled,
        StrKey helpKey,
        std::optional<bmi::core::SubsystemId> subId,
        float rowW,
        const std::string& filterChars,
        size_t maxChars,
        std::function<bool(const std::string&)> onTextChanged,
        std::function<void(int)> onStep
    );

    void onTabClicked(cocos2d::CCObject* sender);
    void onLangClicked(cocos2d::CCObject* sender);
    void onStatusBtnClicked(cocos2d::CCObject* sender);
    void onNotificationsBtnClicked(cocos2d::CCObject* sender);
    void onToggleClicked(cocos2d::CCObject* sender);
    void onHelpClicked(cocos2d::CCObject* sender);
    void onStepClicked(cocos2d::CCObject* sender);

    // Tests tab handlers
    void onTestSubTabClicked(cocos2d::CCObject* sender);
    void onProbeToggleClicked(cocos2d::CCObject*);
    void onWavePlayersClicked(cocos2d::CCObject* sender);
    void onWavePresetClicked(cocos2d::CCObject* sender);
    void onWaveDeliveryClicked(cocos2d::CCObject* sender);
    void onWaveArmClicked(cocos2d::CCObject*);
    void onLiveArmClicked(cocos2d::CCObject*);
    void onCopyTestLevelIdClicked(cocos2d::CCObject*);
    void onCopyTestListIdClicked(cocos2d::CCObject*);
    void onCopyReportClicked(cocos2d::CCObject*);
    void onSaveReportClicked(cocos2d::CCObject*);

    void onLiveTick(float dt);
    void refreshLiveStatusBar();

    float                    m_winW         = 420.f;
    float                    m_winH         = 280.f;
    int                      m_activeTab        = 0;
    int                      m_activeTestSubTab = 0;

    cocos2d::CCNode*         m_chromeNode   = nullptr;
    cocos2d::CCMenu*         m_tabMenu      = nullptr;
    geode::ScrollLayer*      m_scroll       = nullptr;
    cocos2d::CCLabelBMFont*  m_statusBarLbl = nullptr;
    cocos2d::CCLabelBMFont*  m_liveInputLbl = nullptr;
    cocos2d::CCLabelBMFont*  m_liveSyncLbl  = nullptr;
    cocos2d::CCLabelBMFont*  m_probeLiveLbl = nullptr;
    cocos2d::CCLabelBMFont*  m_waveLiveLbl  = nullptr;
    cocos2d::CCLabelBMFont*  m_liveTestLbl  = nullptr;

    std::vector<LiveDotBinding> m_liveDots;

    struct ToggleAction {
        std::string settingId;
        bool        rebuild = false;
    };
    struct HelpAction {
        StrKey                                titleKey;
        StrKey                                bodyKey;
        std::optional<bmi::core::SubsystemId> subId;
        std::string                           copyableLevelId;
        std::string                           copyableListId;
    };
    struct StepAction {
        std::function<void(int)> fn;
        int                      dir = 0;
    };

    std::vector<ToggleAction> m_toggleActions;
    std::vector<HelpAction>   m_helpActions;
    std::vector<StepAction>   m_stepActions;

    uint64_t m_lastStatusRev   = 0;
    uint64_t m_lastProbeRev    = 0;
    bool     m_wasProbeRunning = false;
    bool     m_wasWaveBusy     = false;
    bool     m_wasLiveBusy     = false;
    uint64_t m_lastLiveRev     = 0;
    uint8_t  m_lastNotifMask   = 0xFF;
};

} // namespace bmi::ui
