# Better Mobile Input (BMI)

[English](README.md) | **Русский**

Мод Geode для **Geometry Dash на Android**, который снижает задержку сенсорного ввода и вывода картинки, стабилизирует темп кадров, включает адаптированный под Android движок **Click Between Frames** и набор встроенных тестов точности.

**Только Android. Root не требуется.**

> **Статус — публичная бета (`v0.3.0-beta.1`):** основной функционал готов и проверен на реальном железе, но продолжается тестирование на разных устройствах, доработка интерфейса и создание логотипа. Будем рады вашим отзывам и баг-репортам — создавайте GitHub Issue и прикладывайте диагностический `.txt`-отчёт из вкладки **Тесты**!

> **Совместимость:** несовместим с отдельными модами **Click Between Frames** (`syzzi.click_between_frames`) и **CBF Lite** (`zmx.cbf-lite`), так как доработанный под Android движок CBF уже встроен внутрь. Вы можете в любой момент отключить CBF в меню BMI и получить 100% ванильную физику без метки CBF.

---

## Основные возможности

- **Сенсорный ввод (без изменения физики):** Небуферизованный ввод (`Unbuffered Touch Dispatch`, Android 11+) и автоматический фильтр лишних `ACTION_MOVE` в классических уровнях (Android 8+) снижают задержку регистрации и разгружают очередь ввода.
- **Дисплей и темп кадров:** `eglSwapInterval(0)`, post-swap ограничитель FPS на arm64 (касания не тормозят во сне кадра), аппаратная привязка к VSync (`EGL_ANDROID_get_frame_timestamps`, Android 8+), автоопределение частоты экрана и опциональные подсказки ADPF (Android 13+).
- **Встроенный CBF с Android-патчами (на базе CBF `v1.5.2` от syzzi):** поверх стандартных возможностей CBF добавлены `AndroidSimClock` с наносекундными метками ядра (Android 14+), калибруемое Окно ввода, синхронизация `Mid-Step Spawn` и опциональная поддержка `Custom TPS`.
- **Встроенные тесты и интерфейс:** нативное меню в стиле GD (доступно в паузе, на экране уровня и на экране своего уровня) на **EN / RU** с кнопками справки, интерактивный 5-секундный тест сенсора, синтетический тест волны (ID уровня `154686609`, ID листа `2822551`) и экспорт отчёта в один тап (буфер обмена / выбор файла Android / «Поделиться»).

---

## Результаты замеров

Замеры выполнены на **ASUS ROG Phone 9** (Android 16, 185 Гц / 185 FPS, стоковый SurfaceFlinger, без root-твиков) на уровне `154686609` (мини-волна, скорость `4x`, `Free Mode`, 240 TPS) с прямой инъекцией касаний через ядро ОС `uinput/evdev` (`37.3 / 37.3 мс`, 108 циклов / 216 событий) и независимым read-only зондом ([`tools/gd_touch_probe`](tools/gd_touch_probe)):

| Метрика | Vanilla CBS (GD 2.2091) | Stock CBF (syzzi) | BMI + Patched CBF |
| :--- | :---: | :---: | :---: |
| Ошибка тайминга клика (`avg / p95 / max`) | `1.11 / 3.96 / 6.46 мс` | `0.51 / 1.85 / 5.50 мс` | **`0.02 / 0.10 / 0.25 мс`** |
| Дрифт пиков волны (108 циклов) | `-96.00 u` (`-3.20` кл.) | `-15.08 u` (`-0.50` кл.) | **`-0.73 u`** (`-0.02` кл.) |
| Общий размах пиков (`span`) | `110.40 u` | `18.72 u` | **`0.92 u`** |
| Касание → обработка кадром (`p50 / p95`) | `3.97 / 6.39 мс` | `4.01 / 6.53 мс` | `6.57 / 9.89 мс` |
| Рендер → дисплей (`SF post2present`) | `35.83 мс` | `35.67 мс` | **`12.28 мс`** |
| **Итого Касание → Дисплей (`p50 / p95`)** | `~39.80 / ~42.39 мс` | `~39.68 / ~42.53 мс` | **`~18.85 / ~22.89 мс`** |

Подробная методика, полная таблица и скриншоты волны доступны в [`docs/BENCHMARKS.ru.md`](docs/BENCHMARKS.ru.md) ([English](docs/BENCHMARKS.md)). Для разработчиков и контрибьюторов подготовлен обзор архитектуры в [`docs/ARCHITECTURE.ru.md`](docs/ARCHITECTURE.ru.md) ([English](docs/ARCHITECTURE.md)).

---

## Структура репозитория

```text
├── src/                    # Исходники C++23 (core, platform, physics, sync, bench, ui)
├── java/                   # Java-мост касаний в памяти (BmiTouchBridge.java)
├── third_party/            # Изолированная база Click Between Frames (syzzi, MIT)
├── resources/              # Шрифты SIL OFL для русской локализации интерфейса
├── scripts/build_dex.sh    # Компилирует BmiTouchBridge.java в заголовок DEX
├── tools/                  # Набор для воспроизводимых замеров (gd_touch_probe, gd_touch_bench.sh, wave_test.c)
├── docs/ARCHITECTURE.md    # Архитектура, потоки, DEX-мост и SimClock (EN / RU)
├── docs/BENCHMARKS.md      # Методика замеров, таблица и скриншоты (EN / RU)
├── about.md                # Описание мода для Geode Index
└── mod.json                # Манифест Geode (v0.3.0-beta.1, Geode 6.2.0, GD 2.2091)
```

---

## Сборка из исходников

Файл `src/platform/android/touch_bridge_dex.hpp` (скомпилированный из `java/evga314/bmi/BmiTouchBridge.java`) уже включён в репозиторий, поэтому вы можете собрать C++-мод сразу, без установки JDK и Android Build-Tools (`d8`).

### Необходимые инструменты (для всех систем)
- **Geode SDK `6.2.0`** (переменная окружения `GEODE_SDK`) и **Geode CLI** (`geode`)
- **Android NDK r29** (или совместимый, переменная окружения `ANDROID_NDK_ROOT`)
- **CMake 3.21+** и **Ninja**

### Windows / Linux / macOS (ПК)

Самый простой способ — через Geode CLI:

```bash
geode build -p android64
```

Либо вручную через CMake + Ninja (в Windows CMD используйте `%ANDROID_NDK_ROOT%`, в PowerShell — `$env:ANDROID_NDK_ROOT`):

```bash
cmake -B build -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-23 \
    -DANDROID_STL=c++_shared \
    -DGEODE_TARGET_PLATFORM=Android64 \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo

cmake --build build
```

### Android arm64 (напрямую в Termux)

При нативной сборке прямо на Android-устройстве в Termux необходимо передать хостовый компилятор Termux в подпроект `Codegen` — иначе CMake попытается слинковать хостовый `Codegen` через NDK-компилятор (ошибка `cannot open Scrt1.o`):

```bash
cmake -B build -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-23 \
    -DANDROID_STL=c++_shared \
    -DGEODE_TARGET_PLATFORM=Android64 \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DGEODE_CODEGEN_CMAKE_ARGS="-DCMAKE_C_COMPILER=$(command -v clang);-DCMAKE_CXX_COMPILER=$(command -v clang++)"

cmake --build build
```

Готовый файл мода появится по пути `build/evga314.better_mobile_input.geode`.

### Пересборка DEX для Java-моста (опционально)

Требуется только если вы изменяете `java/evga314/bmi/BmiTouchBridge.java` (или хотите самостоятельно пересобрать и проверить `src/platform/android/touch_bridge_dex.hpp`). Понадобятся **JDK (`javac`)** и **Android SDK Build-Tools (`d8` + `android.jar`)**:

```bash
./scripts/build_dex.sh
```
*(На Windows скрипт запускается через Git Bash или WSL.)*
---

## Опциональное дополнение (Root / KernelSU)

Сам Better Mobile Input работает **полностью без root**. Если на вашем устройстве установлен **KernelSU**, вы можете дополнительно использовать мой модуль **SF Latency Tuner** для безопасного снижения фазовых таймингов SurfaceFlinger и ещё более быстрого визуального отклика — следите за профилем [github.com/Evga314](https://github.com/Evga314) *(open-source релиз модуля скоро появится в этом профиле)*.

---

## Благодарности и лицензия

- **Click Between Frames** от **syzzi** ([theyareonit/Click-Between-Frames](https://github.com/theyareonit/Click-Between-Frames), лицензия MIT).
- Шрифты **Rubik** и **Nunito** (SIL Open Font License).
- Распространяется под лицензией [MIT License](LICENSE).
