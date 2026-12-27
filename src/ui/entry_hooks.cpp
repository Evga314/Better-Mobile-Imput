#include "bmi_popup.hpp"
#include <Geode/Geode.hpp>
#include <Geode/binding/CCMenuItemSpriteExtra.hpp>
#include <Geode/modify/EditLevelLayer.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/ui/BasedButtonSprite.hpp>
#include <algorithm>
#include <climits>
#include <cmath>
#include <vector>

using namespace geode::prelude;

namespace {

CCMenuItemSpriteExtra* createBmiButton(CCObject* target, SEL_MenuHandler selector, float scale = 0.94f) {
    auto* lbl = CCLabelBMFont::create("BMI", "goldFont.fnt");
    lbl->setScale(0.56f);
    auto* spr = CircleButtonSprite::create(lbl, CircleBaseColor::Green, CircleBaseSize::Medium);
    spr->setScale(scale);
    auto* btn = CCMenuItemSpriteExtra::create(spr, target, selector);
    btn->setID("evga314.better_mobile_input/open-menu-btn");
    return btn;
}

void collectLeftColumnButtons(CCNode* node, const CCSize& win, std::vector<CCNode*>& out) {
    if (!node || !node->isVisible()) return;
    if (auto* item = typeinfo_cast<CCMenuItem*>(node)) {
        if (auto* parent = item->getParent()) {
            CCPoint worldPos = parent->convertToWorldSpace(item->getPosition());
            if (worldPos.x >= 5.f && worldPos.x <= 75.f &&
                worldPos.y >= win.height * 0.35f && worldPos.y <= win.height - 5.f) {
                out.push_back(item);
            }
        }
        return;
    }
    if (auto* children = node->getChildren()) {
        for (unsigned int i = 0; i < children->count(); ++i) {
            collectLeftColumnButtons(static_cast<CCNode*>(children->objectAtIndex(i)), win, out);
        }
    }
}

void attachButtonNow(
    CCNode* parent,
    const char* primaryMenuId,
    const char* fallbackMenuId,
    CCMenuItemSpriteExtra* btn,
    bool placeAtBottom,
    bool alignPauseLeftCol = false
) {
    if (!parent || !btn) return;
    if (parent->getChildByIDRecursive("evga314.better_mobile_input/open-menu-btn")) return;

    auto winSize = CCDirector::sharedDirector()->getWinSize();

    // Place BMI button in the LEFT column of PauseLayer so it never collides with RobTop's expandable Timewarp slider on the right
    if (alignPauseLeftCol) {
        if (CCNode* leftMenu = parent->getChildByIDRecursive("left-button-menu")) {
            if (leftMenu->getLayout()) {
                btn->setZOrder(100);
                leftMenu->addChild(btn);
                leftMenu->updateLayout();
                return;
            }
        }

        std::vector<CCNode*> colBtns;
        collectLeftColumnButtons(parent, winSize, colBtns);
        if (!colBtns.empty()) {
            float sumX = 0.f;
            float lowestBottomY = winSize.height;
            for (auto* item : colBtns) {
                CCPoint wp = item->getParent()->convertToWorldSpace(item->getPosition());
                float hh = item->getScaledContentSize().height * 0.5f;
                sumX += wp.x;
                lowestBottomY = std::min(lowestBottomY, wp.y - hh);
            }
            float colCenterX = sumX / static_cast<float>(colBtns.size());
            float btnHalfH   = btn->getScaledContentSize().height * 0.5f;
            float targetY    = std::max(btnHalfH + 12.f, lowestBottomY - btnHalfH - 8.f);
            CCPoint localPos = parent->convertToNodeSpace({colCenterX, targetY});

            auto* menu = CCMenu::create();
            menu->setID("evga314.better_mobile_input/pause-menu");
            menu->setPosition({0.f, 0.f});
            btn->setPosition(localPos);
            menu->addChild(btn);
            parent->addChild(menu, 10);
            return;
        }
    }

    CCNode* targetMenu = primaryMenuId ? parent->getChildByIDRecursive(primaryMenuId) : nullptr;
    if (!targetMenu && fallbackMenuId) targetMenu = parent->getChildByIDRecursive(fallbackMenuId);
    if (targetMenu) {
        if (placeAtBottom) {
            int minZ = INT_MAX, maxZ = INT_MIN;
            float firstY = 0.f, lastY = 0.f;
            int cnt = 0;
            if (auto* children = targetMenu->getChildren()) {
                for (unsigned int i = 0; i < children->count(); ++i) {
                    auto* ch = static_cast<CCNode*>(children->objectAtIndex(i));
                    if (!ch) continue;
                    int z = ch->getZOrder();
                    minZ = std::min(minZ, z);
                    maxZ = std::max(maxZ, z);
                    if (cnt == 0) firstY = ch->getPositionY();
                    lastY = ch->getPositionY();
                    cnt++;
                }
            }
            if (cnt >= 2) {
                btn->setZOrder((firstY >= lastY) ? (maxZ + 1) : (minZ - 1));
            } else if (auto* layout = typeinfo_cast<AxisLayout*>(targetMenu->getLayout())) {
                btn->setZOrder(layout->getAxisReverse() ? 10 : -10);
            } else {
                btn->setZOrder(10);
            }
        }
        targetMenu->addChild(btn);
        targetMenu->updateLayout();
        return;
    }

    auto* fallback = CCMenu::create();
    fallback->setID("evga314.better_mobile_input/fallback-menu");
    fallback->setPosition({winSize.width - 30.f, winSize.height - 150.f});
    fallback->addChild(btn);
    parent->addChild(fallback, 50);
}

void attachButtonDeferred(
    CCNode* parent,
    const char* primaryMenuId,
    const char* fallbackMenuId,
    SEL_MenuHandler selector,
    float scale,
    bool placeAtBottom,
    bool alignPauseLeftCol = false
) {
    Loader::get()->queueInMainThread([
        self = Ref(parent),
        pId = std::string(primaryMenuId ? primaryMenuId : ""),
        fId = std::string(fallbackMenuId ? fallbackMenuId : ""),
        selector, scale, placeAtBottom, alignPauseLeftCol
    ]() {
        if (!self || !self->getParent()) return;
        auto* btn = createBmiButton(self, selector, scale);
        attachButtonNow(
            self,
            pId.empty() ? nullptr : pId.c_str(),
            fId.empty() ? nullptr : fId.c_str(),
            btn, placeAtBottom, alignPauseLeftCol
        );
    });
}

} // namespace

class $modify(BmiPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        attachButtonDeferred(this, "left-button-menu", "right-button-menu", menu_selector(BmiPauseLayer::onOpenBmi), 0.88f, true, true);
    }
    void onOpenBmi(CCObject*) {
        if (auto* p = bmi::ui::BmiPopup::create(0)) p->show();
    }
};

class $modify(BmiLevelInfoLayer, LevelInfoLayer) {
    bool init(GJGameLevel* level, bool challenge) {
        if (!LevelInfoLayer::init(level, challenge)) return false;
        attachButtonDeferred(this, "left-side-menu", "right-side-menu", menu_selector(BmiLevelInfoLayer::onOpenBmi), 0.92f, true);
        return true;
    }
    void onOpenBmi(CCObject*) {
        if (auto* p = bmi::ui::BmiPopup::create(0)) p->show();
    }
};

class $modify(BmiEditLevelLayer, EditLevelLayer) {
    bool init(GJGameLevel* level) {
        if (!EditLevelLayer::init(level)) return false;
        attachButtonDeferred(this, "level-actions-menu", "folder-menu", menu_selector(BmiEditLevelLayer::onOpenBmi), 0.92f, true);
        return true;
    }
    void onOpenBmi(CCObject*) {
        if (auto* p = bmi::ui::BmiPopup::create(0)) p->show();
    }
};
