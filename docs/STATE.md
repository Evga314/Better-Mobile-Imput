# Текущее состояние проекта

- **Активный этап:** Этап 4 — Конвейер кадров и визуальный отклик (Приоритет №2)
- **Версия мода:** `v0.3.0-alpha.5`
- **Среда сборки:** Termux (Android arm64), Geode SDK `6.2.0`, GD `2.2091`, Android NDK `r29`, CMake + Ninja
- **Старый прототип:** сохранён в `~/better-mobile-input-legacy`

## Статус этапов
- [x] **Этап 0:** Каркас репозитория, `docs/`, `scripts/dev.sh`, проверенная сборка и загрузка под Geode `v6.2.0`
- [x] **Этап 1:** Ядро (`src/core/*`: `limits.hpp`, `clock.*`, двухслойный `status.*`, `config.*`, настройки в `mod.json`)
- [x] **Этап 2:** Точность ввода и база CBF (`platform/android/touch_bridge`, `third_party/cbf_upstream`, `sim_clock`, `trace_collector`)
- [x] **Этап 3:** Расширения CBF (`spawn_sync`, `custom_tps`)
- [ ] **Этап 4:** Конвейер кадров (`egl_hooks`, `adpf_session`, `display_monitor`, `vsync_anchor`, `frame_pacer`)
- [ ] **Этап 5:** Встроенные тесты и отчёт (`sensor_probe`, `wave_runner`, `report_builder`)
- [ ] **Этап 6:** Нативный GD UI/UX (`i18n`, `widgets`, `help_popup`, `bmi_popup`, `entry_hooks`) и финальный аудит

## Последние факты и проверки
- Этап 3 подтверждён замерами на 370 TPS (`FPS<->TPS: 185.4/370.0`, `clamped=0`, `resyncs=0`, `net_dY/cycle=+0.0352`) и 240 TPS (`clamped=0`, `resyncs=0`, `net_dY/cycle=-0.0046`), 2-player mode и `Mid-Step Spawn Sync Hook` (`SUPPORTED + ACTIVE`) проверены.
- Подготовлен `stage4_frame_pacer.patch`: реализованы `egl_hooks`, `adpf_session` (честный статус `Supported+Off` и восстановление при смене tid), гибридный `DisplayMonitor` (опрос EGL раз в 250 мс с фильтром 1.5% и дебаунсом + JNI fallback `Display.getRefreshRate()`), `VsyncAnchor` (устранены залипание статуса, заморозка опроса Hz и ложный watchdog) и `FramePacer` с потокобезопасным `SyncSnapshot`.
