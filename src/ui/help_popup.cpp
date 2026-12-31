#include "help_popup.hpp"
#include "widgets.hpp"
#include "../bench/report_builder.hpp"
#include "../core/config.hpp"
#include <Geode/ui/ScrollLayer.hpp>
#include <algorithm>
#include <vector>

using namespace geode::prelude;

namespace bmi::ui {

namespace {

// Capitalize first ASCII or UTF-8 Cyrillic letter of a card body so "Heading: text" always reads cleanly
std::string capitalizeFirstUtf8(std::string s) {
    if (s.empty()) return s;
    unsigned char c0 = static_cast<unsigned char>(s[0]);
    if (c0 >= 'a' && c0 <= 'z') {
        s[0] = static_cast<char>(c0 - ('a' - 'A'));
        return s;
    }
    if (s.size() >= 2) {
        unsigned char c1 = static_cast<unsigned char>(s[1]);
        // UTF-8 Cyrillic lowercase:
        //   а..п: D0 B0 .. D0 BF -> А..П: D0 90 .. D0 9F
        //   р..я: D1 80 .. D1 8F -> Р..Я: D0 A0 .. D0 AF
        //   ё:    D1 91          -> Ё:    D0 81
        if (c0 == 0xD0 && c1 >= 0xB0 && c1 <= 0xBF) {
            s[1] = static_cast<char>(c1 - 0x20);
        } else if (c0 == 0xD1 && c1 >= 0x80 && c1 <= 0x8F) {
            s[0] = static_cast<char>(0xD0);
            s[1] = static_cast<char>(c1 + 0x20);
        } else if (c0 == 0xD1 && c1 == 0x91) {
            s[0] = static_cast<char>(0xD0);
            s[1] = static_cast<char>(0x81);
        }
    }
    return s;
}

} // namespace

HelpPopup* HelpPopup::create(
    const std::string& title,
    const std::string& description,
    std::optional<bmi::core::SubsystemId> subsystem,
    std::string copyableLevelId,
    std::string copyableListId
) {
    auto* ret = new HelpPopup();
    if (ret && ret->initWithContent(title, description, subsystem, std::move(copyableLevelId), std::move(copyableListId))) {
        ret->autorelease();
        return ret;
    }
    CC_SAFE_DELETE(ret);
    return nullptr;
}

bool HelpPopup::initWithContent(
    const std::string& title,
    const std::string& description,
    std::optional<bmi::core::SubsystemId> subsystem,
    std::string copyableLevelId,
    std::string copyableListId
) {
    m_copyableLevelId = std::move(copyableLevelId);
    m_copyableListId  = std::move(copyableListId);
    bool ru = (getLang() == Lang::RU);

    auto win = CCDirector::sharedDirector()->getWinSize();
    float w = std::clamp(win.width * 0.78f, 320.f, 456.f);
    float h = std::clamp(win.height * 0.80f, 214.f, 268.f);

    if (!Popup::init(w, h, "GJ_square01.png")) return false;

    auto hdrFont = headerFont();
    auto* titleLbl = CCLabelBMFont::create(title.c_str(), hdrFont.c_str());
    float titleScale = 0.56f * headerFontMul();
    titleLbl->setScale(titleScale);
    float maxTitleW = w - 64.f;
    if (titleLbl->getScaledContentSize().width > maxTitleW) {
        titleLbl->setScale(titleScale * (maxTitleW / titleLbl->getScaledContentSize().width));
    }
    titleLbl->setPosition({w * 0.5f, h - 22.f});
    m_mainLayer->addChild(titleLbl, 5);

    float scrollW = w - 28.f;
    float scrollH = h - 86.f;
    auto* panelBg = makeCleanPanel("square02b_001.png", {scrollW, scrollH}, {0, 0, 0}, 90);
    panelBg->setPosition({w * 0.5f, 46.f + scrollH * 0.5f});
    m_mainLayer->addChild(panelBg, 1);

    auto* scroll = ScrollLayer::create({scrollW - 10.f, scrollH - 8.f});
    scroll->ignoreAnchorPointForPosition(false);
    scroll->setAnchorPoint({0.5f, 0.5f});
    scroll->setPosition({w * 0.5f, 46.f + scrollH * 0.5f});
    m_mainLayer->addChild(scroll, 2);

    float contentW = scrollW - 16.f;
    std::vector<CCNode*> blocks;
    float totalH = 12.f;

    auto splitParagraphs = [](const std::string& text) {
        std::vector<std::string> out;
        size_t pos = 0;
        while (pos <= text.size()) {
            size_t next = text.find("\n\n", pos);
            std::string chunk = (next == std::string::npos) ? text.substr(pos) : text.substr(pos, next - pos);
            if (!chunk.empty()) out.push_back(std::move(chunk));
            if (next == std::string::npos) break;
            pos = next + 2;
        }
        return out;
    };

    auto parseHeading = [](const std::string& para, std::string& heading, std::string& body) -> bool {
        size_t nl = para.find('\n');
        std::string firstLine = (nl == std::string::npos) ? para : para.substr(0, nl);
        size_t colon = firstLine.find(':');
        if (colon == std::string::npos || colon == 0 || colon > 68) return false;
        if (colon + 1 < firstLine.size() && firstLine[colon + 1] == ':') return false;

        heading = firstLine.substr(0, colon);
        while (!heading.empty() && heading.back() == ' ') heading.pop_back();

        std::string restFirst = firstLine.substr(colon + 1);
        size_t startNonSpace = restFirst.find_first_not_of(' ');
        restFirst = (startNonSpace == std::string::npos) ? "" : restFirst.substr(startNonSpace);

        if (nl != std::string::npos) {
            std::string tail = para.substr(nl + 1);
            body = restFirst.empty() ? tail : (restFirst + "\n" + tail);
        } else {
            body = restFirst;
        }
        body = capitalizeFirstUtf8(std::move(body));
        return !heading.empty() && !body.empty();
    };

    // Dynamic copyable test level card at the very top
    if (!m_copyableLevelId.empty() || !m_copyableListId.empty()) {
        auto* hintLbl = makeWrappedBodyLabel(tr(StrKey::LblTestLevelCard), 0.64f, contentW - 20.f, {255, 225, 115}, kCCTextAlignmentCenter);
        hintLbl->setAnchorPoint({0.5f, 1.f});

        float cardW = contentW - 4.f;
        float cardH = 12.f + hintLbl->getScaledContentSize().height + 34.f;

        auto* card = CCNode::create();
        card->setContentSize({cardW, cardH});
        card->setAnchorPoint({0.f, 1.f});

        auto* bg = makeCleanPanel("square02b_001.png", {cardW, cardH}, {18, 34, 56}, 165);
        bg->setPosition({cardW * 0.5f, cardH * 0.5f});
        card->addChild(bg, 0);

        hintLbl->setPosition({cardW * 0.5f, cardH - 6.f});
        card->addChild(hintLbl, 1);

        auto* idMenu = ScrollFriendlyMenu::create();
        idMenu->setPosition({0.f, 0.f});
        card->addChild(idMenu, 2);

        bool twoLevels = (!m_copyableLevelId.empty() && !m_copyableListId.empty() && m_copyableListId != "2822551");
        std::string lvlLabel = twoLevels
            ? ("1P: " + m_copyableLevelId)
            : ((ru ? "ID уровня: " : "Level ID: ") + m_copyableLevelId);
        std::string lstLabel = twoLevels
            ? ("2P: " + m_copyableListId)
            : ((ru ? "ID листа: " : "List ID: ") + m_copyableListId);

        bool hasBoth = (!m_copyableLevelId.empty() && !m_copyableListId.empty());
        if (hasBoth) {
            float gap  = 8.f;
            float btnW = (cardW - 16.f - gap) * 0.5f;
            auto* lvlBtn = makeCleanGdBtn(
                lvlLabel, btnW, 24.f, "GJ_button_04.png",
                this, menu_selector(HelpPopup::onCopyLevelId), 0.39f, false
            );
            lvlBtn->setPosition({8.f + btnW * 0.5f, 17.f});
            idMenu->addChild(lvlBtn);

            auto* lstBtn = makeCleanGdBtn(
                lstLabel, btnW, 24.f, "GJ_button_04.png",
                this, menu_selector(HelpPopup::onCopyListId), 0.39f, false
            );
            lstBtn->setPosition({8.f + btnW * 1.5f + gap, 17.f});
            idMenu->addChild(lstBtn);
        } else if (!m_copyableLevelId.empty()) {
            auto* idBtn = makeCleanGdBtn(
                lvlLabel, std::min(cardW - 24.f, 206.f), 24.f, "GJ_button_04.png",
                this, menu_selector(HelpPopup::onCopyLevelId), 0.41f, false
            );
            idBtn->setPosition({cardW * 0.5f, 17.f});
            idMenu->addChild(idBtn);
        } else {
            auto* lstBtn = makeCleanGdBtn(
                lstLabel, std::min(cardW - 24.f, 206.f), 24.f, "GJ_button_04.png",
                this, menu_selector(HelpPopup::onCopyListId), 0.41f, false
            );
            lstBtn->setPosition({cardW * 0.5f, 17.f});
            idMenu->addChild(lstBtn);
        }

        blocks.push_back(card);
        totalH += cardH + 10.f;
    }

    auto paragraphs = splitParagraphs(description);
    for (size_t pi = 0; pi < paragraphs.size(); ++pi) {
        std::string heading, body;
        bool hasHeading = (pi > 0) && parseHeading(paragraphs[pi], heading, body);

        if (!hasHeading) {
            auto* lbl = makeWrappedBodyLabel(paragraphs[pi], 0.68f, contentW - 8.f, {242, 246, 255});
            lbl->setAnchorPoint({0.f, 1.f});
            blocks.push_back(lbl);
            totalH += lbl->getScaledContentSize().height + 10.f;
            continue;
        }

        bool isTech = (heading == "Technical" || heading == "Технически");
        bool isWarn = (heading == "Warning" || heading == "Внимание");

        ccColor3B hdrColor  = isTech ? ccColor3B{130, 210, 255}
                            : isWarn ? ccColor3B{255, 180, 85}
                                     : ccColor3B{255, 222, 110};
        ccColor3B bodyColor = isTech ? ccColor3B{205, 220, 240}
                            : isWarn ? ccColor3B{255, 236, 208}
                                     : ccColor3B{236, 241, 250};
        ccColor3B panelTint = isTech ? ccColor3B{14, 24, 42}
                            : isWarn ? ccColor3B{48, 28, 16}
                                     : ccColor3B{20, 30, 48};
        GLubyte panelAlpha  = isTech ? 150 : 125;

        float cardW = contentW - 4.f;
        float textW = cardW - 14.f;

        auto* hdrLbl = makeWrappedBodyLabel(heading, 0.70f, textW, hdrColor);
        hdrLbl->setAnchorPoint({0.f, 1.f});

        auto* bodyLbl = makeWrappedBodyLabel(body, isTech ? 0.62f : 0.66f, textW, bodyColor);
        bodyLbl->setAnchorPoint({0.f, 1.f});

        float cardH = 12.f + hdrLbl->getScaledContentSize().height + 3.f
                           + bodyLbl->getScaledContentSize().height;

        auto* card = CCNode::create();
        card->setContentSize({cardW, cardH});
        card->setAnchorPoint({0.f, 1.f});

        auto* bg = makeCleanPanel("square02b_001.png", {cardW, cardH}, panelTint, panelAlpha);
        bg->setPosition({cardW * 0.5f, cardH * 0.5f});
        card->addChild(bg, 0);

        float y = cardH - 6.f;
        hdrLbl->setPosition({7.f, y});
        card->addChild(hdrLbl, 1);
        y -= hdrLbl->getScaledContentSize().height + 3.f;

        bodyLbl->setPosition({7.f, y});
        card->addChild(bodyLbl, 1);

        blocks.push_back(card);
        totalH += cardH + 8.f;
    }

    if (subsystem.has_value()) {
        auto st = bmi::core::StatusRegistry::get().getStatus(*subsystem);
        std::string capLine = std::string(tr(StrKey::LblCapability)) + " " + trCapability(st.capability);
        if (!st.capDetail.empty()) capLine += "\n  " + st.capDetail;

        std::string rtLine = std::string(tr(StrKey::LblRuntimeState)) + " " + trRuntimeState(st.runtime);
        if (!st.runtimeDetail.empty()) rtLine += "\n  " + st.runtimeDetail;

        auto* subName = makeWrappedBodyLabel(trSubsystem(*subsystem), 0.70f, contentW - 16.f, {255, 225, 110});
        subName->setAnchorPoint({0.f, 1.f});
        auto* capLbl = makeWrappedBodyLabel(capLine, 0.62f, contentW - 16.f, statusDotColor(st));
        capLbl->setAnchorPoint({0.f, 1.f});
        auto* rtLbl = makeWrappedBodyLabel(rtLine, 0.62f, contentW - 16.f, {215, 225, 240});
        rtLbl->setAnchorPoint({0.f, 1.f});

        float cardH = 16.f + subName->getScaledContentSize().height + 5.f
                           + capLbl->getScaledContentSize().height + 5.f
                           + rtLbl->getScaledContentSize().height;

        auto* card = CCNode::create();
        card->setContentSize({contentW - 4.f, cardH});
        card->setAnchorPoint({0.f, 1.f});

        auto* bg = makeCleanPanel("square02b_001.png", {contentW - 4.f, cardH}, {18, 28, 46}, 140);
        bg->setPosition({(contentW - 4.f) * 0.5f, cardH * 0.5f});
        card->addChild(bg, 0);

        float y = cardH - 8.f;
        subName->setPosition({8.f, y});
        card->addChild(subName, 1);
        y -= subName->getScaledContentSize().height + 5.f;

        capLbl->setPosition({8.f, y});
        card->addChild(capLbl, 1);
        y -= capLbl->getScaledContentSize().height + 5.f;

        rtLbl->setPosition({8.f, y});
        card->addChild(rtLbl, 1);

        blocks.push_back(card);
        totalH += cardH + 8.f;
    }

    float finalH = std::max(scrollH - 8.f, totalH);
    scroll->m_contentLayer->setContentSize({scrollW - 10.f, finalH});
    float curY = finalH - 6.f;
    for (auto* blk : blocks) {
        blk->setPosition({4.f, curY});
        scroll->m_contentLayer->addChild(blk);
        curY -= blk->getScaledContentSize().height + 10.f;
    }
    scroll->scrollToTop();

    auto* okBtn = makeCleanGdBtn(tr(StrKey::BtnOk), 74.f, 26.f, "GJ_button_01.png", this, menu_selector(HelpPopup::onOk), 0.50f, false);
    okBtn->setPosition({w * 0.5f, 24.f});
    m_buttonMenu->addChild(okBtn);

    return true;
}

void HelpPopup::onCopyLevelId(CCObject*) {
    if (m_copyableLevelId.empty()) return;
    geode::utils::clipboard::write(m_copyableLevelId);
    bool ru = (getLang() == Lang::RU);
    std::string msg = ru
        ? ("ID уровня " + m_copyableLevelId + " скопирован в буфер")
        : ("Level ID " + m_copyableLevelId + " copied to clipboard");
    showBmiToast(msg, NotificationIcon::Success, 2.5f);
}

void HelpPopup::onCopyListId(CCObject*) {
    if (m_copyableListId.empty()) return;
    geode::utils::clipboard::write(m_copyableListId);
    if (m_copyableListId == "2822551") {
        showBmiToast(tr(StrKey::NotifListIdCopied), NotificationIcon::Success, 2.5f);
    } else {
        bool ru = (getLang() == Lang::RU);
        std::string msg = ru
            ? ("ID уровня (2P) " + m_copyableListId + " скопирован в буфер")
            : ("2P Level ID " + m_copyableListId + " copied to clipboard");
        showBmiToast(msg, NotificationIcon::Success, 2.5f);
    }
}

void HelpPopup::onOk(CCObject*) {
    this->onClose(nullptr);
}

// ==============================================================================
// SystemStatusPopup (full two-layer Capability + RuntimeState overview)
// ==============================================================================

SystemStatusPopup* SystemStatusPopup::create() {
    auto* ret = new SystemStatusPopup();
    if (ret && ret->initStatus()) {
        ret->autorelease();
        return ret;
    }
    CC_SAFE_DELETE(ret);
    return nullptr;
}

bool SystemStatusPopup::initStatus() {
    auto win = CCDirector::sharedDirector()->getWinSize();
    float w = std::clamp(win.width * 0.80f, 340.f, 445.f);
    float h = std::clamp(win.height * 0.84f, 235.f, 290.f);

    if (!Popup::init(w, h, "GJ_square01.png")) return false;

    auto hdrFont = headerFont();
    auto* titleLbl = CCLabelBMFont::create(tr(StrKey::StatusPopupTitle), hdrFont.c_str());
    float titleScale = 0.56f * headerFontMul();
    titleLbl->setScale(titleScale);
    float maxTitleW = w - 64.f;
    if (titleLbl->getScaledContentSize().width > maxTitleW && titleLbl->getScaledContentSize().width > 0.1f) {
        titleLbl->setScale(titleScale * (maxTitleW / titleLbl->getScaledContentSize().width));
    }
    titleLbl->setPosition({w * 0.5f, h - 22.f});
    m_mainLayer->addChild(titleLbl, 5);

    auto dev = bmi::bench::collectDeviceInfo();
    std::string devStr = dev.manufacturer + " " + dev.model +
                         " | Android " + dev.androidRelease +
                         " (API " + std::to_string(dev.apiLevel) + ") | " + dev.socPlatform;
    auto* devLbl = makeWrappedBodyLabel(devStr, 0.62f, w - 34.f, {195, 220, 255}, kCCTextAlignmentCenter);
    devLbl->setPosition({w * 0.5f, h - 42.f});
    m_mainLayer->addChild(devLbl, 5);

    float scrollW = w - 26.f;
    float scrollH = h - 100.f;
    auto* panelBg = makeCleanPanel("square02b_001.png", {scrollW, scrollH}, {0, 0, 0}, 95);
    panelBg->setPosition({w * 0.5f, 44.f + scrollH * 0.5f});
    m_mainLayer->addChild(panelBg, 1);

    auto* scroll = ScrollLayer::create({scrollW - 8.f, scrollH - 8.f});
    scroll->ignoreAnchorPointForPosition(false);
    scroll->setAnchorPoint({0.5f, 0.5f});
    scroll->setPosition({w * 0.5f, 44.f + scrollH * 0.5f});
    m_mainLayer->addChild(scroll, 2);

    auto snap = bmi::core::StatusRegistry::get().snapshotAll();
    float cardW = scrollW - 14.f;
    std::vector<CCNode*> cards;
    float totalH = 10.f;

    for (size_t i = 0; i < bmi::core::kSubsystemCount; ++i) {
        auto id = static_cast<bmi::core::SubsystemId>(i);
        auto const& st = snap[i];

        auto* nameLbl = makeWrappedBodyLabel(trSubsystem(id), 0.68f, cardW - 28.f, {255, 255, 255});
        nameLbl->setAnchorPoint({0.f, 1.f});

        std::string capTxt = std::string(tr(StrKey::LblCapability)) + " " + trCapability(st.capability);
        if (!st.capDetail.empty()) capTxt += " - " + st.capDetail;
        auto* capLbl = makeWrappedBodyLabel(capTxt, 0.64f, cardW - 22.f, statusDotColor(st));
        capLbl->setAnchorPoint({0.f, 1.f});

        std::string rtTxt = std::string(tr(StrKey::LblRuntimeState)) + " " + trRuntimeState(st.runtime);
        if (!st.runtimeDetail.empty()) rtTxt += " - " + st.runtimeDetail;
        auto* rtLbl = makeWrappedBodyLabel(rtTxt, 0.64f, cardW - 22.f, {205, 215, 232});
        rtLbl->setAnchorPoint({0.f, 1.f});

        float cardH = 14.f + nameLbl->getScaledContentSize().height + 3.f
                           + capLbl->getScaledContentSize().height + 3.f
                           + rtLbl->getScaledContentSize().height;

        auto* card = CCNode::create();
        card->setContentSize({cardW, cardH});
        card->setAnchorPoint({0.f, 1.f});

        auto* bg = makeCleanPanel("square02b_001.png", {cardW, cardH}, {22, 32, 52}, 135);
        bg->setPosition({cardW * 0.5f, cardH * 0.5f});
        card->addChild(bg, 0);

        float y = cardH - 6.f;
        if (auto* dot = makeStatusDot(st, 0.56f)) {
            dot->setPosition({11.f, y - nameLbl->getScaledContentSize().height * 0.5f});
            card->addChild(dot, 2);
        }
        nameLbl->setPosition({20.f, y});
        card->addChild(nameLbl, 1);
        y -= nameLbl->getScaledContentSize().height + 3.f;

        capLbl->setPosition({10.f, y});
        card->addChild(capLbl, 1);
        y -= capLbl->getScaledContentSize().height + 3.f;

        rtLbl->setPosition({10.f, y});
        card->addChild(rtLbl, 1);

        cards.push_back(card);
        totalH += cardH + 6.f;
    }

    float finalH = std::max(scrollH - 8.f, totalH);
    scroll->m_contentLayer->setContentSize({scrollW - 8.f, finalH});
    float curY = finalH - 5.f;
    for (auto* c : cards) {
        c->setPosition({3.f, curY});
        scroll->m_contentLayer->addChild(c);
        curY -= c->getScaledContentSize().height + 6.f;
    }
    scroll->scrollToTop();

    auto* okBtn = makeCleanGdBtn(tr(StrKey::BtnOk), 78.f, 25.f, "GJ_button_01.png", this, menu_selector(SystemStatusPopup::onOk), 0.48f, false);
    okBtn->setPosition({w * 0.5f, 22.f});
    m_buttonMenu->addChild(okBtn);

    return true;
}

void SystemStatusPopup::onOk(CCObject*) {
    this->onClose(nullptr);
}

// ==============================================================================
// NotificationsPopup (granular toggle list for warning notifications)
// ==============================================================================

NotificationsPopup* NotificationsPopup::create() {
    auto* ret = new NotificationsPopup();
    if (ret && ret->initNotifications()) {
        ret->autorelease();
        return ret;
    }
    CC_SAFE_DELETE(ret);
    return nullptr;
}

bool NotificationsPopup::initNotifications() {
    auto win = CCDirector::sharedDirector()->getWinSize();
    float w = std::clamp(win.width * 0.78f, 330.f, 430.f);
    float h = std::clamp(win.height * 0.80f, 228.f, 275.f);

    if (!Popup::init(w, h, "GJ_square01.png")) return false;

    auto hdrFont = headerFont();
    auto* titleLbl = CCLabelBMFont::create(tr(StrKey::NotifPopupTitle), hdrFont.c_str());
    float titleScale = 0.56f * headerFontMul();
    titleLbl->setScale(titleScale);
    float maxTitleW = w - 64.f;
    if (titleLbl->getScaledContentSize().width > maxTitleW && titleLbl->getScaledContentSize().width > 0.1f) {
        titleLbl->setScale(titleScale * (maxTitleW / titleLbl->getScaledContentSize().width));
    }
    titleLbl->setPosition({w * 0.5f, h - 21.f});
    m_mainLayer->addChild(titleLbl, 5);

    auto* subLbl = makeWrappedBodyLabel(tr(StrKey::NotifPopupSub), 0.60f, w - 34.f, {195, 220, 255}, kCCTextAlignmentCenter);
    subLbl->setPosition({w * 0.5f, h - 41.f});
    m_mainLayer->addChild(subLbl, 5);

    float scrollW = w - 26.f;
    float scrollH = h - 98.f;
    auto* panelBg = makeCleanPanel("square02b_001.png", {scrollW, scrollH}, {0, 0, 0}, 95);
    panelBg->setPosition({w * 0.5f, 43.f + scrollH * 0.5f});
    m_mainLayer->addChild(panelBg, 1);

    auto* scroll = ScrollLayer::create({scrollW - 8.f, scrollH - 8.f});
    scroll->ignoreAnchorPointForPosition(false);
    scroll->setAnchorPoint({0.5f, 0.5f});
    scroll->setPosition({w * 0.5f, 43.f + scrollH * 0.5f});
    m_mainLayer->addChild(scroll, 2);

    auto& cfg = bmi::core::Config::get();
    struct RowSpec {
        const char* settingId;
        StrKey      titleKey;
        StrKey      descKey;
        bool        value;
    };
    const RowSpec items[4] = {
        { "notify-desync",       StrKey::NotifOptDriftTitle,    StrKey::NotifOptDriftDesc,    cfg.notifyDesync.load() },
        { "notify-sim-resync",   StrKey::NotifOptResyncTitle,   StrKey::NotifOptResyncDesc,   cfg.notifySimResync.load() },
        { "notify-tps-mismatch", StrKey::NotifOptTpsTitle,      StrKey::NotifOptTpsDesc,      cfg.notifyTpsMismatch.load() },
        { "notify-fallback",     StrKey::NotifOptFallbackTitle, StrKey::NotifOptFallbackDesc, cfg.notifyFallback.load() },
    };

    m_settingIds.clear();
    float cardW = scrollW - 14.f;
    std::vector<CCNode*> cards;
    float totalH = 10.f;

    for (int i = 0; i < 4; ++i) {
        auto const& it = items[i];
        float textW = cardW - 50.f;

        auto* tLbl = makeWrappedBodyLabel(tr(it.titleKey), 0.66f, textW, {245, 248, 255});
        tLbl->setAnchorPoint({0.f, 1.f});
        auto* dLbl = makeWrappedBodyLabel(tr(it.descKey), 0.61f, textW, {185, 205, 232});
        dLbl->setAnchorPoint({0.f, 1.f});

        float cardH = std::max(38.f, 12.f + tLbl->getScaledContentSize().height + 3.f + dLbl->getScaledContentSize().height);
        auto* card = CCNode::create();
        card->setContentSize({cardW, cardH});
        card->setAnchorPoint({0.f, 1.f});

        auto* bg = makeCleanPanel("square02b_001.png", {cardW, cardH}, {22, 32, 52}, 135);
        bg->setPosition({cardW * 0.5f, cardH * 0.5f});
        card->addChild(bg, 0);

        float y = cardH - 6.f;
        tLbl->setPosition({9.f, y});
        card->addChild(tLbl, 1);
        y -= tLbl->getScaledContentSize().height + 3.f;
        dLbl->setPosition({9.f, y});
        card->addChild(dLbl, 1);

        auto* menu = ScrollFriendlyMenu::create();
        menu->setPosition({0.f, 0.f});
        card->addChild(menu, 2);

        auto* offSpr = CCSprite::createWithSpriteFrameName("GJ_checkOff_001.png");
        auto* onSpr  = CCSprite::createWithSpriteFrameName("GJ_checkOn_001.png");
        offSpr->setScale(0.68f);
        onSpr->setScale(0.68f);

        int idx = static_cast<int>(m_settingIds.size());
        m_settingIds.push_back(it.settingId);
        auto* tog = CCMenuItemToggler::create(offSpr, onSpr, this, menu_selector(NotificationsPopup::onNotifToggle));
        tog->toggle(it.value);
        tog->setTag(idx);
        tog->setPosition({cardW - 18.f, cardH * 0.5f});
        menu->addChild(tog);

        cards.push_back(card);
        totalH += cardH + 6.f;
    }

    float finalH = std::max(scrollH - 8.f, totalH);
    scroll->m_contentLayer->setContentSize({scrollW - 8.f, finalH});
    float curY = finalH - 5.f;
    for (auto* c : cards) {
        c->setPosition({3.f, curY});
        scroll->m_contentLayer->addChild(c);
        curY -= c->getScaledContentSize().height + 6.f;
    }
    scroll->scrollToTop();

    auto* okBtn = makeCleanGdBtn(tr(StrKey::BtnOk), 78.f, 25.f, "GJ_button_01.png", this, menu_selector(NotificationsPopup::onOk), 0.48f, false);
    okBtn->setPosition({w * 0.5f, 22.f});
    m_buttonMenu->addChild(okBtn);

    return true;
}

void NotificationsPopup::onNotifToggle(CCObject* sender) {
    auto* tog = typeinfo_cast<CCMenuItemToggler*>(sender);
    if (!tog) return;
    int idx = tog->getTag();
    if (idx < 0 || static_cast<size_t>(idx) >= m_settingIds.size()) return;
    bool newVal = !tog->isToggled();
    Mod::get()->setSettingValue<bool>(m_settingIds[static_cast<size_t>(idx)], newVal);
}

void NotificationsPopup::onOk(CCObject*) {
    this->onClose(nullptr);
}

} // namespace bmi::ui
