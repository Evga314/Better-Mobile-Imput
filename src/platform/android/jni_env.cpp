#include "jni_env.hpp"
#include <atomic>
#include <cstdint>
#include <dlfcn.h>

#if __has_include(<Geode/cocos/platform/android/jni/JniHelper.h>)
    #include <Geode/cocos/platform/android/jni/JniHelper.h>
    #define BMI_HAS_JNI_HELPER 1
#elif __has_include(<platform/android/jni/JniHelper.h>)
    #include <platform/android/jni/JniHelper.h>
    #define BMI_HAS_JNI_HELPER 1
#else
    #define BMI_HAS_JNI_HELPER 0
#endif

namespace bmi::platform {

JavaVM* getJavaVM() {
    static std::atomic<JavaVM*> s_cachedVm{nullptr};
    if (auto* cached = s_cachedVm.load(std::memory_order_acquire)) {
        return cached;
    }
#if BMI_HAS_JNI_HELPER
    if (auto* vm = cocos2d::JniHelper::getJavaVM()) {
        s_cachedVm.store(vm, std::memory_order_release);
        return vm;
    }
#endif
    void* art = dlopen("libart.so", RTLD_NOW | RTLD_NOLOAD);
    if (art) {
        using FnGetVMs = jint (*)(JavaVM**, jsize, jsize*);
        if (auto fn = reinterpret_cast<FnGetVMs>(dlsym(art, "JNI_GetCreatedJavaVMs"))) {
            JavaVM* vms[1] = {nullptr};
            jsize count = 0;
            if (fn(vms, 1, &count) == JNI_OK && count > 0 && vms[0]) {
                s_cachedVm.store(vms[0], std::memory_order_release);
                return vms[0];
            }
        }
    }
    return nullptr;
}

JniScope::JniScope() {
    vm = getJavaVM();
    if (!vm) return;
    jint st = vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    if (st == JNI_EDETACHED) {
        if (vm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
            attached = true;
        } else {
            env = nullptr;
        }
    } else if (st != JNI_OK) {
        env = nullptr;
    }
}

JniScope::~JniScope() {
    if (attached && vm) {
        vm->DetachCurrentThread();
    }
}

std::string jstringToStdString(JNIEnv* env, jstring jStr) {
    if (!env || !jStr) return "";
    std::string out;
    if (const char* utf = env->GetStringUTFChars(jStr, nullptr)) {
        out = utf;
        env->ReleaseStringUTFChars(jStr, utf);
    }
    return out;
}

jstring utf8ToJstring(JNIEnv* env, const std::string& utf8) {
    if (!env) return nullptr;
    std::u16string u16;
    u16.reserve(utf8.size());
    const size_t len = utf8.size();
    size_t i = 0;
    while (i < len) {
        uint8_t c = static_cast<uint8_t>(utf8[i]);
        uint32_t cp = 0xFFFD;
        if (c < 0x80) {
            cp = c;
            i += 1;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < len) {
            uint8_t c1 = static_cast<uint8_t>(utf8[i + 1]);
            if ((c1 & 0xC0) == 0x80) {
                cp = ((c & 0x1Fu) << 6) | (c1 & 0x3Fu);
                if (cp < 0x80) cp = 0xFFFD;
                i += 2;
            } else {
                i += 1;
            }
        } else if ((c & 0xF0) == 0xE0 && i + 2 < len) {
            uint8_t c1 = static_cast<uint8_t>(utf8[i + 1]);
            uint8_t c2 = static_cast<uint8_t>(utf8[i + 2]);
            if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80) {
                cp = ((c & 0x0Fu) << 12) | ((c1 & 0x3Fu) << 6) | (c2 & 0x3Fu);
                if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
                i += 3;
            } else {
                i += 1;
            }
        } else if ((c & 0xF8) == 0xF0 && i + 3 < len) {
            uint8_t c1 = static_cast<uint8_t>(utf8[i + 1]);
            uint8_t c2 = static_cast<uint8_t>(utf8[i + 2]);
            uint8_t c3 = static_cast<uint8_t>(utf8[i + 3]);
            if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80 && (c3 & 0xC0) == 0x80) {
                cp = ((c & 0x07u) << 18) | ((c1 & 0x3Fu) << 12) | ((c2 & 0x3Fu) << 6) | (c3 & 0x3Fu);
                if (cp < 0x10000 || cp > 0x10FFFF) cp = 0xFFFD;
                i += 4;
            } else {
                i += 1;
            }
        } else {
            i += 1;
        }

        if (cp <= 0xFFFF) {
            u16.push_back(static_cast<char16_t>(cp));
        } else {
            cp -= 0x10000;
            u16.push_back(static_cast<char16_t>(0xD800 + (cp >> 10)));
            u16.push_back(static_cast<char16_t>(0xDC00 + (cp & 0x3FF)));
        }
    }
    return env->NewString(reinterpret_cast<const jchar*>(u16.data()), static_cast<jsize>(u16.size()));
}

std::string consumeJniException(JNIEnv* env) {
    if (!env || !env->ExceptionCheck()) return "";
    jthrowable ex = env->ExceptionOccurred();
    env->ExceptionClear();
    if (!ex) return "unknown exception";

    std::string msg = "exception";
    jclass exCls = env->GetObjectClass(ex);
    if (exCls) {
        if (jmethodID toStr = env->GetMethodID(exCls, "toString", "()Ljava/lang/String;")) {
            if (auto jStr = static_cast<jstring>(env->CallObjectMethod(ex, toStr))) {
                if (!env->ExceptionCheck()) {
                    msg = jstringToStdString(env, jStr);
                } else {
                    env->ExceptionClear();
                }
                env->DeleteLocalRef(jStr);
            }
        }
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(exCls);
    }
    env->DeleteLocalRef(ex);
    return msg;
}

std::string getJavaClassName(JNIEnv* env, jobject obj) {
    if (!env || !obj) return "null";
    jclass objCls = env->GetObjectClass(obj);
    if (!objCls) return "unknown";
    jclass clsCls = env->FindClass("java/lang/Class");
    jmethodID getName = clsCls ? env->GetMethodID(clsCls, "getName", "()Ljava/lang/String;") : nullptr;

    std::string out = "unknown";
    if (!env->ExceptionCheck() && getName) {
        if (auto jStr = static_cast<jstring>(env->CallObjectMethod(objCls, getName))) {
            if (!env->ExceptionCheck()) {
                out = jstringToStdString(env, jStr);
            } else {
                env->ExceptionClear();
            }
            env->DeleteLocalRef(jStr);
        }
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    if (clsCls) env->DeleteLocalRef(clsCls);
    env->DeleteLocalRef(objCls);
    return out;
}

namespace {

jobject findActivityViaCocos(JNIEnv* env) {
    jclass cocosCls = env->FindClass("org/cocos2dx/lib/Cocos2dxActivity");
    if (env->ExceptionCheck() || !cocosCls) { env->ExceptionClear(); return nullptr; }
    jmethodID getCtx = env->GetStaticMethodID(cocosCls, "getContext", "()Landroid/content/Context;");
    if (env->ExceptionCheck() || !getCtx) { env->ExceptionClear(); env->DeleteLocalRef(cocosCls); return nullptr; }
    jobject ctx = env->CallStaticObjectMethod(cocosCls, getCtx);
    env->DeleteLocalRef(cocosCls);
    if (env->ExceptionCheck() || !ctx) { env->ExceptionClear(); return nullptr; }

    jclass actCls = env->FindClass("android/app/Activity");
    bool isAct = (actCls && !env->ExceptionCheck() && env->IsInstanceOf(ctx, actCls));
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (actCls) env->DeleteLocalRef(actCls);
    if (!isAct) {
        env->DeleteLocalRef(ctx);
        return nullptr;
    }
    return ctx;
}

jobject findActivityViaActivityThread(JNIEnv* env) {
    jclass atCls = env->FindClass("android/app/ActivityThread");
    if (env->ExceptionCheck() || !atCls) { env->ExceptionClear(); return nullptr; }
    jmethodID curMid = env->GetStaticMethodID(atCls, "currentActivityThread", "()Landroid/app/ActivityThread;");
    if (env->ExceptionCheck() || !curMid) { env->ExceptionClear(); env->DeleteLocalRef(atCls); return nullptr; }
    jobject at = env->CallStaticObjectMethod(atCls, curMid);
    if (env->ExceptionCheck() || !at) { env->ExceptionClear(); env->DeleteLocalRef(atCls); return nullptr; }

    jfieldID mapFid = env->GetFieldID(atCls, "mActivities", "Landroid/util/ArrayMap;");
    if (env->ExceptionCheck() || !mapFid) {
        env->ExceptionClear();
        mapFid = env->GetFieldID(atCls, "mActivities", "Ljava/util/Map;");
    }
    env->DeleteLocalRef(atCls);
    if (env->ExceptionCheck() || !mapFid) { env->ExceptionClear(); env->DeleteLocalRef(at); return nullptr; }

    jobject map = env->GetObjectField(at, mapFid);
    env->DeleteLocalRef(at);
    if (env->ExceptionCheck() || !map) { env->ExceptionClear(); return nullptr; }

    jclass mapCls = env->FindClass("java/util/Map");
    jclass colCls = env->FindClass("java/util/Collection");
    jclass itCls  = env->FindClass("java/util/Iterator");
    if (env->ExceptionCheck() || !mapCls || !colCls || !itCls) {
        env->ExceptionClear();
        if (mapCls) env->DeleteLocalRef(mapCls);
        if (colCls) env->DeleteLocalRef(colCls);
        if (itCls)  env->DeleteLocalRef(itCls);
        env->DeleteLocalRef(map);
        return nullptr;
    }

    jmethodID valuesMid  = env->GetMethodID(mapCls, "values", "()Ljava/util/Collection;");
    jmethodID iterMid    = env->GetMethodID(colCls, "iterator", "()Ljava/util/Iterator;");
    jmethodID hasNextMid = env->GetMethodID(itCls, "hasNext", "()Z");
    jmethodID nextMid    = env->GetMethodID(itCls, "next", "()Ljava/lang/Object;");
    env->DeleteLocalRef(mapCls);
    env->DeleteLocalRef(colCls);
    env->DeleteLocalRef(itCls);

    jobject result = nullptr;
    if (!env->ExceptionCheck() && valuesMid && iterMid && hasNextMid && nextMid) {
        jobject vals = env->CallObjectMethod(map, valuesMid);
        if (!env->ExceptionCheck() && vals) {
            jobject it = env->CallObjectMethod(vals, iterMid);
            env->DeleteLocalRef(vals);
            if (!env->ExceptionCheck() && it) {
                jobject fallbackAct = nullptr;
                while (env->CallBooleanMethod(it, hasNextMid)) {
                    if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
                    jobject rec = env->CallObjectMethod(it, nextMid);
                    if (env->ExceptionCheck() || !rec) { env->ExceptionClear(); continue; }
                    jclass recCls = env->GetObjectClass(rec);
                    jfieldID actFid    = recCls ? env->GetFieldID(recCls, "activity", "Landroid/app/Activity;") : nullptr;
                    if (env->ExceptionCheck()) { env->ExceptionClear(); actFid = nullptr; }
                    jfieldID pausedFid = recCls ? env->GetFieldID(recCls, "paused", "Z") : nullptr;
                    if (env->ExceptionCheck()) { env->ExceptionClear(); pausedFid = nullptr; }
                    if (recCls) env->DeleteLocalRef(recCls);
                    if (actFid) {
                        jobject act = env->GetObjectField(rec, actFid);
                        if (!env->ExceptionCheck() && act) {
                            bool isPaused = pausedFid ? (env->GetBooleanField(rec, pausedFid) != 0) : false;
                            if (env->ExceptionCheck()) env->ExceptionClear();
                            if (!isPaused) { result = act; env->DeleteLocalRef(rec); break; }
                            else if (!fallbackAct) fallbackAct = act;
                            else env->DeleteLocalRef(act);
                        } else if (env->ExceptionCheck()) {
                            env->ExceptionClear();
                        }
                    }
                    env->DeleteLocalRef(rec);
                }
                if (!result) result = fallbackAct;
                else if (fallbackAct) env->DeleteLocalRef(fallbackAct);
                env->DeleteLocalRef(it);
            } else if (env->ExceptionCheck()) env->ExceptionClear();
        } else if (env->ExceptionCheck()) env->ExceptionClear();
    } else if (env->ExceptionCheck()) env->ExceptionClear();

    env->DeleteLocalRef(map);
    return result;
}

void findSurfaceViewRecursive(
    JNIEnv* env, jobject view,
    jclass viewGroupCls, jclass surfaceViewCls,
    jmethodID getChildCountMid, jmethodID getChildAtMid,
    int depth,
    jobject& bestView, std::string& bestClass, bool& foundGl
) {
    if (!view || depth > 12 || foundGl) return;

    if (surfaceViewCls && env->IsInstanceOf(view, surfaceViewCls)) {
        std::string clsName = getJavaClassName(env, view);
        bool isGl = (clsName.find("GLSurfaceView") != std::string::npos);
        if (isGl || !bestView) {
            if (bestView) env->DeleteLocalRef(bestView);
            bestView  = env->NewLocalRef(view);
            bestClass = clsName;
            if (isGl) {
                foundGl = true;
                return;
            }
        }
    }

    if (viewGroupCls && getChildCountMid && getChildAtMid && env->IsInstanceOf(view, viewGroupCls)) {
        jint count = env->CallIntMethod(view, getChildCountMid);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
        for (jint i = 0; i < count && !foundGl; ++i) {
            jobject child = env->CallObjectMethod(view, getChildAtMid, i);
            if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
            if (child) {
                findSurfaceViewRecursive(
                    env, child, viewGroupCls, surfaceViewCls,
                    getChildCountMid, getChildAtMid, depth + 1,
                    bestView, bestClass, foundGl
                );
                env->DeleteLocalRef(child);
            }
        }
    }
}

} // namespace

ActivityLookup findActiveActivity(JNIEnv* env) {
    ActivityLookup out{};
    if (!env) return out;
    if (jobject act = findActivityViaCocos(env)) {
        out.activity = act;
        out.viaCocos = true;
        return out;
    }
    out.activity = findActivityViaActivityThread(env);
    out.viaCocos = false;
    return out;
}

ViewHierarchyLookup findActivityViews(JNIEnv* env, jobject activity) {
    ViewHierarchyLookup out{};
    if (!env || !activity) return out;

    jclass actCls = env->FindClass("android/app/Activity");
    if (env->ExceptionCheck() || !actCls) { env->ExceptionClear(); return out; }
    if (!env->IsInstanceOf(activity, actCls)) {
        env->DeleteLocalRef(actCls);
        return out;
    }
    jmethodID getWin = env->GetMethodID(actCls, "getWindow", "()Landroid/view/Window;");
    env->DeleteLocalRef(actCls);
    if (env->ExceptionCheck() || !getWin) { env->ExceptionClear(); return out; }

    jobject win = env->CallObjectMethod(activity, getWin);
    if (env->ExceptionCheck() || !win) { env->ExceptionClear(); return out; }

    jclass winCls = env->GetObjectClass(win);
    jmethodID getDecor = winCls ? env->GetMethodID(winCls, "getDecorView", "()Landroid/view/View;") : nullptr;
    if (winCls) env->DeleteLocalRef(winCls);
    if (env->ExceptionCheck() || !getDecor) { env->ExceptionClear(); env->DeleteLocalRef(win); return out; }

    jobject decor = env->CallObjectMethod(win, getDecor);
    env->DeleteLocalRef(win);
    if (env->ExceptionCheck() || !decor) { env->ExceptionClear(); return out; }

    jclass vgCls = env->FindClass("android/view/ViewGroup");
    if (env->ExceptionCheck()) { env->ExceptionClear(); vgCls = nullptr; }
    jclass svCls = env->FindClass("android/view/SurfaceView");
    if (env->ExceptionCheck()) { env->ExceptionClear(); svCls = nullptr; }
    jmethodID cntMid = vgCls ? env->GetMethodID(vgCls, "getChildCount", "()I") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); cntMid = nullptr; }
    jmethodID atMid = vgCls ? env->GetMethodID(vgCls, "getChildAt", "(I)Landroid/view/View;") : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); atMid = nullptr; }

    bool foundGl = false;
    findSurfaceViewRecursive(env, decor, vgCls, svCls, cntMid, atMid, 0, out.surfaceView, out.surfaceViewClass, foundGl);

    if (vgCls) env->DeleteLocalRef(vgCls);
    if (svCls) env->DeleteLocalRef(svCls);

    out.decorView = decor;
    return out;
}

float queryDisplayRefreshRateHz() {
    JniScope jni;
    if (!jni) return 0.0f;
    JNIEnv* env = jni.env;

    auto actLookup = findActiveActivity(env);
    if (!actLookup.activity) return 0.0f;
    jobject act = actLookup.activity;

    jobject display = nullptr;

    // 1. Prefer Activity.getDisplay() on Android 11+ (API 30+)
    jclass actCls = env->GetObjectClass(act);
    if (actCls) {
        jmethodID getDispMid = env->GetMethodID(actCls, "getDisplay", "()Landroid/view/Display;");
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            getDispMid = nullptr;
        }
        if (getDispMid) {
            display = env->CallObjectMethod(act, getDispMid);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                display = nullptr;
            }
        }

        // 2. Fallback: Activity.getWindowManager().getDefaultDisplay() (API 23+)
        if (!display) {
            jmethodID getWmMid = env->GetMethodID(actCls, "getWindowManager", "()Landroid/view/WindowManager;");
            if (env->ExceptionCheck()) { env->ExceptionClear(); getWmMid = nullptr; }
            if (getWmMid) {
                jobject wm = env->CallObjectMethod(act, getWmMid);
                if (!env->ExceptionCheck() && wm) {
                    jclass wmCls = env->GetObjectClass(wm);
                    jmethodID defDispMid = wmCls ? env->GetMethodID(wmCls, "getDefaultDisplay", "()Landroid/view/Display;") : nullptr;
                    if (wmCls) env->DeleteLocalRef(wmCls);
                    if (!env->ExceptionCheck() && defDispMid) {
                        display = env->CallObjectMethod(wm, defDispMid);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); display = nullptr; }
                    } else if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                    }
                    env->DeleteLocalRef(wm);
                } else if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                }
            }
        }
        env->DeleteLocalRef(actCls);
    }
    env->DeleteLocalRef(act);

    if (!display) return 0.0f;

    float hz = 0.0f;
    jclass dispCls = env->GetObjectClass(display);
    jmethodID getRateMid = dispCls ? env->GetMethodID(dispCls, "getRefreshRate", "()F") : nullptr;
    if (dispCls) env->DeleteLocalRef(dispCls);
    if (!env->ExceptionCheck() && getRateMid) {
        hz = static_cast<float>(env->CallFloatMethod(display, getRateMid));
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            hz = 0.0f;
        }
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    env->DeleteLocalRef(display);
    return hz;
}

} // namespace bmi::platform
