# Integration Points with `cbf_upstream` (v1.5.2)

**English** | [Русский](INTEGRATION_POINTS.ru.md)

Files in this directory mirror upstream **Click Between Frames `v1.5.2`** (`5c393e4`, by **syzzi**, MIT License) with a minimal set of adapter calls into `src/physics/cbf_adapter.hpp` (active when `BMI_EMBEDDED_CBF=1` / `GEODE_IS_ANDROID`):

1. **`buildStepQueue`**: delegates Android step-queue construction to `cbf_adapter::tryBuildAndroidStepQueue(...)` (`AndroidSimClock`).
2. **`popStepQueue`**: wraps `playLayer->handleButton(...)` with `cbf_adapter::beforeHandleButton(...)` / `afterHandleButton(...)` (`TraceCollector::onExec` + `MidStepSpawnSync`).
3. **`calculateStepCount`**: delegates to `cbf_adapter::calculateVanillaStepCount(...)` (`CustomTpsTracker`; defaults to the exact vanilla 240 TPS formula).
4. **`PlayLayer::resetLevel` and `GJBaseGameLayer::calculateSteps` / `processCommands`**: calls `onLevelReset()`, `onCalculateSteps(...)`, and `onProcessCommands()`.
5. **`onFrameStart`**: guarantees `currentFrameTime = getCurrentTimestamp()` is updated on Android and calls `cbf_adapter::onFrameStart(skipped)`.
6. **Configuration (`#ifdef BMI_EMBEDDED_CBF`)**: replaces standalone `$on_mod(Loaded)` with a single `bmi::physics::cbf_adapter::applyUpstreamSettings(...)` entry point.
