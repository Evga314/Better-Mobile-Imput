#include "sensor_probe_popup.hpp"
#include "i18n.hpp"
#include "widgets.hpp"
#include "../bench/sensor_probe.hpp"
#include "../core/limits.hpp"
#include <Geode/Geode.hpp>
#include <algorithm>
#include <cstdio>
#include <string>

using namespace geode::prelude;

namespace bmi::ui {

namespace {

std::string fmtOneDec(double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f", v);
    return buf;
}

ccColor3B probeVerdictColor(bmi::bench::ProbeVerdict v) {
    switch (v) {
        case bmi::bench::ProbeVerdict::Green:  return {90, 235, 115};
        case bmi::bench::ProbeVerdict::Yellow: return {250, 200, 70};
        case bmi::bench::ProbeVerdict::Red:    return {240, 85, 85};
        default:                               return {210, 215, 225};
    }
}

const char* probeVerdictText(bmi::bench::ProbeVerdict v) {
    bool ru = (getLang() == Lang::RU);
    switch (v) {
        case bmi::bench::ProbeVerdict::Green:  return ru ? "ОТЛИЧНО" : "PASS (GOOD)";
        case bmi::bench::ProbeVerdict::Yellow: return ru ? "ВНИМАНИЕ" : "WARN (MODERATE)";
        case bmi::bench::ProbeVerdict::Red:    return ru ? "ПРОБЛЕМА" : "ISSUE";
        default:                               return "N/A";
    }
}

} // namespace

SensorProbePopup* SensorProbePopup::create() {
    auto* ret = new SensorProbePopup();
    if (ret && ret->initProbe()) {
        ret->autorelease();
        return ret;
    }
    CC_SAFE_DELETE(ret);
    return nullptr;
}

bool SensorProbePopup::initProbe() {
    auto win = CCDirector::sharedDirector()->getWinSize();
    m_w = std::clamp(win.width * 0.78f, 330.f, 430.f);
    m_h = std::clamp(win.height * 0.84f, 232.f, 282.f);

    if (!Popup::init(m_w, m_h, "GJ_square01.png")) return false;

    // Header title
    auto hdrFont = headerFont();
    auto* titleLbl = CCLabelBMFont::create(tr(StrKey::SecSensorProbe), hdrFont.c_str());
    float titleScale = 0.54f * headerFontMul();
    titleLbl->setScale(titleScale);
    float maxTitleW = m_w - 64.f;
    if (titleLbl->getScaledContentSize().width > maxTitleW && titleLbl->getScaledContentSize().width > 0.1f) {
        titleLbl->setScale(titleScale * (maxTitleW / titleLbl->getScaledContentSize().width));
    }
    titleLbl->setPosition({m_w * 0.5f, m_h - 20.f});
    m_mainLayer->addChild(titleLbl, 5);

    // Subtitle instruction
    auto* subLbl = makeWrappedBodyLabel(tr(StrKey::ProbeModalSub), 0.54f, m_w - 32.f, {205, 222, 245}, kCCTextAlignmentCenter);
    subLbl->setPosition({m_w * 0.5f, m_h - 42.f});
    m_mainLayer->addChild(subLbl, 5);

    // Interactive touch pad area
    float padX = 16.f;
    float padY = 46.f;
    float padW = m_w - 32.f;
    float padH = m_h - 106.f;
    m_padRect  = CCRect{padX, padY, padW, padH};

    auto* padBg = makeCleanPanel("square02b_001.png", {padW, padH}, {10, 20, 36}, 175);
    padBg->setPosition({padX + padW * 0.5f, padY + padH * 0.5f});
    m_mainLayer->addChild(padBg, 1);

    // Visual finger tracking dot inside touch pad
    m_fingerDot = CCSprite::createWithSpriteFrameName("star_small01_001.png");
    if (!m_fingerDot) m_fingerDot = CCSprite::createWithSpriteFrameName("d_circle_02_001.png");
    if (m_fingerDot) {
        m_fingerDot->setScale(0.90f);
        m_fingerDot->setColor({90, 235, 255});
        m_fingerDot->setVisible(false);
        m_mainLayer->addChild(m_fingerDot, 4);
    }

    // Progress bar inside bottom of touch pad
    m_progMaxW = padW - 28.f;
    float progH = 7.f;
    float progX = padX + 14.f;
    float progY = padY + 10.f;

    m_progBg = makeCleanPanel("square02b_001.png", {m_progMaxW, progH}, {0, 0, 0}, 160);
    m_progBg->setPosition({padX + padW * 0.5f, progY + progH * 0.5f});
    m_progBg->setVisible(false);
    m_mainLayer->addChild(m_progBg, 2);

    m_progFill = CCLayerColor::create({75, 230, 140, 240}, m_progMaxW, progH);
    m_progFill->ignoreAnchorPointForPosition(false);
    m_progFill->setAnchorPoint({0.f, 0.f});
    m_progFill->setPosition({progX, progY});
    m_progFill->setScaleX(0.0f);
    m_progFill->setVisible(false);
    m_mainLayer->addChild(m_progFill, 3);

    // Centered status / metrics label inside touch pad
    m_padStatusLbl = makeWrappedBodyLabel(tr(StrKey::ProbePadWait), 0.64f, padW - 20.f, {255, 225, 115}, kCCTextAlignmentCenter);
    m_padStatusLbl->setPosition({padX + padW * 0.5f, padY + padH * 0.55f});
    m_mainLayer->addChild(m_padStatusLbl, 5);

    m_phase = Phase::WaitingForTouch;
    rebuildBottomButtons();

    this->schedule(schedule_selector(SensorProbePopup::onTick), 0.05f);
    return true;
}

void SensorProbePopup::onExit() {
    this->unschedule(schedule_selector(SensorProbePopup::onTick));
    if (bmi::bench::SensorProbe::get().isRunning()) {
        bmi::bench::SensorProbe::get().cancel();
    }
    Popup::onExit();
}

void SensorProbePopup::updateFingerDot(const CCPoint& localPos) {
    if (!m_fingerDot) return;
    float cx = std::clamp(localPos.x, m_padRect.getMinX() + 8.f, m_padRect.getMaxX() - 8.f);
    float cy = std::clamp(localPos.y, m_padRect.getMinY() + 8.f, m_padRect.getMaxY() - 8.f);
    m_fingerDot->setPosition({cx, cy});
    m_fingerDot->setVisible(true);
}

bool SensorProbePopup::ccTouchBegan(CCTouch* touch, CCEvent* event) {
    if (!touch) return true;
    CCPoint loc = m_mainLayer->convertTouchToNodeSpace(touch);
    if (m_padRect.containsPoint(loc)) {
        m_touchActive = true;
        updateFingerDot(loc);

        if (m_phase == Phase::WaitingForTouch) {
            auto& probe = bmi::bench::SensorProbe::get();
            if (probe.start(5.0)) {
                m_phase = Phase::Running;
                if (m_progBg)   m_progBg->setVisible(true);
                if (m_progFill) {
                    m_progFill->setScaleX(0.0f);
                    m_progFill->setVisible(true);
                }
                rebuildBottomButtons();
                onTick(0.f);
            } else {
                showBmiToast(tr(StrKey::NotifBridgeNotReady), NotificationIcon::Error, 2.5f);
            }
        }
    }
    return true;
}

void SensorProbePopup::ccTouchMoved(CCTouch* touch, CCEvent*) {
    if (!m_touchActive || !touch) return;
    CCPoint loc = m_mainLayer->convertTouchToNodeSpace(touch);
    updateFingerDot(loc);
}

void SensorProbePopup::ccTouchEnded(CCTouch*, CCEvent*) {
    m_touchActive = false;
    if (m_fingerDot) m_fingerDot->setVisible(false);
}

void SensorProbePopup::ccTouchCancelled(CCTouch*, CCEvent*) {
    m_touchActive = false;
    if (m_fingerDot) m_fingerDot->setVisible(false);
}

void SensorProbePopup::rebuildBottomButtons() {
    if (m_actionMenu) {
        m_actionMenu->removeFromParent();
        m_actionMenu = nullptr;
    }

    m_actionMenu = CCMenu::create();
    m_actionMenu->setPosition({0.f, 0.f});
    m_mainLayer->addChild(m_actionMenu, 6);

    float btnY = 23.f;
    if (m_phase == Phase::Running) {
        auto* cancelBtn = makeCleanGdBtn(
            tr(StrKey::BtnCancelProbe), 110.f, 24.f, "GJ_button_06.png",
            this, menu_selector(SensorProbePopup::onCancelClicked), 0.44f, false
        );
        cancelBtn->setPosition({m_w * 0.5f, btnY});
        m_actionMenu->addChild(cancelBtn);
    } else if (m_phase == Phase::Finished) {
        auto& probe = bmi::bench::SensorProbe::get();
        if (probe.hasResult()) {
            double rec = probe.lastResult().recommendedWindowMs;
            std::string applyTxt = std::string(tr(StrKey::BtnApplyWindow)) + " (" + fmtOneDec(rec) + ")";
            auto* applyBtn = makeCleanGdBtn(
                applyTxt, 165.f, 24.f, "GJ_button_01.png",
                this, menu_selector(SensorProbePopup::onApplyClicked), 0.40f, false
            );
            applyBtn->setPosition({m_w * 0.5f - 64.f, btnY});
            m_actionMenu->addChild(applyBtn);

            auto* retryBtn = makeCleanGdBtn(
                tr(StrKey::BtnRetryProbe), 108.f, 24.f, "GJ_button_02.png",
                this, menu_selector(SensorProbePopup::onRetryClicked), 0.42f, false
            );
            retryBtn->setPosition({m_w * 0.5f + 84.f, btnY});
            m_actionMenu->addChild(retryBtn);
        } else {
            auto* retryBtn = makeCleanGdBtn(
                tr(StrKey::BtnRetryProbe), 120.f, 24.f, "GJ_button_02.png",
                this, menu_selector(SensorProbePopup::onRetryClicked), 0.44f, false
            );
            retryBtn->setPosition({m_w * 0.5f, btnY});
            m_actionMenu->addChild(retryBtn);
        }
    }
}

void SensorProbePopup::showFinishedResult() {
    m_phase = Phase::Finished;
    if (m_fingerDot) m_fingerDot->setVisible(false);
    if (m_progFill)  m_progFill->setScaleX(1.0f);

    auto& probe = bmi::bench::SensorProbe::get();
    if (m_padStatusLbl) {
        m_padStatusLbl->removeFromParent();
        m_padStatusLbl = nullptr;
    }

    std::string text;
    ccColor3B color = {240, 85, 85};
    if (probe.hasResult()) {
        auto const& p = probe.lastResult();
        bool ru = (getLang() == Lang::RU);
        char buf[340];
        std::snprintf(
            buf, sizeof(buf),
            ru ? "[%s]\nОпрос: %.0f Гц (p95 %.0f Гц) | Батч: %.2fx\n"
                 "Доставка: p50 %.2f | p95 %.2f | max %.2f мс\n"
                 "Сэмплов: %d | Рекомендовано: %.1f мс"
               : "[%s]\nPolling: %.0f Hz (p95 %.0f Hz) | Batch: %.2fx\n"
                 "Kernel->UI: p50 %.2f | p95 %.2f | max %.2f ms\n"
                 "Samples: %d | Suggested Window: %.1f ms",
            probeVerdictText(p.verdict),
            p.pollingMedianHz, p.pollingP95Hz, p.batchRatio,
            p.deliveryP50Ms, p.deliveryP95Ms, p.deliveryMaxMs,
            p.totalSamples, p.recommendedWindowMs
        );
        text  = buf;
        color = probeVerdictColor(p.verdict);
    } else {
        text = probe.lastResult().summary;
    }

    m_padStatusLbl = makeWrappedBodyLabel(text, 0.58f, m_padRect.size.width - 20.f, color, kCCTextAlignmentCenter);
    m_padStatusLbl->setPosition({m_padRect.getMidX(), m_padRect.getMidY() + 6.f});
    m_mainLayer->addChild(m_padStatusLbl, 5);

    rebuildBottomButtons();
}

void SensorProbePopup::onTick(float) {
    if (m_phase != Phase::Running) return;

    auto& probe = bmi::bench::SensorProbe::get();
    if (!probe.isRunning()) {
        showFinishedResult();
        return;
    }

    double rem  = probe.remainingSec();
    float  frac = std::clamp(static_cast<float>((5.0 - rem) / 5.0), 0.f, 1.f);
    if (m_progFill) m_progFill->setScaleX(frac);

    bool ru = (getLang() == Lang::RU);
    char buf[160];
    if (!m_touchActive) {
        std::snprintf(
            buf, sizeof(buf),
            "%s\n(%.1f %s | %d)",
            tr(StrKey::ProbePadLifted),
            rem, ru ? "с" : "s", probe.liveSampleCount()
        );
        if (m_padStatusLbl) m_padStatusLbl->setColor({255, 195, 85});
    } else {
        std::snprintf(
            buf, sizeof(buf),
            tr(StrKey::ProbeModalRunFmt),
            rem, probe.liveSampleCount(),
            probe.lastResult().usesNanos ? (ru ? "нс" : "ns") : (ru ? "1 мс" : "1 ms")
        );
        if (m_padStatusLbl) m_padStatusLbl->setColor({115, 235, 255});
    }
    if (m_padStatusLbl) {
        m_padStatusLbl->setString(buf);
    }
}

void SensorProbePopup::onApplyClicked(CCObject*) {
    auto& probe = bmi::bench::SensorProbe::get();
    if (!probe.hasResult()) return;
    double rec = bmi::limits::clampInputWindowMs(probe.lastResult().recommendedWindowMs);
    Mod::get()->setSettingValue<double>("input-window-ms", rec);
    std::string msg = std::string(tr(StrKey::NotifWindowApplied)) + fmtOneDec(rec) + " ms";
    showBmiToast(msg, NotificationIcon::Success, 2.5f);
    this->onClose(nullptr);
}

void SensorProbePopup::onRetryClicked(CCObject*) {
    m_phase       = Phase::WaitingForTouch;
    m_touchActive = false;
    if (m_fingerDot) m_fingerDot->setVisible(false);
    if (m_progBg)    m_progBg->setVisible(false);
    if (m_progFill)  { m_progFill->setVisible(false); m_progFill->setScaleX(0.f); }

    if (m_padStatusLbl) {
        m_padStatusLbl->removeFromParent();
        m_padStatusLbl = nullptr;
    }
    m_padStatusLbl = makeWrappedBodyLabel(tr(StrKey::ProbePadWait), 0.64f, m_padRect.size.width - 20.f, {255, 225, 115}, kCCTextAlignmentCenter);
    m_padStatusLbl->setPosition({m_padRect.getMidX(), m_padRect.getMidY() + 6.f});
    m_mainLayer->addChild(m_padStatusLbl, 5);

    rebuildBottomButtons();
}

void SensorProbePopup::onCancelClicked(CCObject*) {
    if (bmi::bench::SensorProbe::get().isRunning()) {
        bmi::bench::SensorProbe::get().cancel();
    }
    onRetryClicked(nullptr);
}

} // namespace bmi::ui
