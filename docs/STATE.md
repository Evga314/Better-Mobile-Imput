# Текущее состояние проекта

- **Активный этап:** Этап 5 — Встроенные тесты и диагностический отчёт (`src/bench/*`)
- **Версия мода:** `v0.3.0-alpha.6`
- **Среда сборки:** Termux (Android arm64), Geode SDK `6.2.0`, GD `2.2091`, Android NDK `r29`, CMake + Ninja
- **Старый прототип:** сохранён в `~/better-mobile-input-legacy`

## Статус этапов
- [x] **Этап 0:** Каркас репозитория, `docs/`, `scripts/dev.sh`, проверенная сборка и загрузка под Geode `v6.2.0`
- [x] **Этап 1:** Ядро (`src/core/*`: `limits.hpp`, `clock.*`, двухслойный `status.*`, `config.*`, настройки в `mod.json`)
- [x] **Этап 2:** Точность ввода и база CBF (`platform/android/touch_bridge`, `third_party/cbf_upstream`, `sim_clock`, `trace_collector`)
- [x] **Этап 3:** Расширения CBF (`spawn_sync`, `custom_tps`)
- [x] **Этап 4:** Конвейер кадров (`egl_hooks`, `adpf_session`, `display_monitor`, `vsync_anchor`, `frame_pacer`)
- [ ] **Этап 5:** Встроенные тесты и отчёт (`sensor_probe`, `wave_runner`, `report_builder`)
- [ ] **Этап 6:** Нативный GD UI/UX (`i18n`, `widgets`, `help_popup`, `bmi_popup`, `entry_hooks`) и финальный аудит

## Последние факты и проверки
- Этап 4 подтверждён на устройстве: `post2present` снижен с `11.04 ms` до `4.42 ms` (`acquire2present = 3.87 ms`, `Display lag = ~8.00 ms`), `LATCH_MISS=0`, `FRAME_OVERRUN=0`, `SLOW_DRAW=0`, `QUEUE_DRAIN=0`, `wait=1.87ms (tgt=1.85)`, `phaseErr=-0.05ms`; `DisplayMonitor` и `VsyncAnchor` бесшовно отслеживают динамическое переключение герцовки `60 <-> 120 <-> 165 <-> 185 Hz` без ложных watchdog и залипания статусов.
- Подготовлен `stage5_bench.patch`: реализованы `SensorProbe` (порог дельты `0.08 ms`, буфер 16K, рекомендация `0.2–18.0 ms`), `WaveRunner` (нормализованные координаты, защита `TouchTimestamps` через `setSyntheticInputActive`, проверка `executedEvents >= 4`, чистый `~WaveRunner()` join) и `ReportBuilder` (двухслойные статусы, источник Hz, без упоминаний root).
