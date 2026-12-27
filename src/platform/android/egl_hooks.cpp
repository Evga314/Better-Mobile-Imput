// Why BMI hooks libEGL.so eglSwapBuffers dispatch (arm64-v8a):
// Standard FPS limiters sleep BEFORE rendering a frame, stalling newly arrived touches
// behind frame sleep. Patching the libEGL.so dispatch slot lets FramePacer pace RIGHT
// AFTER eglSwapBuffers so touches are processed immediately when the next frame wakes.
// Falls back safely to pre-drawScene pacing if the dispatch slot is read-only.

#include "egl_hooks.hpp"
#include "../../core/clock.hpp"
#include "../../core/status.hpp"
#include <Geode/Geode.hpp>
#include <atomic>
#include <cstdio>
#include <dlfcn.h>

namespace bmi::platform {

namespace {

std::atomic<EGLSurface>       g_mainSurface{EGL_NO_SURFACE};
std::atomic<FnSwapBuffers>    g_origSwapBuffersImpl{nullptr};
std::atomic<PostSwapCallback> g_postSwapCb{nullptr};
std::atomic<int64_t>          g_lastSyncEndNs{0};
std::atomic<bool>             g_postSwapActive{false};
std::atomic<bool>             g_postSwapAttempted{false};

bool isAddressWritable(uintptr_t addr, size_t len) {
    FILE* f = std::fopen("/proc/self/maps", "r");
    if (!f) return false;
    char line[512];
    bool ok = false;
    while (std::fgets(line, sizeof(line), f)) {
        unsigned long long start = 0, end = 0;
        char perms[8] = {};
        if (std::sscanf(line, "%llx-%llx %7s", &start, &end, perms) == 3) {
            if (addr >= static_cast<uintptr_t>(start) && addr + len <= static_cast<uintptr_t>(end)) {
                ok = (perms[0] == 'r' && perms[1] == 'w');
                break;
            }
        }
    }
    std::fclose(f);
    return ok;
}

#if defined(__aarch64__)
FnSwapBuffers* findEglSwapDispatchSlot(void* swapBuffersAddr) {
    if (!swapBuffersAddr) return nullptr;
    auto* code = reinterpret_cast<const uint32_t*>(swapBuffersAddr);

    uintptr_t regBase[32]{};
    bool      hasBase[32]{};
    uintptr_t regSlot[32]{};
    bool      hasSlot[32]{};

    for (size_t i = 0; i < 40; ++i) {
        uint32_t  insn = code[i];
        uintptr_t pc   = reinterpret_cast<uintptr_t>(code + i);

        if (insn == 0xD65F03C0u) break;

        if ((insn & 0x9F000000u) == 0x90000000u) {
            uint32_t rd    = insn & 0x1Fu;
            uint32_t immlo = (insn >> 29) & 0x3u;
            uint32_t immhi = (insn >> 5) & 0x7FFFFu;
            int64_t  imm   = static_cast<int64_t>((immhi << 2) | immlo);
            if (imm & (1LL << 20)) imm -= (1LL << 21);
            regBase[rd] = static_cast<uintptr_t>(static_cast<int64_t>(pc & ~0xFFFULL) + (imm << 12));
            hasBase[rd] = true;
            hasSlot[rd] = false;
        } else if ((insn & 0xFFC00000u) == 0x91000000u) {
            uint32_t rd    = insn & 0x1Fu;
            uint32_t rn    = (insn >> 5) & 0x1Fu;
            uint32_t imm12 = (insn >> 10) & 0xFFFu;
            if (rn != 31 && hasBase[rn]) {
                regBase[rd] = regBase[rn] + imm12;
                hasBase[rd] = true;
                hasSlot[rd] = false;
            } else {
                hasBase[rd] = false;
                hasSlot[rd] = false;
            }
        } else if ((insn & 0xFFC00000u) == 0xF9400000u) {
            uint32_t rt    = insn & 0x1Fu;
            uint32_t rn    = (insn >> 5) & 0x1Fu;
            uint32_t imm12 = (insn >> 10) & 0xFFFu;
            if (rn != 31 && hasBase[rn]) {
                regSlot[rt] = regBase[rn] + static_cast<uintptr_t>(imm12) * 8u;
                hasSlot[rt] = true;
            } else {
                hasSlot[rt] = false;
            }
        } else if ((insn & 0xFFFFFC1Fu) == 0xD63F0000u) {
            uint32_t rn = (insn >> 5) & 0x1Fu;
            if (hasSlot[rn] && (regSlot[rn] & 7u) == 0) {
                return reinterpret_cast<FnSwapBuffers*>(regSlot[rn]);
            }
        }
    }
    return nullptr;
}
#endif

EGLBoolean hookedEglSwapBuffersImpl(EGLDisplay dpy, EGLSurface surface) {
    auto orig = g_origSwapBuffersImpl.load(std::memory_order_acquire);
    int64_t tSwapStart = bmi::clock::nowMonotonicNs();
    int64_t lastSync   = g_lastSyncEndNs.load(std::memory_order_relaxed);
    int64_t preSwapNs  = (lastSync > 0) ? (tSwapStart - lastSync) : 0;

    EGLBoolean ret = orig ? orig(dpy, surface) : EGL_FALSE;
    int64_t swapNs = bmi::clock::nowMonotonicNs() - tSwapStart;

    if (ret == EGL_TRUE && surface != EGL_NO_SURFACE &&
        surface == g_mainSurface.load(std::memory_order_relaxed)) {
        if (auto cb = g_postSwapCb.load(std::memory_order_acquire)) {
            cb(preSwapNs, swapNs);
        }
    }
    return ret;
}

} // namespace

EglApi& getEglApi() {
    static EglApi api;
    if (!api.initialized) {
        api.initialized = true;
        auto& status = bmi::core::StatusRegistry::get();
        void* lib = dlopen("libEGL.so", RTLD_NOW | RTLD_NOLOAD);
        if (!lib) lib = dlopen("libEGL.so", RTLD_NOW);
        if (lib) {
            api.getDisplay     = reinterpret_cast<FnGetDisplay>(dlsym(lib, "eglGetCurrentDisplay"));
            api.getSurface     = reinterpret_cast<FnGetSurface>(dlsym(lib, "eglGetCurrentSurface"));
            api.swapInterval   = reinterpret_cast<FnSwapInterval>(dlsym(lib, "eglSwapInterval"));
            api.swapBuffers    = reinterpret_cast<FnSwapBuffers>(dlsym(lib, "eglSwapBuffers"));
            api.surfaceAttrib  = reinterpret_cast<FnSurfaceAttrib>(dlsym(lib, "eglSurfaceAttrib"));
            api.getError       = reinterpret_cast<FnGetError>(dlsym(lib, "eglGetError"));
            api.getProcAddress = reinterpret_cast<FnGetProcAddress>(dlsym(lib, "eglGetProcAddress"));

            auto loadExt = [&](const char* name) -> void* {
                void* p = nullptr;
                if (api.getProcAddress) p = reinterpret_cast<void*>(api.getProcAddress(name));
                if (!p) p = dlsym(lib, name);
                return p;
            };
            api.getCompTiming      = reinterpret_cast<FnGetCompTiming>(loadExt("eglGetCompositorTimingANDROID"));
            api.getNextFrameId     = reinterpret_cast<FnGetNextFrameId>(loadExt("eglGetNextFrameIdANDROID"));
            api.getFrameTimestamps = reinterpret_cast<FnGetFrameTimestmps>(loadExt("eglGetFrameTimestampsANDROID"));
            api.hasTimestamps      = api.surfaceAttrib && api.getCompTiming && api.getNextFrameId && api.getFrameTimestamps;
            if (!api.hasTimestamps) {
                status.setBoth(
                    bmi::core::SubsystemId::VsyncAnchor,
                    bmi::core::Capability::Unsupported, "EGL_ANDROID_get_frame_timestamps unavailable",
                    bmi::core::RuntimeState::Off, "Using fixed-FPS fallback"
                );
            }
        } else {
            geode::log::error("BMI: dlopen(libEGL.so) failed");
            status.setBoth(bmi::core::SubsystemId::EglAsyncSwap,
                bmi::core::Capability::Unsupported, "libEGL.so load failed",
                bmi::core::RuntimeState::Off, "Unavailable");
            status.setBoth(bmi::core::SubsystemId::VsyncAnchor,
                bmi::core::Capability::Unsupported, "libEGL.so load failed",
                bmi::core::RuntimeState::Off, "Unavailable");
        }
    }
    return api;
}

void setMainSurface(EGLSurface surf) {
    g_mainSurface.store(surf, std::memory_order_relaxed);
}

void setLastSyncEndNs(int64_t ns) {
    g_lastSyncEndNs.store(ns, std::memory_order_relaxed);
}

void setPostSwapCallback(PostSwapCallback cb) {
    g_postSwapCb.store(cb, std::memory_order_release);
}

bool isPostSwapHookActive() {
    return g_postSwapActive.load(std::memory_order_acquire);
}

void tryInstallPostSwapHook() {
    if (g_postSwapAttempted.exchange(true, std::memory_order_acq_rel)) return;
    auto& status = bmi::core::StatusRegistry::get();

#if defined(__aarch64__)
    auto& egl = getEglApi();
    if (!egl.swapBuffers) {
        status.setBoth(bmi::core::SubsystemId::PostSwapHook,
            bmi::core::Capability::Limited, "eglSwapBuffers missing; fallback to pre-drawScene pacing",
            bmi::core::RuntimeState::Active, "Pre-drawScene fallback");
        return;
    }

    FnSwapBuffers* slot = findEglSwapDispatchSlot(reinterpret_cast<void*>(egl.swapBuffers));
    if (!slot) {
        status.setBoth(bmi::core::SubsystemId::PostSwapHook,
            bmi::core::Capability::Limited, "EGL dispatch slot pattern mismatch; fallback to pre-drawScene pacing",
            bmi::core::RuntimeState::Active, "Pre-drawScene fallback");
        return;
    }

    uintptr_t slotAddr = reinterpret_cast<uintptr_t>(slot);
    if (!isAddressWritable(slotAddr, sizeof(FnSwapBuffers))) {
        status.setBoth(bmi::core::SubsystemId::PostSwapHook,
            bmi::core::Capability::Limited, "EGL dispatch slot read-only; fallback to pre-drawScene pacing",
            bmi::core::RuntimeState::Active, "Pre-drawScene fallback");
        return;
    }

    FnSwapBuffers orig = __atomic_load_n(slot, __ATOMIC_ACQUIRE);
    if (!orig || orig == &hookedEglSwapBuffersImpl) {
        status.setBoth(bmi::core::SubsystemId::PostSwapHook,
            bmi::core::Capability::Limited, "EGL dispatch slot null/already hooked; fallback to pre-drawScene pacing",
            bmi::core::RuntimeState::Active, "Pre-drawScene fallback");
        return;
    }

    g_origSwapBuffersImpl.store(orig, std::memory_order_release);
    __atomic_store_n(slot, &hookedEglSwapBuffersImpl, __ATOMIC_RELEASE);
    g_postSwapActive.store(true, std::memory_order_release);

    Dl_info info{};
    uintptr_t relOff = 0;
    if (dladdr(reinterpret_cast<void*>(egl.swapBuffers), &info) && info.dli_fbase) {
        relOff = slotAddr - reinterpret_cast<uintptr_t>(info.dli_fbase);
    }
    char buf[64];
    std::snprintf(buf, sizeof(buf), "libEGL.so+0x%llx dispatch hooked", static_cast<unsigned long long>(relOff));
    status.setBoth(
        bmi::core::SubsystemId::PostSwapHook,
        bmi::core::Capability::Supported, buf,
        bmi::core::RuntimeState::Active, "Post-swap pacing active"
    );
#else
    status.setBoth(bmi::core::SubsystemId::PostSwapHook,
        bmi::core::Capability::Limited, "Non-arm64 platform; fallback to pre-drawScene pacing",
        bmi::core::RuntimeState::Active, "Pre-drawScene fallback");
#endif
}

} // namespace bmi::platform
