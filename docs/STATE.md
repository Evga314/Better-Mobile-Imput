# Текущее состояние проекта

- **Активный этап:** Этап 2 — Точность ввода и база CBF (Приоритет №1)
- **Версия мода:** `v0.3.0-alpha.3`
- **Среда сборки:** Termux (Android arm64), Geode SDK `6.2.0`, GD `2.2091`, Android NDK `r29`, CMake + Ninja
- **Старый прототип:** сохранён в `~/better-mobile-input-legacy`

## Статус этапов
- [x] **Этап 0:** Каркас репозитория, `docs/`, `scripts/dev.sh`, проверенная сборка и загрузка под Geode `v6.2.0`
- [x] **Этап 1:** Ядро (`src/core/*`: `limits.hpp`, `clock.*`, двухслойный `status.*`, `config.*`, настройки в `mod.json`)
- [ ] **Этап 2:** Точность ввода и база CBF (`platform/android/touch_bridge`, `third_party/cbf_upstream`, `sim_clock`, `trace_collector`)
- [ ] **Этап 3:** Расширения CBF (`spawn_sync`, `custom_tps`)
- [ ] **Этап 4:** Конвейер кадров (`egl_hooks`, `adpf_session`, `display_monitor`, `vsync_anchor`, `frame_pacer`)
- [ ] **Этап 5:** Встроенные тесты и отчёт (`sensor_probe`, `wave_runner`, `report_builder`)
- [ ] **Этап 6:** Нативный GD UI/UX (`i18n`, `widgets`, `help_popup`, `bmi_popup`, `entry_hooks`) и финальный аудит

## Последние факты и проверки
- Этап 1 собран, проверен (включая зажатие `target-fps: 9 -> 30`) и зафиксирован коммитом в `main`.
- Подготовлен `stage2_input_cbf.patch`: Java-мост `BmiTouchBridge` (буфер `16384`, нормализованные координаты, безопасное проксирование стороннего `OnTouchListener`, выполнение View-мутаций на UI-потоке), `jni_env` + потокобезопасный `touch_bridge` (`surfaceViewMutex` + `NewLocalRef`), изолированный `third_party/cbf_upstream` (`v1.5.2`), `cbf_adapter`, `AndroidSimClock` (диапазон `0.0–20.0 мс` из `limits.hpp`) и `TraceCollector` (`trace.arm`).
