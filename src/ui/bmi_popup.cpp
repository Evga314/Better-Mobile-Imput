#include "bmi_popup.hpp"
#include "help_popup.hpp"
#include "sensor_probe_popup.hpp"
#include "widgets.hpp"
#include "../bench/report_builder.hpp"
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
    m_winW = std::clamp(win.width * 0.86f, 360.f, 470.f);
    m_winH = std::clamp(win.height * 0.88f, 248.f, 300.f);
    m_activeTab = std::clamp(initialTab, 0, 4);

    if (!Popup::init(m_winW, m_winH, "GJ_square01.png")) return false;

    m_lastStatusRev   = bmi::core::StatusRegistry::get().revision();
    m_lastProbeRev    = bmi::bench::SensorProbe::get().resultRevision();
    m_wasProbeRunning = bmi::bench::SensorProbe::get().isRunning();
    m_wasWaveBusy     = bmi::bench::WaveRunner::get().isBusy();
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
    float scrollH = m_winH - 96.f;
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
    float gap    = 4.f;
    float btnW   = (totalW - gap * 4.f) / 5.f;
    float btnH   = 22.f;
    float y      = m_winH - 68.f;
    float startX = 14.f + btnW * 0.5f;

    for (int i = 0; i < 5; ++i) {
        const char* bg = (i == m_activeTab) ? "GJ_button_01.png" : "GJ_button_04.png";
        auto* btn = makeCleanGdBtn(
            tr(keys[i]), btnW, btnH, bg,
            this, menu_selector(BmiPopup::onTabClicked), 0.41f, false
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

    float scrollW = m_winW - 36.f;
    float scrollH = m_winH - 104.f;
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
    auto* lbl = CCLabelBMFont::create(tr(titleKey), headerFont().c_str());
    float baseScale = 0.42f * headerFontMul();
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
    std::string listId  = (helpKey == StrKey::HelpSecWave) ? "2822551" : "";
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
    const float cardH = 78.f;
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
    const float cardH = 78.f;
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

void BmiPopup::buildTestsTab(std::vector<CCNode*>& rows, float rowW) {
    auto& probe = bmi::bench::SensorProbe::get();
    auto& wave  = bmi::bench::WaveRunner::get();

    // 1. Wave Engine Test card (top) (persisted preset, delivery mode & optional custom ns/ms inputs)
    rows.push_back(makeSectionHeader(StrKey::SecWaveTest, StrKey::HelpSecWave, rowW));
    {
        auto selPreset   = wave.selectedPreset();
        auto selDelivery = wave.deliveryMode();
        bool allowNanos  = (selDelivery != bmi::bench::WaveDeliveryMode::UIThread) &&
                           wave.supportsNanosecondInput();
        bool showCustom  = (selPreset == bmi::bench::WavePreset::Custom);
        bool busy        = wave.isBusy();

        auto* desc = makeWrappedBodyLabel(tr(StrKey::WaveDesc), 0.60f, rowW - 14.f, {205, 218, 238});
        desc->setAnchorPoint({0.f, 1.f});

        bool ru = (getLang() == Lang::RU);
        auto st = wave.state();
        CCLabelBMFont* inpStLbl = nullptr;
        CCLabelBMFont* frmStLbl = nullptr;
        CCLabelBMFont* resLbl   = nullptr;
        float resultBlockH      = 0.f;

        auto localizedVerdict = [ru](bmi::bench::ProbeVerdict v) -> const char* {
            switch (v) {
                case bmi::bench::ProbeVerdict::Perfect: return ru ? "ИДЕАЛЬНО" : "PERFECT";
                case bmi::bench::ProbeVerdict::Green:   return ru ? "ОТЛИЧНО" : "GOOD";
                case bmi::bench::ProbeVerdict::Yellow: return ru ? "ВНИМАНИЕ" : "WARN";
                case bmi::bench::ProbeVerdict::Red:    return ru ? "ПРОБЛЕМА" : "ISSUE";
                default:                               return "N/A";
            }
        };

        auto localizedInputReason = [ru](const bmi::bench::WaveTestResult& w) -> std::string {
            if (!ru) return w.inputReason;
            if (w.abortedByPause)    return "тест прерван (пауза или выход)";
            if (w.abortedByDeath)    return "игрок погиб до конца теста";
            if (w.notWaveMode)       return "не режим волны";
            if (w.speedOrTwChanged)  return "сменилась скорость или Timewarp";
            if (w.sizeChanged)       return "сменился размер волны";
            if (w.touchedBoundary)   return "волна коснулась пола или потолка";
            if (w.cbfWasActive && w.executedEvents < 4) return "клики не были обработаны уровнем";
            if (!w.hasClickTiming || w.trimmedClicks < 4) return "мало чистых кликов волны";
            if (w.inputVerdict == bmi::bench::ProbeVerdict::Perfect) {
                return w.cbfWasActive ? "идеальная точность без потерь" : "идеальный тайминг ввода";
            }
            if (w.inputVerdict == bmi::bench::ProbeVerdict::Green) {
                if (!w.cbfModEnabled)      return "чистый ввод (ваниль)";
                if (w.clickOnStepsActive)  return "чистый ввод 240 TPS (CoS)";
                if (w.cbfWasActive)        return "чистый субтиковый ввод";
                return "чистый ввод (сток CBF)";
            }
            std::vector<std::string> parts;
            double phaseP95 = std::max(w.holdErrP95Ms, w.releaseErrP95Ms);
            if (w.cbfWasActive && w.clampedEvents > 0) {
                parts.push_back(fmt::format("обрезано {:.1f}%", w.clampedPct));
            }
            if (w.cbfWasActive && w.resyncCount > 0) {
                parts.push_back(fmt::format("ресинки {}", w.resyncCount));
            }
            if (phaseP95 > 0.35) {
                std::string s = fmt::format("ошибка p95 {:.2f} мс", phaseP95);
                if (w.clickOnStepsActive) s += " [CoS 240 TPS]";
                parts.push_back(std::move(s));
            } else if (w.clickErrMaxMs > 1.00) {
                parts.push_back(fmt::format("скачок макс {:.2f} мс", w.clickErrMaxMs));
            }
            if (std::abs(w.biasMs) > 0.25) {
                parts.push_back(fmt::format("перекос {:+.2f} мс", w.biasMs));
            }
            if (w.hasWaveGeometry && w.waveWobbleBlocks > 0.10) {
                parts.push_back(fmt::format("болтанка {:.2f} бл.", w.waveWobbleBlocks));
            }
            if (w.hasDriftBlocks && std::abs(w.waveDriftBlocks) > 0.15) {
                parts.push_back(fmt::format("увод {:+.2f} бл.", w.waveDriftBlocks));
            }
            std::string out;
            for (size_t i = 0; i < parts.size(); ++i) {
                if (i > 0) out += ", ";
                out += parts[i];
            }
            return out.empty() ? std::string("разброс ввода") : out;
        };

        auto localizedFramesReason = [ru](const bmi::bench::WaveTestResult& w) -> std::string {
            if (!ru) return w.framesReason;
            if (w.frameCount < 10) return "записано мало кадров";
            if (w.framesVerdict == bmi::bench::ProbeVerdict::Perfect) return "идеальный темп без единого срыва";
            if (w.framesVerdict == bmi::bench::ProbeVerdict::Green) return "стабильный темп кадров";
            std::vector<std::string> parts;
            if (w.targetFpsRef > 0 && w.fpsRatioPct < 97.0) {
                parts.push_back(fmt::format("средн. {:.1f}/{} FPS ({:.0f}%)", w.avgFps, w.targetFpsRef, w.fpsRatioPct));
            }
            if (w.overrunPct > 1.0) {
                parts.push_back(fmt::format("превышения {:.1f}%", w.overrunPct));
            }
            if (w.latchMissPct > 1.0) {
                parts.push_back(fmt::format("промахи VSync {:.1f}%", w.latchMissPct));
            }
            std::string out;
            for (size_t i = 0; i < parts.size(); ++i) {
                if (i > 0) out += ", ";
                out += parts[i];
            }
            return out.empty() ? std::string("нестабильные кадры") : out;
        };

        if (st == bmi::bench::WaveRunState::Armed) {
            resLbl = makeWrappedBodyLabel(tr(StrKey::WaveArmedNote), 0.58f, rowW - 14.f, {255, 220, 100});
            resLbl->setAnchorPoint({0.f, 1.f});
            m_waveLiveLbl = resLbl;
            resultBlockH  = resLbl->getScaledContentSize().height;
        } else if (st == bmi::bench::WaveRunState::Warmup) {
            resLbl = makeWrappedBodyLabel(tr(StrKey::WaveWarmupNote), 0.58f, rowW - 14.f, {255, 220, 100});
            resLbl->setAnchorPoint({0.f, 1.f});
            m_waveLiveLbl = resLbl;
            resultBlockH  = resLbl->getScaledContentSize().height;
        } else if (st == bmi::bench::WaveRunState::Running) {
            char buf[96];
            std::snprintf(buf, sizeof(buf), tr(StrKey::WaveRunningFmt), wave.injectedSoFar(), wave.plannedEdges());
            resLbl = makeWrappedBodyLabel(buf, 0.58f, rowW - 14.f, {115, 235, 255});
            resLbl->setAnchorPoint({0.f, 1.f});
            m_waveLiveLbl = resLbl;
            resultBlockH  = resLbl->getScaledContentSize().height;
        } else if (wave.hasResult()) {
            auto const& w = wave.lastResult();
            std::string inpLine = ru
                ? fmt::format("Ввод (Input): {} - {}", localizedVerdict(w.inputVerdict), localizedInputReason(w))
                : fmt::format("Input: {} - {}", localizedVerdict(w.inputVerdict), localizedInputReason(w));
            std::string frmLine = ru
                ? fmt::format("Кадры (Frames): {} - {}", localizedVerdict(w.framesVerdict), localizedFramesReason(w))
                : fmt::format("Frames: {} - {}", localizedVerdict(w.framesVerdict), localizedFramesReason(w));

            inpStLbl = makeWrappedBodyLabel(inpLine, 0.58f, rowW - 14.f, verdictColor(w.inputVerdict));
            inpStLbl->setAnchorPoint({0.f, 1.f});
            frmStLbl = makeWrappedBodyLabel(frmLine, 0.58f, rowW - 14.f, verdictColor(w.framesVerdict));
            frmStLbl->setAnchorPoint({0.f, 1.f});

            std::string holdStr = bmi::bench::formatWaveDurationMs(w.holdMs, w.usesNanos);
            std::string relStr  = bmi::bench::formatWaveDurationMs(w.releaseMs, w.usesNanos);
            std::string detail;
            detail += ru
                ? fmt::format("Режим (Preset): {}/{} мс ({} кликов)\n", holdStr, relStr, w.injectedEdges)
                : fmt::format("Preset: {}/{} ms ({} edges)\n", holdStr, relStr, w.injectedEdges);

            if (w.hasClickTiming) {
                detail += ru
                    ? fmt::format("Ошибка клика (Click Error): p50 {:.2f} | p95 {:.2f} | макс {:.2f} мс\n",
                        w.clickErrP50Ms, w.clickErrP95Ms, w.clickErrMaxMs)
                    : fmt::format("Click Timing Error (Click Error): p50 {:.2f} | p95 {:.2f} | max {:.2f} ms\n",
                        w.clickErrP50Ms, w.clickErrP95Ms, w.clickErrMaxMs);
                detail += ru
                    ? fmt::format("Удержание / Отпускание (UP / DN p95): {:.2f} / {:.2f} мс | Перекос (Bias): {:+.2f} мс\n",
                        w.holdErrP95Ms, w.releaseErrP95Ms, w.biasMs)
                    : fmt::format("Hold / Release (UP / DN p95): {:.2f} / {:.2f} ms | Bias: {:+.2f} ms\n",
                        w.holdErrP95Ms, w.releaseErrP95Ms, w.biasMs);
            }
            if (w.hasWaveGeometry) {
                if (w.hasDriftBlocks) {
                    detail += ru
                        ? fmt::format("Болтанка (Wobble): {:.3f} бл. | Увод (Drift / {}): {:+.3f} бл.\n",
                            w.waveWobbleBlocks, w.driftRefClicks, w.waveDriftBlocks)
                        : fmt::format("Wave Wobble: {:.3f} bl | Drift (per {}): {:+.3f} bl\n",
                            w.waveWobbleBlocks, w.driftRefClicks, w.waveDriftBlocks);
                } else {
                    detail += ru
                        ? fmt::format("Болтанка (Wobble): {:.3f} бл. | Увод (Drift): н/д (разные знач.)\n", w.waveWobbleBlocks)
                        : fmt::format("Wave Wobble: {:.3f} bl | Drift: N/A (hold != release)\n", w.waveWobbleBlocks);
                }
            }

            if (w.targetFpsRef > 0) {
                detail += ru
                    ? fmt::format("Кадры (FPS): средн. {:.1f} / мин. {:.1f} (цель {}) | 95% кадр (dt95): {:.2f} мс\n",
                        w.avgFps, w.minFps, w.targetFpsRef, w.dtP95Ms)
                    : fmt::format("Framerate (FPS): avg {:.1f} / min {:.1f} (target {}) | Frame p95 (dt95): {:.2f} ms\n",
                        w.avgFps, w.minFps, w.targetFpsRef, w.dtP95Ms);
            } else {
                detail += ru
                    ? fmt::format("Кадры (FPS): средн. {:.1f} / мин. {:.1f} | 95% кадр (dt95): {:.2f} мс\n",
                        w.avgFps, w.minFps, w.dtP95Ms)
                    : fmt::format("Framerate (FPS): avg {:.1f} / min {:.1f} | Frame p95 (dt95): {:.2f} ms\n",
                        w.avgFps, w.minFps, w.dtP95Ms);
            }

            if (w.cbfWasActive) {
                detail += ru
                    ? fmt::format("Обрезано (Clamped): {} ({:.1f}%) | Ресинки (Resyncs): {} | Промахи VSync: {:.1f}%",
                        w.clampedEvents, w.clampedPct, w.resyncCount, w.latchMissPct)
                    : fmt::format("Clamped Inputs (Clamped): {} ({:.1f}%) | Resyncs: {} | VSync Miss: {:.1f}%",
                        w.clampedEvents, w.clampedPct, w.resyncCount, w.latchMissPct);
            } else {
                detail += ru
                    ? fmt::format("Промахи VSync (LatchMiss): {:.1f}% | Превышения (Overruns): {:.1f}%",
                        w.latchMissPct, w.overrunPct)
                    : fmt::format("VSync Miss (LatchMiss): {:.1f}% | Overruns: {:.1f}%",
                        w.latchMissPct, w.overrunPct);
            }

            resLbl = makeWrappedBodyLabel(detail, 0.56f, rowW - 14.f, {215, 228, 245});
            resLbl->setAnchorPoint({0.f, 1.f});
            m_waveLiveLbl = resLbl;
            resultBlockH = inpStLbl->getScaledContentSize().height + 2.f
                         + frmStLbl->getScaledContentSize().height + 4.f
                         + resLbl->getScaledContentSize().height;
        } else {
            resLbl = makeWrappedBodyLabel(tr(StrKey::LblNotRunYet), 0.58f, rowW - 14.f, {175, 190, 210});
            resLbl->setAnchorPoint({0.f, 1.f});
            m_waveLiveLbl = resLbl;
            resultBlockH  = resLbl->getScaledContentSize().height;
        }

        float customBlockH = showCustom ? 58.f : 0.f;
        float presetsBlockH = 48.f;  // 2x2 grid of 4 presets
        float deliveryBlockH = 26.f; // 2 delivery mode buttons

        float cardH = 10.f + desc->getScaledContentSize().height + 6.f
                           + presetsBlockH + 4.f
                           + deliveryBlockH + 4.f
                           + customBlockH
                           + resultBlockH + 66.f;
        auto* card = CCNode::create();
        card->setContentSize({rowW, cardH});

        auto* bg = makeCleanPanel("square02b_001.png", {rowW, cardH}, {20, 30, 48}, 135);
        bg->setPosition({rowW * 0.5f, cardH * 0.5f});
        card->addChild(bg, 0);

        float y = cardH - 6.f;
        desc->setPosition({7.f, y});
        card->addChild(desc, 1);
        y -= desc->getScaledContentSize().height + 6.f;

        auto* menu = ScrollFriendlyMenu::create();
        menu->setPosition({0.f, 0.f});
        card->addChild(menu, 2);

        // 2x2 grid of presets: [37.3/37.3] [12.5/12.5 (240)] / [7.3/7.3] [Custom]
        const StrKey pKeys[4] = {
            StrKey::PresetStandard, StrKey::PresetCoS240,
            StrKey::PresetFast,     StrKey::PresetCustom
        };
        float pGap = 6.f;
        float pW   = (rowW - 14.f - pGap) * 0.5f;
        for (int i = 0; i < 4; ++i) {
            int col = i % 2;
            int rw  = i / 2;
            bool active = (static_cast<int>(selPreset) == i);
            auto* pb = makeCleanGdBtn(
                tr(pKeys[i]), pW, 21.f, active ? "GJ_button_02.png" : "GJ_button_04.png",
                this, menu_selector(BmiPopup::onWavePresetClicked), 0.39f, false
            );
            pb->setTag(i);
            pb->setEnabled(!busy);
            pb->setOpacity(busy ? 130 : 255);
            float bx = 7.f + pW * 0.5f + static_cast<float>(col) * (pW + pGap);
            float by = y - 10.5f - static_cast<float>(rw) * 25.f;
            pb->setPosition({bx, by});
            menu->addChild(pb);
        }
        y -= presetsBlockH + 4.f;

        // Delivery mode row: [UI Pipeline (Rec)] [Ideal (0 ms)] [Sensor Profile]
        struct DelivOpt { StrKey key; int modeVal; };
        const DelivOpt dOpts[3] = {
            {StrKey::ModeDeliveryUi,     static_cast<int>(bmi::bench::WaveDeliveryMode::UIThread)},
            {StrKey::ModeDeliveryIdeal,  static_cast<int>(bmi::bench::WaveDeliveryMode::Ideal)},
            {StrKey::ModeDeliverySensor, static_cast<int>(bmi::bench::WaveDeliveryMode::SensorProfile)}
        };
        float dGap = 4.f;
        float dW   = (rowW - 14.f - dGap * 2.f) / 3.f;
        for (int i = 0; i < 3; ++i) {
            bool active = (static_cast<int>(selDelivery) == dOpts[i].modeVal);
            auto* db = makeCleanGdBtn(
                tr(dOpts[i].key), dW, 20.f, active ? "GJ_button_05.png" : "GJ_button_04.png",
                this, menu_selector(BmiPopup::onWaveDeliveryClicked), 0.32f, false
            );
            db->setTag(dOpts[i].modeVal);
            db->setEnabled(!busy);
            db->setOpacity(busy ? 130 : 255);
            float bx = 7.f + dW * 0.5f + static_cast<float>(i) * (dW + dGap);
            db->setPosition({bx, y - 10.f});
            menu->addChild(db);
        }
        y -= deliveryBlockH + 4.f;

        // Custom Hold / Release / Cycles inputs with visible range hint above each field
        if (showCustom) {
            float colW   = (rowW - 18.f) / 3.f;
            float lblY   = y - 7.f;
            float rangeY = y - 18.f;
            float inpY   = y - 38.f;
            std::string durFilter = allowNanos ? "0123456789.," : "0123456789";
            size_t      durMaxCh  = allowNanos ? 10 : 3;
            StrKey      durRangeK = allowNanos ? StrKey::RangeWaveDurNs : StrKey::RangeWaveDurMs;

            auto addCustomField = [&](int col, StrKey kLbl, StrKey kRange, const std::string& initVal,
                                      const std::string& filt, size_t maxCh,
                                      std::function<bool(const std::string&)> cb) {
                float cx = 9.f + colW * (static_cast<float>(col) + 0.5f);
                auto* fl = CCLabelBMFont::create(tr(kLbl), bodyFont().c_str());
                fl->setScale(0.54f * bodyFontMul());
                fl->setColor({240, 244, 252});
                fl->setPosition({cx, lblY});
                card->addChild(fl, 2);

                auto* rl = CCLabelBMFont::create(tr(kRange), bodyFont().c_str());
                rl->setScale(0.48f * bodyFontMul());
                rl->setColor({165, 205, 245});
                rl->setPosition({cx, rangeY});
                card->addChild(rl, 2);

                auto* inp = TextInput::create(colW * 1.15f, "", "bigFont.fnt");
                inp->setScale(0.70f);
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

        if (inpStLbl && frmStLbl) {
            inpStLbl->setPosition({7.f, y});
            card->addChild(inpStLbl, 1);
            y -= inpStLbl->getScaledContentSize().height + 2.f;

            frmStLbl->setPosition({7.f, y});
            card->addChild(frmStLbl, 1);
            y -= frmStLbl->getScaledContentSize().height + 4.f;
        }
        resLbl->setPosition({7.f, y});
        card->addChild(resLbl, 1);

        // Primary action button ABOVE the Test Level ID & Test List ID buttons
        auto* armBtn = makeCleanGdBtn(
            busy ? tr(StrKey::BtnCancelWave) : tr(StrKey::BtnArmWave),
            std::min(176.f, rowW - 14.f), 23.f, busy ? "GJ_button_06.png" : "GJ_button_01.png",
            this, menu_selector(BmiPopup::onWaveArmClicked), 0.42f, false
        );
        armBtn->setPosition({rowW * 0.5f, 45.f});
        menu->addChild(armBtn);

        // 2-column row below: Copy Test Level ID & Copy Test List ID
        auto* idBtn = makeCleanGdBtn(
            tr(StrKey::BtnCopyLevelId),
            pW, 21.f, "GJ_button_04.png",
            this, menu_selector(BmiPopup::onCopyTestLevelIdClicked), 0.38f, false
        );
        idBtn->setPosition({7.f + pW * 0.5f, 16.f});
        menu->addChild(idBtn);

        auto* listBtn = makeCleanGdBtn(
            tr(StrKey::BtnCopyListId),
            pW, 21.f, "GJ_button_04.png",
            this, menu_selector(BmiPopup::onCopyTestListIdClicked), 0.38f, false
        );
        listBtn->setPosition({7.f + pW * 1.5f + pGap, 16.f});
        menu->addChild(listBtn);

        rows.push_back(card);
    }

    // 2. Report export & diagnostics (middle) (2x2 grid: Copy | Save .txt / Share | System Status)
    rows.push_back(makeSectionHeader(StrKey::SecReportDiag, StrKey::HelpSecDiag, rowW));
    {
        const float barH = 60.f;
        auto* bar = CCNode::create();
        bar->setContentSize({rowW, barH});
        auto* bg = makeCleanPanel("square02b_001.png", {rowW, barH}, {20, 30, 48}, 130);
        bg->setPosition({rowW * 0.5f, barH * 0.5f});
        bar->addChild(bg, 0);

        auto* menu = ScrollFriendlyMenu::create();
        menu->setPosition({0.f, 0.f});
        bar->addChild(menu, 1);

        float gap = 6.f;
        float bW  = (rowW - 14.f - gap) * 0.5f;
        float bH  = 22.f;
        float col0X = 7.f + bW * 0.5f;
        float col1X = 7.f + bW * 1.5f + gap;
        float row0Y = barH - 17.f;
        float row1Y = 17.f;

        auto* bCopy  = makeCleanGdBtn(tr(StrKey::BtnCopyReport),   bW, bH, "GJ_button_01.png", this, menu_selector(BmiPopup::onCopyReportClicked),  0.40f, false);
        auto* bSave  = makeCleanGdBtn(tr(StrKey::BtnSaveReport),   bW, bH, "GJ_button_02.png", this, menu_selector(BmiPopup::onSaveReportClicked),  0.40f, false);
        auto* bShare = makeCleanGdBtn(tr(StrKey::BtnShareReport),  bW, bH, "GJ_button_05.png", this, menu_selector(BmiPopup::onShareReportClicked), 0.40f, false);
        auto* bStat  = makeCleanGdBtn(tr(StrKey::BtnSystemStatus), bW, bH, "GJ_button_04.png", this, menu_selector(BmiPopup::onStatusBtnClicked),   0.40f, false);

        bCopy->setPosition({col0X, row0Y});
        bSave->setPosition({col1X, row0Y});
        bShare->setPosition({col0X, row1Y});
        bStat->setPosition({col1X, row1Y});
        menu->addChild(bCopy);
        menu->addChild(bSave);
        menu->addChild(bShare);
        menu->addChild(bStat);
        rows.push_back(bar);
    }

    // 3. Touch Sensor Probe card (bottom)
    rows.push_back(makeSectionHeader(StrKey::SecSensorProbe, StrKey::HelpSecProbe, rowW));
    {
        auto* desc = makeWrappedBodyLabel(tr(StrKey::ProbeDesc), 0.60f, rowW - 14.f, {205, 218, 238});
        desc->setAnchorPoint({0.f, 1.f});

        std::string resText;
        ccColor3B resColor = {175, 190, 210};
        if (probe.isRunning()) {
            char buf[96];
            std::snprintf(buf, sizeof(buf), tr(StrKey::ProbeRunningFmt), probe.remainingSec(), probe.liveSampleCount());
            resText  = buf;
            resColor = {255, 220, 100};
        } else if (probe.hasResult()) {
            auto const& p = probe.lastResult();
            char buf[260];
            std::snprintf(
                buf, sizeof(buf),
                "[%s] Poll: %.0f Hz (p95 %.0f Hz) | Batch: %.2fx\n"
                "Kernel->Game: p50 %.2f | p95 %.2f | max %.2f ms\n"
                "Samples: %d | Suggested Input Window: %.1f ms",
                verdictLabel(p.verdict), p.pollingMedianHz, p.pollingP95Hz, p.batchRatio,
                p.deliveryP50Ms, p.deliveryP95Ms, p.deliveryMaxMs,
                p.totalSamples, p.recommendedWindowMs
            );
            resText  = buf;
            resColor = verdictColor(p.verdict);
        } else {
            resText = tr(StrKey::LblNotRunYet);
        }

        auto* resLbl = makeWrappedBodyLabel(resText, 0.60f, rowW - 14.f, resColor);
        resLbl->setAnchorPoint({0.f, 1.f});
        m_probeLiveLbl = resLbl;

        float cardH = 12.f + desc->getScaledContentSize().height + 6.f
                           + resLbl->getScaledContentSize().height + 34.f;
        auto* card = CCNode::create();
        card->setContentSize({rowW, cardH});

        auto* bg = makeCleanPanel("square02b_001.png", {rowW, cardH}, {20, 30, 48}, 135);
        bg->setPosition({rowW * 0.5f, cardH * 0.5f});
        card->addChild(bg, 0);

        float y = cardH - 6.f;
        desc->setPosition({7.f, y});
        card->addChild(desc, 1);
        y -= desc->getScaledContentSize().height + 6.f;

        resLbl->setPosition({7.f, y});
        card->addChild(resLbl, 1);

        auto* menu = ScrollFriendlyMenu::create();
        menu->setPosition({0.f, 0.f});
        card->addChild(menu, 2);

        auto* runBtn = makeCleanGdBtn(
            tr(StrKey::BtnOpenProbe),
            148.f, 23.f, "GJ_button_01.png",
            this, menu_selector(BmiPopup::onProbeToggleClicked), 0.40f, false
        );
        runBtn->setPosition({81.f, 16.f});
        menu->addChild(runBtn);

        if (probe.hasResult()) {
            auto* applyBtn = makeCleanGdBtn(
                tr(StrKey::BtnApplyWindow), 124.f, 23.f, "GJ_button_02.png",
                this, menu_selector(BmiPopup::onApplyRecWindowClicked), 0.40f, false
            );
            applyBtn->setPosition({224.f, 16.f});
            menu->addChild(applyBtn);
        }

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

void BmiPopup::onApplyRecWindowClicked(CCObject*) {
    auto& probe = bmi::bench::SensorProbe::get();
    if (!probe.hasResult()) return;
    double rec = bmi::limits::clampInputWindowMs(probe.lastResult().recommendedWindowMs);
    Mod::get()->setSettingValue<double>("input-window-ms", rec);
    std::string msg = std::string(tr(StrKey::NotifWindowApplied)) + fmtFloat(rec, 1) + " ms";
    showBmiToast(msg, NotificationIcon::Success, 2.5f);
}

void BmiPopup::onWavePresetClicked(CCObject* sender) {
    int idx = sender ? sender->getTag() : 0;
    if (idx < 0 || idx > 3) return;
    bmi::bench::WaveRunner::get().setSelectedPreset(static_cast<bmi::bench::WavePreset>(idx));
    buildTabContent(true);
}

void BmiPopup::onWaveDeliveryClicked(CCObject* sender) {
    int idx = sender ? sender->getTag() : 0;
    if (idx < 0 || idx > 2) return;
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

void BmiPopup::onCopyTestLevelIdClicked(CCObject*) {
    geode::utils::clipboard::write("154686609");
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

void BmiPopup::onShareReportClicked(CCObject*) {
    bool ok = bmi::bench::shareReport();
    showBmiToast(
        ok ? tr(StrKey::NotifReportShared) : tr(StrKey::NotifShareFailed),
        ok ? NotificationIcon::Info : NotificationIcon::Error,
        2.5f
    );
}

void BmiPopup::refreshLiveStatusBar() {
    auto  sync   = bmi::sync::FramePacer::get().snapshot();
    auto& cfg    = bmi::core::Config::get();
    auto& status = bmi::core::StatusRegistry::get();
    bool  ru     = (getLang() == Lang::RU);

    // Top compact summary bar (essential live state across all tabs)
    if (m_statusBarLbl) {
        char buf[160];
        std::snprintf(
            buf, sizeof(buf),
            "%d Hz | Anchor: %s | wait %.2fms | a2p %.2fms | CBF: %s",
            sync.hwHz,
            sync.anchorActive ? "LOCKED" : "OFF/PAUSED",
            sync.waitMs,
            sync.a2pMs,
            cfg.cbfEnabled.load() ? "ON" : "OFF"
        );
        m_statusBarLbl->setString(buf);
        float maxW = m_winW - 40.f;
        float baseS = 0.62f * bodyFontMul();
        m_statusBarLbl->setScale(baseS);
        if (m_statusBarLbl->getScaledContentSize().width > maxW) {
            m_statusBarLbl->setScale(baseS * (maxW / m_statusBarLbl->getScaledContentSize().width));
        }
    }

    // Input tab bottom card: input-specific live telemetry
    if (m_liveInputLbl) {
        auto unbufSt = status.getStatus(bmi::core::SubsystemId::UnbufferedTouch);
        auto tsSt    = status.getStatus(bmi::core::SubsystemId::TouchTimestamps);
        auto tbSt    = status.getStatus(bmi::core::SubsystemId::TouchBridge);
        auto& bridge = bmi::platform::TouchBridge::get();
        auto& probe  = bmi::bench::SensorProbe::get();

        int dropped = bridge.getDroppedMoveCount();
        const char* tsMode = (tsSt.capability == bmi::core::Capability::Supported)
            ? (ru ? "нс" : "ns")
            : (ru ? "1 мс" : "1 ms");

        char line3[128];
        if (probe.hasResult()) {
            auto const& p = probe.lastResult();
            std::snprintf(
                line3, sizeof(line3),
                ru ? "Сенсор: %.0f Гц | Доставка p50 %.2f / p95 %.2f мс | Батч %.2fx"
                   : "Probe: %.0f Hz | Kernel->Game p50 %.2f / p95 %.2f ms | Batch %.2fx",
                p.pollingMedianHz, p.deliveryP50Ms, p.deliveryP95Ms, p.batchRatio
            );
        } else {
            std::snprintf(
                line3, sizeof(line3),
                ru ? "Тест сенсора: не запускался (вкладка Тесты)"
                   : "Sensor Probe: not run yet (Tests tab)"
            );
        }

        char buf[384];
        std::snprintf(
            buf, sizeof(buf),
            ru ? "Unbuffered: %s | Метки: %s (API %d) | Окно: %.1f мс\n"
                 "Java-мост: %s | Отброшено ACTION_MOVE: %d\n"
                 "%s"
               : "Unbuffered: %s | Timestamps: %s (API %d) | Window: %.1f ms\n"
                 "Touch Bridge: %s | Dropped ACTION_MOVE: %d\n"
                 "%s",
            trRuntimeState(unbufSt.runtime), tsMode, status.apiLevel(), cfg.inputWindowMs.load(),
            trCapability(tbSt.capability), dropped,
            line3
        );
        m_liveInputLbl->setString(buf);
        float maxW  = m_winW - 58.f;
        float baseS = 0.57f * bodyFontMul();
        m_liveInputLbl->setScale(baseS);
        if (m_liveInputLbl->getScaledContentSize().width > maxW && m_liveInputLbl->getScaledContentSize().width > 0.1f) {
            m_liveInputLbl->setScale(baseS * (maxW / m_liveInputLbl->getScaledContentSize().width));
        }
    }

    // Frames tab bottom card: display & frame-pacing specific live telemetry
    if (m_liveSyncLbl) {
        auto ancSt  = status.getStatus(bmi::core::SubsystemId::VsyncAnchor);
        auto adpfSt = status.getStatus(bmi::core::SubsystemId::AdpfHint);
        int64_t tgtFps = cfg.targetFps.load();
        char tgtBuf[32];
        if (tgtFps == 0) {
            std::snprintf(tgtBuf, sizeof(tgtBuf), ru ? "Авто (%d)" : "Auto (%d)", sync.hwHz);
        } else {
            std::snprintf(tgtBuf, sizeof(tgtBuf), "%lld", static_cast<long long>(tgtFps));
        }

        char buf[384];
        std::snprintf(
            buf, sizeof(buf),
            ru ? "Экран: %d Гц (%s) | Цель: %s FPS | Якорь: %s | ADPF: %s\n"
                 "a2p: %.2f мс | l2p: %.2f мс | wait: %.2f (запас %.2f) | work: %.2f мс\n"
                 "phaseErr: %+.2f мс | LatchMiss: %d | Overruns: %d | Drains: %d"
               : "Display: %d Hz (%s) | Target: %s FPS | Anchor: %s | ADPF: %s\n"
                 "a2p: %.2f ms | l2p: %.2f ms | wait: %.2f (tgt %.2f) | work: %.2f ms\n"
                 "phaseErr: %+.2f ms | LatchMiss: %d | Overruns: %d | Drains: %d",
            sync.hwHz,
            sync.eglHzSource ? "EGL" : "DisplayAPI",
            tgtBuf,
            trRuntimeState(ancSt.runtime),
            trRuntimeState(adpfSt.runtime),
            sync.a2pMs, sync.l2pMs, sync.waitMs, cfg.vsyncMarginMs.load(), sync.workMs,
            sync.phaseErrMs, sync.latchMissCnt, sync.overrunCnt, sync.drainCnt
        );
        m_liveSyncLbl->setString(buf);
        float maxW  = m_winW - 58.f;
        float baseS = 0.57f * bodyFontMul();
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
    bool     probeNow = probe.isRunning();
    bool     waveNow  = wave.isBusy();
    uint64_t probeRev = probe.resultRevision();

    if (m_activeTab == 3) {
        if (m_wasProbeRunning != probeNow || m_wasWaveBusy != waveNow || m_lastProbeRev != probeRev) {
            m_wasProbeRunning = probeNow;
            m_wasWaveBusy     = waveNow;
            m_lastProbeRev    = probeRev;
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
    } else {
        m_wasProbeRunning = probeNow;
        m_wasWaveBusy     = waveNow;
        m_lastProbeRev    = probeRev;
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
