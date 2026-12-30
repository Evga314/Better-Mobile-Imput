#pragma once
#include "../core/status.hpp"
#include <cstdint>
#include <string>

namespace bmi::ui {

enum class Lang : uint8_t {
    EN = 0,
    RU
};

enum class StrKey : uint16_t {
    TitleBmi = 0,
    TabInput,
    TabFrames,
    TabCbf,
    TabTests,

    SecTouchInput,
    SecDisplaySync,
    SecCbfPhysics,
    SecSensorProbe,
    SecWaveTest,
    SecReportDiag,

    LblUnbuffered,
    LblFilterMove,
    LblDisableVsync,
    LblFpsLimiter,
    LblTargetFps,
    LblVsyncAnchor,
    LblVsyncMargin,
    LblNotifyDesync,
    LblAdpfHint,
    LblCbfEnabled,
    LblClickOnSteps,
    LblSafeMode,
    LblPrecisionFix,
    LblInputWindow,
    LblCustomTps,
    LblSpawnSync,
    LblDebugLog,

    RangeTargetFps,
    RangeVsyncMargin,
    RangeInputWindow,
    HintAutoHz,
    HintFilterMoveNote,
    HintCbfVanillaNote,
    HintCustomTpsNote,

    BtnOpenProbe,
    BtnRetryProbe,
    BtnCancelProbe,
    BtnApplyWindow,
    BtnArmWave,
    BtnCancelWave,
    BtnCopyReport,
    BtnSaveReport,
    BtnShareReport,
    BtnSystemStatus,
    BtnOk,

    PresetStandard,
    PresetCoS240,
    PresetFast,
    PresetCustom,
    ModeDeliveryIdeal,
    ModeDeliverySensor,
    LblCustomHold,
    LblCustomRel,
    LblCustomCycles,
    RangeWaveDurNs,
    RangeWaveDurMs,
    RangeWaveCycles,
    NotifSyncDriftFmt,
    NotifReportShared,
    NotifShareFailed,
    LblTestLevelCard,
    BtnCopyLevelId,
    BtnCopyListId,
    NotifLevelIdCopied,
    NotifListIdCopied,
    ProbeModalSub,
    ProbePadWait,
    ProbePadLifted,
    ProbeModalRunFmt,

    ProbeDesc,
    ProbeRunningFmt,
    WaveDesc,
    WaveArmedNote,
    WaveWarmupNote,
    WaveRunningFmt,

    HelpTitlePrefix,
    StatusPopupTitle,
    LblCapability,
    LblRuntimeState,
    LblDeviceInfo,
    LblInputLiveTitle,
    LblNotRunYet,

    NotifReportCopied,
    NotifReportSaved,
    NotifReportFailed,
    NotifWindowApplied,
    NotifBridgeNotReady,
    NotifWaveArmed,

    // Help bodies
    HelpUnbuffered,
    HelpFilterMove,
    HelpDisableVsync,
    HelpFpsLimiter,
    HelpTargetFps,
    HelpVsyncAnchor,
    HelpVsyncMargin,
    HelpNotifyDesync,
    HelpAdpfHint,
    HelpCbfEnabled,
    HelpClickOnSteps,
    HelpSafeMode,
    HelpPrecisionFix,
    HelpInputWindow,
    HelpCustomTps,
    HelpSpawnSync,
    HelpDebugLog,

    // Section-level help articles
    HelpSecInput,
    HelpSecFrames,
    HelpSecCbf,
    HelpSecProbe,
    HelpSecWave,
    HelpSecDiag,

    LblCustomTpsVal,
    RangeCustomTpsVal,
    HelpCustomTpsVal,
    NotifTpsMismatchFmt,
    NotifSimResyncFmt,
    ModeDeliveryUi,
    TabOther,
    SecOther,
    HelpSecOther,
    LblNotifications,
    HelpNotifications,
    BtnConfigure,
    NotifPopupTitle,
    NotifPopupSub,
    NotifOptDriftTitle,
    NotifOptDriftDesc,
    NotifOptResyncTitle,
    NotifOptResyncDesc,
    NotifOptTpsTitle,
    NotifOptTpsDesc,
    NotifOptFallbackTitle,
    NotifOptFallbackDesc,
    Count
};

Lang        getLang();
void        setLang(Lang lang);
void        toggleLang();
const char* langCode(Lang lang);

// Font helpers (returns Geode sprite-prefixed SIL OFL fonts for RU, native GD fonts for EN)
std::string headerFont();
std::string bodyFont();
float       headerFontMul();
float       bodyFontMul();

const char* tr(StrKey key);
const char* trSubsystem(bmi::core::SubsystemId id);
const char* trCapability(bmi::core::Capability cap);
const char* trRuntimeState(bmi::core::RuntimeState st);

} // namespace bmi::ui
