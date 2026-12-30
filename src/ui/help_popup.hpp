#pragma once
#include "i18n.hpp"
#include "../core/status.hpp"
#include <Geode/ui/Popup.hpp>
#include <optional>
#include <string>
#include <vector>

namespace bmi::ui {

class HelpPopup : public geode::Popup {
public:
    static HelpPopup* create(
        const std::string& title,
        const std::string& description,
        std::optional<bmi::core::SubsystemId> subsystem = std::nullopt,
        std::string copyableLevelId = "",
        std::string copyableListId = ""
    );

protected:
    bool initWithContent(
        const std::string& title,
        const std::string& description,
        std::optional<bmi::core::SubsystemId> subsystem,
        std::string copyableLevelId,
        std::string copyableListId
    );
    void onCopyLevelId(cocos2d::CCObject*);
    void onCopyListId(cocos2d::CCObject*);
    void onOk(cocos2d::CCObject*);

    std::string m_copyableLevelId;
    std::string m_copyableListId;
};

class SystemStatusPopup : public geode::Popup {
public:
    static SystemStatusPopup* create();

protected:
    bool initStatus();
    void onOk(cocos2d::CCObject*);
};

class NotificationsPopup : public geode::Popup {
public:
    static NotificationsPopup* create();

protected:
    bool initNotifications();
    void onNotifToggle(cocos2d::CCObject* sender);
    void onOk(cocos2d::CCObject*);

    std::vector<const char*> m_settingIds;
};

} // namespace bmi::ui
