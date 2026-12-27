#include <Geode/Geode.hpp>

#ifdef __ANDROID__
#include <android/api-level.h>
#endif

using namespace geode::prelude;

$on_mod(Loaded) {
    int apiLevel = 0;
#ifdef __ANDROID__
    apiLevel = android_get_device_api_level();
#endif
    log::info(
        "Better Mobile Input {} loaded (Geode {}, Android API {}, Stage 0 skeleton)",
        Mod::get()->getVersion().toVString(),
        Loader::get()->getVersion().toVString(),
        apiLevel
    );
}
