#pragma once
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdint>

#ifndef EGL_TIMESTAMPS_ANDROID
#define EGL_TIMESTAMPS_ANDROID                   0x3430
#define EGL_COMPOSITE_DEADLINE_ANDROID           0x3431
#define EGL_COMPOSITE_INTERVAL_ANDROID           0x3432
#define EGL_COMPOSITE_TO_PRESENT_LATENCY_ANDROID 0x3433
#define EGL_RENDERING_COMPLETE_TIME_ANDROID      0x3435
#define EGL_COMPOSITION_LATCH_TIME_ANDROID       0x3436
#define EGL_DISPLAY_PRESENT_TIME_ANDROID         0x343A
#endif
#ifndef EGL_TIMESTAMP_INVALID_ANDROID
#define EGL_TIMESTAMP_INVALID_ANDROID (static_cast<int64_t>(-1))
#endif

namespace bmi::platform {

using FnGetDisplay        = decltype(&eglGetCurrentDisplay);
using FnGetSurface        = decltype(&eglGetCurrentSurface);
using FnSwapInterval      = decltype(&eglSwapInterval);
using FnSwapBuffers       = decltype(&eglSwapBuffers);
using FnSurfaceAttrib     = decltype(&eglSurfaceAttrib);
using FnGetError          = decltype(&eglGetError);
using FnGetProcAddress    = decltype(&eglGetProcAddress);
using FnGetCompTiming     = EGLBoolean (*)(EGLDisplay, EGLSurface, EGLint, const EGLint*, int64_t*);
using FnGetNextFrameId    = EGLBoolean (*)(EGLDisplay, EGLSurface, uint64_t*);
using FnGetFrameTimestmps = EGLBoolean (*)(EGLDisplay, EGLSurface, uint64_t, EGLint, const EGLint*, int64_t*);

struct EglApi {
    FnGetDisplay        getDisplay         = nullptr;
    FnGetSurface        getSurface         = nullptr;
    FnSwapInterval      swapInterval       = nullptr;
    FnSwapBuffers       swapBuffers        = nullptr;
    FnSurfaceAttrib     surfaceAttrib      = nullptr;
    FnGetError          getError           = nullptr;
    FnGetProcAddress    getProcAddress     = nullptr;
    FnGetCompTiming     getCompTiming      = nullptr;
    FnGetNextFrameId    getNextFrameId     = nullptr;
    FnGetFrameTimestmps getFrameTimestamps = nullptr;
    bool initialized   = false;
    bool hasTimestamps = false;
};

using PostSwapCallback = void (*)(int64_t preSwapNs, int64_t swapNs);

EglApi& getEglApi();
void    setMainSurface(EGLSurface surf);
void    setLastSyncEndNs(int64_t ns);
void    setPostSwapCallback(PostSwapCallback cb);
void    tryInstallPostSwapHook();
bool    isPostSwapHookActive();

} // namespace bmi::platform
