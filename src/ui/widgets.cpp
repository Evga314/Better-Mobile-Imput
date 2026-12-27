#include "widgets.hpp"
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
    bool useHeaderFont
) {
    // Render button sprite inside a clean container at real size so CCMenuItemSpriteExtra hit-box is exact
    auto* container = CCNode::create();
    container->setContentSize({width, height});

    auto* bg = CCScale9Sprite::create(bgSprite);
    CCSize orig = bg->getContentSize();
    float s = (height < 28.f || width < 48.f) ? 0.45f : 0.60f;
    if (orig.width > 1.f && (width / s) < orig.width) {
        s = std::min(s, width / orig.width);
    }
    if (orig.height > 1.f && (height / s) < orig.height) {
        s = std::min(s, height / orig.height);
    }
    s = std::clamp(s, 0.15f, 1.0f);
    bg->setContentSize({width / s, height / s});
    bg->setScale(s);
    bg->setPosition({width * 0.5f, height * 0.5f});
    container->addChild(bg, 0);

    std::string font;
    float fScale = fontScale;
    if (useHeaderFont) {
        font   = headerFont();
        fScale = fontScale * headerFontMul();
    } else if (getLang() == Lang::RU) {
        // Use outlined Rubik-Black on RU buttons so they match native GD bigFont.fnt weight & size
        font   = headerFont();
        fScale = fontScale * 0.98f;
    } else {
        font   = "bigFont.fnt";
        fScale = fontScale * 0.85f;
    }

    auto* lbl = CCLabelBMFont::create(text.c_str(), font.c_str());
    lbl->setScale(fScale);
    float maxTextW = std::max(8.f, width - 10.f);
    float curW = lbl->getContentSize().width * lbl->getScaleX();
    if (curW > maxTextW && curW > 0.1f) {
        lbl->setScale(lbl->getScale() * (maxTextW / curW));
    }
    lbl->setPosition({width * 0.5f, height * 0.5f + 0.5f});
    container->addChild(lbl, 1);

    return CCMenuItemSpriteExtra::create(container, target, selector);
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
    // Render a crisp matching toast with our bundled SIL OFL Cyrillic font instead.
    CCNode* host = OverlayManager::get();
    if (!host) host = CCDirector::sharedDirector()->getRunningScene();
    if (!host) return;

    constexpr int kToastTag = 0x424D4954; // 'BMIT'
    while (auto* prev = host->getChildByTag(kToastTag)) {
        prev->removeFromParent();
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

    auto* toast = CCNode::create();
    toast->setTag(kToastTag);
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

    toast->setScale(0.92f);
    toast->runAction(CCSequence::create(
        CCEaseOut::create(CCScaleTo::create(0.14f, 1.0f), 2.f),
        CCDelayTime::create(std::max(0.5f, durationSec)),
        CCScaleTo::create(0.16f, 0.92f),
        CCRemoveSelf::create(),
        nullptr
    ));

    host->addChild(toast, 10000);
}

} // namespace bmi::ui
