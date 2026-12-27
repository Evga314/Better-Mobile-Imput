# Текущее состояние проекта

- **Активный этап:** Этап 1 — Ядро (`src/core/*`)
- **Версия мода:** `v0.3.0-alpha.2`
- **Среда сборки:** Termux (Android arm64), Geode SDK `6.2.0`, GD `2.2091`, Android NDK `r29`, CMake + Ninja
- **Старый прототип:** сохранён в `~/better-mobile-input-legacy`

## Статус этапов
- [x] **Этап 0:** Каркас репозитория, `docs/`, `scripts/dev.sh`, проверенная сборка и загрузка под Geode `v6.2.0`
- [ ] **Этап 1:** Ядро (`src/core/*`: `limits.hpp`, `clock.*`, двухслойный `status.*`, `config.*`, настройки в `mod.json`)
- [ ] **Этап 2:** Точность ввода и база CBF (`platform/android/touch_bridge`, `third_party/cbf_upstream`, `sim_clock`, `trace_collector`)
- [ ] **Этап 3:** Расширения CBF (`spawn_sync`, `custom_tps`)
- [ ] **Этап 4:** Конвейер кадров (`egl_hooks`, `adpf_session`, `display_monitor`, `vsync_anchor`, `frame_pacer`)
- [ ] **Этап 5:** Встроенные тесты и отчёт (`sensor_probe`, `wave_runner`, `report_builder`)
- [ ] **Этап 6:** Нативный GD UI/UX (`i18n`, `widgets`, `help_popup`, `bmi_popup`, `entry_hooks`) и финальный аудит

## Последние факты и проверки
- Этап 0 собран под Geode `v6.2.0` (GD `2.2091`, `arm64-v8a`), успешно загружен в игре и зафиксирован коммитом в `main`.
- Подготовлен `stage1_core.patch`: реализован Слой 0 (`limits.hpp`, `clock.*`, двухслойный `StatusRegistry`, потокобезопасный `Config` с подпиской по группам без обратных зависимостей) и полная схема настроек в `mod.json`.
