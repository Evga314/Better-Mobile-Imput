cmake_minimum_required(VERSION 3.21)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

project(BetterMobileInput VERSION 0.3.0)

add_library(${PROJECT_NAME} SHARED
    src/main.cpp
    src/core/clock.cpp
    src/core/status.cpp
    src/core/config.cpp
    src/platform/android/jni_env.cpp
    src/platform/android/touch_bridge.cpp
    src/platform/android/egl_hooks.cpp
    src/platform/android/adpf_session.cpp
    src/sync/display_monitor.cpp
    src/sync/vsync_anchor.cpp
    src/sync/frame_pacer.cpp
    src/bench/trace_collector.cpp
    src/bench/sensor_probe.cpp
    src/bench/wave_runner.cpp
    src/bench/live_runner.cpp
    src/bench/report_builder.cpp
    src/physics/sim_clock.cpp
    src/physics/custom_tps.cpp
    src/physics/spawn_sync.cpp
    src/physics/cbf_adapter.cpp
    src/ui/i18n.cpp
    src/ui/widgets.cpp
    src/ui/help_popup.cpp
    src/ui/sensor_probe_popup.cpp
    src/ui/bmi_popup.cpp
    src/ui/entry_hooks.cpp
    third_party/cbf_upstream/main.cpp
)

target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)

target_compile_definitions(${PROJECT_NAME} PRIVATE BMI_EMBEDDED_CBF=1)

if (NOT DEFINED ENV{GEODE_SDK})
    message(FATAL_ERROR "GEODE_SDK is not set")
endif()

add_subdirectory($ENV{GEODE_SDK} ${CMAKE_CURRENT_BINARY_DIR}/geode)
setup_geode_mod(${PROJECT_NAME})
