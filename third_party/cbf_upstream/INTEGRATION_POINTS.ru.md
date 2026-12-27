# Точки интеграции с `cbf_upstream` (v1.5.2)

[English](INTEGRATION_POINTS.md) | **Русский**

Файлы в этой директории повторяют оригинальный **Click Between Frames `v1.5.2`** (`5c393e4`, автор **syzzi**, лицензия MIT) с минимальным набором точечных вызовов адаптера `src/physics/cbf_adapter.hpp` (активируются при `BMI_EMBEDDED_CBF=1` / `GEODE_IS_ANDROID`):

1. **`buildStepQueue`**: делегирование построения очереди шагов в `cbf_adapter::tryBuildAndroidStepQueue(...)` (Android `SimClock`).
2. **`popStepQueue`**: обёртка вокруг `playLayer->handleButton(...)` — `cbf_adapter::beforeHandleButton(...)` / `afterHandleButton(...)` (трассировка `onExec` + `MidStepSpawnSync`).
3. **`calculateStepCount`**: вызов `cbf_adapter::calculateVanillaStepCount(...)` (поддержка `CustomTps`; по умолчанию — точная ванильная формула 240 TPS).
4. **`PlayLayer::resetLevel` и `GJBaseGameLayer::calculateSteps` / `processCommands`**: вызовы `onLevelReset()`, `onCalculateSteps(...)`, `onProcessCommands()`.
5. **`onFrameStart`**: гарантированное обновление `currentFrameTime = getCurrentTimestamp()` на Android и вызов `cbf_adapter::onFrameStart(skipped)`.
6. **Конфигурация (`#ifdef BMI_EMBEDDED_CBF`)**: вместо собственного `$on_mod(Loaded)` предоставляется единая функция `bmi::physics::cbf_adapter::applyUpstreamSettings(...)`.
