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

} // namespace bmi::platform
