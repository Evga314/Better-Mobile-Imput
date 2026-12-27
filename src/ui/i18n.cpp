#include "i18n.hpp"
#include <Geode/Geode.hpp>
#include <array>

using namespace geode::prelude;

namespace bmi::ui {

namespace {

bool g_langLoaded = false;
Lang g_lang       = Lang::EN;

void ensureLangLoaded() {
    if (g_langLoaded) return;
    g_langLoaded = true;
    auto saved = Mod::get()->getSavedValue<std::string>("ui-lang", "en");
    g_lang = (saved == "ru") ? Lang::RU : Lang::EN;
}

struct Entry {
    const char* en;
    const char* ru;
};

// Note: RU bitmap fonts cover ASCII (32-126) and Cyrillic (А-Я, а-я, Ё, ё).
// Keep all RU strings strictly within this charset and always use polite formal "вы".
constexpr std::array<Entry, static_cast<size_t>(StrKey::Count)> kStrings = {{
    {"Better Mobile Input", "Better Mobile Input"},
    {"Input", "Ввод"},
    {"Frames", "Кадры"},
    {"CBF", "CBF"},
    {"Tests", "Тесты"},

    {"Touch Input (No Physics Changes)", "Сенсорный ввод (без изменения физики)"},
    {"Display & Frame Pacing", "Дисплей и темп кадров"},
    {"Physics (Embedded CBF)", "Физика (встроенный CBF)"},
    {"Touch Sensor Probe (5s)", "Тест сенсора касаний (5 с)"},
    {"Synthetic Wave Engine Test", "Синтетический тест волны"},
    {"Diagnostics & Export", "Диагностика и экспорт"},

    {"Unbuffered Touch Input", "Небуферизованный ввод (Unbuffered)"},
    {"Filter ACTION_MOVE (Classic)", "Фильтр ACTION_MOVE (классика)"},
    {"Disable VSync (SwapInterval 0)", "Отключить VSync (SwapInterval 0)"},
    {"Post-Swap FPS Limiter", "Post-Swap ограничитель FPS"},
    {"Target FPS (0 = Auto Hz)", "Целевой FPS (0 = авто Гц)"},
    {"Hardware VSync Anchor", "Аппаратная привязка к VSync"},
    {"VSync Safety Margin (ms)", "Запас до VSync (мс)"},
    {"Notify on Sync Drift", "Уведомлять о дрейфе синхр."},
    {"Android ADPF Hint (API 33+)", "Android ADPF Hint (API 33+)"},
    {"Enable Click Between Frames", "Включить Click Between Frames"},
    {"Click on Steps (240 TPS)", "Click on Steps (240 TPS)"},
    {"Safe Mode", "Безопасный режим (Safe Mode)"},
    {"Android Precision Fix", "Android Precision Fix (SimClock)"},
    {"Android Input Window (ms)", "Окно ввода Android (мс)"},
    {"Custom TPS Support (Exp.)", "Поддержка кастомного TPS (эксп.)"},
    {"Sync Mid-Step Spawns (Exp.)", "Синхр. Mid-Step Spawn (эксп.)"},
    {"Debug Telemetry Logging", "Подробные логи телеметрии"},

    {"0 or 30 - 2400", "0 или 30 - 2400"},
    {"0.10 - 12.00 ms", "0.10 - 12.00 мс"},
    {"0.0 - 20.0 ms", "0.0 - 20.0 мс"},
    {"0 = auto-match active display refresh rate", "0 = автоматически под частоту экрана"},
    {"Auto-disables in Platformer, Pause, Menus, Editor and Popups.", "Автоматически отключается в платформере, паузе, меню, редакторе и окнах."},
    {"When CBF is OFF, BMI preserves 100% vanilla physics and removes the CBF watermark.", "При выключенном CBF мод сохраняет 100% ванильную физику без метки CBF."},
    {"Warning: changing TPS is banned on leaderboards. Keep OFF for vanilla 240 TPS.", "Внимание: изменение TPS запрещено в рейтингах. Оставьте выключенным для 240 TPS."},

    {"Open Sensor Test (5s)", "Открыть тест (5 с)"},
    {"Retry", "Повторить"},
    {"Cancel", "Отмена"},
    {"Apply Window", "Применить окно"},
    {"Arm Wave Test", "Запустить тест"},
    {"Cancel Test", "Отменить тест"},
    {"Copy Report", "Копировать отчет"},
    {"Save .txt", "Сохранить .txt"},
    {"Share", "Поделиться"},
    {"System Status", "Статус систем"},
    {"OK", "ОК"},

    {"37.3 / 37.3 ms", "37.3 / 37.3 мс"},
    {"12.5 / 12.5 (240)", "12.5 / 12.5 (240)"},
    {"7.3 / 7.3 ms", "7.3 / 7.3 мс"},
    {"Custom", "Свой"},
    {"Delivery: Ideal (0 ms)", "Доставка: Идеал (0 мс)"},
    {"Delivery: Sensor Profile", "Доставка: Профиль сенсора"},
    {"Hold (ms)", "Удерж. (мс)"},
    {"Rel. (ms)", "Пауза (мс)"},
    {"Cycles", "Циклы"},
    {"1-500 (1 ns)", "1-500 (1 нс)"},
    {"1-500 (1 ms)", "1-500 (1 мс)"},
    {"5 - 2000", "5 - 2000"},
    {"BMI: Sync drift detected (%d frames)", "BMI: зафиксирован дрейф синхронизации (%d кадров)"},
    {"Share dialog opened", "Открыто окно Поделиться"},
    {"Failed to open Android Share dialog", "Не удалось открыть окно Поделиться"},
    {"Test Level & List (tap to copy ID):", "Тестовый уровень и лист (нажмите, чтобы скопировать ID):"},
    {"Level ID: 154686609", "ID уровня: 154686609"},
    {"List ID: 2822551", "ID листа: 2822551"},
    {"Level ID 154686609 copied to clipboard", "ID уровня 154686609 скопирован в буфер"},
    {"List ID 2822551 copied to clipboard", "ID листа 2822551 скопирован в буфер"},
    {"Touch inside the dark area below and slide your finger smoothly for 5 seconds.", "Коснитесь темной области ниже и плавно водите пальцем 5 секунд."},
    {"Touch & slide here to start (5s)", "Коснитесь и водите здесь (старт 5 с)"},
    {"Finger lifted - touch and keep sliding...", "Палец отпущен - коснитесь и продолжайте водить..."},
    {"Time left: %.1fs | Samples: %d (%s)", "Осталось: %.1f с | Сэмплов: %d (%s)"},

    {"Measures raw touchscreen polling rate (Hz), batching ratio, and Kernel -> UI touch delay in a dedicated 5s test window, then calculates a safe Input Window.", "Измеряет реальную частоту опроса сенсора (Гц), группировку пакетов и задержку доставки касаний в отдельном окне (5 с), после чего подбирает безопасное Окно ввода."},
    {"Move finger across screen... %.1fs | samples: %d", "Водите пальцем по экрану... %.1f с | сэмплов: %d"},
    {"Injects timed virtual clicks into a test level. Tap the blue 'i' above for mode details.", "Подает точные виртуальные клики в тестовый уровень. Нажмите синюю кнопку 'i' выше для подробностей о режимах."},
    {"ARMED: close this menu and unpause inside an open wave level.", "ГОТОВ: закройте это окно и снимите паузу в открытом коридоре волны."},
    {"Warming up SimClock & FramePacer (0.5s)...", "Прогрев SimClock и FramePacer (0.5 с)..."},
    {"Running test: %d / %d edges...", "Идет тест: %d / %d событий..."},

    {"Help: ", "Справка: "},
    {"System & Hardware Status", "Статус подсистем и устройства"},
    {"Hardware / OS:", "Устройство / ОС:"},
    {"Current state:", "Текущий режим:"},
    {"Live Display & Frame Pacing", "Дисплей и темп кадров"},
    {"Live Touch & Input Telemetry", "Телеметрия ввода и касаний"},
    {"No results yet. Run the test above.", "Результатов пока нет. Запустите тест выше."},

    {"Diagnostic report copied to clipboard", "Диагностический отчет скопирован в буфер"},
    {"Report saved: ", "Отчет сохранен: "},
    {"Failed to save diagnostic report", "Не удалось сохранить отчет"},
    {"Applied recommended Input Window: ", "Применено рекомендованное окно ввода: "},
    {"Touch Bridge is not ready on this device", "Мост касаний не готов на этом устройстве"},
    {"Wave test armed! Close menu and resume an open wave level.", "Тест волны готов! Закройте меню и продолжите игру в коридоре волны."},

    // Help bodies (Variant 2: clear player-facing explanation + balance + Technical API/Android details)
    {
        "Delivers your finger touches straight to the game as soon as the touchscreen reports them, removing the artificial VSync grouping delay.\n\n"
        "Effect: noticeably lowers touch latency and input spread without changing game physics.\n\n"
        "Technical: calls View.requestUnbufferedDispatch(InputDevice.SOURCE_ANY) on DecorView and GLSurfaceView. Requires Android 11+ (API 30+); unavailable on Android 8-10.",

        "Передает ваши касания в игру сразу после срабатывания сенсора, убирая системную задержку группировки по кадрам (VSync batching).\n\n"
        "Эффект: заметно снижает задержку и разброс регистрации касаний без какого-либо изменения физики игры.\n\n"
        "Технически: вызывает View.requestUnbufferedDispatch(InputDevice.SOURCE_ANY) для DecorView и GLSurfaceView. Требует Android 11+ (API 30+); на Android 8-10 недоступно."
    },
    {
        "Filters out redundant finger-slide updates while you are holding or tapping in an unpaused Classic level, reducing input-queue noise and micro-stutters on high-polling screens (240-2000 Hz).\n\n"
        "Safety: automatically turns OFF in Platformer, Pause, Menus, Editor, and Popups so swiping and UI controls work normally.\n\n"
        "Technical: intercepts MotionEvent.ACTION_MOVE inside the in-memory BmiTouchBridge (OnTouchListener on GLSurfaceView) while chaining any existing listener. Requires Android 8.0+ (API 26+, InMemoryDexClassLoader).",

        "Отсекает лишние события микро-сдвига пальца во время активной игры в классическом уровне, снижая шум в очереди ввода и риск микрофризов на сенсорах 240-2000 Гц.\n\n"
        "Важно: фильтр автоматически отключается в платформере, паузе, меню, редакторе и всплывающих окнах - свайпы и интерфейс работают как обычно.\n\n"
        "Технически: перехватывает MotionEvent.ACTION_MOVE в Java-мосте BmiTouchBridge (OnTouchListener на GLSurfaceView) с сохранением цепочки сторонних слушателей. Требует Android 8.0+ (API 26+, InMemoryDexClassLoader)."
    },
    {
        "Turns off blocking triple-buffered VSync so rendered frames are no longer stuck waiting in the display queue.\n\n"
        "Effect: removes 1-2 frames of visual latency and prevents sudden half-rate FPS drops. Recommended ON together with Post-Swap FPS Limiter.\n\n"
        "Technical: calls eglSwapInterval(display, 0) on the active EGLSurface. Supported on almost all Android OpenGL ES drivers (Android 6+, API 23+), though some vendor overlays may override swap interval.",

        "Отключает блокирующий тройной буфер VSync, чтобы готовые кадры не стояли в лишней очереди перед выводом на экран.\n\n"
        "Эффект: убирает 1-2 кадра визуальной задержки и защищает от резкого падения FPS вдвое. Рекомендуется держать включенным вместе с Post-Swap ограничителем FPS.\n\n"
        "Технически: вызывает eglSwapInterval(display, 0) для активной EGLSurface. Работает на большинстве драйверов Android (API 23+), но редкие системные оверлеи могут ограничивать интервал принудительно."
    },
    {
        "Spaces out frames right after each frame is submitted to the GPU instead of sleeping before rendering. Because the game wakes up just before drawing, your touches are processed immediately instead of sitting behind limiter sleep.\n\n"
        "Technical: hooks the libEGL.so eglSwapBuffers dispatch slot on arm64-v8a and paces via CLOCK_MONOTONIC + prctl(PR_SET_TIMERSLACK, 1) with a short hybrid spin tail. Falls back to pre-drawScene pacing if the EGL slot is read-only.",

        "Выполняет ожидание кадра сразу после отправки предыдущего кадра на экран, а не перед началом отрисовки. Благодаря этому ваши касания обрабатываются сразу в начале кадра и не задерживаются во сне ограничителя.\n\n"
        "Технически: перехватывает диспетчер eglSwapBuffers в libEGL.so (arm64-v8a) и отмеряет интервал через CLOCK_MONOTONIC + prctl(PR_SET_TIMERSLACK, 1) с коротким спин-хвостом. При недоступности слота переключается на резервный режим перед drawScene."
    },
    {
        "Sets the frame rate limit for the Post-Swap FPS Limiter.\n\n"
        "Advice: leave at 0 (Auto Hz) so BMI automatically tracks your active screen refresh rate (60, 90, 120, 144, 165, 185 Hz) and keeps Hardware VSync Anchor locked. Or enter any fixed value from 30 to 2400 FPS.\n\n"
        "Technical: live screen period is polled every 250 ms via EGL_COMPOSITE_INTERVAL_ANDROID (with Display.getRefreshRate() fallback). Hardware VSync Anchor automatically pauses when fixed Target FPS differs from screen Hz by more than 5%.",

        "Задает целевую частоту кадров для Post-Swap ограничителя.\n\n"
        "Совет: оставьте 0 (авто Гц), чтобы мод автоматически подстраивался под текущую частоту экрана (60, 90, 120, 144, 165, 185 Гц) и держал активной аппаратную привязку к VSync. Также вы можете указать фиксированное значение от 30 до 2400 FPS.\n\n"
        "Технически: реальный период экрана опрашивается раз в 250 мс через EGL_COMPOSITE_INTERVAL_ANDROID (резерв: Display.getRefreshRate()). При отличии фиксированного FPS от частоты экрана более чем на 5% якорь VSync ставится на паузу."
    },
    {
        "Locks frame wakeups to the exact hardware moment your display compositor latches each frame, giving the lowest and most consistent visual delay possible.\n\n"
        "Behavior: automatically pauses if Target FPS differs from screen Hz or Disable VSync is OFF, and resumes automatically once conditions match.\n\n"
        "Technical: uses EGL_ANDROID_get_frame_timestamps (eglGetNextFrameIdANDROID, EGL_COMPOSITION_LATCH_TIME_ANDROID, EGL_DISPLAY_PRESENT_TIME_ANDROID). Requires Android 8.0+ (API 26+) and GPU driver support; falls back to fixed-FPS pacing if unsupported.",

        "Привязывает пробуждение потока рендера к точному моменту аппаратного захвата кадра дисплеем, обеспечивая минимальную и максимально ровную визуальную задержку.\n\n"
        "Поведение: автоматически ставится на паузу, если Целевой FPS не совпадает с частотой экрана или выключено отключение VSync, и сам возвращается в работу при совпадении условий.\n\n"
        "Технически: использует EGL_ANDROID_get_frame_timestamps (eglGetNextFrameIdANDROID, EGL_COMPOSITION_LATCH_TIME_ANDROID, EGL_DISPLAY_PRESENT_TIME_ANDROID). Требует Android 8.0+ (API 26+) и поддержки в GPU-драйвере; иначе работает обычный фиксированный ограничитель."
    },
    {
        "Safety time cushion before the display latches a finished frame (0.10 - 12.00 ms, default 1.25 ms).\n\n"
        "Balance: lower values shave off display latency, but going too low causes missed display slots (Latch Miss) and micro-stutters on heavy levels. Higher values add stability headroom on demanding levels or 60 Hz screens.\n\n"
        "Technical: wake target is computed as nextLatch - (emaWorkMs + safetyMarginMs), where emaWorkMs tracks live CPU+GPU frame time from wakeup to EGL_RENDERING_COMPLETE_TIME_ANDROID.",

        "Целевой запас времени до аппаратного захвата готового кадра дисплеем (0.10 - 12.00 мс, по умолчанию 1.25 мс).\n\n"
        "Баланс: меньшее значение снижает визуальную задержку, но слишком низкий запас вызывает пропуски слота (Latch Miss) и микроподтормаживания на тяжелых уровнях. Большее значение дает надежный запас на 60 Гц и тяжелых объектах.\n\n"
        "Технически: время пробуждения считается как nextLatch - (emaWorkMs + safetyMarginMs), где emaWorkMs отслеживает реальное время CPU+GPU до EGL_RENDERING_COMPLETE_TIME_ANDROID."
    },
    {
        "Shows a brief warning toast only when you pause or exit a level if sustained display sync drift happened during your attempt. Never appears during active gameplay.\n\n"
        "Advice: if you see this warning repeatedly, raise VSync Safety Margin by +0.25 to +0.50 ms.\n\n"
        "Technical: counts consecutive active-PlayLayer frames where latch wait exceeds 85% of a frame period under normal render load (streak >= 8 frames).",

        "Показывает краткое уведомление после паузы или выхода из уровня, если во время попытки произошел устойчивый дрейф синхронизации кадров. Никогда не мешает во время самой игры.\n\n"
        "Совет: если уведомление появляется регулярно, увеличьте Запас до VSync на +0.25..0.50 мс.\n\n"
        "Технически: фиксирует серии активных кадров в PlayLayer, где ожидание до защелкивания превышает 85% периода кадра при нормальной нагрузке (от 8 кадров подряд)."
    },
    {
        "Optional hint telling the Android CPU scheduler how long each game frame takes to render, helping keep CPU clocks responsive on demanding levels.\n\n"
        "Balance: can reduce frame drops on heavy levels, but may slightly increase battery usage or warmth on some devices (OFF by default).\n\n"
        "Technical: uses Android ADPF (APerformanceHintManager / APerformanceHint_createSession / reportActualWorkDuration in libandroid.so) bound to GLThread tid. Requires Android 13+ (API 33+) and PowerHAL support.",

        "Опциональная подсказка планировщику Android, сообщающая реальное время отрисовки каждого кадра, чтобы процессор не сбрасывал частоты на тяжелых уровнях.\n\n"
        "Баланс: помогает уменьшить просадки FPS в нагруженных сценах, но на части устройств может чуть повысить нагрев и расход батареи (по умолчанию выключено).\n\n"
        "Технически: использует Android ADPF (APerformanceHintManager / APerformanceHint_createSession / reportActualWorkDuration в libandroid.so) для потока GLThread. Требует Android 13+ (API 33+) и поддержку PowerHAL."
    },
    {
        "Enables the embedded Click Between Frames engine (original mod by syzzi) enhanced with our Android-specific timing fixes and extensions. Registers inputs at sub-tick precision between frames instead of waiting for the next 240 TPS step.\n\n"
        "Vanilla option: turn OFF at any time to keep only BMI touch/frame optimizations with 100% vanilla physics and no CBF watermark.\n\n"
        "Technical: based on syzzi/Click-Between-Frames v1.5.2, integrated via cbf_adapter with AndroidSimClock, CustomTpsTracker, and MidStepSpawnSync.",

        "Включает встроенный сторонний движок Click Between Frames (оригинальный мод от syzzi) с нашими доработками и исправлениями под Android. Регистрирует нажатия с субтиковой точностью между кадрами вместо ожидания следующего тика 240 TPS.\n\n"
        "Ванильный режим: вы можете отключить эту опцию в любой момент - останутся только оптимизации ввода и кадров BMI, 100% ванильная физика и исчезнет метка CBF.\n\n"
        "Технически: основан на syzzi/Click-Between-Frames v1.5.2 и подключен через cbf_adapter с модулями AndroidSimClock, CustomTpsTracker и MidStepSpawnSync."
    },
    {
        "Snaps all inputs to standard 240 TPS physics step boundaries while keeping BMI's low-latency input pipeline active.\n\n"
        "Effect: physics behave identically to vanilla Geometry Dash 2.2 (and no CBF watermark is shown), while still benefiting from Unbuffered Touch and Frame Pacing.\n\n"
        "Technical: drains queued sub-steps at the start of GJBaseGameLayer::processCommands instead of splitting PlayerObject::update mid-step.",

        "Привязывает все нажатия к границам стандартных физических тиков 240 TPS при сохранении оптимизаций ввода и кадров BMI.\n\n"
        "Эффект: физика полностью эквивалентна ванильной Geometry Dash 2.2 (метка CBF не отображается), но сохраняются плюсы от Unbuffered Touch и конвейера кадров.\n\n"
        "Технически: обрабатывает очередь нажатий на границе GJBaseGameLayer::processCommands без субтикового разбиения PlayerObject::update."
    },
    {
        "Blocks level completion progress and stats from being saved on rated (starred) levels while CBF is active. Useful for practicing without submitting CBF completions.\n\n"
        "Technical: temporarily sets PlayLayer::m_isTestMode = true during levelComplete() and skips GJGameLevel::savePercentage / showNewBest when CBF is ON.",

        "Блокирует сохранение прогресса и статистики на оцененных (rated) уровнях, пока включен CBF. Удобно для тренировок без сохранения прохождений с CBF.\n\n"
        "Технически: временно выставляет PlayLayer::m_isTestMode = true внутри levelComplete() и пропускает GJGameLevel::savePercentage и showNewBest при активном CBF."
    },
    {
        "Fixes sub-tick drift and boundary jitter specific to Android by replacing raw frame-delta interpolation with a monotonic simulation clock.\n\n"
        "Recommendation: keep ON on all Android devices when using CBF.\n\n"
        "Technical: anchors AndroidSimClock to CLOCK_MONOTONIC and PlayLayer::m_extraDelta. Uses nanosecond kernel touch timestamps on Android 14+ (API 34+, MotionEvent.getEventTimeNanos) and 1 ms timestamps on Android 6-13 (API 23-33).",

        "Устраняет специфический для Android дрифт и дрожание субтиковых нажатий, заменяя грубую интерполяцию между кадрами на точные монотонные часы симуляции.\n\n"
        "Совет: держите включенным на всех Android-устройствах при игре с CBF.\n\n"
        "Технически: привязывает AndroidSimClock к CLOCK_MONOTONIC и PlayLayer::m_extraDelta. На Android 14+ (API 34+, MotionEvent.getEventTimeNanos) использует наносекундные метки ядра, на Android 6-13 (API 23-33) - шаг 1 мс."
    },
    {
        "Buffer time window before physics step evaluation so touches arriving from Android are not cut off at the tick boundary (0.0 - 20.0 ms, default 1.5 ms).\n\n"
        "Balance: setting this too low causes input spread/jitter because late touches get clamped to step edges (clamped > 0%). Setting it too high adds slight input-to-render delay.\n\n"
        "Advice: run the 5s Touch Sensor Probe in the Tests tab and tap Apply Window for your device.\n\n"
        "Technical: shifts AndroidSimClock targetEnd back by inputWindowMs to absorb Kernel -> UI -> GLThread delivery latency. Requires Android Precision Fix.",

        "Буферное окно времени перед расчетом физического шага, чтобы касания из системы успевали прийти без обрезания по границе тика (0.0 - 20.0 мс, по умолчанию 1.5 мс).\n\n"
        "Баланс: при слишком низком значении появляется разброс ввода - часть касаний обрезается о границу тика (clamped > 0%). При слишком высоком чуть растет общая задержка отклика.\n\n"
        "Совет: пройдите 5-секундный тест сенсора во вкладке Тесты и нажмите Применить окно.\n\n"
        "Технически: смещает границу AndroidSimClock targetEnd назад на inputWindowMs, компенсируя время доставки Kernel -> UI -> GLThread. Требует Android Precision Fix."
    },
    {
        "Automatically detects non-240 TPS set by external mods so CBF step calculations stay synchronized instead of drifting or stuttering.\n\n"
        "Warning: altering game TPS is considered cheating on leaderboards and Demonlist. Keep OFF for standard 240 TPS play.\n\n"
        "Technical: CustomTpsTracker measures actual processCommands ticks per modifiedDelta (30-2400 TPS, locks after 3 matching frames) and resets cleanly to 240 TPS on pause or disable.",

        "Автоматически определяет нестандартный TPS от сторонних модов, чтобы расчеты шагов CBF оставались синхронными и волну не дергало.\n\n"
        "Внимание: изменение TPS игры считается читом в рейтингах и списках (Demonlist). Для обычной игры на ванильных 240 TPS оставьте опцию выключенной.\n\n"
        "Технически: CustomTpsTracker вычисляет реальное число тиков processCommands на modifiedDelta (30-2400 TPS, захват за 3 кадра) и сбрасывается к 240 TPS при паузе или отключении."
    },
    {
        "Fixes specific CBF physics and trigger bugs related to delayed Spawn triggers (such as desynced setups or broken trigger order in complex levels).\n\n"
        "How it works: if a mid-step CBF click queues a delayed Spawn trigger, it is deferred to the next tick so Move/Rotate and Spawn triggers execute in vanilla order.\n\n"
        "Technical: hooks GJEffectManager::updateSpawnTriggers(float) and buffers newly added m_spawnTriggerActions entries created during mid-step PlayLayer::handleButton.",

        "Нужно для исправления некоторых ошибок физики и триггеров CBF, связанных с отложенными Spawn-триггерами (когда в сложных уровнях ломается порядок срабатывания).\n\n"
        "Как работает: если субтиковый клик CBF ставит в очередь отложенный Spawn, он переносится на следующий тик, чтобы Move/Rotate и Spawn выполнялись в ванильном порядке.\n\n"
        "Технически: перехватывает GJEffectManager::updateSpawnTriggers(float) и временно буферизует новые элементы m_spawnTriggerActions, добавленные внутри субтикового PlayLayer::handleButton."
    },
    {
        "Controls continuous logging of frame pacing telemetry (sync status, Latch Miss, slow frames, queue drains, ACTION_MOVE filter toggles) into the Geode log during normal gameplay.\n\n"
        "Note: summaries of completed Sensor Probe and Wave Engine tests are always recorded to the Geode log automatically, even when this setting is OFF.\n\n"
        "Technical: writes diagnostic lines via geode::log::info/warn without impacting active frame pacing when OFF.",

        "Управляет постоянной записью телеметрии кадров (статус синхронизации, Latch Miss, медленные кадры, сбросы очереди, переключения фильтра ACTION_MOVE) в лог Geode во время обычной игры.\n\n"
        "Примечание: итоги завершенных тестов сенсора и волны записываются в лог Geode автоматически, даже если эта опция выключена.\n\n"
        "Технически: выводит служебные сообщения через geode::log::info/warn; в выключенном состоянии не создает лишнего шума в логе."
    },

    // Section-level help articles
    {
        "Optimizes how Android delivers your physical touches to Geometry Dash without altering physics.\n\n"
        "Unbuffered Touch removes VSync batching, while the ACTION_MOVE filter reduces queue spam in classic levels (automatically off in platformer, menus, and editor). The bottom card shows live input status, dropped move count, and your last sensor probe.\n\n"
        "Technical: combines View.requestUnbufferedDispatch (API 30+) and the in-memory Java BmiTouchBridge (API 26+, InMemoryDexClassLoader).",

        "Оптимизирует доставку ваших физических касаний от сенсора Android в Geometry Dash без какого-либо вмешательства в физику.\n\n"
        "Небуферизованный ввод убирает VSync-группировку, а фильтр ACTION_MOVE снижает шум очереди в классических уровнях (автоматически выключается в платформере, меню и редакторе). Нижняя карточка показывает живую телеметрию ввода.\n\n"
        "Технически: объединяет View.requestUnbufferedDispatch (API 30+) и Java-мост BmiTouchBridge в памяти (API 26+, InMemoryDexClassLoader)."
    },
    {
        "Controls visual responsiveness and frame pacing stability.\n\n"
        "Recommended setup: for the lowest, cleanest display latency, keep Disable VSync ON, Post-Swap FPS Limiter ON, Target FPS = 0 (Auto Hz), and Hardware VSync Anchor ON. The bottom card tracks live refresh rate, a2p/l2p delay, queue wait, and frame overruns.\n\n"
        "Technical: uses eglSwapInterval(0), arm64 libEGL.so post-swap hook, EGL_COMPOSITE_INTERVAL_ANDROID (250 ms poll), EGL_ANDROID_get_frame_timestamps (API 26+), and optional ADPF (API 33+).",

        "Отвечает за визуальный отклик и стабильность конвейера кадров.\n\n"
        "Оптимальная связка: для минимальной задержки картинки оставьте Отключить VSync = ВКЛ, Post-Swap ограничитель = ВКЛ, Целевой FPS = 0 (авто Гц) и Аппаратная привязка к VSync = ВКЛ. Внизу отображается живая телеметрия экрана и задержек.\n\n"
        "Технически: использует eglSwapInterval(0), post-swap хук libEGL.so (arm64), опрос EGL_COMPOSITE_INTERVAL_ANDROID (250 мс), EGL_ANDROID_get_frame_timestamps (API 26+) и опциональный ADPF (API 33+)."
    },
    {
        "Configures the embedded Click Between Frames engine (originally created by syzzi) with our Android timing fixes and extensions.\n\n"
        "Keep Android Precision Fix ON and calibrate Input Window using the 5s Sensor Probe so sub-tick clicks stay sharp with 0% clamping. You can switch to vanilla-equivalent Click on Steps (240 TPS) or turn CBF OFF completely for 100% vanilla physics.\n\n"
        "Technical: built on syzzi/Click-Between-Frames v1.5.2 + AndroidSimClock (CLOCK_MONOTONIC + extraDelta), CustomTpsTracker, and MidStepSpawnSync.",

        "Настройки встроенного движка Click Between Frames (оригинальный мод от syzzi) с нашими доработками и исправлениями под Android.\n\n"
        "Держите включенным Android Precision Fix и подберите Окно ввода через 5-секундный тест сенсора, чтобы убрать обрезание кликов (0% clamped). При желании можно включить Click on Steps (240 TPS) или полностью отключить CBF ради 100% ванильной физики.\n\n"
        "Технически: база syzzi/Click-Between-Frames v1.5.2 + AndroidSimClock (CLOCK_MONOTONIC + extraDelta), CustomTpsTracker и MidStepSpawnSync."
    },
    {
        "Measures your real touchscreen polling rate (Hz), batching ratio, and Kernel -> UI touch delivery latency over 5 seconds.\n\n"
        "How to read: Batch Ratio near 1.00x means touches arrive 1:1 immediately; values above 1.35x mean Android is grouping touches per frame. Tap Apply Window afterward to set a safe Input Window with headroom for UI -> GLThread delivery.\n\n"
        "Technical: samples MotionEvent timestamps inside BmiTouchBridge (16384-sample buffer). Uses getEventTimeNanos() on Android 14+ (API 34+) and millisecond getEventTime() on Android 8-13 (API 26-33). Requires Android 8.0+ (API 26+).",

        "Измеряет реальную частоту опроса вашего сенсора (Гц), коэффициент группировки (Batch Ratio) и задержку доставки касания за 5 секунд.\n\n"
        "Как читать результат: Batch Ratio около 1.00x означает мгновенную доставку 1:1; выше 1.35x - система копит касания пачками до кадра. После теста нажмите Применить окно, чтобы выставить безопасное Окно ввода с запасом на переброс UI -> GLThread.\n\n"
        "Технически: записывает до 16384 сэмплов в BmiTouchBridge. Использует MotionEvent.getEventTimeNanos() на Android 14+ (API 34+) и миллисекундный getEventTime() на Android 8-13 (API 26-33). Требует Android 8.0+ (API 26+)."
    },
    {
        "Runs an automated virtual-click wave test inside an open wave corridor level (do not touch the screen while the test is active). You can use the main test level (ID: 154686609) or the test list (ID: 2822551) below - the list contains additional tests for different scenarios.\n\n"
        "Delivery modes (key difference):\n"
        "- Ideal (0 ms): delivers clicks with zero delay. Tests pure engine, SimClock, and FramePacer math without your phone's touch latency.\n"
        "- Sensor Profile: simulates real touch delivery on your device using the latency measured by your 5s Sensor Probe. This is the more realistic test - it shows how your setup behaves in real play and verifies whether your Input Window prevents clamped clicks (goal: 0% clamped).\n\n"
        "Presets: 37.3/37.3 ms (classic non-multiple wave); 12.5/12.5 (exact 3/3 ticks at 240 TPS - stays flat even with Click on Steps); 7.3/7.3 ms (fast sub-tick stress test); Custom (any values).\n\n"
        "Technical: injects analytical CLOCK_MONOTONIC timestamps directly via PlayLayer::queueButton on GLThread (1 ns precision on Android 14+ / API 34+; quantized to 1 ms on Android 6-13 / API 23-33 to match OS behavior).",

        "Проводит автоматический тест виртуальных нажатий в открытом коридоре волны (не касайтесь экрана во время теста). Вы можете использовать основной тестовый уровень (ID: 154686609) или лист с тестами ниже (ID: 2822551) - в этом листе собраны дополнительные тесты для разных ситуаций.\n\n"
        "Разница между режимами доставки:\n"
        "- Идеал (0 мс): подает клики с нулевой задержкой. Проверяет чистую математику движка, SimClock и темпа кадров без влияния задержки вашего телефона.\n"
        "- Профиль сенсора: имитирует реальный ввод именно на вашем устройстве по замерам 5-секундного теста сенсора. Это более достоверный режим: он показывает реальную картину в игре и проверяет, хватает ли вашего Окна ввода (цель - 0% clamped и ровная волна).\n\n"
        "Пресеты: 37.3/37.3 мс - крупная неудобная волна; 12.5/12.5 - ровно 3/3 тика на 240 TPS (ровная волна даже с Click on Steps); 7.3/7.3 мс - быстрый стресс-тест; Свой - любые значения.\n\n"
        "Технически: подает аналитическую сетку меток CLOCK_MONOTONIC через PlayLayer::queueButton на GLThread (точность до 1 нс на Android 14+ / API 34+; шаг 1 мс на Android 6-13 / API 23-33 под поведение ОС)."
    },
    {
        "Builds a full diagnostic report with device info, active settings, two-layer status of all 9 subsystems, live FramePacer metrics, and latest Sensor Probe / Wave Test results.\n\n"
        "Export options: Copy Report places text into clipboard; Save .txt opens the Android file picker to choose where to save; Share opens the Android Share Sheet to send directly to any chat or notes app.\n\n"
        "Technical: Save .txt uses Geode file::pick (Android SAF) + asp::fs; Share uses Intent.ACTION_SEND (text/plain, API 23-36, no permissions). Completed test summaries are always written to the Geode log even when Debug Telemetry Logging is OFF.",

        "Формирует полный диагностический отчет: модель устройства, настройки, двухслойный статус всех 9 подсистем, метрики FramePacer и последние результаты тестов сенсора и волны.\n\n"
        "Экспорт: Копировать отчет - в буфер обмена; Сохранить .txt - выбор папки через системное окно Android; Поделиться - стандартное меню Android для отправки в любой мессенджер или заметки.\n\n"
        "Технически: Сохранить .txt использует Geode file::pick (Android SAF); Поделиться - Intent.ACTION_SEND (text/plain, API 23-36, без разрешений). Итоги завершенных тестов пишутся в лог Geode автоматически, даже если Подробные логи телеметрии выключены."
    }
}};

} // namespace

Lang getLang() {
    ensureLangLoaded();
    return g_lang;
}

void setLang(Lang lang) {
    ensureLangLoaded();
    g_lang = lang;
    Mod::get()->setSavedValue<std::string>("ui-lang", (lang == Lang::RU) ? "ru" : "en");
}

void toggleLang() {
    setLang(getLang() == Lang::EN ? Lang::RU : Lang::EN);
}

const char* langCode(Lang lang) {
    return (lang == Lang::RU) ? "RU" : "EN";
}

std::string headerFont() {
    if (getLang() == Lang::RU) {
        return Mod::get()->expandSpriteName("bmi-ru-header.fnt");
    }
    return "goldFont.fnt";
}

std::string bodyFont() {
    if (getLang() == Lang::RU) {
        return Mod::get()->expandSpriteName("bmi-ru-body.fnt");
    }
    return "chatFont.fnt";
}

float headerFontMul() {
    return (getLang() == Lang::RU) ? 1.15f : 1.0f;
}

float bodyFontMul() {
    return (getLang() == Lang::RU) ? 0.95f : 1.0f;
}

const char* tr(StrKey key) {
    ensureLangLoaded();
    const auto idx = static_cast<size_t>(key);
    if (idx >= kStrings.size()) return "";
    return (g_lang == Lang::RU) ? kStrings[idx].ru : kStrings[idx].en;
}

const char* trSubsystem(bmi::core::SubsystemId id) {
    if (getLang() == Lang::EN) return bmi::core::subsystemName(id);
    switch (id) {
        case bmi::core::SubsystemId::EglAsyncSwap:    return "EGL Async Swap (без VSync)";
        case bmi::core::SubsystemId::PostSwapHook:    return "Post-Swap хук темпа кадров";
        case bmi::core::SubsystemId::DisplayMonitor:  return "Монитор частоты экрана";
        case bmi::core::SubsystemId::VsyncAnchor:     return "Аппаратная привязка к VSync";
        case bmi::core::SubsystemId::UnbufferedTouch: return "Небуферизованный ввод";
        case bmi::core::SubsystemId::TouchTimestamps: return "Метки касаний ядра";
        case bmi::core::SubsystemId::TouchBridge:     return "Java-мост касаний";
        case bmi::core::SubsystemId::AdpfHint:        return "Android ADPF Hint";
        case bmi::core::SubsystemId::SpawnSyncHook:   return "Хук Mid-Step Spawn Sync";
        default:                                      return "Неизвестно";
    }
}

const char* trCapability(bmi::core::Capability cap) {
    if (getLang() == Lang::EN) return bmi::core::capabilityStr(cap);
    switch (cap) {
        case bmi::core::Capability::Supported:   return "ПОДДЕРЖИВАЕТСЯ";
        case bmi::core::Capability::Limited:     return "ОГРАНИЧЕНО";
        case bmi::core::Capability::Unsupported: return "НЕ ПОДДЕРЖИВАЕТСЯ";
        default:                                 return "НЕ ПРОВЕРЕНО";
    }
}

const char* trRuntimeState(bmi::core::RuntimeState st) {
    if (getLang() == Lang::EN) return bmi::core::runtimeStateStr(st);
    switch (st) {
        case bmi::core::RuntimeState::Active:     return "АКТИВНО";
        case bmi::core::RuntimeState::Paused:     return "ПАУЗА";
        case bmi::core::RuntimeState::Recovering: return "ЗАХВАТ";
        default:                                  return "ВЫКЛ";
    }
}

} // namespace bmi::ui
