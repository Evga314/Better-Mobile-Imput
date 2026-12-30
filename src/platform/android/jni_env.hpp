#pragma once
#include <jni.h>
#include <string>

namespace bmi::platform {

JavaVM* getJavaVM();

struct JniScope {
    JavaVM* vm       = nullptr;
    JNIEnv* env      = nullptr;
    bool    attached = false;

    JniScope();
    ~JniScope();

    JniScope(const JniScope&) = delete;
    JniScope& operator=(const JniScope&) = delete;

    explicit operator bool() const { return env != nullptr; }
};

std::string consumeJniException(JNIEnv* env);
std::string jstringToStdString(JNIEnv* env, jstring jStr);
jstring     utf8ToJstring(JNIEnv* env, const std::string& utf8);
std::string getJavaClassName(JNIEnv* env, jobject obj);

struct ActivityLookup {
    jobject activity = nullptr; // LocalRef owned by caller
    bool    viaCocos = false;
};

ActivityLookup findActiveActivity(JNIEnv* env);

struct ViewHierarchyLookup {
    jobject decorView   = nullptr; // LocalRef owned by caller
    jobject surfaceView = nullptr; // LocalRef owned by caller (prefers GLSurfaceView)
    std::string surfaceViewClass;
};

ViewHierarchyLookup findActivityViews(JNIEnv* env, jobject activity);

// One-shot JNI fallback for DisplayMonitor when EGL compositor timing is unavailable.
// Returns refresh rate in Hz (e.g. 60.0, 120.0, 185.0), or 0.0f on failure.
float queryDisplayRefreshRateHz();

} // namespace bmi::platform
