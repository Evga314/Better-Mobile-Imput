#include "bmi_popup.hpp"
#include "help_popup.hpp"
#include "sensor_probe_popup.hpp"
#include "widgets.hpp"
#include "../bench/report_builder.hpp"
#include "../bench/live_runner.hpp"
#include "../bench/sensor_probe.hpp"
#include "../core/config.hpp"
#include "../core/limits.hpp"
#include "../physics/custom_tps.hpp"
#include "../platform/android/touch_bridge.hpp"
#include "../sync/frame_pacer.hpp"

#include <Geode/Geode.hpp>
#include <Geode/ui/Notification.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace geode::prelude;

namespace bmi::ui {

namespace {

std::string fmtFloat(double v, int decimals) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.*f", decimals, v);
    return buf;
}

bool parseIntStrict(const std::string& s, int64_t& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    long long v = std::strtoll(s.c_str(), &end, 10);
    if (!end || *end != '\0') return false;
    out = static_cast<int64_t>(v);
    return true;
}

bool parseDoubleStrict(const std::string& s, double& out) {
    if (s.empty()) return false;
    std::string norm = s;
    std::replace(norm.begin(), norm.end(), ',', '.');
    char* end = nullptr;
    double v = std::strtod(norm.c_str(), &end);
    if (!end || *end != '\0' || !std::isfinite(v)) return false;
    out = v;
    return true;
}

ccColor3B verdictColor(bmi::bench::ProbeVerdict v) {
    switch (v) {
        case bmi::bench::ProbeVerdict::Perfect: return {70, 240, 235};
        case bmi::bench::ProbeVerdict::Green:   return {90, 235, 115};
        case bmi::bench::ProbeVerdict::Yellow: return {250, 200, 70};
        case bmi::bench::ProbeVerdict::Red:    return {240, 85, 85};
        default:                               return {210, 215, 225};
    }
}

const char* verdictLabel(bmi::bench::ProbeVerdict v) {
    bool ru = (getLang() == Lang::RU);
    switch (v) {
        case bmi::bench::ProbeVerdict::None:    return "N/A";
        case bmi::bench::ProbeVerdict::Perfect: return ru ? "ИДЕАЛЬНО" : "PERFECT";
        case bmi::bench::ProbeVerdict::Green:   return ru ? "ОТЛИЧНО" : "PASS (GOOD)";
        case bmi::bench::ProbeVerdict::Yellow:  return ru ? "ВНИМАНИЕ" : "WARN (MODERATE)";
        case bmi::bench::ProbeVerdict::Red:     return ru ? "ПРОБЛЕМА" : "ISSUE";
    }
    return "N/A";
}

uint8_t currentNotifMask() {
    auto& cfg = bmi::core::Config::get();
    uint8_t m = 0;
    if (cfg.notifyDesync.load(std::memory_order_relaxed))      m |= 1u << 0;
    if (cfg.notifySimResync.load(std::memory_order_relaxed))   m |= 1u << 1;
    if (cfg.notifyTpsMismatch.load(std::memory_order_relaxed)) m |= 1u << 2;
    if (cfg.notifyFallback.load(std::memory_order_relaxed))    m |= 1u << 3;
    return m;
}

int s_savedTestSubTab = 0;

} // namespace

BmiPopup* BmiPopup::create(int initialTab) {
    auto* ret = new BmiPopup();
    if (ret && ret->initBmi(initialTab)) {
        ret->autorelease();
        return ret;
    }
    CC_SAFE_DELETE(ret);
    return nullptr;
}

bool BmiPopup::initBmi(int initialTab) {
    auto win = CCDirector::sharedDirector()->getWinSize();
    // Adaptive sizing for both wide 20:9 phones and narrow 4:3 / 16:10 tablets:
    // keeps horizontal margin >= vertical margin on every aspect ratio.
    float maxWByMargin = win.width - std::max(54.f, win.width * 0.105f);
    m_winW = std::clamp(maxWByMargin, 356.f, 548.f);
    float maxHByAspect = m_winW * 0.685f;
    m_winH = std::clamp(std::min(win.height * 0.91f, maxHByAspect), 248.f, 292.f);
    m_activeTab = std::clamp(initialTab, 0, 4);

    if (!Popup::init(m_winW, m_winH, "GJ_square01.png")) return false;

    m_lastStatusRev   = bmi::core::StatusRegistry::get().revision();
    m_lastProbeRev    = bmi::bench::SensorProbe::get().resultRevision();
    m_wasProbeRunning = bmi::bench::SensorProbe::get().isRunning();
    m_wasWaveBusy     = bmi::bench::WaveRunner::get().isBusy();
    m_wasLiveBusy     = bmi::bench::LiveRunner::get().isBusy();
    m_lastLiveRev     = bmi::bench::LiveRunner::get().resultRevision();
    m_activeTestSubTab = std::clamp(s_savedTestSubTab, 0, 3);
    if (m_wasLiveBusy) m_activeTestSubTab = 1;
    else if (m_wasWaveBusy) m_activeTestSubTab = 0;
    else if (m_wasProbeRunning) m_activeTestSubTab = 2;
    m_lastNotifMask   = currentNotifMask();

    rebuildAll(false);
    this->schedule(schedule_selector(BmiPopup::onLiveTick), 0.25f);
    return true;
}

void BmiPopup::onExit() {
    this->unschedule(schedule_selector(BmiPopup::onLiveTick));
    Popup::onExit();
}

void BmiPopup::rebuildAll(bool preserveScroll) {
    if (m_chromeNode) {
        m_chromeNode->removeFromParent();
        m_chromeNode = nullptr;
    }
    if (m_tabMenu) {
        m_tabMenu->removeFromParent();
        m_tabMenu = nullptr;
    }

    m_chromeNode = CCNode::create();
    m_chromeNode->setContentSize({m_winW, m_winH});
    m_mainLayer->addChild(m_chromeNode, 2);

    // Header title
    auto hdrFont = headerFont();
    auto* titleLbl = CCLabelBMFont::create(tr(StrKey::TitleBmi), hdrFont.c_str());
    float titleScale = 0.58f * headerFontMul();
    titleLbl->setScale(titleScale);
    float maxTitleW = m_winW - 156.f;
    if (titleLbl->getScaledContentSize().width > maxTitleW && titleLbl->getScaledContentSize().width > 0.1f) {
        titleLbl->setScale(titleScale * (maxTitleW / titleLbl->getScaledContentSize().width));
    }
    titleLbl->setPosition({m_winW * 0.5f, m_winH - 18.f});
    m_chromeNode->addChild(titleLbl, 4);

    // Top-right quick controls: [EN/RU] and native GD blue [i] status button
    auto* topMenu = CCMenu::create();
    topMenu->setPosition({0.f, 0.f});
    m_chromeNode->addChild(topMenu, 6);

    auto* langBtn = makeCleanGdBtn(
        langCode(getLang()), 34.f, 20.f, "GJ_button_05.png",
        this, menu_selector(BmiPopup::onLangClicked), 0.42f, false
    );
    langBtn->setPosition({m_winW - 32.f, m_winH - 18.f});
    topMenu->addChild(langBtn);

    auto* infoBtn = makeGdInfoBtn(
        20.f, this, menu_selector(BmiPopup::onStatusBtnClicked)
    );
    infoBtn->setPosition({m_winW - 64.f, m_winH - 18.f});
    topMenu->addChild(infoBtn);

    float panelW = m_winW - 28.f;

    // Larger live status bar placed at the top, ABOVE the tab buttons
    float barH = 22.f;
    float barY = m_winH - 42.f;
    auto* barBg = makeCleanPanel("square02b_001.png", {panelW, barH}, {10, 18, 32}, 155);
    barBg->setPosition({m_winW * 0.5f, barY});
    m_chromeNode->addChild(barBg, 2);

    m_statusBarLbl = CCLabelBMFont::create("", bodyFont().c_str());
    m_statusBarLbl->setScale(0.62f * bodyFontMul());
    m_statusBarLbl->setColor({205, 232, 255});
    m_statusBarLbl->setPosition({m_winW * 0.5f, barY});
    m_chromeNode->addChild(m_statusBarLbl, 3);

    // Scroll container backdrop (fills cleanly down to the bottom margin)
    float scrollY = 12.f;
    float scrollH = m_winH - 94.f;
    auto* scrollBg = makeCleanPanel("square02b_001.png", {panelW, scrollH}, {0, 0, 0}, 95);
    scrollBg->setPosition({m_winW * 0.5f, scrollY + scrollH * 0.5f});
    m_chromeNode->addChild(scrollBg, 1);

    buildTabBar();
    buildTabContent(preserveScroll);
    refreshLiveStatusBar();
}

void BmiPopup::buildTabBar() {
    m_tabMenu = CCMenu::create();
    m_tabMenu->setPosition({0.f, 0.f});
    m_mainLayer->addChild(m_tabMenu, 5);

    const StrKey keys[5] = {
        StrKey::TabInput, StrKey::TabFrames, StrKey::TabCbf, StrKey::TabTests, StrKey::TabOther
    };
    float totalW = m_winW - 28.f;
    float gap    = 6.f;
    float btnW   = (totalW - gap * 4.f) / 5.f;
    float btnH   = 22.f;
    float y      = m_winH - 68.f;
    float startX = 14.f + btnW * 0.5f;

    for (int i = 0; i < 5; ++i) {
        const char* bg = (i == m_activeTab) ? "GJ_button_01.png" : "GJ_button_04.png";
        auto* btn = makeCleanGdBtn(
            tr(keys[i]), btnW, btnH, bg,
            this, menu_selector(BmiPopup::onTabClicked), 0.44f, false
        );
        btn->setTag(i);
        btn->setPosition({startX + static_cast<float>(i) * (btnW + gap), y});
        m_tabMenu->addChild(btn);
    }
}

void BmiPopup::buildTabContent(bool preserveScroll) {
    float savedScrollY = 0.f;
    bool  hadScroll    = false;
    if (m_scroll) {
        savedScrollY = m_scroll->m_contentLayer->getPositionY();
        hadScroll    = true;
        m_scroll->removeFromParent();
        m_scroll = nullptr;
    }

    m_liveDots.clear();
    m_toggleActions.clear();
    m_helpActions.clear();
    m_stepActions.clear();
    m_liveInputLbl = nullptr;
    m_liveSyncLbl  = nullptr;
    m_probeLiveLbl = nullptr;
    m_waveLiveLbl  = nullptr;
    m_liveTestLbl  = nullptr;

    float scrollW = m_winW - 36.f;
    float scrollH = m_winH - 102.f;
    m_scroll = ScrollLayer::create({scrollW, scrollH});
    m_scroll->ignoreAnchorPointForPosition(false);
    m_scroll->setAnchorPoint({0.5f, 0.5f});
    m_scroll->setPosition({m_winW * 0.5f, 16.f + scrollH * 0.5f});
    m_mainLayer->addChild(m_scroll, 4);

    std::vector<CCNode*> rows;
    float rowW = scrollW - 4.f;

    switch (m_activeTab) {
        case 0: buildInputTab(rows, rowW);  break;
        case 1: buildFramesTab(rows, rowW); break;
        case 2: buildCbfTab(rows, rowW);    break;
        case 3: buildTestsTab(rows, rowW);  break;
        case 4: buildOtherTab(rows, rowW);  break;
        default: buildInputTab(rows, rowW); break;
    }

    float totalH = 10.f;
    for (auto* r : rows) {
        totalH += r->getContentSize().height + 5.f;
    }
    float contentH = std::max(scrollH, totalH);
    m_scroll->m_contentLayer->setContentSize({scrollW, contentH});

    float curY = contentH - 5.f;
    for (auto* r : rows) {
        r->setAnchorPoint({0.f, 1.f});
        r->setPosition({2.f, curY});
        m_scroll->m_contentLayer->addChild(r);
        curY -= r->getContentSize().height + 5.f;
    }

    if (preserveScroll && hadScroll) {
        float minY = std::min(0.f, scrollH - contentH);
        m_scroll->m_contentLayer->setPositionY(std::clamp(savedScrollY, minY, 0.f));
    } else {
        m_scroll->scrollToTop();
    }
}

CCNode* BmiPopup::makeSectionHeader(StrKey titleKey, StrKey helpKey, float rowW) {
    auto* node = CCNode::create();
    node->setContentSize({rowW, 22.f});
    auto* lbl = CCLabelBMFont::create(tr(titleKey), buttonFont().c_str());
    float baseScale = 0.42f * buttonFontMul();
    lbl->setScale(baseScale);
    float maxW = rowW - 32.f;
    if (lbl->getScaledContentSize().width > maxW && lbl->getScaledContentSize().width > 0.1f) {
        lbl->setScale(baseScale * (maxW / lbl->getScaledContentSize().width));
    }
    lbl->setColor({255, 220, 105});
    lbl->setAnchorPoint({0.f, 0.5f});
    lbl->setPosition({4.f, 11.f});
    node->addChild(lbl, 1);

    auto* menu = ScrollFriendlyMenu::create();
    menu->setPosition({0.f, 0.f});
    node->addChild(menu, 2);

    int hIdx = static_cast<int>(m_helpActions.size());
    std::string levelId = (helpKey == StrKey::HelpSecWave) ? "154686609" : "";
    std::string listId  = (helpKey == StrKey::HelpSecWave) ? "154880959" : "";
    m_helpActions.push_back({titleKey, helpKey, std::nullopt, std::move(levelId), std::move(listId)});
    auto* infoBtn = makeGdInfoBtn(16.f, this, menu_selector(BmiPopup::onHelpClicked));
    infoBtn->setTag(hIdx);
    float infoX = std::min(4.f + lbl->getScaledContentSize().width + 12.f, rowW - 12.f);
    infoBtn->setPosition({infoX, 11.f});
    menu->addChild(infoBtn);
    return node;
}

CCNode* BmiPopup::makeInfoNote(const std::string& text, float rowW, ccColor3B color) {
    auto* lbl = makeWrappedBodyLabel(text, 0.62f, rowW - 14.f, color);
    lbl->setAnchorPoint({0.f, 1.f});
    float h = lbl->getScaledContentSize().height + 10.f;

    auto* node = CCNode::create();
    node->setContentSize({rowW, h});
    auto* bg = makeCleanPanel("square02b_001.png", {rowW, h}, {18, 28, 44}, 115);
    bg->setPosition({rowW * 0.5f, h * 0.5f});
    node->addChild(bg, 0);

    lbl->setPosition({7.f, h - 5.f});
    node->addChild(lbl, 1);
    return node;
}

CCNode* BmiPopup::makeToggleRow(
    StrKey labelKey,
    const char* settingId,
    bool value,
    bool enabled,
    StrKey helpKey,
    std::optional<bmi::core::SubsystemId> subId,
    float rowW,
    bool rebuildOnToggle
) {
    const float rowH = 30.f;
    auto* row = CCNode::create();
    row->setContentSize({rowW, rowH});

    auto* bg = makeCleanPanel("square02b_001.png", {rowW, rowH}, {22, 32, 50}, enabled ? 130 : 75);
    bg->setPosition({rowW * 0.5f, rowH * 0.5f});
    row->addChild(bg, 0);

    float textX = 8.f;
    if (subId.has_value()) {
        auto st = bmi::core::StatusRegistry::get().getStatus(*subId);
        if (auto* dot = makeStatusDot(st, 0.58f)) {
            dot->setPosition({13.f, rowH * 0.5f});
            row->addChild(dot, 2);
            m_liveDots.push_back({dot, *subId});
            textX = 24.f;
        }
    }

    float maxLblW = rowW - textX - 62.f;
    auto* lbl = CCLabelBMFont::create(tr(labelKey), bodyFont().c_str());
    float baseScale = 0.68f * bodyFontMul();
    lbl->setScale(baseScale);
    if (lbl->getScaledContentSize().width > maxLblW && lbl->getScaledContentSize().width > 0.1f) {
        lbl->setScale(baseScale * (maxLblW / lbl->getScaledContentSize().width));
    }
    lbl->setColor(enabled ? ccColor3B{245, 248, 255} : ccColor3B{135, 145, 160});
    lbl->setAnchorPoint({0.f, 0.5f});
    lbl->setPosition({textX, rowH * 0.5f});
    row->addChild(lbl, 1);

    auto* menu = ScrollFriendlyMenu::create();
    menu->setPosition({0.f, 0.f});
    row->addChild(menu, 3);

    int hIdx = static_cast<int>(m_helpActions.size());
    m_helpActions.push_back({labelKey, helpKey, subId});
    auto* helpBtn = makeGdInfoBtn(16.f, this, menu_selector(BmiPopup::onHelpClicked));
    helpBtn->setTag(hIdx);
    float infoX = std::min(textX + lbl->getScaledContentSize().width + 12.f, rowW - 44.f);
    helpBtn->setPosition({infoX, rowH * 0.5f});
    menu->addChild(helpBtn);

    auto* offSpr = CCSprite::createWithSpriteFrameName("GJ_checkOff_001.png");
    auto* onSpr  = CCSprite::createWithSpriteFrameName("GJ_checkOn_001.png");
    offSpr->setScale(0.68f);
    onSpr->setScale(0.68f);
    if (!enabled) {
        offSpr->setOpacity(110);
        onSpr->setOpacity(110);
    }

    int tIdx = static_cast<int>(m_toggleActions.size());
    m_toggleActions.push_back({settingId, rebuildOnToggle});
    auto* tog = CCMenuItemToggler::create(offSpr, onSpr, this, menu_selector(BmiPopup::onToggleClicked));
    tog->toggle(value);
    tog->setEnabled(enabled);
    tog->setTag(tIdx);
    tog->setPosition({rowW - 18.f, rowH * 0.5f});
    menu->addChild(tog);

    return row;
}

CCNode* BmiPopup::makeNumericRow(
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
) {
    const float rowH = 44.f;
    auto* row = CCNode::create();
    row->setContentSize({rowW, rowH});

    auto* bg = makeCleanPanel("square02b_001.png", {rowW, rowH}, {22, 32, 50}, enabled ? 130 : 75);
    bg->setPosition({rowW * 0.5f, rowH * 0.5f});
    row->addChild(bg, 0);

    float textX = 8.f;
    if (subId.has_value()) {
        auto st = bmi::core::StatusRegistry::get().getStatus(*subId);
        if (auto* dot = makeStatusDot(st, 0.58f)) {
            dot->setPosition({13.f, rowH * 0.5f});
            row->addChild(dot, 2);
            m_liveDots.push_back({dot, *subId});
            textX = 24.f;
        }
    }

    // Exact alignment with checkbox column:
    //   [+] square 22x22 centered at rowW - 18.f (identical vertical line & size as GJ_checkOff/On)
    //   [input] ~52pt wide centered at rowW - 59.f
    //   [-] square 22x22 centered at rowW - 100.f
    //   [i] placed right next to label text
    constexpr float kBtnSize  = 22.f;
    const float     kPlusX    = rowW - 18.f;
    const float     kInputX   = rowW - 59.f;
    const float     kMinusX   = rowW - 100.f;
    const float     kCtrlY    = 16.f;

    float leftMaxW = (kMinusX - kBtnSize * 0.5f - 28.f) - textX;
    auto* lbl = CCLabelBMFont::create(tr(labelKey), bodyFont().c_str());
    float baseScale = 0.64f * bodyFontMul();
    lbl->setScale(baseScale);
    if (lbl->getScaledContentSize().width > leftMaxW && lbl->getScaledContentSize().width > 0.1f) {
        lbl->setScale(baseScale * (leftMaxW / lbl->getScaledContentSize().width));
    }
    lbl->setColor(enabled ? ccColor3B{245, 248, 255} : ccColor3B{135, 145, 160});
    lbl->setAnchorPoint({0.f, 0.5f});
    lbl->setPosition({textX, rowH * 0.5f});
    row->addChild(lbl, 1);

    // Visible range hint centered directly above the numeric input field
    auto* rangeLbl = CCLabelBMFont::create(tr(rangeKey), bodyFont().c_str());
    rangeLbl->setScale(0.52f * bodyFontMul());
    rangeLbl->setColor(enabled ? ccColor3B{165, 200, 245} : ccColor3B{120, 130, 145});
    rangeLbl->setPosition({kInputX, rowH - 8.f});
    row->addChild(rangeLbl, 2);

    auto* input = TextInput::create(68.f, "", "bigFont.fnt");
    input->setScale(0.76f);
    input->setFilter(filterChars);
    input->setMaxCharCount(maxChars);
    input->setString(initialText, false);
    input->setEnabled(enabled);
    input->setPosition({kInputX, kCtrlY});
    row->addChild(input, 3);
    attachScrollFriendlyInputGuard(row, input, enabled);

    input->setCallback([input, rangeLbl, onTextChanged = std::move(onTextChanged)](std::string const& val) {
        bool valid = onTextChanged ? onTextChanged(val) : true;
        setTextInputDigitsColor(input, valid ? ccColor3B{255, 255, 255} : ccColor3B{255, 75, 75});
        rangeLbl->setColor(valid ? ccColor3B{165, 200, 245} : ccColor3B{255, 95, 95});
    });

    auto* menu = ScrollFriendlyMenu::create();
    menu->setPosition({0.f, 0.f});
    row->addChild(menu, 4);

    int hIdx = static_cast<int>(m_helpActions.size());
    m_helpActions.push_back({labelKey, helpKey, subId});
    auto* helpBtn = makeGdInfoBtn(16.f, this, menu_selector(BmiPopup::onHelpClicked));
    helpBtn->setTag(hIdx);
    float infoX = std::min(textX + lbl->getScaledContentSize().width + 12.f, kMinusX - kBtnSize * 0.5f - 12.f);
    helpBtn->setPosition({infoX, rowH * 0.5f});
    menu->addChild(helpBtn);

    int minusIdx = static_cast<int>(m_stepActions.size());
    m_stepActions.push_back({onStep, -1});
    auto* minusBtn = makeCleanGdBtn("-", kBtnSize, kBtnSize, "GJ_button_04.png", this, menu_selector(BmiPopup::onStepClicked), 0.52f, false);
    minusBtn->setTag(minusIdx);
    minusBtn->setEnabled(enabled);
    minusBtn->setOpacity(enabled ? 255 : 110);
    minusBtn->setPosition({kMinusX, kCtrlY});
    menu->addChild(minusBtn);

    int plusIdx = static_cast<int>(m_stepActions.size());
    m_stepActions.push_back({std::move(onStep), +1});
    auto* plusBtn = makeCleanGdBtn("+", kBtnSize, kBtnSize, "GJ_button_04.png", this, menu_selector(BmiPopup::onStepClicked), 0.52f, false);
    plusBtn->setTag(plusIdx);
    plusBtn->setEnabled(enabled);
    plusBtn->setOpacity(enabled ? 255 : 110);
    plusBtn->setPosition({kPlusX, kCtrlY});
    menu->addChild(plusBtn);

    return row;
}

void BmiPopup::buildInputTab(std::vector<CCNode*>& rows, float rowW) {
    auto& cfg = bmi::core::Config::get();

    rows.push_back(makeSectionHeader(StrKey::SecTouchInput, StrKey::HelpSecInput, rowW));
    rows.push_back(makeToggleRow(
        StrKey::LblUnbuffered, "unbuffered-input",
        cfg.unbufferedInput.load(), true,
        StrKey::HelpUnbuffered, bmi::core::SubsystemId::UnbufferedTouch, rowW
    ));
    rows.push_back(makeToggleRow(
        StrKey::LblFilterMove, "filter-action-move",
        cfg.filterMove.load(), true,
        StrKey::HelpFilterMove, bmi::core::SubsystemId::TouchBridge, rowW
    ));

    // If TouchBridge detected an external chained OnTouchListener, surface it transparently here
    auto tbSt = bmi::core::StatusRegistry::get().getStatus(bmi::core::SubsystemId::TouchBridge);
    if (tbSt.capability == bmi::core::Capability::Limited && !tbSt.capDetail.empty()) {
        rows.push_back(makeInfoNote(tbSt.capDetail, rowW, {255, 215, 110}));
    }

    // Bottom live card with input-specific telemetry (Unbuffered, Timestamps, MOVE filter, Sensor Probe)
    const float cardH = 84.f;
    auto* card = CCNode::create();
    card->setContentSize({rowW, cardH});
    auto* cardBg = makeCleanPanel("square02b_001.png", {rowW, cardH}, {16, 26, 44}, 135);
    cardBg->setPosition({rowW * 0.5f, cardH * 0.5f});
    card->addChild(cardBg, 0);

    if (auto* dot = makeStatusDot(tbSt, 0.56f)) {
        dot->setPosition({13.f, cardH - 11.f});
        card->addChild(dot, 2);
        m_liveDots.push_back({dot, bmi::core::SubsystemId::TouchBridge});
    }
    auto* hdr = CCLabelBMFont::create(tr(StrKey::LblInputLiveTitle), bodyFont().c_str());
    hdr->setScale(0.64f * bodyFontMul());
    hdr->setColor({255, 225, 115});
    hdr->setAnchorPoint({0.f, 0.5f});
    hdr->setPosition({24.f, cardH - 11.f});
    card->addChild(hdr, 1);

    m_liveInputLbl = CCLabelBMFont::create("", bodyFont().c_str());
    m_liveInputLbl->setAlignment(kCCTextAlignmentLeft);
    m_liveInputLbl->setScale(0.57f * bodyFontMul());
    m_liveInputLbl->setColor({210, 230, 255});
    m_liveInputLbl->setAnchorPoint({0.f, 1.f});
    m_liveInputLbl->setPosition({10.f, cardH - 22.f});
    card->addChild(m_liveInputLbl, 1);
    rows.push_back(card);
}

void BmiPopup::buildFramesTab(std::vector<CCNode*>& rows, float rowW) {
    auto& cfg = bmi::core::Config::get();
    bool fpsLimitOn = cfg.enableFpsLimit.load();
    bool anchorOn   = cfg.vsyncAnchor.load();

    rows.push_back(makeSectionHeader(StrKey::SecDisplaySync, StrKey::HelpSecFrames, rowW));

    rows.push_back(makeToggleRow(
        StrKey::LblFpsLimiter, "enable-fps-limit",
        fpsLimitOn, true,
        StrKey::HelpFpsLimiter, bmi::core::SubsystemId::PostSwapHook, rowW, true
    ));

    rows.push_back(makeNumericRow(
        StrKey::LblTargetFps, StrKey::RangeTargetFps,
        std::to_string(cfg.targetFps.load()), fpsLimitOn,
        StrKey::HelpTargetFps, std::nullopt, rowW,
        "0123456789", 4,
        [](const std::string& val) -> bool {
            int64_t parsed = 0;
            if (!parseIntStrict(val, parsed) || !bmi::limits::isValidTargetFps(parsed)) {
                return false;
            }
            Mod::get()->setSettingValue<int64_t>("target-fps", parsed);
            return true;
        },
        [this](int dir) {
            int64_t cur = bmi::core::Config::get().targetFps.load();
            auto const& presets = bmi::limits::kTargetFpsPresets;
            int idx = 0;
            if (dir > 0) {
                idx = static_cast<int>(presets.size()) - 1;
                for (size_t i = 0; i < presets.size(); ++i) {
                    if (presets[i] > cur) { idx = static_cast<int>(i); break; }
                }
            } else {
                idx = 0;
                for (int i = static_cast<int>(presets.size()) - 1; i >= 0; --i) {
                    if (presets[static_cast<size_t>(i)] < cur) { idx = i; break; }
                }
            }
            Mod::get()->setSettingValue<int64_t>("target-fps", presets[static_cast<size_t>(idx)]);
            this->buildTabContent(true);
        }
    ));

    rows.push_back(makeToggleRow(
        StrKey::LblVsyncAnchor, "soft-pll",
        anchorOn, fpsLimitOn,
        StrKey::HelpVsyncAnchor, bmi::core::SubsystemId::VsyncAnchor, rowW, true
    ));

    rows.push_back(makeNumericRow(
        StrKey::LblVsyncMargin, StrKey::RangeVsyncMargin,
        fmtFloat(cfg.vsyncMarginMs.load(), 2), fpsLimitOn && anchorOn,
        StrKey::HelpVsyncMargin, std::nullopt, rowW,
        "0123456789.,", 5,
        [](const std::string& val) -> bool {
            double parsed = 0.0;
            if (!parseDoubleStrict(val, parsed) || !bmi::limits::isValidVsyncMarginMs(parsed)) {
                return false;
            }
            Mod::get()->setSettingValue<double>("pll-margin-ms", bmi::limits::clampVsyncMarginMs(parsed));
            return true;
        },
        [this](int dir) {
            double cur  = bmi::core::Config::get().vsyncMarginMs.load();
            double next = bmi::limits::clampVsyncMarginMs(cur + (dir > 0 ? 0.05 : -0.05));
            Mod::get()->setSettingValue<double>("pll-margin-ms", next);
            this->buildTabContent(true);
        }
    ));

    rows.push_back(makeToggleRow(
        StrKey::LblDisableVsync, "disable-vsync",
        cfg.disableVsync.load(), true,
        StrKey::HelpDisableVsync, bmi::core::SubsystemId::EglAsyncSwap, rowW, true
    ));

    rows.push_back(makeToggleRow(
        StrKey::LblAdpfHint, "adpf-hint",
        cfg.adpfHint.load(), true,
        StrKey::HelpAdpfHint, bmi::core::SubsystemId::AdpfHint, rowW
    ));

    // Detailed Live Display & Frame Pacing card (3 lines of display/frame telemetry)
    auto dispSt = bmi::core::StatusRegistry::get().getStatus(bmi::core::SubsystemId::DisplayMonitor);
    const float cardH = 84.f;
    auto* card = CCNode::create();
    card->setContentSize({rowW, cardH});
    auto* cardBg = makeCleanPanel("square02b_001.png", {rowW, cardH}, {16, 26, 44}, 135);
    cardBg->setPosition({rowW * 0.5f, cardH * 0.5f});
    card->addChild(cardBg, 0);

    if (auto* dot = makeStatusDot(dispSt, 0.56f)) {
        dot->setPosition({13.f, cardH - 11.f});
        card->addChild(dot, 2);
        m_liveDots.push_back({dot, bmi::core::SubsystemId::DisplayMonitor});
    }
    auto* hdr = CCLabelBMFont::create(tr(StrKey::LblDeviceInfo), bodyFont().c_str());
    hdr->setScale(0.64f * bodyFontMul());
    hdr->setColor({255, 225, 115});
    hdr->setAnchorPoint({0.f, 0.5f});
    hdr->setPosition({24.f, cardH - 11.f});
    card->addChild(hdr, 1);

    m_liveSyncLbl = CCLabelBMFont::create("", bodyFont().c_str());
    m_liveSyncLbl->setAlignment(kCCTextAlignmentLeft);
    m_liveSyncLbl->setScale(0.57f * bodyFontMul());
    m_liveSyncLbl->setColor({210, 230, 255});
    m_liveSyncLbl->setAnchorPoint({0.f, 1.f});
    m_liveSyncLbl->setPosition({10.f, cardH - 22.f});
    card->addChild(m_liveSyncLbl, 1);
    rows.push_back(card);
}

void BmiPopup::buildCbfTab(std::vector<CCNode*>& rows, float rowW) {
    auto& cfg = bmi::core::Config::get();
    bool cbfOn = cfg.cbfEnabled.load();
    bool pfOn  = cfg.precisionFix.load();

    rows.push_back(makeSectionHeader(StrKey::SecCbfPhysics, StrKey::HelpSecCbf, rowW));

    // Core CBF toggle + Android SimClock precision controls
    rows.push_back(makeToggleRow(
        StrKey::LblCbfEnabled, "cbf-enabled",
        cbfOn, true,
        StrKey::HelpCbfEnabled, std::nullopt, rowW, true
    ));
    rows.push_back(makeToggleRow(
        StrKey::LblPrecisionFix, "precision-fix",
        pfOn, cbfOn,
        StrKey::HelpPrecisionFix, bmi::core::SubsystemId::TouchTimestamps, rowW, true
    ));
    rows.push_back(makeNumericRow(
        StrKey::LblInputWindow, StrKey::RangeInputWindow,
        fmtFloat(cfg.inputWindowMs.load(), 1), cbfOn && pfOn,
        StrKey::HelpInputWindow, std::nullopt, rowW,
        "0123456789.,", 4,
        [](const std::string& val) -> bool {
            double parsed = 0.0;
            if (!parseDoubleStrict(val, parsed) || !bmi::limits::isValidInputWindowMs(parsed)) {
                return false;
            }
            Mod::get()->setSettingValue<double>("input-window-ms", bmi::limits::clampInputWindowMs(parsed));
            return true;
        },
        [this](int dir) {
            double cur  = bmi::core::Config::get().inputWindowMs.load();
            double next = bmi::limits::clampInputWindowMs(cur + (dir > 0 ? 0.1 : -0.1));
            Mod::get()->setSettingValue<double>("input-window-ms", next);
            this->buildTabContent(true);
        }
    ));

    // Click on Steps & Safe Mode directly after Precision Fix / Input Window
    rows.push_back(makeToggleRow(
        StrKey::LblClickOnSteps, "click-on-steps",
        cfg.clickOnSteps.load(), cbfOn,
        StrKey::HelpClickOnSteps, std::nullopt, rowW
    ));
    rows.push_back(makeToggleRow(
        StrKey::LblSafeMode, "safe-mode",
        cfg.safeMode.load(), cbfOn,
        StrKey::HelpSafeMode, std::nullopt, rowW
    ));

    // Custom TPS support + manual TPS lock (leaderboard warning stays inside Custom TPS 'i' help)
    rows.push_back(makeToggleRow(
        StrKey::LblCustomTps, "custom-tps-support",
        cfg.customTpsSupport.load(), cbfOn,
        StrKey::HelpCustomTps, std::nullopt, rowW, true
    ));
    {
        double curManualTps = cfg.customTpsValue.load();
        std::string tpsStr  = (curManualTps < bmi::limits::kCustomTpsMinNonZero)
            ? "0"
            : fmtFloat(curManualTps, 2);
        rows.push_back(makeNumericRow(
            StrKey::LblCustomTpsVal, StrKey::RangeCustomTpsVal,
            tpsStr, cbfOn && cfg.customTpsSupport.load(),
            StrKey::HelpCustomTpsVal, std::nullopt, rowW,
            "0123456789.,", 8,
            [](const std::string& val) -> bool {
                double parsed = 0.0;
                if (!parseDoubleStrict(val, parsed) || !bmi::limits::isValidCustomTps(parsed)) {
                    return false;
                }
                Mod::get()->setSettingValue<double>("custom-tps-value", bmi::limits::clampCustomTps(parsed));
                return true;
            },
            [this](int dir) {
                double cur = bmi::core::Config::get().customTpsValue.load();
                const auto& presets = bmi::limits::kCustomTpsPresets;
                int idx = 0;
                if (dir > 0) {
                    idx = static_cast<int>(presets.size()) - 1;
                    for (size_t i = 0; i < presets.size(); ++i) {
                        if (presets[i] > cur + 0.005) { idx = static_cast<int>(i); break; }
                    }
                } else {
                    idx = 0;
                    for (int i = static_cast<int>(presets.size()) - 1; i >= 0; --i) {
                        if (presets[static_cast<size_t>(i)] < cur - 0.005) { idx = i; break; }
                    }
                }
                Mod::get()->setSettingValue<double>("custom-tps-value", presets[static_cast<size_t>(idx)]);
                this->buildTabContent(true);
            }
        ));
    }

    // Trigger sync
    rows.push_back(makeToggleRow(
        StrKey::LblSpawnSync, "midstep-spawn-sync",
        cfg.midStepSpawnSync.load(), cbfOn,
        StrKey::HelpSpawnSync, bmi::core::SubsystemId::SpawnSyncHook, rowW
    ));

    if (!cbfOn) {
        rows.push_back(makeInfoNote(tr(StrKey::HintCbfVanillaNote), rowW));
    }
}

CCNode* BmiPopup::makeReportExportRow(float rowW) {
    const float barH = 24.f;
    auto* bar = CCNode::create();
    bar->setContentSize({rowW, barH});

    auto* menu = ScrollFriendlyMenu::create();
    menu->setPosition({0.f, 0.f});
    bar->addChild(menu, 1);

    float gap = 14.f;
    float bW  = std::min(156.f, (rowW - 28.f - gap) * 0.5f);
    float bH  = 22.f;
    float cx  = rowW * 0.5f;

    auto* bCopy = makeCleanGdBtn(
        tr(StrKey::BtnCopyReport), bW, bH, "GJ_button_04.png",
        this, menu_selector(BmiPopup::onCopyReportClicked), 0.39f, false
    );
    auto* bSave = makeCleanGdBtn(
        tr(StrKey::BtnSaveReport), bW, bH, "GJ_button_04.png",
        this, menu_selector(BmiPopup::onSaveReportClicked), 0.39f, false
    );

    bCopy->setPosition({cx - gap * 0.5f - bW * 0.5f, barH * 0.5f});
    bSave->setPosition({cx + gap * 0.5f + bW * 0.5f, barH * 0.5f});
    menu->addChild(bCopy);
    menu->addChild(bSave);
    return bar;
}

void BmiPopup::buildTestsSubNav(std::vector<CCNode*>& rows, float rowW) {
    const float barH = 30.f;
    auto* bar = CCNode::create();
    bar->setContentSize({rowW, barH});

    auto* bg = makeCleanPanel("square02b_001.png", {rowW, barH}, {10, 18, 32}, 155);
    bg->setPosition({rowW * 0.5f, barH * 0.5f});
    bar->addChild(bg, 0);

    auto* menu = ScrollFriendlyMenu::create();
    menu->setPosition({0.f, 0.f});
    bar->addChild(menu, 2);

    const StrKey keys[4] = {
        StrKey::SubTabWave,
        StrKey::SubTabLive,
        StrKey::SubTabSensor,
        StrKey::SubTabHelp
    };
    constexpr float kPadX   = 10.f;
    const float     innerW  = rowW - kPadX * 2.f;
    const float     sideCol = std::clamp(innerW * 0.12f, 44.f, 58.f);
    const float     bandW   = innerW - sideCol * 2.f;

    float gap  = 8.f;
    float btnW = (bandW - gap * 3.f) / 4.f;
    float btnH = 25.5f;
    float x0   = kPadX + sideCol + btnW * 0.5f;

    for (int i = 0; i < 4; ++i) {
        bool active = (i == m_activeTestSubTab);
        auto* btn = makeGdSettingsTabBtn(
            tr(keys[i]), btnW, btnH, active,
            this, menu_selector(BmiPopup::onTestSubTabClicked), 0.40f
        );
        btn->setTag(i);
        btn->setPosition({x0 + static_cast<float>(i) * (btnW + gap), barH * 0.5f});
        menu->addChild(btn);
    }

    rows.push_back(bar);
}

void BmiPopup::buildTestsTab(std::vector<CCNode*>& rows, float rowW) {
    buildTestsSubNav(rows, rowW);

    switch (m_activeTestSubTab) {
        case 0: buildWaveSubTab(rows, rowW);   break;
        case 1: buildLiveSubTab(rows, rowW);   break;
        case 2: buildSensorSubTab(rows, rowW); break;
        case 3: buildHelpSubTab(rows, rowW);   break;
        default: buildWaveSubTab(rows, rowW);  break;
    }
}

void BmiPopup::buildWaveSubTab(std::vector<CCNode*>& rows, float rowW) {
    auto& wave = bmi::bench::WaveRunner::get();

    auto selPlayers  = wave.playerMode();
    auto selPreset   = wave.selectedPreset();
    auto selDelivery = wave.deliveryMode();
    bool allowNanos  = (selDelivery != bmi::bench::WaveDeliveryMode::UIThread) &&
                       wave.supportsNanosecondInput();
    bool showCustom  = (selPreset == bmi::bench::WavePreset::Custom);
    bool busy        = wave.isBusy();
    bool ru          = (getLang() == Lang::RU);

    constexpr float kPadX   = 10.f;
    const float     innerW  = rowW - kPadX * 2.f;
    const float     sideCol = std::clamp(innerW * 0.12f, 44.f, 58.f);
    const float     ctrlX0  = kPadX + sideCol;
    const float     ctrlW   = innerW - sideCol * 2.f;
    const float     resMaxW = innerW - 14.f;

    auto st = wave.state();
    CCLabelBMFont* inpStLbl = nullptr;
    CCLabelBMFont* frmStLbl = nullptr;
    CCLabelBMFont* resLbl   = nullptr;
    float resultTextH       = 0.f;

    auto localizedVerdict = [ru](bmi::bench::ProbeVerdict v) -> const char* {
        switch (v) {
            case bmi::bench::ProbeVerdict::None:    return "N/A";
            case bmi::bench::ProbeVerdict::Perfect: return ru ? "ИДЕАЛЬНО" : "PERFECT";
            case bmi::bench::ProbeVerdict::Green:   return ru ? "ОТЛИЧНО" : "GOOD";
            case bmi::bench::ProbeVerdict::Yellow:  return ru ? "ВНИМАНИЕ" : "WARN";
            case bmi::bench::ProbeVerdict::Red:     return ru ? "ПРОБЛЕМА" : "ISSUE";
        }
        return "N/A";
    };

    auto localizedInputReason = [ru](const bmi::bench::WaveTestResult& w) -> std::string {
        if (!ru) return w.inputReason;
        if (w.abortedByPause)    return "тест остановлен до конца";
        if (w.abortedByDeath)    return "игрок погиб до конца теста";
        if (w.notWaveMode)       return "уровень не в режиме волны";
        if (w.playerMode == bmi::bench::WavePlayerMode::TwoPlayer && w.notTwoPlayerWave) {
            return "нужен 2-Player режим двойной волны";
        }
        if (w.speedOrTwChanged)  return "сменилась скорость или Timewarp";
        if (w.sizeChanged)       return "сменился размер волны";
        if (w.touchedBoundary)   return "волна коснулась пола или потолка";
        if (w.cbfWasActive && w.executedEvents < 4) return "клики не дошли до уровня";
        if (!w.hasClickTiming || w.trimmedClicks < 4) return "мало чистых кликов волны";
        if (w.inputVerdict == bmi::bench::ProbeVerdict::Perfect) return "точные клики без потерь";
        if (w.inputVerdict == bmi::bench::ProbeVerdict::Green)   return "стабильная точность кликов";

        std::vector<std::string> parts;
        double phaseP95 = std::max(w.holdErrP95Ms, w.releaseErrP95Ms);
        if (w.cbfWasActive && w.clampedEvents > 0) parts.push_back(fmt::format("обрезано {:.1f}%", w.clampedPct));
        if (w.cbfWasActive && w.resyncCount > 0)   parts.push_back(fmt::format("рассинхроны: {}", w.resyncCount));
        if (phaseP95 > 0.35)                       parts.push_back(fmt::format("разброс {:.2f} мс", phaseP95));
        else if (w.clickErrMaxMs > 1.00)           parts.push_back(fmt::format("скачок {:.2f} мс", w.clickErrMaxMs));
        if (std::abs(w.biasMs) > 0.25)             parts.push_back(fmt::format("перекос {:+.2f} мс", w.biasMs));
        if (w.hasWaveGeometry && w.waveWobbleBlocks > 0.10) parts.push_back(fmt::format("болтанка {:.2f} блока", w.waveWobbleBlocks));
        if (w.hasDriftBlocks && std::abs(w.waveDriftBlocks) > 0.15) parts.push_back(fmt::format("увод {:+.2f} блока", w.waveDriftBlocks));
        std::string out;
        for (size_t i = 0; i < parts.size(); ++i) {
            if (i > 0) out += ", ";
            out += parts[i];
        }
        return out.empty() ? std::string("заметный разброс кликов") : out;
    };

    auto localizedFramesReason = [ru](const bmi::bench::WaveTestResult& w) -> std::string {
        if (!ru) return w.framesReason;
        if (w.frameCount < 10) return "записано мало кадров";
        if (w.framesVerdict == bmi::bench::ProbeVerdict::Perfect) return "идеально ровный темп";
        if (w.framesVerdict == bmi::bench::ProbeVerdict::Green)   return "стабильный темп кадров";
        std::vector<std::string> parts;
        if (w.targetFpsRef > 0 && w.fpsRatioPct < 97.0) {
            parts.push_back(fmt::format("средн. {:.0f}/{} FPS", w.avgFps, w.targetFpsRef));
        }
        if (w.overrunPct > 1.0)   parts.push_back(fmt::format("медленные кадры {:.1f}%", w.overrunPct));
        if (w.latchMissPct > 1.0) parts.push_back(fmt::format("пропуски VSync {:.1f}%", w.latchMissPct));
        std::string out;
        for (size_t i = 0; i < parts.size(); ++i) {
            if (i > 0) out += ", ";
            out += parts[i];
        }
        return out.empty() ? std::string("нестабильные кадры") : out;
    };

    if (st == bmi::bench::WaveRunState::Armed) {
        resLbl = makeWrappedBodyLabel(tr(StrKey::WaveArmedNote), 0.62f, resMaxW, {255, 220, 100});
        resLbl->setAnchorPoint({0.f, 1.f});
        m_waveLiveLbl = resLbl;
        resultTextH   = resLbl->getScaledContentSize().height;
    } else if (st == bmi::bench::WaveRunState::Warmup) {
        resLbl = makeWrappedBodyLabel(tr(StrKey::WaveWarmupNote), 0.62f, resMaxW, {255, 220, 100});
        resLbl->setAnchorPoint({0.f, 1.f});
        m_waveLiveLbl = resLbl;
        resultTextH   = resLbl->getScaledContentSize().height;
    } else if (st == bmi::bench::WaveRunState::Running) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), tr(StrKey::WaveRunningFmt), wave.injectedSoFar(), wave.plannedEdges());
        resLbl = makeWrappedBodyLabel(buf, 0.62f, resMaxW, {115, 235, 255});
        resLbl->setAnchorPoint({0.f, 1.f});
        m_waveLiveLbl = resLbl;
        resultTextH   = resLbl->getScaledContentSize().height;
    } else if (wave.hasResult()) {
        auto const& w = wave.lastResult();
        bool is2P = (w.playerMode == bmi::bench::WavePlayerMode::TwoPlayer);

        std::string inpLine = ru
            ? fmt::format("Ввод ({}): {} - {}", is2P ? "2P" : "1P", localizedVerdict(w.inputVerdict), localizedInputReason(w))
            : fmt::format("Input ({}): {} - {}", is2P ? "2P" : "1P", localizedVerdict(w.inputVerdict), localizedInputReason(w));
        std::string frmLine = ru
            ? fmt::format("Кадры: {} - {}", localizedVerdict(w.framesVerdict), localizedFramesReason(w))
            : fmt::format("Frames: {} - {}", localizedVerdict(w.framesVerdict), localizedFramesReason(w));

        inpStLbl = makeWrappedBodyLabel(inpLine, 0.63f, resMaxW, verdictColor(w.inputVerdict));
        inpStLbl->setAnchorPoint({0.f, 1.f});
        frmStLbl = makeWrappedBodyLabel(frmLine, 0.63f, resMaxW, verdictColor(w.framesVerdict));
        frmStLbl->setAnchorPoint({0.f, 1.f});

        std::string detail;
        if (is2P && w.p1.hasClickTiming && w.p2.hasClickTiming) {
            detail += ru
                ? fmt::format("Игрок 1: ошибка {:.2f} мс (макс {:.2f}), болтанка {:.2f} блока",
                    w.p1.clickErrP95Ms, w.p1.clickErrMaxMs, w.p1.waveWobbleBlocks)
                : fmt::format("Player 1: error {:.2f} ms (max {:.2f}), wobble {:.2f} bl",
                    w.p1.clickErrP95Ms, w.p1.clickErrMaxMs, w.p1.waveWobbleBlocks);
            if (w.p1.hasDriftBlocks) {
                detail += ru
                    ? fmt::format(", увод {:+.2f} блока\n", w.p1.waveDriftBlocks)
                    : fmt::format(", drift {:+.2f} bl\n", w.p1.waveDriftBlocks);
            } else {
                detail += "\n";
            }

            detail += ru
                ? fmt::format("Игрок 2: ошибка {:.2f} мс (макс {:.2f}), болтанка {:.2f} блока",
                    w.p2.clickErrP95Ms, w.p2.clickErrMaxMs, w.p2.waveWobbleBlocks)
                : fmt::format("Player 2: error {:.2f} ms (max {:.2f}), wobble {:.2f} bl",
                    w.p2.clickErrP95Ms, w.p2.clickErrMaxMs, w.p2.waveWobbleBlocks);
            if (w.p2.hasDriftBlocks) {
                detail += ru
                    ? fmt::format(", увод {:+.2f} блока\n", w.p2.waveDriftBlocks)
                    : fmt::format(", drift {:+.2f} bl\n", w.p2.waveDriftBlocks);
            } else {
                detail += "\n";
            }
        } else if (w.hasClickTiming) {
            detail += ru
                ? fmt::format("Точность кликов ({} шт.): обычно {:.2f} мс, макс {:.2f} мс, перекос {:+.2f} мс\n",
                    w.trimmedClicks, w.clickErrP95Ms, w.clickErrMaxMs, w.biasMs)
                : fmt::format("Click accuracy ({} clicks): typical {:.2f} ms, max {:.2f} ms, bias {:+.2f} ms\n",
                    w.trimmedClicks, w.clickErrP95Ms, w.clickErrMaxMs, w.biasMs);
            if (w.hasWaveGeometry) {
                if (w.hasDriftBlocks) {
                    detail += ru
                        ? fmt::format("Ровность волны: болтанка {:.2f} блока, увод {:+.2f} блока за {} кликов\n",
                            w.waveWobbleBlocks, w.waveDriftBlocks, w.driftRefClicks)
                        : fmt::format("Wave stability: wobble {:.2f} bl, drift {:+.2f} bl over {} clicks\n",
                            w.waveWobbleBlocks, w.waveDriftBlocks, w.driftRefClicks);
                } else {
                    detail += ru
                        ? fmt::format("Ровность волны: болтанка {:.2f} блока\n", w.waveWobbleBlocks)
                        : fmt::format("Wave stability: wobble {:.2f} bl\n", w.waveWobbleBlocks);
                }
            }
        }

        detail += ru
            ? fmt::format("FPS: средн. {:.0f}, минимум {:.0f}, пропуски VSync {:.1f}%",
                w.avgFps, w.minFps, w.latchMissPct)
            : fmt::format("FPS: avg {:.0f}, min {:.0f}, VSync misses {:.1f}%",
                w.avgFps, w.minFps, w.latchMissPct);

        if (w.cbfWasActive && (w.clampedEvents > 0 || w.resyncCount > 0)) {
            detail += ru
                ? fmt::format("\nПотери ввода: обрезано {:.1f}%, рассинхроны: {}", w.clampedPct, w.resyncCount)
                : fmt::format("\nInput drops: clipped {:.1f}%, clock resyncs: {}", w.clampedPct, w.resyncCount);
        }

        resLbl = makeWrappedBodyLabel(detail, 0.61f, resMaxW, {220, 232, 248});
        resLbl->setAnchorPoint({0.f, 1.f});
        m_waveLiveLbl = resLbl;
        resultTextH = inpStLbl->getScaledContentSize().height + 3.f
                    + frmStLbl->getScaledContentSize().height + 5.f
                    + resLbl->getScaledContentSize().height;
    } else {
        resLbl = makeWrappedBodyLabel(tr(StrKey::LblNotRunYet), 0.62f, resMaxW, {175, 192, 215});
        resLbl->setAnchorPoint({0.f, 1.f});
        m_waveLiveLbl = resLbl;
        resultTextH   = resLbl->getScaledContentSize().height;
    }

    const float topBarH      = 24.5f;
    const float optionRowH   = 21.f;
    const float customBlockH = showCustom ? 56.f : 0.f;
    const float resBoxH      = resultTextH + 12.f;

    float cardH = 7.f + topBarH + 6.5f
                      + optionRowH + 5.5f
                      + optionRowH + 5.5f
                      + optionRowH + 7.f
                      + customBlockH
                      + resBoxH + 7.f;
    auto* card = CCNode::create();
    card->setContentSize({rowW, cardH});

    auto* bg = makeCleanPanel("square02b_001.png", {rowW, cardH}, {18, 28, 44}, 130);
    bg->setPosition({rowW * 0.5f, cardH * 0.5f});
    card->addChild(bg, 0);

    auto* menu = ScrollFriendlyMenu::create();
    menu->setPosition({0.f, 0.f});
    card->addChild(menu, 2);

    float y = cardH - 7.f;

    // 1. Centered Start/Cancel button + [i] help (dynamic 1P/2P Level ID inside!)
    {
        const float armW = std::min(196.f, ctrlW * 0.60f);
        const float cy   = y - topBarH * 0.5f;

        auto* armBtn = makeCleanGdBtn(
            busy ? tr(StrKey::BtnCancelWave) : tr(StrKey::BtnArmWave),
            armW, topBarH, busy ? "GJ_button_06.png" : "GJ_button_01.png",
            this, menu_selector(BmiPopup::onWaveArmClicked), 0.43f, false
        );
        armBtn->setPosition({rowW * 0.5f, cy});
        menu->addChild(armBtn);

        int hIdx = static_cast<int>(m_helpActions.size());
        m_helpActions.push_back({StrKey::SecWaveTest, StrKey::HelpSecWave, std::nullopt, "154686609", "154880959"});
        auto* infoBtn = makeGdInfoBtn(18.f, this, menu_selector(BmiPopup::onHelpClicked));
        infoBtn->setTag(hIdx);
        infoBtn->setPosition({rowW - kPadX - 11.f, cy});
        menu->addChild(infoBtn);

        y -= topBarH + 6.5f;
    }

    // 2. Players row (1P / 2P)
    {
        float cy = y - optionRowH * 0.5f;
        auto* rowLbl = CCLabelBMFont::create(ru ? "Игроки:" : "Players:", bodyFont().c_str());
        rowLbl->setScale(0.60f * bodyFontMul());
        rowLbl->setColor({186, 206, 232});
        rowLbl->setAnchorPoint({0.f, 0.5f});
        rowLbl->setPosition({kPadX, cy});
        card->addChild(rowLbl, 1);

        const StrKey pKeys[2] = { StrKey::WaveMode1P, StrKey::WaveMode2P };
        float gap = 10.f;
        float bW  = (ctrlW - gap) * 0.5f;
        for (int i = 0; i < 2; ++i) {
            bool active     = (static_cast<int>(selPlayers) == i);
            const char* spr = active ? "GJ_button_02.png" : "GJ_button_04.png";
            ccColor3B tint  = active ? ccColor3B{255, 255, 255} : ccColor3B{150, 165, 188};
            auto* pb = makeCleanGdBtn(
                tr(pKeys[i]), bW, optionRowH, spr,
                this, menu_selector(BmiPopup::onWavePlayersClicked), 0.37f, false, tint
            );
            pb->setTag(i);
            pb->setEnabled(!busy);
            pb->setOpacity(busy ? 130 : 255);
            pb->setPosition({ctrlX0 + bW * 0.5f + static_cast<float>(i) * (bW + gap), cy});
            menu->addChild(pb);
        }
        y -= optionRowH + 5.5f;
    }

    // 3. Delivery Mode row
    {
        float cy = y - optionRowH * 0.5f;
        auto* rowLbl = CCLabelBMFont::create(ru ? "Режим:" : "Mode:", bodyFont().c_str());
        rowLbl->setScale(0.60f * bodyFontMul());
        rowLbl->setColor({186, 206, 232});
        rowLbl->setAnchorPoint({0.f, 0.5f});
        rowLbl->setPosition({kPadX, cy});
        card->addChild(rowLbl, 1);

        struct DelivOpt { StrKey key; int modeVal; };
        const DelivOpt dOpts[2] = {
            {StrKey::ModeDeliveryUi,    static_cast<int>(bmi::bench::WaveDeliveryMode::UIThread)},
            {StrKey::ModeDeliveryIdeal, static_cast<int>(bmi::bench::WaveDeliveryMode::Ideal)}
        };
        float dGap = 10.f;
        float dW   = (ctrlW - dGap) * 0.5f;
        for (int i = 0; i < 2; ++i) {
            bool active     = (static_cast<int>(selDelivery) == dOpts[i].modeVal);
            const char* spr = active ? "GJ_button_02.png" : "GJ_button_04.png";
            ccColor3B tint  = active ? ccColor3B{255, 255, 255} : ccColor3B{150, 165, 188};
            auto* db = makeCleanGdBtn(
                tr(dOpts[i].key), dW, optionRowH, spr,
                this, menu_selector(BmiPopup::onWaveDeliveryClicked), 0.37f, false, tint
            );
            db->setTag(dOpts[i].modeVal);
            db->setEnabled(!busy);
            db->setOpacity(busy ? 130 : 255);
            db->setPosition({ctrlX0 + dW * 0.5f + static_cast<float>(i) * (dW + dGap), cy});
            menu->addChild(db);
        }
        y -= optionRowH + 5.5f;
    }

    // 4. Presets row
    {
        float cy = y - optionRowH * 0.5f;
        auto* rowLbl = CCLabelBMFont::create(ru ? "Пресет:" : "Preset:", bodyFont().c_str());
        rowLbl->setScale(0.60f * bodyFontMul());
        rowLbl->setColor({186, 206, 232});
        rowLbl->setAnchorPoint({0.f, 0.5f});
        rowLbl->setPosition({kPadX, cy});
        card->addChild(rowLbl, 1);

        const StrKey pKeysNs[4] = {
            StrKey::PresetStandard, StrKey::PresetCoS240,
            StrKey::PresetFast,     StrKey::PresetCustom
        };
        const StrKey pKeysMs[4] = {
            StrKey::PresetStandardMs, StrKey::PresetCoS240Ms,
            StrKey::PresetFastMs,     StrKey::PresetCustom
        };
        const StrKey* pKeys = allowNanos ? pKeysNs : pKeysMs;

        float pGap = 8.f;
        float pW   = (ctrlW - pGap * 3.f) / 4.f;
        for (int i = 0; i < 4; ++i) {
            bool active     = (static_cast<int>(selPreset) == i);
            const char* spr = active ? "GJ_button_02.png" : "GJ_button_04.png";
            ccColor3B tint  = active ? ccColor3B{255, 255, 255} : ccColor3B{150, 165, 188};
            auto* pb = makeCleanGdBtn(
                tr(pKeys[i]), pW, optionRowH, spr,
                this, menu_selector(BmiPopup::onWavePresetClicked), 0.35f, false, tint
            );
            pb->setTag(i);
            pb->setEnabled(!busy);
            pb->setOpacity(busy ? 130 : 255);
            pb->setPosition({ctrlX0 + pW * 0.5f + static_cast<float>(i) * (pW + pGap), cy});
            menu->addChild(pb);
        }
        y -= optionRowH + 7.f;
    }

    // 5. Custom Hold / Release / Cycles inputs
    if (showCustom) {
        float colW   = ctrlW / 3.f;
        float lblY   = y - 6.f;
        float rangeY = y - 16.f;
        float inpY   = y - 37.f;
        std::string durFilter = allowNanos ? "0123456789.," : "0123456789";
        size_t      durMaxCh  = allowNanos ? 10 : 3;
        StrKey      durRangeK = allowNanos ? StrKey::RangeWaveDurNs : StrKey::RangeWaveDurMs;

        auto addCustomField = [&](int col, StrKey kLbl, StrKey kRange, const std::string& initVal,
                                  const std::string& filt, size_t maxCh,
                                  std::function<bool(const std::string&)> cb) {
            float cx = ctrlX0 + colW * (static_cast<float>(col) + 0.5f);
            auto* fl = CCLabelBMFont::create(tr(kLbl), bodyFont().c_str());
            fl->setScale(0.56f * bodyFontMul());
            fl->setColor({240, 244, 252});
            fl->setPosition({cx, lblY});
            card->addChild(fl, 2);

            auto* rl = CCLabelBMFont::create(tr(kRange), bodyFont().c_str());
            rl->setScale(0.50f * bodyFontMul());
            rl->setColor({165, 205, 245});
            rl->setPosition({cx, rangeY});
            card->addChild(rl, 2);

            auto* inp = TextInput::create(colW * 1.04f, "", "bigFont.fnt");
            inp->setScale(0.68f);
            inp->setFilter(filt);
            inp->setMaxCharCount(maxCh);
            inp->setString(initVal, false);
            inp->setEnabled(!busy);
            inp->setPosition({cx, inpY});
            card->addChild(inp, 3);
            attachScrollFriendlyInputGuard(card, inp, !busy);
            inp->setCallback([inp, fl, rl, cb = std::move(cb)](std::string const& v) {
                bool ok = cb ? cb(v) : true;
                setTextInputDigitsColor(inp, ok ? ccColor3B{255, 255, 255} : ccColor3B{255, 75, 75});
                fl->setColor(ok ? ccColor3B{240, 244, 252} : ccColor3B{255, 95, 95});
                rl->setColor(ok ? ccColor3B{165, 205, 245} : ccColor3B{255, 95, 95});
            });
        };

        addCustomField(0, StrKey::LblCustomHold, durRangeK,
            bmi::bench::formatWaveDurationMs(wave.customHoldMs(), allowNanos),
            durFilter, durMaxCh,
            [allowNanos](const std::string& val) {
                double d = 0.0;
                if (!parseDoubleStrict(val, d) || !bmi::limits::isValidWaveDurationMs(d)) return false;
                if (!allowNanos && std::abs(d - std::round(d)) > 1e-6) return false;
                bmi::bench::WaveRunner::get().setCustomHoldMs(d);
                return true;
            }
        );
        addCustomField(1, StrKey::LblCustomRel, durRangeK,
            bmi::bench::formatWaveDurationMs(wave.customReleaseMs(), allowNanos),
            durFilter, durMaxCh,
            [allowNanos](const std::string& val) {
                double d = 0.0;
                if (!parseDoubleStrict(val, d) || !bmi::limits::isValidWaveDurationMs(d)) return false;
                if (!allowNanos && std::abs(d - std::round(d)) > 1e-6) return false;
                bmi::bench::WaveRunner::get().setCustomReleaseMs(d);
                return true;
            }
        );
        addCustomField(2, StrKey::LblCustomCycles, StrKey::RangeWaveCycles,
            std::to_string(wave.customCycles()),
            "0123456789", 4,
            [](const std::string& val) {
                int64_t n = 0;
                if (!parseIntStrict(val, n) || !bmi::limits::isValidWaveCycles(n)) return false;
                bmi::bench::WaveRunner::get().setCustomCycles(static_cast<int>(n));
                return true;
            }
        );
        y -= customBlockH;
    }

    // 6. Recessed result inset panel
    {
        auto* resBg = makeCleanPanel("square02b_001.png", {innerW, resBoxH}, {10, 16, 28}, 160);
        resBg->setPosition({rowW * 0.5f, y - resBoxH * 0.5f});
        card->addChild(resBg, 1);

        float ty = y - 6.f;
        if (inpStLbl && frmStLbl) {
            inpStLbl->setPosition({kPadX + 7.f, ty});
            card->addChild(inpStLbl, 2);
            ty -= inpStLbl->getScaledContentSize().height + 3.f;

            frmStLbl->setPosition({kPadX + 7.f, ty});
            card->addChild(frmStLbl, 2);
            ty -= frmStLbl->getScaledContentSize().height + 5.f;
        }
        resLbl->setPosition({kPadX + 7.f, ty});
        card->addChild(resLbl, 2);
    }

    rows.push_back(card);
    rows.push_back(makeReportExportRow(rowW));
}

void BmiPopup::buildLiveSubTab(std::vector<CCNode*>& rows, float rowW) {
    auto& live = bmi::bench::LiveRunner::get();
    auto  st   = live.state();
    bool  busy = live.isBusy();
    bool  ru   = (getLang() == Lang::RU);

    constexpr float kPadX   = 10.f;
    const float     innerW  = rowW - kPadX * 2.f;
    const float     sideCol = std::clamp(innerW * 0.12f, 44.f, 58.f);
    const float     ctrlW   = innerW - sideCol * 2.f;
    const float     resMaxW = innerW - 14.f;

    auto localizedVerdict = [ru](bmi::bench::ProbeVerdict v) -> const char* {
        switch (v) {
            case bmi::bench::ProbeVerdict::None:    return "N/A";
            case bmi::bench::ProbeVerdict::Perfect: return ru ? "ИДЕАЛЬНО" : "PERFECT";
            case bmi::bench::ProbeVerdict::Green:   return ru ? "ОТЛИЧНО" : "GOOD";
            case bmi::bench::ProbeVerdict::Yellow:  return ru ? "ВНИМАНИЕ" : "WARN";
            case bmi::bench::ProbeVerdict::Red:     return ru ? "ПРОБЛЕМА" : "ISSUE";
        }
        return "N/A";
    };

    auto localizedTsKind = [ru](bmi::bench::LiveTimestampKind k) -> const char* {
        switch (k) {
            case bmi::bench::LiveTimestampKind::None:         return ru ? "нет кликов" : "no clicks";
            case bmi::bench::LiveTimestampKind::Nanoseconds:  return ru ? "наносекунды" : "nanosecond";
            case bmi::bench::LiveTimestampKind::Milliseconds: return ru ? "1 мс" : "1 ms";
            case bmi::bench::LiveTimestampKind::MissingZero:  return ru ? "отсутствуют" : "missing";
        }
        return "n/a";
    };

    auto* desc = makeWrappedBodyLabel(tr(StrKey::LiveSubDesc), 0.61f, innerW, {195, 212, 234});
    desc->setAnchorPoint({0.f, 1.f});

    CCLabelBMFont* frmStLbl = nullptr;
    CCLabelBMFont* inpStLbl = nullptr;
    CCLabelBMFont* resLbl   = nullptr;
    float resultTextH       = 0.f;

    if (st == bmi::bench::LiveRunState::Armed) {
        resLbl = makeWrappedBodyLabel(tr(StrKey::LiveArmedNote), 0.62f, resMaxW, {255, 220, 100});
        resLbl->setAnchorPoint({0.f, 1.f});
        m_liveTestLbl = resLbl;
        resultTextH   = resLbl->getScaledContentSize().height;
    } else if (st == bmi::bench::LiveRunState::Running) {
        char buf[128];
        if (live.isPausedByDeath()) {
            std::snprintf(buf, sizeof(buf), "%s", tr(StrKey::LivePausedDeathNote));
        } else {
            std::snprintf(buf, sizeof(buf), tr(StrKey::LiveRunningPauseFmt),
                live.elapsedSec(), live.capturedButtonsSoFar());
        }
        resLbl = makeWrappedBodyLabel(buf, 0.62f, resMaxW, {115, 235, 255});
        resLbl->setAnchorPoint({0.f, 1.f});
        m_liveTestLbl = resLbl;
        resultTextH   = resLbl->getScaledContentSize().height;
    } else if (live.hasResult()) {
        auto const& r = live.lastResult();
        std::string frmExtra;
        if (r.framesVerdict == bmi::bench::ProbeVerdict::Yellow || r.framesVerdict == bmi::bench::ProbeVerdict::Red) {
            if (r.syncDriftSeen) {
                frmExtra = ru ? ", сбой синхронизации" : ", sync drift";
            } else if (r.drainDelta > 1) {
                frmExtra = ru ? fmt::format(", сбросы очереди: {}", r.drainDelta) : fmt::format(", queue drains: {}", r.drainDelta);
            }
        }
        std::string frmLine = ru
            ? fmt::format("Кадры: {} - за {:.1f} с игры (попыток: {}){}", localizedVerdict(r.framesVerdict), r.activeDurationSec, r.attemptsCount, frmExtra)
            : fmt::format("Frames: {} - {:.1f}s of play (attempts: {}){}", localizedVerdict(r.framesVerdict), r.activeDurationSec, r.attemptsCount, frmExtra);
        std::string inpLine = ru
            ? fmt::format("Ввод: {} - {} кликов (метки: {})", localizedVerdict(r.inputVerdict), r.buttonEvents, localizedTsKind(r.timestampKind))
            : fmt::format("Input: {} - {} clicks (timestamps: {})", localizedVerdict(r.inputVerdict), r.buttonEvents, localizedTsKind(r.timestampKind));

        frmStLbl = makeWrappedBodyLabel(frmLine, 0.63f, resMaxW, verdictColor(r.framesVerdict));
        frmStLbl->setAnchorPoint({0.f, 1.f});
        inpStLbl = makeWrappedBodyLabel(inpLine, 0.63f, resMaxW, verdictColor(r.inputVerdict));
        inpStLbl->setAnchorPoint({0.f, 1.f});

        std::string detail;
        detail += ru
            ? fmt::format("FPS: средн. {:.0f}, просадки до {:.0f}, пропуски VSync {:.1f}%\n",
                r.avgFps, r.low1Fps, r.latchMissPct)
            : fmt::format("FPS: avg {:.0f}, drops to {:.0f}, VSync misses {:.1f}%\n",
                r.avgFps, r.low1Fps, r.latchMissPct);

        if (r.hwTouchEvents > 0 || r.estTotalP50Ms > 0.0) {
            if (r.hwTouchEvents > 0 && r.estTotalP50Ms > 0.0) {
                detail += ru
                    ? fmt::format("Отклик ввода: касание {:.1f} мс, от нажатия до экрана ~{:.1f} мс\n",
                        r.kernelToUiP50Ms, r.estTotalP50Ms)
                    : fmt::format("Input response: touch {:.1f} ms, tap to screen ~{:.1f} ms\n",
                        r.kernelToUiP50Ms, r.estTotalP50Ms);
            } else if (r.hwTouchEvents > 0) {
                detail += ru
                    ? fmt::format("Отклик ввода: задержка касания {:.1f} мс\n", r.kernelToUiP50Ms)
                    : fmt::format("Input response: touch delay {:.1f} ms\n", r.kernelToUiP50Ms);
            } else if (r.estTotalP50Ms > 0.0) {
                detail += ru
                    ? fmt::format("Отклик ввода: от нажатия до экрана ~{:.1f} мс\n", r.estTotalP50Ms)
                    : fmt::format("Input response: tap to screen ~{:.1f} ms\n", r.estTotalP50Ms);
            }
        }

        if (r.hasLiveWaveError) {
            detail += ru
                ? fmt::format("Точность на волне ({} кликов): обычно {:.2f} мс, макс {:.2f} мс\n",
                    r.liveWaveClicks, r.liveClickErrP50Ms, r.liveClickErrMaxMs)
                : fmt::format("Wave click accuracy ({} clicks): typical {:.2f} ms, max {:.2f} ms\n",
                    r.liveWaveClicks, r.liveClickErrP50Ms, r.liveClickErrMaxMs);
        }

        if (r.cbfWasActive && (r.clampedEvents > 0 || r.resyncCount > 0)) {
            detail += ru
                ? fmt::format("Потери ввода: обрезано {:.1f}%, рассинхроны: {}\n", r.clampedPct, r.resyncCount)
                : fmt::format("Input drops: clipped {:.1f}%, clock resyncs: {}\n", r.clampedPct, r.resyncCount);
        }

        if (r.hasMarginRec) {
            detail += ru
                ? fmt::format("Совет: для этого уровня подойдет запас VSync ~{:.2f} мс (вкладка Кадры)", r.recommendedMarginMs)
                : fmt::format("Tip: a VSync Safety Margin around {:.2f} ms fits this level (Frames tab)", r.recommendedMarginMs);
        } else if (!detail.empty() && detail.back() == '\n') {
            detail.pop_back();
        }

        resLbl = makeWrappedBodyLabel(detail, 0.61f, resMaxW, {220, 232, 248});
        resLbl->setAnchorPoint({0.f, 1.f});
        m_liveTestLbl = resLbl;
        resultTextH = frmStLbl->getScaledContentSize().height + 3.f
                    + inpStLbl->getScaledContentSize().height + 5.f
                    + resLbl->getScaledContentSize().height;
    } else {
        resLbl = makeWrappedBodyLabel(tr(StrKey::LblNotRunYet), 0.62f, resMaxW, {175, 192, 215});
        resLbl->setAnchorPoint({0.f, 1.f});
        m_liveTestLbl = resLbl;
        resultTextH   = resLbl->getScaledContentSize().height;
    }

    const float topBarH = 24.5f;
    const float resBoxH = resultTextH + 12.f;

    float cardH = 8.f + topBarH + 7.f
                      + desc->getScaledContentSize().height + 7.f
                      + resBoxH + 8.f;
    auto* card = CCNode::create();
    card->setContentSize({rowW, cardH});

    auto* bg = makeCleanPanel("square02b_001.png", {rowW, cardH}, {18, 28, 44}, 130);
    bg->setPosition({rowW * 0.5f, cardH * 0.5f});
    card->addChild(bg, 0);

    auto* menu = ScrollFriendlyMenu::create();
    menu->setPosition({0.f, 0.f});
    card->addChild(menu, 2);

    float y = cardH - 8.f;

    // Centered Start Live button (always Until Pause, no Apply Margin clutter) + [i] on right
    {
        const float cy   = y - topBarH * 0.5f;
        const float armW = std::min(196.f, ctrlW * 0.60f);

        auto* armBtn = makeCleanGdBtn(
            busy ? tr(StrKey::BtnCancelLive) : tr(StrKey::BtnStartLive),
            armW, topBarH, busy ? "GJ_button_06.png" : "GJ_button_01.png",
            this, menu_selector(BmiPopup::onLiveArmClicked), 0.43f, false
        );
        armBtn->setPosition({rowW * 0.5f, cy});
        menu->addChild(armBtn);

        int hIdx = static_cast<int>(m_helpActions.size());
        m_helpActions.push_back({StrKey::SubTabLive, StrKey::HelpSecLive, std::nullopt, "", ""});
        auto* infoBtn = makeGdInfoBtn(18.f, this, menu_selector(BmiPopup::onHelpClicked));
        infoBtn->setTag(hIdx);
        infoBtn->setPosition({rowW - kPadX - 11.f, cy});
        menu->addChild(infoBtn);

        y -= topBarH + 7.f;
    }

    desc->setPosition({kPadX, y});
    card->addChild(desc, 1);
    y -= desc->getScaledContentSize().height + 7.f;

    {
        auto* resBg = makeCleanPanel("square02b_001.png", {innerW, resBoxH}, {10, 16, 28}, 160);
        resBg->setPosition({rowW * 0.5f, y - resBoxH * 0.5f});
        card->addChild(resBg, 1);

        float ty = y - 6.f;
        if (frmStLbl && inpStLbl) {
            frmStLbl->setPosition({kPadX + 7.f, ty});
            card->addChild(frmStLbl, 2);
            ty -= frmStLbl->getScaledContentSize().height + 3.f;

            inpStLbl->setPosition({kPadX + 7.f, ty});
            card->addChild(inpStLbl, 2);
            ty -= inpStLbl->getScaledContentSize().height + 5.f;
        }
        resLbl->setPosition({kPadX + 7.f, ty});
        card->addChild(resLbl, 2);
    }

    rows.push_back(card);
    rows.push_back(makeReportExportRow(rowW));
}

void BmiPopup::buildSensorSubTab(std::vector<CCNode*>& rows, float rowW) {
    auto& probe = bmi::bench::SensorProbe::get();
    bool ru = (getLang() == Lang::RU);
    constexpr float kPadX   = 10.f;
    const float     innerW  = rowW - kPadX * 2.f;
    const float     sideCol = std::clamp(innerW * 0.12f, 44.f, 58.f);
    const float     ctrlW   = innerW - sideCol * 2.f;
    const float     resMaxW = innerW - 14.f;

    auto* desc = makeWrappedBodyLabel(tr(StrKey::ProbeDesc), 0.61f, innerW, {195, 212, 234});
    desc->setAnchorPoint({0.f, 1.f});

    std::string resText;
    ccColor3B resColor = {175, 192, 215};
    if (probe.isRunning()) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), tr(StrKey::ProbeRunningFmt), probe.remainingSec(), probe.liveSampleCount());
        resText  = buf;
        resColor = {255, 220, 100};
    } else if (probe.hasResult()) {
        auto const& p = probe.lastResult();
        resText = ru
            ? fmt::format(
                "Сенсор: {} - частота ~{:.0f} Гц (пик {:.0f} Гц)\n"
                "Задержка касания: обычно {:.1f} мс, макс {:.1f} мс (замеров: {})\n"
                "Совет: для этого экрана подойдет Окно ввода {:.1f} мс (вкладка CBF)",
                verdictLabel(p.verdict), p.pollingMedianHz, p.pollingP95Hz,
                p.deliveryP50Ms, p.deliveryMaxMs, p.totalSamples,
                p.recommendedWindowMs)
            : fmt::format(
                "Touchscreen: {} - polling ~{:.0f} Hz (peak {:.0f} Hz)\n"
                "Touch delay: typical {:.1f} ms, max {:.1f} ms ({} samples)\n"
                "Tip: an Input Window of {:.1f} ms fits this screen (CBF tab)",
                verdictLabel(p.verdict), p.pollingMedianHz, p.pollingP95Hz,
                p.deliveryP50Ms, p.deliveryMaxMs, p.totalSamples,
                p.recommendedWindowMs);
        resColor = verdictColor(p.verdict);
    } else {
        resText = tr(StrKey::LblNotRunYet);
    }

    auto* resLbl = makeWrappedBodyLabel(resText, 0.61f, resMaxW, resColor);
    resLbl->setAnchorPoint({0.f, 1.f});
    m_probeLiveLbl = resLbl;

    const float topBarH = 24.5f;
    const float resBoxH = resLbl->getScaledContentSize().height + 12.f;
    float cardH = 8.f + topBarH + 7.f
                      + desc->getScaledContentSize().height + 7.f
                      + resBoxH + 8.f;
    auto* card = CCNode::create();
    card->setContentSize({rowW, cardH});

    auto* bg = makeCleanPanel("square02b_001.png", {rowW, cardH}, {18, 28, 44}, 130);
    bg->setPosition({rowW * 0.5f, cardH * 0.5f});
    card->addChild(bg, 0);

    auto* menu = ScrollFriendlyMenu::create();
    menu->setPosition({0.f, 0.f});
    card->addChild(menu, 2);

    float y  = cardH - 8.f;
    float cy = y - topBarH * 0.5f;
    {
        // Clean single centered Start button (no Apply Window button clutter) + [i] on right
        const float runW = std::min(196.f, ctrlW * 0.60f);
        auto* runBtn = makeCleanGdBtn(
            tr(StrKey::BtnOpenProbe), runW, topBarH, "GJ_button_01.png",
            this, menu_selector(BmiPopup::onProbeToggleClicked), 0.43f, false
        );
        runBtn->setPosition({rowW * 0.5f, cy});
        menu->addChild(runBtn);

        int hIdx = static_cast<int>(m_helpActions.size());
        m_helpActions.push_back({StrKey::SecSensorProbe, StrKey::HelpSecProbe, std::nullopt, "", ""});
        auto* infoBtn = makeGdInfoBtn(18.f, this, menu_selector(BmiPopup::onHelpClicked));
        infoBtn->setTag(hIdx);
        infoBtn->setPosition({rowW - kPadX - 11.f, cy});
        menu->addChild(infoBtn);
    }
    y -= topBarH + 7.f;

    desc->setPosition({kPadX, y});
    card->addChild(desc, 1);
    y -= desc->getScaledContentSize().height + 7.f;

    auto* resBg = makeCleanPanel("square02b_001.png", {innerW, resBoxH}, {10, 16, 28}, 160);
    resBg->setPosition({rowW * 0.5f, y - resBoxH * 0.5f});
    card->addChild(resBg, 1);

    resLbl->setPosition({kPadX + 7.f, y - 6.f});
    card->addChild(resLbl, 2);

    rows.push_back(card);
    rows.push_back(makeReportExportRow(rowW));
}

void BmiPopup::buildHelpSubTab(std::vector<CCNode*>& rows, float rowW) {
    {
        auto* titleLbl = makeWrappedBodyLabel(tr(StrKey::TestsHelpListTitle), 0.68f, rowW - 20.f, {255, 225, 115});
        titleLbl->setAnchorPoint({0.f, 1.f});
        auto* bodyLbl = makeWrappedBodyLabel(tr(StrKey::TestsHelpListDesc), 0.62f, rowW - 20.f, {220, 234, 250});
        bodyLbl->setAnchorPoint({0.f, 1.f});

        float cardH = 16.f + titleLbl->getScaledContentSize().height + 4.f
                           + bodyLbl->getScaledContentSize().height + 34.f;
        auto* card = CCNode::create();
        card->setContentSize({rowW, cardH});

        auto* bg = makeCleanPanel("square02b_001.png", {rowW, cardH}, {18, 32, 52}, 165);
        bg->setPosition({rowW * 0.5f, cardH * 0.5f});
        card->addChild(bg, 0);

        float y = cardH - 8.f;
        titleLbl->setPosition({10.f, y});
        card->addChild(titleLbl, 1);
        y -= titleLbl->getScaledContentSize().height + 4.f;
        bodyLbl->setPosition({10.f, y});
        card->addChild(bodyLbl, 1);

        auto* menu = ScrollFriendlyMenu::create();
        menu->setPosition({0.f, 0.f});
        card->addChild(menu, 2);

        auto* listBtn = makeCleanGdBtn(
            tr(StrKey::BtnCopyListId), std::min(rowW - 40.f, 188.f), 23.f, "GJ_button_04.png",
            this, menu_selector(BmiPopup::onCopyTestListIdClicked), 0.40f, false
        );
        listBtn->setPosition({rowW * 0.5f, 17.5f});
        menu->addChild(listBtn);

        rows.push_back(card);
    }

    struct GuideCard { StrKey title; StrKey body; ccColor3B titleCol; };
    const GuideCard cards[3] = {
        { StrKey::TestsHelpWaveTitle,   StrKey::TestsHelpWaveDesc,   {125, 225, 255} },
        { StrKey::TestsHelpLiveTitle,   StrKey::TestsHelpLiveDesc,   {130, 240, 175} },
        { StrKey::TestsHelpSensorTitle, StrKey::TestsHelpSensorDesc, {255, 220, 115} }
    };
    for (auto const& c : cards) {
        auto* tLbl = makeWrappedBodyLabel(tr(c.title), 0.68f, rowW - 20.f, c.titleCol);
        tLbl->setAnchorPoint({0.f, 1.f});
        auto* bLbl = makeWrappedBodyLabel(tr(c.body), 0.62f, rowW - 20.f, {225, 236, 250});
        bLbl->setAnchorPoint({0.f, 1.f});

        float cardH = 16.f + tLbl->getScaledContentSize().height + 4.f + bLbl->getScaledContentSize().height;
        auto* card = CCNode::create();
        card->setContentSize({rowW, cardH});

        auto* bg = makeCleanPanel("square02b_001.png", {rowW, cardH}, {18, 28, 44}, 130);
        bg->setPosition({rowW * 0.5f, cardH * 0.5f});
        card->addChild(bg, 0);

        float y = cardH - 8.f;
        tLbl->setPosition({10.f, y});
        card->addChild(tLbl, 1);
        y -= tLbl->getScaledContentSize().height + 4.f;
        bLbl->setPosition({10.f, y});
        card->addChild(bLbl, 1);

        rows.push_back(card);
    }
}

void BmiPopup::buildOtherTab(std::vector<CCNode*>& rows, float rowW) {
    auto& cfg = bmi::core::Config::get();

    rows.push_back(makeSectionHeader(StrKey::SecOther, StrKey::HelpSecOther, rowW));

    // Notifications launcher row (opens NotificationsPopup with all warning toggles)
    {
        const float rowH = 32.f;
        auto* row = CCNode::create();
        row->setContentSize({rowW, rowH});

        auto* bg = makeCleanPanel("square02b_001.png", {rowW, rowH}, {22, 32, 50}, 130);
        bg->setPosition({rowW * 0.5f, rowH * 0.5f});
        row->addChild(bg, 0);

        int onCnt = 0;
        uint8_t mask = currentNotifMask();
        for (int b = 0; b < 4; ++b) {
            if (mask & (1u << b)) onCnt++;
        }

        auto* lbl = CCLabelBMFont::create(tr(StrKey::LblNotifications), bodyFont().c_str());
        float baseScale = 0.68f * bodyFontMul();
        lbl->setScale(baseScale);
        float maxLblW = rowW - 148.f;
        if (lbl->getScaledContentSize().width > maxLblW && lbl->getScaledContentSize().width > 0.1f) {
            lbl->setScale(baseScale * (maxLblW / lbl->getScaledContentSize().width));
        }
        lbl->setColor({245, 248, 255});
        lbl->setAnchorPoint({0.f, 0.5f});
        lbl->setPosition({8.f, rowH * 0.5f});
        row->addChild(lbl, 1);

        auto* menu = ScrollFriendlyMenu::create();
        menu->setPosition({0.f, 0.f});
        row->addChild(menu, 3);

        int hIdx = static_cast<int>(m_helpActions.size());
        m_helpActions.push_back({StrKey::LblNotifications, StrKey::HelpNotifications, std::nullopt});
        auto* helpBtn = makeGdInfoBtn(16.f, this, menu_selector(BmiPopup::onHelpClicked));
        helpBtn->setTag(hIdx);
        float infoX = std::min(8.f + lbl->getScaledContentSize().width + 12.f, rowW - 118.f);
        helpBtn->setPosition({infoX, rowH * 0.5f});
        menu->addChild(helpBtn);

        std::string btnTxt = fmt::format("{} ({}/4)", tr(StrKey::BtnConfigure), onCnt);
        auto* openBtn = makeCleanGdBtn(
            btnTxt, 96.f, 22.f, "GJ_button_05.png",
            this, menu_selector(BmiPopup::onNotificationsBtnClicked), 0.36f, false
        );
        openBtn->setPosition({rowW - 55.f, rowH * 0.5f});
        menu->addChild(openBtn);

        rows.push_back(row);
    }

    rows.push_back(makeToggleRow(
        StrKey::LblDebugLog, "debug-logging",
        cfg.debugLog.load(), true,
        StrKey::HelpDebugLog, std::nullopt, rowW
    ));
}
void BmiPopup::onTabClicked(CCObject* sender) {
    int tab = sender ? sender->getTag() : 0;
    if (tab == m_activeTab || tab < 0 || tab > 4) return;
    m_activeTab = tab;
    if (m_tabMenu) {
        m_tabMenu->removeFromParent();
        m_tabMenu = nullptr;
    }
    buildTabBar();
    buildTabContent(false);
    refreshLiveStatusBar();
}

void BmiPopup::onLangClicked(CCObject*) {
    toggleLang();
    rebuildAll(true);
}

void BmiPopup::onStatusBtnClicked(CCObject*) {
    if (auto* p = SystemStatusPopup::create()) p->show();
}

void BmiPopup::onNotificationsBtnClicked(CCObject*) {
    if (auto* p = NotificationsPopup::create()) p->show();
}

void BmiPopup::onToggleClicked(CCObject* sender) {
    auto* tog = typeinfo_cast<CCMenuItemToggler*>(sender);
    if (!tog) return;
    int idx = tog->getTag();
    if (idx < 0 || static_cast<size_t>(idx) >= m_toggleActions.size()) return;

    // CCMenuItemToggler triggers callback BEFORE flipping its internal toggled state
    bool newVal = !tog->isToggled();
    auto action = m_toggleActions[static_cast<size_t>(idx)];
    Mod::get()->setSettingValue<bool>(action.settingId, newVal);

    if (action.rebuild) {
        this->buildTabContent(true);
    }
}

void BmiPopup::onHelpClicked(CCObject* sender) {
    int idx = sender ? sender->getTag() : -1;
    if (idx < 0 || static_cast<size_t>(idx) >= m_helpActions.size()) return;
    auto const& act = m_helpActions[static_cast<size_t>(idx)];
    std::string title = std::string(tr(StrKey::HelpTitlePrefix)) + tr(act.titleKey);
    if (auto* p = HelpPopup::create(title, tr(act.bodyKey), act.subId, act.copyableLevelId, act.copyableListId)) {
        p->show();
    }
}

void BmiPopup::onStepClicked(CCObject* sender) {
    int idx = sender ? sender->getTag() : -1;
    if (idx < 0 || static_cast<size_t>(idx) >= m_stepActions.size()) return;
    auto act = m_stepActions[static_cast<size_t>(idx)];
    if (act.fn) act.fn(act.dir);
}

void BmiPopup::onProbeToggleClicked(CCObject*) {
    if (!bmi::platform::TouchBridge::get().isReady()) {
        showBmiToast(tr(StrKey::NotifBridgeNotReady), NotificationIcon::Error, 2.5f);
        return;
    }
    if (auto* p = SensorProbePopup::create()) {
        p->show();
    }
}

void BmiPopup::onWavePlayersClicked(CCObject* sender) {
    int idx = sender ? sender->getTag() : 0;
    if (idx < 0 || idx > 1) return;
    bmi::bench::WaveRunner::get().setPlayerMode(static_cast<bmi::bench::WavePlayerMode>(idx));
    buildTabContent(true);
}

void BmiPopup::onWavePresetClicked(CCObject* sender) {
    int idx = sender ? sender->getTag() : 0;
    if (idx < 0 || idx > 3) return;
    bmi::bench::WaveRunner::get().setSelectedPreset(static_cast<bmi::bench::WavePreset>(idx));
    buildTabContent(true);
}

void BmiPopup::onTestSubTabClicked(CCObject* sender) {
    int sub = sender ? sender->getTag() : 0;
    if (sub == m_activeTestSubTab || sub < 0 || sub > 3) return;
    m_activeTestSubTab = sub;
    s_savedTestSubTab  = sub;
    buildTabContent(false);
}

void BmiPopup::onWaveDeliveryClicked(CCObject* sender) {
    int idx = sender ? sender->getTag() : 0;
    if (idx < 0 || idx > 1) return;
    bmi::bench::WaveRunner::get().setDeliveryMode(static_cast<bmi::bench::WaveDeliveryMode>(idx));
    buildTabContent(true);
}

void BmiPopup::onWaveArmClicked(CCObject*) {
    auto& wave = bmi::bench::WaveRunner::get();
    if (wave.isBusy()) {
        wave.cancel();
    } else if (!wave.armCurrent()) {
        showBmiToast(tr(StrKey::NotifBridgeNotReady), NotificationIcon::Error, 2.5f);
        return;
    } else {
        showBmiToast(tr(StrKey::NotifWaveArmed), NotificationIcon::Info, 3.0f);
    }
    m_wasWaveBusy = wave.isBusy();
    buildTabContent(true);
}

void BmiPopup::onLiveArmClicked(CCObject*) {
    auto& live = bmi::bench::LiveRunner::get();
    if (live.isBusy()) {
        live.cancel();
    } else if (live.armCurrent()) {
        showBmiToast(tr(StrKey::NotifLiveArmed), NotificationIcon::Info, 3.0f);
    }
    m_wasLiveBusy = live.isBusy();
    m_wasWaveBusy = bmi::bench::WaveRunner::get().isBusy();
    buildTabContent(true);
}

void BmiPopup::onCopyTestLevelIdClicked(CCObject*) {
    geode::utils::clipboard::write(bmi::bench::WaveRunner::get().activeTestLevelId());
    showBmiToast(tr(StrKey::NotifLevelIdCopied), NotificationIcon::Success, 2.5f);
}

void BmiPopup::onCopyTestListIdClicked(CCObject*) {
    geode::utils::clipboard::write("2822551");
    showBmiToast(tr(StrKey::NotifListIdCopied), NotificationIcon::Success, 2.5f);
}

void BmiPopup::onCopyReportClicked(CCObject*) {
    bool ok = bmi::bench::copyReportToClipboard();
    showBmiToast(
        ok ? tr(StrKey::NotifReportCopied) : tr(StrKey::NotifReportFailed),
        ok ? NotificationIcon::Success : NotificationIcon::Error,
        2.5f
    );
}

void BmiPopup::onSaveReportClicked(CCObject*) {
    bmi::bench::saveReportWithPicker([](bool ok, bool cancelled, std::string pathOrErr) {
        if (cancelled) return;
        if (ok && !pathOrErr.empty()) {
            std::string msg = std::string(tr(StrKey::NotifReportSaved)) + pathOrErr;
            showBmiToast(msg, NotificationIcon::Success, 3.5f);
        } else {
            showBmiToast(tr(StrKey::NotifReportFailed), NotificationIcon::Error, 2.5f);
        }
    });
}

void BmiPopup::refreshLiveStatusBar() {
    auto  sync   = bmi::sync::FramePacer::get().snapshot();
    auto& cfg    = bmi::core::Config::get();
    auto& status = bmi::core::StatusRegistry::get();
    bool  ru     = (getLang() == Lang::RU);

    // Human-friendly top status bar (zero internal jargon like a2p/Anchor:LOCKED)
    if (m_statusBarLbl) {
        std::string bar;
        if (ru) {
            bar = fmt::format("{} Гц | Синхр.: {}", sync.hwHz, sync.anchorActive ? "активна" : "выкл");
            if (sync.a2pMs > 0.05) {
                bar += fmt::format(" | Задержка экрана: {:.1f} мс", sync.a2pMs);
            }
            bar += fmt::format(" | CBF: {}", cfg.cbfEnabled.load() ? "ВКЛ" : "ВЫКЛ");
        } else {
            bar = fmt::format("{} Hz | Sync: {}", sync.hwHz, sync.anchorActive ? "Active" : "Off");
            if (sync.a2pMs > 0.05) {
                bar += fmt::format(" | Display delay: {:.1f} ms", sync.a2pMs);
            }
            bar += fmt::format(" | CBF: {}", cfg.cbfEnabled.load() ? "ON" : "OFF");
        }
        m_statusBarLbl->setString(bar.c_str());
        float maxW  = m_winW - 40.f;
        float baseS = 0.64f * bodyFontMul();
        m_statusBarLbl->setScale(baseS);
        if (m_statusBarLbl->getScaledContentSize().width > maxW) {
            m_statusBarLbl->setScale(baseS * (maxW / m_statusBarLbl->getScaledContentSize().width));
        }
    }

    // Input tab bottom card: clean, readable player telemetry
    if (m_liveInputLbl) {
        auto unbufSt = status.getStatus(bmi::core::SubsystemId::UnbufferedTouch);
        auto tsSt    = status.getStatus(bmi::core::SubsystemId::TouchTimestamps);
        auto& bridge = bmi::platform::TouchBridge::get();
        auto& probe  = bmi::bench::SensorProbe::get();

        int dropped = bridge.getDroppedMoveCount();
        const char* tsMode = (tsSt.capability == bmi::core::Capability::Supported)
            ? (ru ? "наносекунды" : "nanosecond")
            : (ru ? "1 мс" : "1 ms");

        std::string line3;
        if (probe.hasResult()) {
            auto const& p = probe.lastResult();
            line3 = ru
                ? fmt::format("Тест сенсора: ~{:.0f} Гц, задержка касания ~{:.1f} мс", p.pollingMedianHz, p.deliveryP50Ms)
                : fmt::format("Sensor test: ~{:.0f} Hz, touch delay ~{:.1f} ms", p.pollingMedianHz, p.deliveryP50Ms);
        } else {
            line3 = ru
                ? "Тест сенсора: еще не пройден (вкладка Тесты)"
                : "Sensor test: not run yet (Tests tab)";
        }

        std::string text = ru
            ? fmt::format(
                "Быстрый ввод: {} | Точность меток: {}\n"
                "Фильтр сдвига: отсечено {} событий | Окно ввода: {:.1f} мс\n"
                "{}",
                trRuntimeState(unbufSt.runtime), tsMode,
                dropped, cfg.inputWindowMs.load(),
                line3)
            : fmt::format(
                "Fast touch: {} | Touch clock: {}\n"
                "Slide filter: {} filtered | Input Window: {:.1f} ms\n"
                "{}",
                trRuntimeState(unbufSt.runtime), tsMode,
                dropped, cfg.inputWindowMs.load(),
                line3);

        m_liveInputLbl->setString(text.c_str());
        float maxW  = m_winW - 58.f;
        float baseS = 0.61f * bodyFontMul();
        m_liveInputLbl->setScale(baseS);
        if (m_liveInputLbl->getScaledContentSize().width > maxW && m_liveInputLbl->getScaledContentSize().width > 0.1f) {
            m_liveInputLbl->setScale(baseS * (maxW / m_liveInputLbl->getScaledContentSize().width));
        }
    }

    // Frames tab bottom card: clean, readable display & pacing telemetry
    if (m_liveSyncLbl) {
        auto ancSt  = status.getStatus(bmi::core::SubsystemId::VsyncAnchor);
        auto adpfSt = status.getStatus(bmi::core::SubsystemId::AdpfHint);
        int64_t tgtFps = cfg.targetFps.load();
        std::string tgtStr = (tgtFps == 0)
            ? (ru ? fmt::format("авто ({} FPS)", sync.hwHz) : fmt::format("Auto ({} FPS)", sync.hwHz))
            : fmt::format("{} FPS", tgtFps);

        std::string text = ru
            ? fmt::format(
                "Экран: {} Гц | Лимит: {} | Синхр. VSync: {}\n"
                "Задержка экрана: {:.1f} мс | Запас до кадра: {:.2f} мс (цель {:.2f} мс)\n"
                "Пропуски VSync: {} | Медленные кадры: {} | Ускорение CPU: {}",
                sync.hwHz, tgtStr, trRuntimeState(ancSt.runtime),
                sync.a2pMs, sync.waitMs, cfg.vsyncMarginMs.load(),
                sync.latchMissCnt, sync.overrunCnt, trRuntimeState(adpfSt.runtime))
            : fmt::format(
                "Display: {} Hz | Cap: {} | VSync sync: {}\n"
                "Display delay: {:.1f} ms | Frame headroom: {:.2f} ms (target {:.2f} ms)\n"
                "VSync misses: {} | Slow frames: {} | CPU boost: {}",
                sync.hwHz, tgtStr, trRuntimeState(ancSt.runtime),
                sync.a2pMs, sync.waitMs, cfg.vsyncMarginMs.load(),
                sync.latchMissCnt, sync.overrunCnt, trRuntimeState(adpfSt.runtime));

        m_liveSyncLbl->setString(text.c_str());
        float maxW  = m_winW - 58.f;
        float baseS = 0.61f * bodyFontMul();
        m_liveSyncLbl->setScale(baseS);
        if (m_liveSyncLbl->getScaledContentSize().width > maxW && m_liveSyncLbl->getScaledContentSize().width > 0.1f) {
            m_liveSyncLbl->setScale(baseS * (maxW / m_liveSyncLbl->getScaledContentSize().width));
        }
    }
}

void BmiPopup::onLiveTick(float) {
    refreshLiveStatusBar();

    auto& status = bmi::core::StatusRegistry::get();
    uint64_t rev = status.revision();
    if (rev != m_lastStatusRev) {
        m_lastStatusRev = rev;
        auto snap = status.snapshotAll();
        for (auto const& b : m_liveDots) {
            const auto idx = static_cast<size_t>(b.id);
            if (b.dot && idx < bmi::core::kSubsystemCount) {
                updateStatusDot(b.dot, snap[idx]);
            }
        }
    }

    auto& probe = bmi::bench::SensorProbe::get();
    auto& wave  = bmi::bench::WaveRunner::get();
    auto& live  = bmi::bench::LiveRunner::get();
    bool     probeNow = probe.isRunning();
    bool     waveNow  = wave.isBusy();
    bool     liveNow  = live.isBusy();
    uint64_t probeRev = probe.resultRevision();
    uint64_t liveRev  = live.resultRevision();

    if (m_activeTab == 3) {
        if (m_wasProbeRunning != probeNow || m_wasWaveBusy != waveNow ||
            m_wasLiveBusy != liveNow || m_lastProbeRev != probeRev || m_lastLiveRev != liveRev) {
            m_wasProbeRunning = probeNow;
            m_wasWaveBusy     = waveNow;
            m_wasLiveBusy     = liveNow;
            m_lastProbeRev    = probeRev;
            m_lastLiveRev     = liveRev;
            buildTabContent(true);
            return;
        }
        if (probeNow && m_probeLiveLbl) {
            char buf[96];
            std::snprintf(buf, sizeof(buf), tr(StrKey::ProbeRunningFmt), probe.remainingSec(), probe.liveSampleCount());
            m_probeLiveLbl->setString(buf);
        }
        if (waveNow && m_waveLiveLbl && wave.state() == bmi::bench::WaveRunState::Running) {
            char buf[96];
            std::snprintf(buf, sizeof(buf), tr(StrKey::WaveRunningFmt), wave.injectedSoFar(), wave.plannedEdges());
            m_waveLiveLbl->setString(buf);
        }
        if (liveNow && m_liveTestLbl && live.state() == bmi::bench::LiveRunState::Running) {
            char buf[128];
            if (live.isPausedByDeath()) {
                std::snprintf(buf, sizeof(buf), "%s", tr(StrKey::LivePausedDeathNote));
            } else {
                std::snprintf(buf, sizeof(buf), tr(StrKey::LiveRunningPauseFmt),
                    live.elapsedSec(), live.capturedButtonsSoFar());
            }
            m_liveTestLbl->setString(buf);
        }
    } else {
        m_wasProbeRunning = probeNow;
        m_wasWaveBusy     = waveNow;
        m_wasLiveBusy     = liveNow;
        m_lastProbeRev    = probeRev;
        m_lastLiveRev     = liveRev;
        if (m_activeTab == 4) {
            uint8_t curMask = currentNotifMask();
            if (curMask != m_lastNotifMask) {
                m_lastNotifMask = curMask;
                buildTabContent(true);
            }
        }
    }
}

} // namespace bmi::ui
