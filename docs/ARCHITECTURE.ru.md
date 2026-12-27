# Архитектура Better Mobile Input

[English](ARCHITECTURE.md) | **Русский**

Этот документ объясняет устройство **Better Mobile Input (BMI)** для разработчиков и контрибьюторов: слои модулей, модель потоков Android, работу Java-моста в памяти (`DEX`) и ключевые алгоритмы точности ввода и темпа кадров.

---

## 1. Слои проекта

Мод организован по строго однонаправленной иерархии зависимостей (нижние слои не зависят от верхних):

```text
  src/ui/                Нативные окна GD (BmiPopup, SensorProbePopup, HelpPopup, локализация EN/RU)
       │
  src/bench/             SensorProbe, Virtual Kernel WaveRunner, TraceCollector, ReportBuilder
       │
  src/physics/  src/sync/
  ├─ cbf_adapter         ├─ frame_pacer (Post-Swap ограничитель + интеграция якоря)
  ├─ sim_clock           ├─ vsync_anchor (EGL_ANDROID_get_frame_timestamps)
  ├─ spawn_sync          └─ display_monitor (опрос реальной частоты экрана Гц)
  └─ custom_tps
       │
  third_party/cbf_upstream/   Изолированный Click Between Frames v1.5.2 (syzzi, MIT)
       │
  src/platform/android/  TouchBridge (JNI + in-memory DEX), EGL hooks (arm64), ADPF PowerHAL
       │
  src/core/              Limits (единые константы), Clock (CLOCK_MONOTONIC), StatusRegistry, Config
```

---

## 2. Потоки и путь касания

В Geometry Dash на Android параллельно работают три ключевых потока:

1. **Android UI Thread (`View` / `MotionEvent`):** получает сырые касания от `InputDispatcher` ядра и пересылает их в `Cocos2dxGLSurfaceView`.
2. **GLThread (`CCDirector::drawScene`, физика и OpenGL ES):** запускает тики `GJBaseGameLayer`, встроенный CBF и вызывает `eglSwapBuffers`.
3. **SurfaceFlinger (композитор Android):** защелкивает (latch) готовый буфер GPU перед аппаратным VSync и выводит кадр на матрицу дисплея.

`Config` хранит настройки в `std::atomic`, чтобы `GLThread` и `UI Thread` читали их без мьютексов. Любые операции с Android `View` (подключение слушателя, `requestUnbufferedDispatch`, запуск Share Sheet) `TouchBridge` всегда выполняет строго на `UI Thread`.

---

## 3. Зачем нужен in-memory DEX (`BmiTouchBridge.java`)

Geode-мод на Android — это нативная `.so`-библиотека без собственного APK, поэтому она не может напрямую положить `.class`-файлы в пакет Geometry Dash.

- Скрипт [`scripts/build_dex.sh`](../scripts/build_dex.sh) компилирует [`java/evga314/bmi/BmiTouchBridge.java`](../java/evga314/bmi/BmiTouchBridge.java) через `javac` + `d8` в байткод `.dex` и генерирует заголовок `src/platform/android/touch_bridge_dex.hpp` (массив байтов `kBmiTouchBridgeDex[]`, хранится в репозитории, чтобы сборка на ПК и в Termux не требовала `javac`/`d8`; любой желающий может проверить `BmiTouchBridge.java` и пересобрать его через `./scripts/build_dex.sh`).
- Во время запуска `src/platform/android/touch_bridge.cpp` передаёт эти байты напрямую в `dalvik.system.InMemoryDexClassLoader` (Android 8+, API 26+) без записи временных файлов на диск.
- Загруженный в память класс `BmiTouchBridge` решает 4 задачи:
  1. вызывает `View.requestUnbufferedDispatch(SOURCE_ANY)` (Android 11+);
  2. фильтрует избыточные `ACTION_MOVE` в активных классических уровнях, сохраняя цепочку сторонних `OnTouchListener`;
  3. собирает до `16 384` сэмплов `MotionEvent` (`getEventTimeNanos()` на API 34+, `getEventTime()` на API 26–33) для 5-секундного `SensorProbe`;
  4. открывает системное окно Android «Поделиться» (`Intent.ACTION_SEND`) для экспорта диагностических отчётов.

---

## 4. Точность физики: `AndroidSimClock`, `SpawnSync` и `CustomTps`

- **Изоляция upstream CBF:** код в [`third_party/cbf_upstream/`](../third_party/cbf_upstream) воспроизводит `syzzi/Click-Between-Frames v1.5.2` с минимальным набором точек вызова в `cbf_adapter` (подробнее — [`third_party/cbf_upstream/INTEGRATION_POINTS.ru.md`](../third_party/cbf_upstream/INTEGRATION_POINTS.ru.md)).
- **`AndroidSimClock` (`src/physics/sim_clock.cpp`):** на Android нестабильные интервалы между кадрами вызывают дрифт при обычной дельта-интерполяции. `AndroidSimClock` привязывает виртуальное время симуляции к монотонным часам `CLOCK_MONOTONIC` и внутреннему остатку движка `m_extraDelta`:
  $$\text{targetEnd} = t_{\text{frame}} - \text{extraWall} - \frac{1}{2}\text{stepWall} - \text{inputWindow}$$
  Буфер `inputWindow` поглощает задержку доставки `Kernel → UI → GLThread`, не давая поздним касаниям обрезаться о границу тика (`clamped = 0%`).
- **`MidStepSpawnSync` (`src/physics/spawn_sync.cpp`):** перехватывает `GJEffectManager::updateSpawnTriggers(float)` и откладывает отложенные Spawn-триггеры, поставленные в очередь внутри субтикового клика CBF, на границу следующего тика, сохраняя ванильный порядок выполнения `Move/Rotate` и `Spawn`.
- **`CustomTpsTracker` (`src/physics/custom_tps.cpp`):** при включённой опции автоматически определяет нестандартный TPS от сторонних модов по реальному соотношению числа тиков к `modifiedDelta` (с захватом за 3 совпадающих кадра) и чисто сбрасывается к `240 TPS` при паузе или отключении.

---

## 5. Конвейер кадров: `egl_hooks`, `VSyncAnchor` и `FramePacer`

- **Post-Swap перехват (`src/platform/android/egl_hooks.cpp`):** стандартный ограничитель FPS спит *перед* рендером кадра, задерживая уже пришедшие касания. BMI перехватывает указатель функции `eglSwapBuffers` в таблице диспетчера `libEGL.so` (arm64-v8a) и выполняет сон **сразу после** `eglSwapBuffers` с помощью `CLOCK_MONOTONIC`, `prctl(PR_SET_TIMERSLACK, 1)` и короткого спин-хвоста. При недоступности слота срабатывает резервный режим перед `drawScene`.
- **Аппаратная привязка к VSync (`src/sync/vsync_anchor.cpp`):** использует `EGL_ANDROID_get_frame_timestamps` (`EGL_COMPOSITION_LATCH_TIME_ANDROID`, `EGL_RENDERING_COMPLETE_TIME_ANDROID`), чтобы рассчитывать точное время пробуждения кадра:
  $$t_{\text{wake}} = t_{\text{nextLatch}} - (\text{emaWork} + \text{safetyMargin})$$
  Это удерживает очередь буферов SurfaceFlinger на минимуме (~1 кадр вместо 2–3), сокращая `post2present` с ~36 мс до ~12 мс без root.

---

## 6. Двухслойный статус и диагностика

Каждая из 9 подсистем регистрирует в `StatusRegistry` два независимых состояния:
1. **Capability (Поддержка устройством / ОС)** — фиксируется один раз при инициализации;
2. **Runtime State (Текущий режим работы)** — обновляется в реальном времени (`ACTIVE`, `PAUSED`, `DISABLED`, `FALLBACK`, `FAILED`).

Это позволяет интерфейсу и `ReportBuilder` точно отличать неподдерживаемую функцию ОС от временно поставленной на паузу (например, когда пользователь выставил фиксированный `Target FPS`, отличающийся от частоты экрана, и `VSyncAnchor` штатно встал на паузу).
