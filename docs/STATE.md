# Текущее состояние проекта

- **Активный этап:** Этап 0 — Инфраструктура, документация и каркас `v6.2.0`
- **Версия мода:** `v0.3.0-alpha.1`
- **Среда сборки:** Termux (Android arm64), Geode SDK `6.2.0`, GD `2.2091`, Android NDK `r29`, CMake + Ninja
- **Старый прототип:** сохранён в `~/better-mobile-input-legacy`

## Статус этапов
- [ ] **Этап 0:** Каркас репозитория, `docs/`, `scripts/dev.sh`, проверенная сборка и загрузка под Geode `v6.2.0`
- [ ] **Этап 1:** Ядро (`src/core/*`)
- [ ] **Этап 2:** Точность ввода и база CBF (`platform/android/touch_bridge`, `third_party/cbf_upstream`, `sim_clock`, `trace_collector`)
- [ ] **Этап 3:** Расширения CBF (`spawn_sync`, `custom_tps`)
- [ ] **Этап 4:** Конвейер кадров (`egl_hooks`, `adpf_session`, `display_monitor`, `vsync_anchor`, `frame_pacer`)
- [ ] **Этап 5:** Встроенные тесты и отчёт (`sensor_probe`, `wave_runner`, `report_builder`)
- [ ] **Этап 6:** Нативный GD UI/UX (`i18n`, `widgets`, `help_popup`, `bmi_popup`, `entry_hooks`) и финальный аудит

## Последние факты и проверки
- `~/better-mobile-input` переименован в `~/better-mobile-input-legacy`, создан чистый Git-репозиторий (`main`).
- Geode SDK обновлён до `6.2.0` с установленными бинарниками `android64`.
- Подготовлен `stage0_init.patch` для развёртывания базового каркаса.
