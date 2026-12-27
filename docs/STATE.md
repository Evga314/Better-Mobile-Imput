# Текущее состояние проекта

- **Активный этап:** Этап 3 — Расширения CBF (`SpawnSync`, `CustomTps`)
- **Версия мода:** `v0.3.0-alpha.4`
- **Среда сборки:** Termux (Android arm64), Geode SDK `6.2.0`, GD `2.2091`, Android NDK `r29`, CMake + Ninja
- **Старый прототип:** сохранён в `~/better-mobile-input-legacy`

## Статус этапов
- [x] **Этап 0:** Каркас репозитория, `docs/`, `scripts/dev.sh`, проверенная сборка и загрузка под Geode `v6.2.0`
- [x] **Этап 1:** Ядро (`src/core/*`: `limits.hpp`, `clock.*`, двухслойный `status.*`, `config.*`, настройки в `mod.json`)
- [x] **Этап 2:** Точность ввода и база CBF (`platform/android/touch_bridge`, `third_party/cbf_upstream`, `sim_clock`, `trace_collector`)
- [ ] **Этап 3:** Расширения CBF (`spawn_sync`, `custom_tps`)
- [ ] **Этап 4:** Конвейер кадров (`egl_hooks`, `adpf_session`, `display_monitor`, `vsync_anchor`, `frame_pacer`)
- [ ] **Этап 5:** Встроенные тесты и отчёт (`sensor_probe`, `wave_runner`, `report_builder`)
- [ ] **Этап 6:** Нативный GD UI/UX (`i18n`, `widgets`, `help_popup`, `bmi_popup`, `entry_hooks`) и финальный аудит

## Последние факты и проверки
- Этап 2 подтверждён эталонным тестом на 240 TPS (`37.3/37.3 ms`, 108 циклов / 216 кликов): `clamped=0`, `resyncs=0`, `phaseErr max=0.014 ms`, `net_dY/cycle=-0.0257`, `TouchBridge` / `UnbufferedTouch` / `TouchTimestamps` = `SUPPORTED + ACTIVE`.
- Подготовлен `stage3_cbf_ext.patch`: реализованы `CustomTpsTracker` (автодетект TPS с автосбросом при паузе/отключении CBF) и `MidStepSpawnSync` (`GJEffectManager::updateSpawnTriggers` с двухслойным статусом и безопасной очисткой очереди) без единой правки в `third_party/cbf_upstream/`.
