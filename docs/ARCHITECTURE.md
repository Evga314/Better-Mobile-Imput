# Архитектура Better Mobile Input (v0.3+)

## 1. Назначение и границы
Better Mobile Input (`evga314.better_mobile_input`) — модульный Geode-мод (`v6.2.0`) для Geometry Dash `2.2091` (Android `arm64-v8a`), полностью работающий без root-прав.

Приоритеты проектирования (в строгом порядке):
1. Эталонная точность и стабильность субтикового ввода (с включённым CBF).
2. Стабильность и минимизация визуальной задержки вывода кадров.
3. Минимизация задержки регистрации касаний без ущерба для стабильности.

## 2. Карта слоёв (строгий DAG)
Зависимости направлены строго сверху вниз: `ui -> bench -> {physics, sync} -> platform -> core`.

- `src/core/` (**Слой 0**): константы и диапазоны (`limits.hpp`), монотонные часы и точный сон (`clock.hpp`), двухслойный реестр статусов (`status.*`), атомарный конфиг (`config.*`). Не зависит от UI, EGL, JNI и GD-физики.
- `src/platform/android/` (**Слой 1**): RAII JNI (`jni_env.*`), Java-мост и доставка касаний (`touch_bridge.*`), EGL и arm64 post-swap хук (`egl_hooks.*`), PowerHAL ADPF (`adpf_session.*`).
- `src/sync/` (**Слой 2**): гибридный мониторинг частоты экрана (`display_monitor.*`), аппаратная привязка VSync (`vsync_anchor.*`), оркестратор темпа кадров (`frame_pacer.*`). Не модифицирует игровую физику.
- `src/physics/` (**Слой 3**): тонкий адаптер `cbf_adapter.*` к изолированному `third_party/cbf_upstream/` (Click Between Frames `v1.5.2`) и отдельные Android-модули (`sim_clock.*`, `custom_tps.*`, `spawn_sync.*`). При `cbf-enabled = false` обеспечивается 100% ванильная физика без водяного знака CBF.
- `src/bench/` (**Слой 4**): сборщик трасс (`trace_collector.*`), 5-секундный тест сенсора (`sensor_probe.*`), нерутовый синтетический тест волны (`wave_runner.*`), экспорт диагностического отчёта (`report_builder.*`).
- `src/ui/` (**Слой 5**): локализация EN/RU (`i18n.*`, в русском тексте используется вежливое обращение на «вы»), чистые 9-slice виджеты и UTF-8 перенос (`widgets.*`), справка (`help_popup.*`), главное 4-вкладочное окно (`bmi_popup.*`), точка входа (`entry_hooks.*`).

## 3. Модель потоков
- **`GLThread` (Cocos2d / Geode):** единственный поток для EGL, Cocos2d, `PlayLayer`, `FramePacer`, `DisplayMonitor`, `VsyncAnchor`, `AndroidSimClock`, `AdpfSession` и всех узлов UI.
- **Android `UI / Main Thread`:** обработка `MotionEvent` в `BmiTouchBridge.onTouch()` (без аллокаций и без блокировок при неактивном зонде), мутации `View` (`requestUnbufferedDispatch`, `setOnTouchListener`, `dispatchTouchEvent`).
- **Фоновый поток `WaveRunner`:** живёт только во время синтетического теста волны. Доступ к `surfaceViewRef` защищён мьютексом с созданием `NewLocalRef` на время JNI-вызова; поток гарантированно завершается через `join()` при паузе, смерти или отмене.

## 4. Двухслойная модель статусов (`Capability` vs `RuntimeState`)
Для каждой подсистемы разделены два независимых состояния:
- **`Capability` (поддержка устройством/ОС/драйвером):** `Unknown`, `Supported`, `Limited`, `Unsupported`.
- **`RuntimeState` (текущее состояние при активных настройках):** `Active`, `Off`, `Paused`, `Recovering`.

Смена настроек (например, `Target FPS != Hz`), переключение частоты LTPO или краткий фриз меняют только `RuntimeState` и никогда не понижают подтверждённую `Capability` до `Unsupported`.

## 5. Ключевые архитектурные решения
- **Гибридный `DisplayMonitor`:** опрос `EGL_COMPOSITE_INTERVAL_ANDROID` по таймеру `CLOCK_MONOTONIC` (раз в `250 мс`, независимо от FPS и паузы якоря) с фильтром `24–500 Гц`, допуском шума `1.5%` и дебаунсом `2–3` опроса; разовый JNI-фолбэк `Display.getRefreshRate()` при старте и `surfaceChanged`.
- **Совместимость `OnTouchListener`:** при подключении `BmiTouchBridge` выполняется безопасная попытка прочитать существующий `OnTouchListener` для проксирования событий и вывода имени стороннего класса в диагностический статус (при ограничении рефлексии ОС — без сбоев).
- **Точка расширения для Android 6–7 (`API 23–25`):** загрузка DEX-моста изолирована в единой функции `loadBridgeDex()`; на `API 26+` используется `InMemoryDexClassLoader`, на `API < 26` — честный `Capability::Unsupported` с документированной точкой расширения под файловый `DexClassLoader` для будущих контрибьюторов.
