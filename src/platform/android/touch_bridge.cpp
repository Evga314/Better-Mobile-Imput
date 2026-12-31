// In-memory DEX bridge overview:
// Loads compiled BmiTouchBridge.java bytecode (touch_bridge_dex.hpp) into Android's
// dalvik.system.InMemoryDexClassLoader (API 26+) so this native .so mod can call
// View.requestUnbufferedDispatch, filter Classic ACTION_MOVE events, sample ns touch
// timestamps for SensorProbe, and open Android's Share Sheet without writing temp files.
// All View mutations run on the Android UI thread; JNI env is acquired per-thread.

#include "touch_bridge.hpp"
#include "jni_env.hpp"
#include "touch_bridge_dex.hpp"
#include "../../core/clock.hpp"
#include "../../core/config.hpp"
#include "../../core/status.hpp"
#include <Geode/Geode.hpp>
#include <Geode/binding/FLAlertLayer.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <algorithm>
#include <atomic>
#include <optional>
#include <mutex>
#include <string>

using namespace geode::prelude;

namespace bmi::platform {

namespace {

constexpr int kMaxLoadAttempts = 3;

struct BridgeJniState {
    jobject   loaderRef          = nullptr;
    jclass    clsRef             = nullptr;

    std::mutex surfaceViewMutex;
    jobject    surfaceViewRef    = nullptr; // GlobalRef protected by surfaceViewMutex

    jfieldID  dropMoveFid        = nullptr;
    jfieldID  droppedCountFid    = nullptr;
    jfieldID  probeNanosFid      = nullptr;
    jfieldID  applySeqFid        = nullptr;
    jfieldID  bridgeAttachedFid  = nullptr;
    jfieldID  unbufCountFid      = nullptr;
    jfieldID  chainedClassFid    = nullptr;
    jfieldID  inspectRestrFid    = nullptr;
    jfieldID  lastErrorFid       = nullptr;

    jmethodID attachConfigMid    = nullptr;
    jmethodID startProbeMid      = nullptr;
    jmethodID stopProbeMid       = nullptr;
    jmethodID sampleCountMid     = nullptr;
    jmethodID packetsMid         = nullptr;
    jmethodID copyEvNsMid        = nullptr;
    jmethodID copyRecvNsMid      = nullptr;
    jmethodID copyActMid         = nullptr;
    jmethodID injectTouchMid     = nullptr;
    jmethodID injectMultiTouchMid = nullptr;
    jmethodID shareTextMid       = nullptr;
    jmethodID startLiveTapMid    = nullptr;
    jmethodID stopLiveTapMid     = nullptr;
    jmethodID copyLiveEvNsMid    = nullptr;
    jmethodID copyLiveRecvNsMid  = nullptr;
    jmethodID copyLiveActMid     = nullptr;

    std::atomic<bool> ready{false};
    std::atomic<bool> usesNanos{false};
    std::atomic<bool> attachedOk{false};

    int                 loadAttempts     = 0;
    int                 expectedSeq      = 0;
    int                 lastSeenSeq      = 0;
    int64_t             pollDeadlineNs   = 0;
    bool                pendingAsyncPoll = false;
    bool                retryPending     = false;
    int                 retryAttempts    = 0;
    int64_t             nextRetryNs      = 0;
    bool                lastReqUnbuf     = false;
    bool                lastViaCocos     = false;
    std::string         lastSurfaceCls;
    std::optional<bool> lastDropMove;
    std::optional<bool> lastCfgOn;

    // Isolated DEX loading entry point:
    // - Android 8.0+ (API 26+): InMemoryDexClassLoader (zero filesystem writes)
    // - Android 6-7 (API 23-25): extension point for future contributors (file-backed DexClassLoader)
    jobject loadBridgeDex(JNIEnv* env, jobject parentCL) {
        int api = bmi::core::StatusRegistry::get().apiLevel();
        if (api > 0 && api < 26) {
            return nullptr;
        }

        jobject dexBuf = env->NewDirectByteBuffer(
            const_cast<uint8_t*>(kBmiTouchBridgeDex),
            static_cast<jlong>(sizeof(kBmiTouchBridgeDex))
        );
        jclass loaderCls = env->FindClass("dalvik/system/InMemoryDexClassLoader");
        jmethodID loaderCtor = loaderCls
            ? env->GetMethodID(loaderCls, "<init>", "(Ljava/nio/ByteBuffer;Ljava/lang/ClassLoader;)V")
            : nullptr;
        jobject loader = (dexBuf && loaderCls && loaderCtor)
            ? env->NewObject(loaderCls, loaderCtor, dexBuf, parentCL)
            : nullptr;

        if (dexBuf) env->DeleteLocalRef(dexBuf);
        if (loaderCls) env->DeleteLocalRef(loaderCls);
        if (env->ExceptionCheck() || !loader) {
            if (loader) env->DeleteLocalRef(loader);
            return nullptr;
        }
        return loader;
    }

    bool ensureLoaded(JNIEnv* env, jobject surfaceView) {
        if (ready.load(std::memory_order_acquire)) return true;
        if (!env || !surfaceView) return false;

        int api = bmi::core::StatusRegistry::get().apiLevel();
        if (api > 0 && api < 26) {
            return false; // StatusRegistry already marked Unsupported in probeDeviceBasics()
        }
        if (loadAttempts >= kMaxLoadAttempts) return false;
        loadAttempts++;

        jclass viewCls  = env->GetObjectClass(surfaceView);
        jclass clsCls   = env->FindClass("java/lang/Class");
        jmethodID getCL = (viewCls && clsCls)
            ? env->GetMethodID(clsCls, "getClassLoader", "()Ljava/lang/ClassLoader;")
            : nullptr;
        jobject parentCL = (viewCls && getCL) ? env->CallObjectMethod(viewCls, getCL) : nullptr;
        if (viewCls) env->DeleteLocalRef(viewCls);
        if (clsCls)  env->DeleteLocalRef(clsCls);
        if (env->ExceptionCheck() || !parentCL) {
            std::string err = consumeJniException(env);
            if (parentCL) env->DeleteLocalRef(parentCL);
            bmi::core::StatusRegistry::get().setBoth(
                bmi::core::SubsystemId::TouchBridge,
                bmi::core::Capability::Unsupported, "ClassLoader failed: " + err,
                bmi::core::RuntimeState::Off, "Bridge unavailable"
            );
            return false;
        }

        jobject loader = loadBridgeDex(env, parentCL);
        env->DeleteLocalRef(parentCL);
        if (!loader) {
            std::string err = consumeJniException(env);
            bmi::core::StatusRegistry::get().setBoth(
                bmi::core::SubsystemId::TouchBridge,
                bmi::core::Capability::Unsupported,
                err.empty() ? "InMemoryDexClassLoader unavailable" : ("InMemoryDexClassLoader failed: " + err),
                bmi::core::RuntimeState::Off, "Bridge unavailable"
            );
            return false;
        }

        jclass loaderCls = env->GetObjectClass(loader);
        jmethodID loadClassMid = loaderCls
            ? env->GetMethodID(loaderCls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;")
            : nullptr;
        if (loaderCls) env->DeleteLocalRef(loaderCls);

        jstring clsName = env->NewStringUTF("evga314.bmi.BmiTouchBridge");
        jclass bridgeCls = (loadClassMid && clsName)
            ? static_cast<jclass>(env->CallObjectMethod(loader, loadClassMid, clsName))
            : nullptr;
        if (clsName) env->DeleteLocalRef(clsName);
        if (env->ExceptionCheck() || !bridgeCls) {
            std::string err = consumeJniException(env);
            env->DeleteLocalRef(loader);
            if (bridgeCls) env->DeleteLocalRef(bridgeCls);
            bmi::core::StatusRegistry::get().setBoth(
                bmi::core::SubsystemId::TouchBridge,
                bmi::core::Capability::Unsupported, "BmiTouchBridge loadClass failed: " + err,
                bmi::core::RuntimeState::Off, "Bridge unavailable"
            );
            return false;
        }

        dropMoveFid       = env->GetStaticFieldID(bridgeCls, "dropMove", "Z");
        droppedCountFid   = env->GetStaticFieldID(bridgeCls, "droppedCount", "I");
        probeNanosFid     = env->GetStaticFieldID(bridgeCls, "probeUsesNanos", "Z");
        applySeqFid       = env->GetStaticFieldID(bridgeCls, "applySeq", "I");
        bridgeAttachedFid = env->GetStaticFieldID(bridgeCls, "bridgeAttached", "Z");
        unbufCountFid     = env->GetStaticFieldID(bridgeCls, "unbufferedAppliedCount", "I");
        chainedClassFid   = env->GetStaticFieldID(bridgeCls, "chainedListenerClass", "Ljava/lang/String;");
        inspectRestrFid   = env->GetStaticFieldID(bridgeCls, "inspectionRestricted", "Z");
        lastErrorFid      = env->GetStaticFieldID(bridgeCls, "lastError", "Ljava/lang/String;");

        attachConfigMid   = env->GetStaticMethodID(bridgeCls, "attachAndConfigure", "(Landroid/view/View;Landroid/view/View;ZI)Z");
        startProbeMid     = env->GetStaticMethodID(bridgeCls, "startProbe", "()V");
        stopProbeMid      = env->GetStaticMethodID(bridgeCls, "stopProbe", "()V");
        sampleCountMid    = env->GetStaticMethodID(bridgeCls, "getSampleCount", "()I");
        packetsMid        = env->GetStaticMethodID(bridgeCls, "getEventPackets", "()I");
        copyEvNsMid       = env->GetStaticMethodID(bridgeCls, "copyEventNs", "()[J");
        copyRecvNsMid     = env->GetStaticMethodID(bridgeCls, "copyRecvNs", "()[J");
        copyActMid        = env->GetStaticMethodID(bridgeCls, "copyActions", "()[I");
        injectTouchMid    = env->GetStaticMethodID(bridgeCls, "injectTouch", "(Landroid/view/View;IFFJJ)Z");
        injectMultiTouchMid = env->GetStaticMethodID(bridgeCls, "injectMultiTouch", "(Landroid/view/View;II[I[F[FJJ)Z");
        shareTextMid      = env->GetStaticMethodID(bridgeCls, "shareText", "(Landroid/app/Activity;Ljava/lang/String;Ljava/lang/String;)Z");
        startLiveTapMid   = env->GetStaticMethodID(bridgeCls, "startLiveTapCapture", "()V");
        stopLiveTapMid    = env->GetStaticMethodID(bridgeCls, "stopLiveTapCapture", "()V");
        copyLiveEvNsMid   = env->GetStaticMethodID(bridgeCls, "copyLiveEventNs", "()[J");
        copyLiveRecvNsMid = env->GetStaticMethodID(bridgeCls, "copyLiveRecvNs", "()[J");
        copyLiveActMid    = env->GetStaticMethodID(bridgeCls, "copyLiveActions", "()[I");

        bool ok = dropMoveFid && droppedCountFid && probeNanosFid &&
                  applySeqFid && bridgeAttachedFid && unbufCountFid &&
                  chainedClassFid && inspectRestrFid && lastErrorFid &&
                  attachConfigMid && startProbeMid && stopProbeMid &&
                  sampleCountMid && packetsMid && copyEvNsMid &&
                  copyRecvNsMid && copyActMid && injectTouchMid && injectMultiTouchMid && shareTextMid &&
                  startLiveTapMid && stopLiveTapMid && copyLiveEvNsMid && copyLiveRecvNsMid && copyLiveActMid;

        if (env->ExceptionCheck() || !ok) {
            std::string err = consumeJniException(env);
            env->DeleteLocalRef(bridgeCls);
            env->DeleteLocalRef(loader);
            bmi::core::StatusRegistry::get().setBoth(
                bmi::core::SubsystemId::TouchBridge,
                bmi::core::Capability::Unsupported, "BmiTouchBridge symbol lookup failed: " + err,
                bmi::core::RuntimeState::Off, "Bridge unavailable"
            );
            return false;
        }

        loaderRef = env->NewGlobalRef(loader);
        clsRef    = static_cast<jclass>(env->NewGlobalRef(bridgeCls));

        jboolean nanos = env->GetStaticBooleanField(bridgeCls, probeNanosFid);
        if (env->ExceptionCheck()) env->ExceptionClear();
        usesNanos.store(nanos != JNI_FALSE, std::memory_order_relaxed);

        env->DeleteLocalRef(bridgeCls);
        env->DeleteLocalRef(loader);

        bool refsOk = (loaderRef && clsRef);
        ready.store(refsOk, std::memory_order_release);
        return refsOk;
    }

    void replaceSurfaceViewRef(JNIEnv* env, jobject newLocalView) {
        jobject newGlobal = newLocalView ? env->NewGlobalRef(newLocalView) : nullptr;
        jobject oldGlobal = nullptr;
        {
            std::lock_guard<std::mutex> lock(surfaceViewMutex);
            oldGlobal = surfaceViewRef;
            surfaceViewRef = newGlobal;
        }
        if (oldGlobal) {
            env->DeleteGlobalRef(oldGlobal);
        }
    }

    jobject acquireSurfaceViewLocal(JNIEnv* env) {
        std::lock_guard<std::mutex> lock(surfaceViewMutex);
        if (!surfaceViewRef) return nullptr;
        return env->NewLocalRef(surfaceViewRef);
    }

    void syncDropMove(bool enable) {
        if (!ready.load(std::memory_order_acquire)) return;
        JniScope jni;
        if (!jni) return;
        jni.env->SetStaticBooleanField(clsRef, dropMoveFid, enable ? JNI_TRUE : JNI_FALSE);
        jint dropped = jni.env->GetStaticIntField(clsRef, droppedCountFid);
        if (jni.env->ExceptionCheck()) jni.env->ExceptionClear();
        if (bmi::core::Config::get().debugLog.load(std::memory_order_relaxed)) {
            log::info("BMI: ACTION_MOVE filter -> {} (total dropped={})", enable ? "ON" : "OFF", dropped);
        }
    }
};

BridgeJniState g_bridge;

bool hasAlertPopup(CCNode* root) {
    if (!root) return false;
    if (auto* children = root->getChildren()) {
        for (unsigned int i = 0; i < children->count(); ++i) {
            if (typeinfo_cast<FLAlertLayer*>(children->objectAtIndex(i))) {
                return true;
            }
        }
    }
    return false;
}

bool computeShouldDropMove() {
    if (!bmi::core::Config::get().filterMove.load(std::memory_order_relaxed)) return false;
    auto* pl = PlayLayer::get();
    if (!pl) return false;
    if (pl->m_isPaused || pl->m_hasCompletedLevel || pl->m_isPlatformer) return false;
    auto* scene = CCDirector::get()->getRunningScene();
    if (!scene) return false;
    if (hasAlertPopup(scene)) return false;
    if (hasAlertPopup(OverlayManager::get())) return false;
    return true;
}

} // namespace

TouchBridge& TouchBridge::get() {
    static TouchBridge inst;
    return inst;
}

void TouchBridge::onSurfaceChanged() {
    if (!g_bridge.ready.load(std::memory_order_acquire)) {
        g_bridge.loadAttempts = 0;
    }
    g_bridge.retryAttempts = 0;
    g_bridge.retryPending  = false;
    g_bridge.lastDropMove.reset();
    g_bridge.lastCfgOn.reset();
}

void TouchBridge::applyInputSettings(bool enableUnbuffered) {
    auto& status = bmi::core::StatusRegistry::get();
    JniScope jni;
    if (!jni) {
        status.setBoth(bmi::core::SubsystemId::UnbufferedTouch,
            bmi::core::Capability::Unsupported, "JavaVM not found",
            bmi::core::RuntimeState::Off, "Unavailable");
        status.setBoth(bmi::core::SubsystemId::TouchBridge,
            bmi::core::Capability::Unsupported, "JavaVM not found",
            bmi::core::RuntimeState::Off, "Unavailable");
        return;
    }

    auto scheduleTransientRetry = [&](const char* reason) {
        g_bridge.lastReqUnbuf = enableUnbuffered;
        if (g_bridge.retryAttempts < 8) {
            g_bridge.retryAttempts++;
            g_bridge.retryPending = true;
            g_bridge.nextRetryNs  = bmi::clock::nowMonotonicNs() + 250'000'000LL;
            status.setRuntime(bmi::core::SubsystemId::TouchBridge, bmi::core::RuntimeState::Recovering, reason);
        } else {
            g_bridge.retryPending = false;
            status.setRuntime(bmi::core::SubsystemId::TouchBridge, bmi::core::RuntimeState::Paused, reason);
        }
    };

    JNIEnv* env = jni.env;
    auto actLookup = findActiveActivity(env);
    if (!actLookup.activity) {
        scheduleTransientRetry("Waiting for Android Activity");
        return;
    }

    auto views = findActivityViews(env, actLookup.activity);
    env->DeleteLocalRef(actLookup.activity);

    if (!views.surfaceView) {
        if (views.decorView) env->DeleteLocalRef(views.decorView);
        scheduleTransientRetry("Waiting for GLSurfaceView");
        return;
    }

    int api = status.apiLevel();
    bool canUnbuf = (api == 0 || api >= 30);

    jint source = 0;
    if (enableUnbuffered && canUnbuf) {
        source = 0x00001002; // InputDevice.SOURCE_TOUCHSCREEN fallback
        if (jclass idCls = env->FindClass("android/view/InputDevice")) {
            if (jfieldID fid = env->GetStaticFieldID(idCls, "SOURCE_ANY", "I")) {
                source = env->GetStaticIntField(idCls, fid);
            }
            if (env->ExceptionCheck()) env->ExceptionClear();
            env->DeleteLocalRef(idCls);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }

    g_bridge.replaceSurfaceViewRef(env, views.surfaceView);
    g_bridge.lastSurfaceCls = views.surfaceViewClass;
    g_bridge.lastViaCocos   = actLookup.viaCocos;
    g_bridge.lastReqUnbuf   = enableUnbuffered;

    if (g_bridge.ensureLoaded(env, views.surfaceView)) {
        jboolean posted = env->CallStaticBooleanMethod(
            g_bridge.clsRef,
            g_bridge.attachConfigMid,
            views.surfaceView,
            views.decorView,
            canUnbuf ? JNI_TRUE : JNI_FALSE,
            source
        );
        if (env->ExceptionCheck()) {
            std::string err = consumeJniException(env);
            g_bridge.retryPending = false;
            status.setRuntime(bmi::core::SubsystemId::TouchBridge, bmi::core::RuntimeState::Paused, "attachAndConfigure failed: " + err);
        } else if (posted != JNI_FALSE) {
            g_bridge.retryPending     = false;
            g_bridge.retryAttempts    = 0;
            g_bridge.expectedSeq      = std::max(g_bridge.expectedSeq, g_bridge.lastSeenSeq) + 1;
            g_bridge.pendingAsyncPoll = true;
            g_bridge.pollDeadlineNs   = bmi::clock::nowMonotonicNs() + 2'000'000'000LL;
            status.setRuntime(bmi::core::SubsystemId::TouchBridge, bmi::core::RuntimeState::Recovering, "Attaching on UI thread");
        } else {
            scheduleTransientRetry("Waiting for attached GLSurfaceView");
        }
    }

    if (views.decorView) env->DeleteLocalRef(views.decorView);
    env->DeleteLocalRef(views.surfaceView);
}

void TouchBridge::pollAsyncStatus() {
    if (g_bridge.retryPending && bmi::clock::nowMonotonicNs() >= g_bridge.nextRetryNs) {
        g_bridge.retryPending = false;
        applyInputSettings(bmi::core::Config::get().unbufferedInput.load(std::memory_order_relaxed));
        return;
    }

    if (!g_bridge.pendingAsyncPoll || !g_bridge.ready.load(std::memory_order_acquire)) return;

    JniScope jni;
    if (!jni) return;
    JNIEnv* env = jni.env;

    jint seq = env->GetStaticIntField(g_bridge.clsRef, g_bridge.applySeqFid);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    if (seq == g_bridge.lastSeenSeq) {
        if (g_bridge.pollDeadlineNs > 0 && bmi::clock::nowMonotonicNs() >= g_bridge.pollDeadlineNs) {
            g_bridge.pendingAsyncPoll = false;
        }
        return;
    }

    g_bridge.lastSeenSeq = seq;
    if (seq >= g_bridge.expectedSeq) {
        g_bridge.pendingAsyncPoll = false;
    }

    jboolean attached = env->GetStaticBooleanField(g_bridge.clsRef, g_bridge.bridgeAttachedFid);
    jint unbufCnt     = env->GetStaticIntField(g_bridge.clsRef, g_bridge.unbufCountFid);
    jboolean restr    = env->GetStaticBooleanField(g_bridge.clsRef, g_bridge.inspectRestrFid);
    auto jChained     = static_cast<jstring>(env->GetStaticObjectField(g_bridge.clsRef, g_bridge.chainedClassFid));
    auto jErr         = static_cast<jstring>(env->GetStaticObjectField(g_bridge.clsRef, g_bridge.lastErrorFid));

    std::string chainedCls = jChained ? jstringToStdString(env, jChained) : "";
    std::string errStr     = jErr ? jstringToStdString(env, jErr) : "";
    if (jChained) env->DeleteLocalRef(jChained);
    if (jErr)     env->DeleteLocalRef(jErr);
    if (env->ExceptionCheck()) env->ExceptionClear();

    auto& status = bmi::core::StatusRegistry::get();
    bool filterEnabled = bmi::core::Config::get().filterMove.load(std::memory_order_relaxed);

    g_bridge.attachedOk.store(attached != JNI_FALSE, std::memory_order_release);

    if (attached != JNI_FALSE) {
        std::string probeSuffix = g_bridge.usesNanos.load(std::memory_order_relaxed) ? " (ns probe ready)" : " (ms probe ready)";
        if (!chainedCls.empty()) {
            // Inform user about the exact external OnTouchListener class chained behind BMI
            status.setBoth(
                bmi::core::SubsystemId::TouchBridge,
                bmi::core::Capability::Limited,
                "Chained with external OnTouchListener: " + chainedCls + probeSuffix,
                filterEnabled ? bmi::core::RuntimeState::Active : bmi::core::RuntimeState::Off,
                filterEnabled ? "Ready (auto-activates in classic PlayLayer)" : "ACTION_MOVE filter OFF (bridge armed for tests)"
            );
        } else {
            std::string capMsg = "Attached to " + g_bridge.lastSurfaceCls + probeSuffix;
            if (restr != JNI_FALSE) capMsg += " (listener inspection restricted by OS)";
            status.setBoth(
                bmi::core::SubsystemId::TouchBridge,
                bmi::core::Capability::Supported,
                capMsg,
                filterEnabled ? bmi::core::RuntimeState::Active : bmi::core::RuntimeState::Off,
                filterEnabled ? "Ready (auto-activates in classic PlayLayer)" : "ACTION_MOVE filter OFF (bridge armed for tests)"
            );
        }
    } else {
        status.setBoth(
            bmi::core::SubsystemId::TouchBridge,
            bmi::core::Capability::Unsupported,
            errStr.empty() ? "Failed to attach OnTouchListener" : errStr,
            bmi::core::RuntimeState::Off,
            "Bridge attachment failed"
        );
    }

    int api = status.apiLevel();
    if (api == 0 || api >= 30) {
        std::string via = g_bridge.lastViaCocos ? "Cocos2dxActivity" : "ActivityThread";
        if (unbufCnt > 0) {
            status.setBoth(
                bmi::core::SubsystemId::UnbufferedTouch,
                bmi::core::Capability::Supported,
                "View.requestUnbufferedDispatch supported (" + via + ")",
                g_bridge.lastReqUnbuf ? bmi::core::RuntimeState::Active : bmi::core::RuntimeState::Off,
                g_bridge.lastReqUnbuf ? "Unbuffered dispatch active" : "Disabled by user"
            );
        } else {
            status.setBoth(
                bmi::core::SubsystemId::UnbufferedTouch,
                bmi::core::Capability::Unsupported,
                errStr.empty() ? "requestUnbufferedDispatch unsupported on View" : errStr,
                bmi::core::RuntimeState::Off,
                "Unavailable"
            );
        }
    }
}

void TouchBridge::syncMoveFilterState() {
    if (!g_bridge.ready.load(std::memory_order_acquire) ||
        !g_bridge.attachedOk.load(std::memory_order_acquire)) {
        return;
    }

    bool cfgOn    = bmi::core::Config::get().filterMove.load(std::memory_order_relaxed);
    bool wantDrop = computeShouldDropMove();

    if (!g_bridge.lastDropMove.has_value() || *g_bridge.lastDropMove != wantDrop) {
        g_bridge.lastDropMove = wantDrop;
        g_bridge.syncDropMove(wantDrop);
    }

    if (!g_bridge.lastCfgOn.has_value() || *g_bridge.lastCfgOn != cfgOn) {
        g_bridge.lastCfgOn = cfgOn;
        bmi::core::StatusRegistry::get().setRuntime(
            bmi::core::SubsystemId::TouchBridge,
            cfgOn ? bmi::core::RuntimeState::Active : bmi::core::RuntimeState::Off,
            cfgOn ? "Ready (auto-activates in classic PlayLayer)" : "ACTION_MOVE filter OFF (bridge armed for tests)"
        );
    }
}

bool TouchBridge::isReady() const {
    return g_bridge.ready.load(std::memory_order_acquire) &&
           g_bridge.attachedOk.load(std::memory_order_acquire);
}

bool TouchBridge::usesNanos() const {
    return g_bridge.usesNanos.load(std::memory_order_relaxed);
}

int TouchBridge::getDroppedMoveCount() const {
    if (!g_bridge.ready.load(std::memory_order_acquire) || !g_bridge.droppedCountFid) return 0;
    JniScope jni;
    if (!jni) return 0;
    jint dropped = jni.env->GetStaticIntField(g_bridge.clsRef, g_bridge.droppedCountFid);
    if (jni.env->ExceptionCheck()) {
        jni.env->ExceptionClear();
        return 0;
    }
    return static_cast<int>(dropped);
}

bool TouchBridge::startTouchProbe() {
    if (!isReady()) return false;
    JniScope jni;
    if (!jni) return false;
    jni.env->CallStaticVoidMethod(g_bridge.clsRef, g_bridge.startProbeMid);
    if (jni.env->ExceptionCheck()) {
        consumeJniException(jni.env);
        return false;
    }
    return true;
}

void TouchBridge::stopTouchProbe() {
    if (!g_bridge.ready.load(std::memory_order_acquire)) return;
    JniScope jni;
    if (!jni) return;
    jni.env->CallStaticVoidMethod(g_bridge.clsRef, g_bridge.stopProbeMid);
    if (jni.env->ExceptionCheck()) jni.env->ExceptionClear();
}

int TouchBridge::getTouchProbeSampleCount() {
    if (!g_bridge.ready.load(std::memory_order_acquire)) return 0;
    JniScope jni;
    if (!jni) return 0;
    jint n = jni.env->CallStaticIntMethod(g_bridge.clsRef, g_bridge.sampleCountMid);
    if (jni.env->ExceptionCheck()) {
        jni.env->ExceptionClear();
        return 0;
    }
    return static_cast<int>(n);
}

bool TouchBridge::fetchTouchProbeSamples(std::vector<RawTouchSample>& outSamples, int& outPackets) {
    outSamples.clear();
    outPackets = 0;
    if (!g_bridge.ready.load(std::memory_order_acquire)) return false;
    JniScope jni;
    if (!jni) return false;

    JNIEnv* env = jni.env;
    outPackets = static_cast<int>(env->CallStaticIntMethod(g_bridge.clsRef, g_bridge.packetsMid));
    auto jEv   = static_cast<jlongArray>(env->CallStaticObjectMethod(g_bridge.clsRef, g_bridge.copyEvNsMid));
    auto jRecv = static_cast<jlongArray>(env->CallStaticObjectMethod(g_bridge.clsRef, g_bridge.copyRecvNsMid));
    auto jAct  = static_cast<jintArray>(env->CallStaticObjectMethod(g_bridge.clsRef, g_bridge.copyActMid));

    if (env->ExceptionCheck() || !jEv || !jRecv || !jAct) {
        consumeJniException(env);
        if (jEv)   env->DeleteLocalRef(jEv);
        if (jRecv) env->DeleteLocalRef(jRecv);
        if (jAct)  env->DeleteLocalRef(jAct);
        return false;
    }

    jsize nEv   = env->GetArrayLength(jEv);
    jsize nRecv = env->GetArrayLength(jRecv);
    jsize nAct  = env->GetArrayLength(jAct);
    jsize n     = std::min({nEv, nRecv, nAct});
    bool  ok    = true;
    if (n > 0) {
        std::vector<jlong> evBuf(static_cast<size_t>(n));
        std::vector<jlong> rvBuf(static_cast<size_t>(n));
        std::vector<jint>  acBuf(static_cast<size_t>(n));
        env->GetLongArrayRegion(jEv, 0, n, evBuf.data());
        env->GetLongArrayRegion(jRecv, 0, n, rvBuf.data());
        env->GetIntArrayRegion(jAct, 0, n, acBuf.data());
        if (!env->ExceptionCheck()) {
            outSamples.resize(static_cast<size_t>(n));
            for (jsize i = 0; i < n; ++i) {
                outSamples[static_cast<size_t>(i)] = RawTouchSample{
                    static_cast<int64_t>(evBuf[static_cast<size_t>(i)]),
                    static_cast<int64_t>(rvBuf[static_cast<size_t>(i)]),
                    static_cast<int32_t>(acBuf[static_cast<size_t>(i)])
                };
            }
        } else {
            env->ExceptionClear();
            ok = false;
        }
    }

    env->DeleteLocalRef(jEv);
    env->DeleteLocalRef(jRecv);
    env->DeleteLocalRef(jAct);
    return ok;
}

bool TouchBridge::injectSyntheticTouch(int action, float normX, float normY, int64_t downTimeMs, int64_t eventTimeMs) {
    if (!isReady()) return false;
    JniScope jni;
    if (!jni) return false;

    jobject localView = g_bridge.acquireSurfaceViewLocal(jni.env);
    if (!localView) return false;

    jboolean ok = jni.env->CallStaticBooleanMethod(
        g_bridge.clsRef,
        g_bridge.injectTouchMid,
        localView,
        static_cast<jint>(action),
        static_cast<jfloat>(normX),
        static_cast<jfloat>(normY),
        static_cast<jlong>(downTimeMs),
        static_cast<jlong>(eventTimeMs)
    );
    jni.env->DeleteLocalRef(localView);

    if (jni.env->ExceptionCheck()) {
        consumeJniException(jni.env);
        return false;
    }
    return ok != JNI_FALSE;
}

bool TouchBridge::injectSyntheticMultiTouch(
    int action,
    int pointerCount,
    const int* pointerIds,
    const float* normXs,
    const float* normYs,
    int64_t downTimeMs,
    int64_t eventTimeMs
) {
    if (!isReady() || !g_bridge.injectMultiTouchMid || pointerCount <= 0 || !pointerIds || !normXs || !normYs) {
        return false;
    }
    JniScope jni;
    if (!jni) return false;
    JNIEnv* env = jni.env;

    jobject localView = g_bridge.acquireSurfaceViewLocal(env);
    if (!localView) return false;

    jintArray   jIds = env->NewIntArray(pointerCount);
    jfloatArray jXs  = env->NewFloatArray(pointerCount);
    jfloatArray jYs  = env->NewFloatArray(pointerCount);
    jboolean    ok   = JNI_FALSE;

    if (jIds && jXs && jYs) {
        std::vector<jint>   idsBuf(static_cast<size_t>(pointerCount));
        std::vector<jfloat> xsBuf(static_cast<size_t>(pointerCount));
        std::vector<jfloat> ysBuf(static_cast<size_t>(pointerCount));
        for (int i = 0; i < pointerCount; ++i) {
            idsBuf[static_cast<size_t>(i)] = static_cast<jint>(pointerIds[i]);
            xsBuf[static_cast<size_t>(i)]  = static_cast<jfloat>(normXs[i]);
            ysBuf[static_cast<size_t>(i)]  = static_cast<jfloat>(normYs[i]);
        }
        env->SetIntArrayRegion(jIds, 0, pointerCount, idsBuf.data());
        env->SetFloatArrayRegion(jXs, 0, pointerCount, xsBuf.data());
        env->SetFloatArrayRegion(jYs, 0, pointerCount, ysBuf.data());

        ok = env->CallStaticBooleanMethod(
            g_bridge.clsRef,
            g_bridge.injectMultiTouchMid,
            localView,
            static_cast<jint>(action),
            static_cast<jint>(pointerCount),
            jIds,
            jXs,
            jYs,
            static_cast<jlong>(downTimeMs),
            static_cast<jlong>(eventTimeMs)
        );
    }

    if (jIds) env->DeleteLocalRef(jIds);
    if (jXs)  env->DeleteLocalRef(jXs);
    if (jYs)  env->DeleteLocalRef(jYs);
    env->DeleteLocalRef(localView);

    if (env->ExceptionCheck()) {
        consumeJniException(env);
        return false;
    }
    return ok != JNI_FALSE;
}

bool TouchBridge::shareText(const std::string& title, const std::string& text) {
    if (!g_bridge.ready.load(std::memory_order_acquire) || !g_bridge.shareTextMid) return false;
    JniScope jni;
    if (!jni) return false;

    JNIEnv* env = jni.env;
    auto actLookup = findActiveActivity(env);
    if (!actLookup.activity) return false;

    jstring jTitle = utf8ToJstring(env, title);
    jstring jText  = utf8ToJstring(env, text);
    jboolean ok = JNI_FALSE;
    if (jTitle && jText) {
        ok = env->CallStaticBooleanMethod(
            g_bridge.clsRef,
            g_bridge.shareTextMid,
            actLookup.activity,
            jTitle,
            jText
        );
    }
    if (jTitle) env->DeleteLocalRef(jTitle);
    if (jText)  env->DeleteLocalRef(jText);
    env->DeleteLocalRef(actLookup.activity);

    if (env->ExceptionCheck()) {
        consumeJniException(env);
        return false;
    }
    return ok != JNI_FALSE;
}


bool TouchBridge::startLiveTapCapture() {
    if (!isReady() || !g_bridge.startLiveTapMid) return false;
    JniScope jni;
    if (!jni) return false;
    jni.env->CallStaticVoidMethod(g_bridge.clsRef, g_bridge.startLiveTapMid);
    if (jni.env->ExceptionCheck()) {
        consumeJniException(jni.env);
        return false;
    }
    return true;
}

void TouchBridge::stopLiveTapCapture() {
    if (!g_bridge.ready.load(std::memory_order_acquire) || !g_bridge.stopLiveTapMid) return;
    JniScope jni;
    if (!jni) return;
    jni.env->CallStaticVoidMethod(g_bridge.clsRef, g_bridge.stopLiveTapMid);
    if (jni.env->ExceptionCheck()) jni.env->ExceptionClear();
}

bool TouchBridge::fetchLiveTapSamples(std::vector<RawTouchSample>& outSamples) {
    outSamples.clear();
    if (!g_bridge.ready.load(std::memory_order_acquire) || !g_bridge.copyLiveEvNsMid) return false;
    JniScope jni;
    if (!jni) return false;

    JNIEnv* env = jni.env;
    auto jEv   = static_cast<jlongArray>(env->CallStaticObjectMethod(g_bridge.clsRef, g_bridge.copyLiveEvNsMid));
    auto jRecv = static_cast<jlongArray>(env->CallStaticObjectMethod(g_bridge.clsRef, g_bridge.copyLiveRecvNsMid));
    auto jAct  = static_cast<jintArray>(env->CallStaticObjectMethod(g_bridge.clsRef, g_bridge.copyLiveActMid));

    if (env->ExceptionCheck() || !jEv || !jRecv || !jAct) {
        consumeJniException(env);
        if (jEv)   env->DeleteLocalRef(jEv);
        if (jRecv) env->DeleteLocalRef(jRecv);
        if (jAct)  env->DeleteLocalRef(jAct);
        return false;
    }

    jsize n = std::min({env->GetArrayLength(jEv), env->GetArrayLength(jRecv), env->GetArrayLength(jAct)});
    bool ok = true;
    if (n > 0) {
        std::vector<jlong> evBuf(static_cast<size_t>(n));
        std::vector<jlong> rvBuf(static_cast<size_t>(n));
        std::vector<jint>  acBuf(static_cast<size_t>(n));
        env->GetLongArrayRegion(jEv, 0, n, evBuf.data());
        env->GetLongArrayRegion(jRecv, 0, n, rvBuf.data());
        env->GetIntArrayRegion(jAct, 0, n, acBuf.data());
        if (!env->ExceptionCheck()) {
            outSamples.resize(static_cast<size_t>(n));
            for (jsize i = 0; i < n; ++i) {
                outSamples[static_cast<size_t>(i)] = RawTouchSample{
                    static_cast<int64_t>(evBuf[static_cast<size_t>(i)]),
                    static_cast<int64_t>(rvBuf[static_cast<size_t>(i)]),
                    static_cast<int32_t>(acBuf[static_cast<size_t>(i)])
                };
            }
        } else {
            env->ExceptionClear();
            ok = false;
        }
    }

    env->DeleteLocalRef(jEv);
    env->DeleteLocalRef(jRecv);
    env->DeleteLocalRef(jAct);
    return ok;
}

} // namespace bmi::platform
