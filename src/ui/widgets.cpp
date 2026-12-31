#include "widgets.hpp"
#include <deque>
#include <cmath>
#include <Geode/ui/ScrollLayer.hpp>
#include <algorithm>
#include <sstream>
#include <vector>

using namespace geode::prelude;

namespace bmi::ui {

CCScale9Sprite* makeCleanPanel(
    const char* spriteName,
    CCSize size,
    ccColor3B color,
    GLubyte opacity,
    float innerScale
) {
    auto* spr = CCScale9Sprite::create(spriteName);
    if (!spr) return nullptr;

    // Prevent 9-slice cap overlap (which causes a dark center band on thin semi-transparent panels):
    // ensure the unscaled contentSize is always >= the source texture's native dimensions.
    CCSize orig = spr->getContentSize();
    float s = std::clamp(innerScale, 0.12f, 1.0f);
    if (orig.width > 1.f && (size.width / s) < orig.width) {
        s = std::min(s, size.width / orig.width);
    }
    if (orig.height > 1.f && (size.height / s) < orig.height) {
        s = std::min(s, size.height / orig.height);
    }
    s = std::clamp(s, 0.10f, 1.0f);

    spr->setContentSize({size.width / s, size.height / s});
    spr->setScale(s);
    spr->setColor(color);
    spr->setOpacity(opacity);
    return spr;
}

CCMenuItemSpriteExtra* makeCleanGdBtn(
    const std::string& text,
    float width,
    float height,
    const char* bgSprite,
    CCObject* target,
    SEL_MenuHandler selector,
    float fontScale,
    bool useHeaderFont,
    ccColor3B bgTint
) {
    // Render button sprite inside a clean container at real size so CCMenuItemSpriteExtra hit-box is exact
    auto* container = CCNode::create();
    container->setContentSize({width, height});

    auto* bg = CCScale9Sprite::create(bgSprite);
    CCSize orig = bg->getContentSize();
    float s = (height < 20.f || width < 44.f) ? 0.46f : 0.60f;
    if (orig.width > 1.f && (width / s) < orig.width) {
        s = std::min(s, width / orig.width);
    }
    if (orig.height > 1.f && (height / s) < orig.height) {
        s = std::min(s, height / orig.height);
    }
    s = std::clamp(s, 0.15f, 1.0f);
    bg->setContentSize({width / s, height / s});
    bg->setScale(s);
    if (bgTint.r != 255 || bgTint.g != 255 || bgTint.b != 255) {
        bg->setColor(bgTint);
    }
    bg->setPosition({width * 0.5f, height * 0.5f});
    container->addChild(bg, 0);

    std::string font;
    float fScale = fontScale;
    if (useHeaderFont) {
        font   = headerFont();
        fScale = fontScale * headerFontMul() * 1.08f;
    } else {
        font   = buttonFont();
        fScale = fontScale * buttonFontMul() * ((getLang() == Lang::RU) ? 1.18f : 1.12f);
    }

    auto* lbl = CCLabelBMFont::create(text.c_str(), font.c_str());
    lbl->setScale(fScale);
    float maxTextW = std::max(8.f, width - 10.f);
    float maxTextH = std::max(8.f, height * 0.62f);
    float curW = lbl->getContentSize().width  * lbl->getScaleX();
    float curH = lbl->getContentSize().height * lbl->getScaleY();
    float fit  = 1.f;
    if (curW > maxTextW && curW > 0.1f) fit = std::min(fit, maxTextW / curW);
    if (curH > maxTextH && curH > 0.1f) fit = std::min(fit, maxTextH / curH);
    if (fit < 1.f) {
        lbl->setScale(lbl->getScale() * fit);
    }
    lbl->setPosition({width * 0.5f, height * 0.5f + 0.5f});
    container->addChild(lbl, 1);

    return CCMenuItemSpriteExtra::create(container, target, selector);
}

CCMenuItemSpriteExtra* makeGdSettingsTabBtn(
    const std::string& text,
    float width,
    float height,
    bool active,
    CCObject* target,
    SEL_MenuHandler selector,
    float fontScale
) {
    // Authentic GD MoreOptionsLayer tab button using native ButtonSprite::create
    // at full 30 pt unscaled height (preserves thick white border & chunky rounded corners).
    const char* bgSprite = active ? "GJ_button_02.png" : "GJ_button_05.png";
    std::string font     = buttonFont();

    constexpr float kNativeH = 30.f;
    const float outerScale   = std::clamp(height / kNativeH, 0.55f, 1.0f);
    const float unscaledW    = width / outerScale;
    // ButtonSprite adds ~18 pt horizontal padding around the requested caption width
    const int   capW         = std::max(24, static_cast<int>(std::round(unscaledW - 18.f)));

    auto* spr = ButtonSprite::create(
        text.c_str(), capW, 0, std::clamp(fontScale * 1.95f, 0.60f, 0.92f),
        true, font.c_str(), bgSprite, kNativeH
    );
    if (!spr) {
        return makeCleanGdBtn(text, width, height, bgSprite, target, selector, fontScale, false);
    }

    // Enforce exact uniform tab width & clean label fit inside ButtonSprite
    if (spr->m_BGSprite) {
        spr->m_BGSprite->setContentSize({unscaledW, kNativeH});
        if (!active) {
            spr->m_BGSprite->setColor({218, 226, 240});
        }
    }
    spr->setContentSize({unscaledW, kNativeH});
    if (spr->m_BGSprite) {
        spr->m_BGSprite->setPosition({unscaledW * 0.5f, kNativeH * 0.5f});
    }
    if (spr->m_label) {
        float maxW = std::max(10.f, unscaledW - 16.f);
        float maxH = kNativeH * 0.62f;
        float curW = spr->m_label->getContentSize().width  * spr->m_label->getScaleX();
        float curH = spr->m_label->getContentSize().height * spr->m_label->getScaleY();
        float fit  = 1.f;
        if (curW > maxW && curW > 0.1f) fit = std::min(fit, maxW / curW);
        if (curH > maxH && curH > 0.1f) fit = std::min(fit, maxH / curH);
        if (fit < 1.f) spr->m_label->setScale(spr->m_label->getScale() * fit);
        spr->m_label->setPosition({unscaledW * 0.5f, kNativeH * 0.5f + 1.f});
    }
    spr->setScale(outerScale);

    return CCMenuItemSpriteExtra::create(spr, target, selector);
}

ccColor3B statusDotColor(const bmi::core::SubsystemStatus& st) {
    using Cap = bmi::core::Capability;
    using Rt  = bmi::core::RuntimeState;

    if (st.capability == Cap::Unsupported) return {235, 75, 75};   // Red: unsupported
    if (st.runtime == Rt::Off)             return {150, 155, 165}; // Gray: disabled by user
    if (st.runtime == Rt::Paused || st.runtime == Rt::Recovering) {
        return {245, 195, 65}; // Yellow: paused / acquiring
    }
    if (st.capability == Cap::Limited)     return {245, 195, 65};  // Yellow: active in limited/chained mode
    if (st.capability == Cap::Supported && st.runtime == Rt::Active) {
        return {80, 235, 110}; // Green: supported & active
    }
    return {150, 155, 165};
}

CCMenuItemSpriteExtra* makeGdInfoBtn(
    float targetSize,
    CCObject* target,
    SEL_MenuHandler selector
) {
    auto* spr = CCSprite::createWithSpriteFrameName("GJ_infoIcon_001.png");
    if (spr) {
        float baseDim = std::max(spr->getContentSize().width, spr->getContentSize().height);
        if (baseDim > 1.f) {
            spr->setScale(targetSize / baseDim);
        }
        return CCMenuItemSpriteExtra::create(spr, target, selector);
    }
    return makeCleanGdBtn("i", targetSize, targetSize, "GJ_button_04.png", target, selector, 0.44f, false);
}

CCSprite* makeStatusDot(const bmi::core::SubsystemStatus& st, float scale) {
    // Crisp white star with black outline from GD sprite sheet; tints cleanly to green/yellow/red/gray
    auto* spr = CCSprite::createWithSpriteFrameName("star_small01_001.png");
    if (!spr) spr = CCSprite::createWithSpriteFrameName("GJ_starsIcon_001.png");
    if (!spr) spr = CCSprite::createWithSpriteFrameName("d_circle_02_001.png");
    if (spr) {
        spr->setScale(scale);
        spr->setColor(statusDotColor(st));
    }
    return spr;
}

void updateStatusDot(CCSprite* dot, const bmi::core::SubsystemStatus& st) {
    if (!dot) return;
    dot->setColor(statusDotColor(st));
}

namespace {

// Advance by one full UTF-8 codepoint so multi-byte Cyrillic characters are never split
size_t nextUtf8Pos(const std::string& s, size_t pos) {
    if (pos >= s.size()) return s.size();
    unsigned char c = static_cast<unsigned char>(s[pos]);
    size_t step = 1;
    if ((c & 0xE0) == 0xC0)      step = 2;
    else if ((c & 0xF0) == 0xE0) step = 3;
    else if ((c & 0xF8) == 0xF0) step = 4;
    return std::min(s.size(), pos + step);
}

} // namespace

std::string wrapTextToWidth(const std::string& text, const std::string& fontFile, float fontScale, float maxWidth) {
    if (text.empty() || maxWidth <= 12.f) return text;

    auto* probe = CCLabelBMFont::create("", fontFile.c_str());
    if (!probe) return text;
    probe->setScale(fontScale);

    auto fits = [&](const std::string& candidate) -> bool {
        probe->setString(candidate.c_str());
        return (probe->getContentSize().width * fontScale) <= maxWidth;
    };

    std::string result;
    std::istringstream paragraphs(text);
    std::string para;
    bool firstPara = true;

    while (std::getline(paragraphs, para, '\n')) {
        if (!firstPara) result += '\n';
        firstPara = false;

        if (para.empty()) continue;

        std::vector<std::string> words;
        size_t i = 0;
        while (i < para.size()) {
            while (i < para.size() && para[i] == ' ') i++;
            size_t start = i;
            while (i < para.size() && para[i] != ' ') i++;
            if (i > start) words.push_back(para.substr(start, i - start));
        }

        std::string line;
        for (auto const& word : words) {
            std::string cand = line.empty() ? word : (line + " " + word);
            if (fits(cand)) {
                line = std::move(cand);
            } else {
                if (!line.empty()) {
                    result += line + '\n';
                    line.clear();
                }
                if (fits(word)) {
                    line = word;
                } else {
                    // Long token without spaces: split cleanly on UTF-8 codepoint boundaries
                    size_t pos = 0;
                    std::string chunk;
                    while (pos < word.size()) {
                        size_t nxt = nextUtf8Pos(word, pos);
                        std::string ch = word.substr(pos, nxt - pos);
                        if (!chunk.empty() && !fits(chunk + ch)) {
                            result += chunk + '\n';
                            chunk = ch;
                        } else {
                            chunk += ch;
                        }
                        pos = nxt;
                    }
                    line = chunk;
                }
            }
        }
        result += line;
    }

    return result;
}

CCLabelBMFont* makeWrappedBodyLabel(
    const std::string& text,
    float fontScale,
    float maxWidth,
    ccColor3B color,
    CCTextAlignment align
) {
    std::string font = bodyFont();
    float realScale  = fontScale * bodyFontMul();
    std::string wrapped = wrapTextToWidth(text, font, realScale, maxWidth);
    auto* lbl = CCLabelBMFont::create(wrapped.c_str(), font.c_str());
    lbl->setAlignment(align);
    lbl->setScale(realScale);
    lbl->setColor(color);
    return lbl;
}

namespace {

void tintLabelsRecursive(CCNode* node, ccColor3B color) {
    if (!node) return;
    if (auto* lbl = typeinfo_cast<CCLabelBMFont*>(node)) {
        lbl->setColor(color);
    }
    if (auto* children = node->getChildren()) {
        for (unsigned int i = 0; i < children->count(); ++i) {
            tintLabelsRecursive(static_cast<CCNode*>(children->objectAtIndex(i)), color);
        }
    }
}

} // namespace

void setTextInputDigitsColor(geode::TextInput* input, ccColor3B color) {
    if (!input) return;
    tintLabelsRecursive(input, color);
}

namespace {

constexpr int kRuToastTag = 0x424D4954; // 'BMIT'

struct QueuedRuToast {
    std::string             text;
    geode::NotificationIcon icon = geode::NotificationIcon::Info;
    float                   durationSec = 2.5f;
};

std::deque<QueuedRuToast> s_ruToastQueue;
std::string               s_activeRuToastText;

void renderRuToastNow(const std::string& text, geode::NotificationIcon icon, float durationSec);

class BmiToastNode : public cocos2d::CCNode {
public:
    static BmiToastNode* create() {
        auto* n = new BmiToastNode();
        if (n && n->init()) {
            n->autorelease();
            return n;
        }
        CC_SAFE_DELETE(n);
        return nullptr;
    }

    void onExit() override {
        if (!m_done) {
            m_done = true;
            this->setTag(0);
            s_activeRuToastText.clear();
            s_ruToastQueue.clear();
        }
        cocos2d::CCNode::onExit();
    }

    void onToastDone() {
        if (m_done) return;
        m_done = true;
        this->setTag(0);
        s_activeRuToastText.clear();
        if (!s_ruToastQueue.empty()) {
            QueuedRuToast next = std::move(s_ruToastQueue.front());
            s_ruToastQueue.pop_front();
            renderRuToastNow(next.text, next.icon, next.durationSec);
        }
    }

private:
    bool m_done = false;
};

void renderRuToastNow(const std::string& text, geode::NotificationIcon icon, float durationSec) {
    CCNode* host = OverlayManager::get();
    if (!host) host = CCDirector::sharedDirector()->getRunningScene();
    if (!host) {
        s_activeRuToastText.clear();
        s_ruToastQueue.clear();
        return;
    }

    auto win = CCDirector::sharedDirector()->getWinSize();
    float maxTextW = std::clamp(win.width * 0.64f, 180.f, 340.f);
    auto* lbl = makeWrappedBodyLabel(text, 0.62f, maxTextW, {245, 248, 255}, kCCTextAlignmentLeft);
    CCSize lblSz = lbl->getScaledContentSize();

    const char* iconFrame = "GJ_infoIcon_001.png";
    if (icon == NotificationIcon::Success)      iconFrame = "GJ_completesIcon_001.png";
    else if (icon == NotificationIcon::Warning) iconFrame = "exMark_001.png";
    else if (icon == NotificationIcon::Error)   iconFrame = "GJ_deleteIcon_001.png";

    CCSprite* iconSpr = CCSprite::createWithSpriteFrameName(iconFrame);
    float iconW = 0.f;
    if (iconSpr) {
        float baseDim = std::max(iconSpr->getContentSize().width, iconSpr->getContentSize().height);
        if (baseDim > 1.f) iconSpr->setScale(16.f / baseDim);
        iconW = 22.f;
    }

    float boxW = std::max(110.f, lblSz.width + iconW + 22.f);
    float boxH = std::max(26.f, lblSz.height + 12.f);

    auto* toast = BmiToastNode::create();
    if (!toast) return;
    toast->setTag(kRuToastTag);
    toast->setContentSize({boxW, boxH});
    toast->setAnchorPoint({0.5f, 0.5f});
    toast->setPosition({win.width * 0.5f, 30.f + boxH * 0.5f});

    auto* bg = makeCleanPanel("square02b_001.png", {boxW, boxH}, {10, 14, 22}, 215);
    bg->setPosition({boxW * 0.5f, boxH * 0.5f});
    toast->addChild(bg, 0);

    float contentStartX = 10.f;
    if (iconSpr) {
        iconSpr->setPosition({contentStartX + 8.f, boxH * 0.5f});
        toast->addChild(iconSpr, 1);
        contentStartX += iconW;
    }

    lbl->setAnchorPoint({0.f, 0.5f});
    lbl->setPosition({contentStartX, boxH * 0.5f});
    toast->addChild(lbl, 1);

    s_activeRuToastText = text;
    toast->setScale(0.92f);
    toast->runAction(CCSequence::create(
        CCEaseOut::create(CCScaleTo::create(0.14f, 1.0f), 2.f),
        CCDelayTime::create(std::max(0.5f, durationSec)),
        CCScaleTo::create(0.16f, 0.92f),
        CCCallFunc::create(toast, callfunc_selector(BmiToastNode::onToastDone)),
        CCRemoveSelf::create(),
        nullptr
    ));

    host->addChild(toast, 10000);
}

} // namespace

void showBmiToast(const std::string& text, geode::NotificationIcon icon, float durationSec) {
    if (text.empty()) return;

    // On EN (ASCII), native Geode Notification renders cleanly
    if (getLang() == Lang::EN) {
        if (auto* notif = Notification::create(text, icon, durationSec)) {
            notif->show();
        }
        return;
    }

    // On RU (Cyrillic), native Geode Notification uses bigFont.fnt which lacks Cyrillic glyphs.
    // Queue crisp matching toasts sequentially with our bundled SIL OFL Cyrillic font.
    CCNode* host = OverlayManager::get();
    if (!host) host = CCDirector::sharedDirector()->getRunningScene();
    if (!host) return;

    if (host->getChildByTag(kRuToastTag) != nullptr) {
        if (text == s_activeRuToastText) return;
        if (!s_ruToastQueue.empty() && s_ruToastQueue.back().text == text) return;
        if (s_ruToastQueue.size() < 5u) {
            s_ruToastQueue.push_back(QueuedRuToast{text, icon, durationSec});
        }
        return;
    }

    renderRuToastNow(text, icon, durationSec);
}


namespace {
geode::ScrollLayer* findParentScrollLayer(cocos2d::CCNode* node) {
    for (cocos2d::CCNode* p = node ? node->getParent() : nullptr; p != nullptr; p = p->getParent()) {
        if (auto* sl = geode::cast::typeinfo_cast<geode::ScrollLayer*>(p)) {
            return sl;
        }
    }
    return nullptr;
}

bool isTouchInScrollViewport(geode::ScrollLayer* scroll, cocos2d::CCTouch* touch) {
    if (!scroll || !touch) return true;
    cocos2d::CCPoint local = scroll->convertToNodeSpace(touch->getLocation());
    cocos2d::CCSize  sz    = scroll->getContentSize();
    return local.x >= 0.f && local.x <= sz.width && local.y >= 0.f && local.y <= sz.height;
}
} // namespace

ScrollFriendlyMenu* ScrollFriendlyMenu::create() {
    auto* ret = new ScrollFriendlyMenu();
    if (ret && ret->initWithArray(nullptr)) {
        ret->autorelease();
        return ret;
    }
    CC_SAFE_DELETE(ret);
    return nullptr;
}

bool ScrollFriendlyMenu::ccTouchBegan(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) {
    m_handedToScroll = false;
    m_scrollActive   = false;
    if (auto* scroll = findParentScrollLayer(this)) {
        if (!isTouchInScrollViewport(scroll, touch)) {
            return false;
        }
    }
    bool accepted = cocos2d::CCMenu::ccTouchBegan(touch, event);
    if (accepted && touch) {
        m_touchStartWorld = touch->getLocation();
    }
    return accepted;
}

void ScrollFriendlyMenu::ccTouchMoved(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) {
    if (m_handedToScroll) {
        if (m_scrollActive) {
            if (auto* scroll = findParentScrollLayer(this)) {
                static_cast<cocos2d::CCTouchDelegate*>(scroll)->ccTouchMoved(touch, event);
            }
        }
        return;
    }
    if (touch) {
        float dy = std::abs(touch->getLocation().y - m_touchStartWorld.y);
        if (dy > 7.0f) {
            if (auto* scroll = findParentScrollLayer(this)) {
                cocos2d::CCMenu::ccTouchCancelled(touch, event);
                m_handedToScroll = true;
                m_scrollActive   = static_cast<cocos2d::CCTouchDelegate*>(scroll)->ccTouchBegan(touch, event);
                return;
            }
        }
    }
    cocos2d::CCMenu::ccTouchMoved(touch, event);
}

void ScrollFriendlyMenu::ccTouchEnded(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) {
    if (m_handedToScroll) {
        if (m_scrollActive) {
            if (auto* scroll = findParentScrollLayer(this)) {
                static_cast<cocos2d::CCTouchDelegate*>(scroll)->ccTouchEnded(touch, event);
            }
        }
        m_handedToScroll = false;
        m_scrollActive   = false;
        return;
    }
    cocos2d::CCMenu::ccTouchEnded(touch, event);
}

void ScrollFriendlyMenu::ccTouchCancelled(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) {
    if (m_handedToScroll) {
        if (m_scrollActive) {
            if (auto* scroll = findParentScrollLayer(this)) {
                static_cast<cocos2d::CCTouchDelegate*>(scroll)->ccTouchCancelled(touch, event);
            }
        }
        m_handedToScroll = false;
        m_scrollActive   = false;
        return;
    }
    cocos2d::CCMenu::ccTouchCancelled(touch, event);
}


namespace {

class ScrollInputGuard : public cocos2d::CCNode, public cocos2d::CCTouchDelegate {
public:
    static ScrollInputGuard* create(geode::TextInput* input) {
        auto* ret = new ScrollInputGuard();
        if (ret && ret->init()) {
            ret->m_input = input;
            ret->autorelease();
            return ret;
        }
        CC_SAFE_DELETE(ret);
        return nullptr;
    }

    ~ScrollInputGuard() override {
        unregisterTouch();
    }

    void onEnter() override {
        cocos2d::CCNode::onEnter();
        this->scheduleOnce(schedule_selector(ScrollInputGuard::attachAfterEnter), 0.f);
    }

    void onExit() override {
        this->unscheduleAllSelectors();
        unregisterTouch();
        m_input = nullptr;
        cocos2d::CCNode::onExit();
    }

    bool ccTouchBegan(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override {
        (void)event;
        m_handedToScroll = false;
        m_scrollActive   = false;
        if (!touch || !m_input || !m_input->isVisible()) {
            return false;
        }
        if (auto* scroll = findParentScrollLayer(this)) {
            if (!isTouchInScrollViewport(scroll, touch)) {
                return false;
            }
        }
        cocos2d::CCPoint local = m_input->convertToNodeSpace(touch->getLocation());
        cocos2d::CCSize  sz    = m_input->getContentSize();
        if (local.x < 0.f || local.x > sz.width || local.y < 0.f || local.y > sz.height) {
            return false;
        }
        m_touchStartWorld = touch->getLocation();
        return true;
    }

    void ccTouchMoved(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override {
        if (m_handedToScroll) {
            if (m_scrollActive) {
                if (auto* scroll = findParentScrollLayer(this)) {
                    static_cast<cocos2d::CCTouchDelegate*>(scroll)->ccTouchMoved(touch, event);
                }
            }
            return;
        }
        if (touch) {
            float dy = std::abs(touch->getLocation().y - m_touchStartWorld.y);
            if (dy > 7.0f) {
                if (auto* scroll = findParentScrollLayer(this)) {
                    m_handedToScroll = true;
                    m_scrollActive   = static_cast<cocos2d::CCTouchDelegate*>(scroll)->ccTouchBegan(touch, event);
                    return;
                }
            }
        }
    }

    void ccTouchEnded(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override {
        if (m_handedToScroll) {
            if (m_scrollActive) {
                if (auto* scroll = findParentScrollLayer(this)) {
                    static_cast<cocos2d::CCTouchDelegate*>(scroll)->ccTouchEnded(touch, event);
                }
            }
            m_handedToScroll = false;
            m_scrollActive   = false;
            return;
        }
        if (touch && m_input && m_input->isVisible()) {
            cocos2d::CCPoint local = m_input->convertToNodeSpace(touch->getLocation());
            cocos2d::CCSize  sz    = m_input->getContentSize();
            constexpr float  kPad  = 8.f;
            if (local.x >= -kPad && local.x <= sz.width + kPad &&
                local.y >= -kPad && local.y <= sz.height + kPad) {
                m_input->focus();
            }
        }
    }

    void ccTouchCancelled(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override {
        if (m_handedToScroll) {
            if (m_scrollActive) {
                if (auto* scroll = findParentScrollLayer(this)) {
                    static_cast<cocos2d::CCTouchDelegate*>(scroll)->ccTouchCancelled(touch, event);
                }
            }
            m_handedToScroll = false;
            m_scrollActive   = false;
        }
    }

private:
    void attachAfterEnter(float) {
        if (m_registered || !m_input || !this->isRunning()) return;
        auto* disp = cocos2d::CCDirector::sharedDirector()->getTouchDispatcher();
        if (!disp) return;

        auto* inputDel = static_cast<cocos2d::CCTouchDelegate*>(m_input);
        auto* handler  = disp->findHandler(inputDel);
        if (!handler) return;

        int  prio     = handler->getPriority();
        bool swallows = true;
        if (auto* th = dynamic_cast<cocos2d::CCTargetedTouchHandler*>(handler)) {
            swallows = th->isSwallowsTouches();
        }

        // Place this guard immediately ahead of m_input at the exact same touch priority
        // so it intercepts drags on the input box without ever bleeding over popups on top.
        m_input->retain();
        disp->addTargetedDelegate(this, prio, true);
        disp->removeDelegate(inputDel);
        disp->addTargetedDelegate(inputDel, prio, swallows);
        m_input->release();
        m_registered = true;
    }

    void unregisterTouch() {
        if (!m_registered) return;
        if (auto* disp = cocos2d::CCDirector::sharedDirector()->getTouchDispatcher()) {
            disp->removeDelegate(this);
        }
        m_registered = false;
    }

    geode::TextInput* m_input           = nullptr;
    bool              m_registered      = false;
    bool              m_handedToScroll  = false;
    bool              m_scrollActive    = false;
    cocos2d::CCPoint  m_touchStartWorld = {0.f, 0.f};
};

} // namespace

void attachScrollFriendlyInputGuard(cocos2d::CCNode* parent, geode::TextInput* input, bool enabled) {
    if (!parent || !input || !enabled) return;
    if (auto* guard = ScrollInputGuard::create(input)) {
        parent->addChild(guard, 100);
    }
}

} // namespace bmi::ui
