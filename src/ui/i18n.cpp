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

constexpr std::array<Entry, static_cast<size_t>(StrKey::Count)> kStrings = {{
    { "Better Mobile Input", "Better Mobile Input" },
    { "Input", "Ввод" },
    { "Frames", "Кадры" },
    { "CBF", "CBF" },
    { "Tests", "Тесты" },
    { "Touch Input (No Physics Changes)", "Сенсорный ввод (без изменения физики)" },
    { "Display & Frame Pacing", "Экран и плавность кадров" },
    { "Physics (Click Between Frames)", "Физика (Click Between Frames)" },
    { "Touch Sensor Test (5s)", "Тест сенсора экрана (5 с)" },
    { "Wave Precision Test", "Тест точности на волне" },
    { "Diagnostics & Export", "Диагностика и отчет" },
    { "Fast Direct Touch", "Быстрый прямой ввод" },
    { "Ignore Finger Slide (Classic)", "Фильтр сдвига пальца (классика)" },
    { "Disable System VSync", "Отключить системный VSync" },
    { "Low-Latency FPS Limiter", "Ограничитель FPS без задержки" },
    { "Target FPS (0 = Auto Hz)", "Целевой FPS (0 = авто Гц)" },
    { "VSync Display Sync", "Синхронизация с экраном (VSync)" },
    { "VSync Safety Margin (ms)", "Запас синхронизации (мс)" },
    { "Notify on Sync Drift", "Уведомлять о сбое синхронизации" },
    { "CPU Performance Boost", "Ускорение производительности CPU" },
    { "Enable Click Between Frames", "Включить Click Between Frames" },
    { "Click on Steps (240 TPS)", "Click on Steps (240 TPS)" },
    { "Safe Mode", "Безопасный режим (Safe Mode)" },
    { "Android Precision Fix", "Фикс точности на Android" },
    { "Input Window (ms)", "Окно ввода (мс)" },
    { "Custom TPS Support", "Поддержка кастомного TPS" },
    { "Spawn Trigger Fix", "Фикс Spawn-триггеров" },
    { "Detailed Diagnostic Logs", "Подробные логи для отладки" },
    { "0 or 30 - 2400", "0 или 30 - 2400" },
    { "0.10 - 12.00 ms", "0.10 - 12.00 мс" },
    { "0.0 - 20.0 ms", "0.0 - 20.0 мс" },
    { "0 = automatically match your screen refresh rate", "0 = автоматически под частоту вашего экрана" },
    { "Automatically turns off in Platformer, Pause, Menus, and Editor.", "Автоматически отключается в платформере, паузе, меню и редакторе." },
    { "When CBF is OFF, physics stay 100% vanilla with no CBF watermark.", "При выключенном CBF физика остается 100% ванильной и без метки CBF." },
    { "Changing TPS is banned on leaderboards. Keep OFF for standard 240 TPS.", "Изменение TPS запрещено в рейтингах. Оставьте выключенным для обычных 240 TPS." },
    { "Start Sensor Test (5s)", "Начать тест (5 с)" },
    { "Retry", "Повторить" },
    { "Cancel", "Отмена" },
    { "Apply Window", "Применить окно" },
    { "Start Wave Test", "Запустить тест" },
    { "Cancel Test", "Отменить тест" },
    { "Copy Report", "Копировать отчет" },
    { "Save .txt", "Сохранить .txt" },
    { "Share", "Поделиться" },
    { "System Status", "Статус систем" },
    { "OK", "ОК" },
    { "37.3 / 37.3", "37.3 / 37.3" },
    { "12.5 / 12.5", "12.5 / 12.5" },
    { "7.3 / 7.3", "7.3 / 7.3" },
    { "Custom", "Свой" },
    { "Ideal (0 ms)", "Идеал (0 мс)" },
    { "Sensor Profile", "Профиль сенс." },
    { "Hold (ms)", "Удерж. (мс)" },
    { "Pause (ms)", "Пауза (мс)" },
    { "Cycles", "Циклы" },
    { "1-500 (1 ns)", "1-500 (1 нс)" },
    { "1-500 (1 ms)", "1-500 (1 мс)" },
    { "5 - 2000", "5 - 2000" },
    { "BMI: Frame sync drift detected (%d frames)", "BMI: зафиксирован сбой синхронизации (%d кадров)" },
    { "Share dialog opened", "Открыто окно отправки" },
    { "Failed to open Share dialog", "Не удалось открыть окно отправки" },
    { "Wave Test Levels (tap to copy ID):", "Тестовые уровни волны (нажмите, чтобы скопировать):" },
    { "Level ID: 154686609", "ID уровня: 154686609" },
    { "List ID: 2822551", "ID листа: 2822551" },
    { "Level ID copied to clipboard", "ID уровня скопирован в буфер" },
    { "List ID 2822551 copied to clipboard", "ID листа 2822551 скопирован в буфер" },
    { "Touch inside the dark area below and slide your finger smoothly for 5 seconds.", "Коснитесь темной области ниже и плавно водите пальцем 5 секунд." },
    { "Touch & slide here to start (5s)", "Коснитесь и водите здесь (5 с)" },
    { "Finger lifted - touch and keep sliding...", "Палец отпущен - коснитесь и продолжайте водить..." },
    { "Time left: %.1fs | Samples: %d (%s)", "Осталось: %.1f с | Замеров: %d (%s)" },
    { "Slide your finger on the test pad for 5 seconds to check screen polling rate, touch delay, and recommended Input Window.", "Водите пальцем по экрану 5 секунд, чтобы узнать частоту сенсора, задержку касания и подходящее Окно ввода." },
    { "Slide your finger... %.1fs left | samples: %d", "Водите пальцем... осталось %.1f с | замеров: %d" },
    { "Injects exact timed clicks into a flat wave level to test input accuracy and frame stability.", "Подает точные клики в ровный уровень волны для проверки точности ввода и стабильности кадров." },
    { "READY: Close this window and resume an open wave level.", "ГОТОВ: закройте это окно и снимите паузу в открытом коридоре волны." },
    { "Starting test in 0.5s - do not touch the screen...", "Подготовка к тесту (0.5 с) - не касайтесь экрана..." },
    { "Running test: %d / %d clicks...", "Идет тест: %d / %d нажатий..." },
    { "Help: ", "Справка: " },
    { "System & Hardware Status", "Статус подсистем и устройства" },
    { "Device support:", "Поддержка:" },
    { "Current state:", "Состояние:" },
    { "Display & Frame Pacing", "Экран и темп кадров" },
    { "Touch & Input Status", "Состояние ввода" },
    { "No results yet. Start the test above.", "Результатов пока нет. Запустите тест выше." },
    { "Diagnostic report copied to clipboard", "Отчет скопирован в буфер обмена" },
    { "Report saved: ", "Отчет сохранен: " },
    { "Failed to save diagnostic report", "Не удалось сохранить отчет" },
    { "Input Window set to ", "Окно ввода установлено: " },
    { "Touch Bridge is not ready on this device", "Мост касаний еще не готов на этом устройстве" },
    { "Wave test ready! Close menu and resume an open wave level.", "Тест волны готов! Закройте меню и продолжите игру на волне." },
    { "Sends your taps straight to the game as soon as the screen detects them instead of waiting for the next display frame.\n\nWhat it gives you: Lower touch latency and cleaner timing without changing game physics.\n\nTechnical: Calls View.requestUnbufferedDispatch(SOURCE_ANY) on DecorView and GLSurfaceView (Android 11+, API 30+).", "Передает ваши касания в игру сразу после срабатывания сенсора, не дожидаясь следующего кадра экрана.\n\nЧто это дает: Заметно снижает задержку отклика и разброс нажатий, никак не меняя физику игры.\n\nТехнически: Вызывает View.requestUnbufferedDispatch(SOURCE_ANY) для DecorView и GLSurfaceView (Android 11+, API 30+)." },
    { "Ignores tiny finger slide updates while you hold or tap in Classic levels, preventing input-queue spam on fast 240-2000 Hz touchscreens.\n\nImportant: Automatically turns off in Platformer, Pause, Menus, Editor, and Popups so swiping and buttons work normally.\n\nTechnical: Drops MotionEvent.ACTION_MOVE inside BmiTouchBridge (OnTouchListener on GLSurfaceView, Android 8+, API 26+).", "Отсекает лишние микросдвиги пальца во время игры в классических уровнях, снижая нагрузку на очередь ввода у быстрых экранов (240-2000 Гц).\n\nВажно: Автоматически отключается в платформере, паузе, меню, редакторе и окнах, поэтому свайпы и интерфейс работают как обычно.\n\nТехнически: Отбрасывает MotionEvent.ACTION_MOVE в Java-мосте BmiTouchBridge на GLSurfaceView (Android 8+, API 26+)." },
    { "Turns off Android's extra VSync frame queue so rendered frames reach the screen faster without waiting behind buffered frames.\n\nRecommendation: Keep ON together with the Low-Latency FPS Limiter for the lowest display delay.\n\nTechnical: Calls eglSwapInterval(display, 0) on the active EGLSurface (Android 6+, API 23+).", "Отключает лишнюю системную очередь кадров VSync, чтобы готовые кадры быстрее попадали на экран.\n\nСовет: Держите включенным вместе с Ограничителем FPS без задержки для минимального отклика экрана.\n\nТехнически: Вызывает eglSwapInterval(display, 0) для активной EGLSurface (Android 6+, API 23+)." },
    { "Waits for the next frame right after showing the previous one instead of sleeping before drawing. Your taps are processed immediately at the start of the frame.\n\nRecommendation: Keep ON with Target FPS = 0 (Auto Hz) so frame timing stays smooth and responsive.\n\nTechnical: Hooks libEGL.so eglSwapBuffers on arm64-v8a with CLOCK_MONOTONIC pacing and pre-drawScene fallback.", "Выполняет паузу ограничителя сразу после отправки кадра на экран, а не перед началом его отрисовки. Благодаря этому ваши нажатия не задерживаются в ожидании.\n\nСовет: Держите включенным вместе с Целевым FPS = 0 (авто Гц) для ровного темпа и быстрого отклика.\n\nТехнически: Перехватывает eglSwapBuffers в libEGL.so (arm64-v8a) с ожиданием по CLOCK_MONOTONIC и резервным режимом перед drawScene." },
    { "Sets the FPS cap used by the Low-Latency FPS Limiter.\n\nHow to set: Leave at 0 (Auto Hz) to match your screen's real refresh rate (60, 90, 120, 144, 165, 185 Hz) and keep VSync Display Sync active. Or enter a fixed cap from 30 to 2400.\n\nImportant: If your fixed FPS differs from screen Hz by more than 5%, VSync Display Sync automatically pauses.\n\nTechnical: Polls display refresh period via EGL_COMPOSITE_INTERVAL_ANDROID every 250 ms with Display.getRefreshRate() fallback.", "Задает предел частоты кадров для ограничителя FPS.\n\nКак настроить: Оставьте 0 (авто Гц), чтобы мод автоматически подстраивался под частоту вашего экрана (60, 90, 120, 144, 165, 185 Гц) и держал активной синхронизацию VSync. Либо укажите свое значение от 30 до 2400.\n\nВажно: Если фиксированный FPS отличается от частоты экрана более чем на 5%, синхронизация с экраном (VSync) ставится на паузу.\n\nТехнически: Период экрана опрашивается раз в 250 мс через EGL_COMPOSITE_INTERVAL_ANDROID (резерв: Display.getRefreshRate())." },
    { "Times each frame right before your display refreshes, giving the lowest and steadiest visual delay without tearing or stutter.\n\nBehavior: Automatically pauses if Disable System VSync is OFF or Target FPS does not match your screen Hz, and resumes once they match.\n\nTechnical: Uses EGL_ANDROID_get_frame_timestamps (composition latch and display present times, Android 8+, API 26+).", "Подстраивает момент отрисовки каждого кадра точно под обновление экрана, давая минимальную и максимально стабильную задержку картинки.\n\nПоведение: Автоматически ставится на паузу, если выключено отключение системного VSync или Целевой FPS не совпадает с частотой экрана.\n\nТехнически: Использует EGL_ANDROID_get_frame_timestamps (метки захвата композитора и вывода на дисплей, Android 8+, API 26+)." },
    { "Extra time cushion before each screen refresh so heavy frames finish on time without stuttering (default 2.00 ms).\n\nHow to tune: Lower values reduce display delay slightly, while higher values prevent micro-stutters on heavy levels or 60 Hz screens. Run the Live Test on your levels and pick the lowest value that looks completely smooth.\n\nTechnical: Wakeup target is computed as nextLatch - (emaWorkMs + safetyMarginMs) using live CPU+GPU frame completion timestamps.", "Запас времени перед обновлением экрана, чтобы сложные кадры успевали отрисоваться без микрофризов (по умолчанию 2.00 мс).\n\nКак подобрать: Меньше значение - чуть ниже задержка картинки, но на тяжелых уровнях могут появиться подтормаживания. Пройдите Live-тест на своих уровнях и подберите минимальный запас, при котором движение выглядит идеально плавно.\n\nТехнически: Время пробуждения считается как nextLatch - (emaWorkMs + safetyMarginMs) по реальным меткам завершения кадра CPU+GPU." },
    { "Shows a short notice on pause or level exit if display sync drifted during your run. Never interrupts gameplay.\n\nWhat to do: If you see this notice often, raise VSync Safety Margin by +0.25 to +0.50 ms.\n\nTechnical: Triggers after 8+ consecutive PlayLayer frames where latch wait exceeds 85% of the frame period.", "Показывает короткое предупреждение на паузе или при выходе, если во время попытки сбилась синхронизация кадров. Никогда не мешает в самой игре.\n\nЧто делать: Если уведомление появляется часто, увеличьте Запас синхронизации на +0.25..0.50 мс.\n\nТехнически: Срабатывает при серии от 8 активных кадров подряд с ожиданием до защелкивания выше 85% периода кадра." },
    { "Tells Android how long each frame takes to draw so the CPU keeps steady clocks on heavy levels instead of throttling down.\n\nNote: Enabled by default and automatically turns off if your device driver does not support it.\n\nTechnical: Uses Android ADPF (APerformanceHintManager in libandroid.so) bound to GLThread (Android 13+, API 33+).", "Сообщает системе Android реальное время отрисовки кадров, чтобы процессор не сбрасывал частоты на тяжелых уровнях.\n\nПримечание: Включено по умолчанию и автоматически отключается, если драйвер вашего устройства не поддерживает эту функцию.\n\nТехнически: Использует Android ADPF (APerformanceHintManager в libandroid.so) для потока GLThread (Android 13+, API 33+)." },
    { "Enables the built-in Click Between Frames engine (originally by syzzi) with our Android timing fixes. Registers your clicks at exact sub-tick moments instead of snapping them to 240 TPS steps.\n\nVanilla mode: You can turn this OFF at any time - BMI keeps its touch and frame optimizations with 100% vanilla physics and no CBF watermark.\n\nTechnical: Based on syzzi/Click-Between-Frames v1.5.2 integrated with AndroidSimClock, CustomTpsTracker, and MidStepSpawnSync.", "Включает встроенный движок Click Between Frames (оригинальный мод от syzzi) с нашими исправлениями под Android. Регистрирует нажатия в точный момент между кадрами вместо ожидания следующего тика 240 TPS.\n\nВанильный режим: Вы можете отключить эту опцию в любой момент - останутся только оптимизации ввода и кадров BMI, 100% ванильная физика и исчезнет метка CBF.\n\nТехнически: Основан на syzzi/Click-Between-Frames v1.5.2 и подключен через cbf_adapter с AndroidSimClock, CustomTpsTracker и MidStepSpawnSync." },
    { "Snaps clicks to standard 240 TPS physics steps while keeping BMI's fast touch and display pipeline active.\n\nEffect: Physics match vanilla Geometry Dash 2.2 (with no CBF watermark), while keeping smoother frames and lower display delay.\n\nTechnical: Processes queued inputs on GJBaseGameLayer::processCommands step boundaries without mid-step sub-tick splitting.", "Привязывает нажатия к стандартным шагам 240 TPS, сохраняя быстрый ввод и плавный конвейер кадров BMI.\n\nЭффект: Физика совпадает с ванильной Geometry Dash 2.2 (метка CBF скрыта), но остаются плюсы от оптимизаций экрана и ввода.\n\nТехнически: Обрабатывает очередь нажатий на границах GJBaseGameLayer::processCommands без разбиения шага PlayerObject::update." },
    { "Prevents level progress and stats from saving on rated levels while CBF is turned on.\n\nUse case: Handy if you want to practice or test with CBF without saving completions.\n\nTechnical: Temporarily enables PlayLayer::m_isTestMode during levelComplete() and skips savePercentage / showNewBest.", "Блокирует сохранение прогресса и статистики на оцененных уровнях, пока включен CBF.\n\nЗачем нужно: Удобно для тренировок и тестов с CBF без сохранения прохождений.\n\nТехнически: Временно выставляет PlayLayer::m_isTestMode в levelComplete() и пропускает savePercentage / showNewBest." },
    { "Fixes click drift and timing jitter specific to Android by using an exact monotonic physics clock instead of rough frame deltas.\n\nRecommendation: Keep ON on all Android devices whenever CBF is enabled.\n\nTechnical: Anchors AndroidSimClock to CLOCK_MONOTONIC and m_extraDelta with nanosecond touch timestamps on Android 14+ (1 ms on Android 6-13).", "Устраняет дрифт и дрожание кликов на Android, заменяя грубый расчет по кадрам на точные монотонные часы физики.\n\nСовет: Держите включенным на всех Android-устройствах при использовании CBF.\n\nТехнически: Привязывает AndroidSimClock к CLOCK_MONOTONIC и m_extraDelta; на Android 14+ использует наносекундные метки касаний (на Android 6-13 шаг 1 мс)." },
    { "Small time buffer so touches arriving slightly late from Android are not clipped to the edge of a physics tick (0.0 - 20.0 ms).\n\nHow to set: On modern Android 14+ phones, 0.0 ms usually works with zero clipping. On Android 13 and older, BMI starts at 1.0 ms. If the Wave Test reports clipped clicks or you play on high TPS (1000+), run the Sensor Test and enter its suggested value.\n\nTechnical: Shifts AndroidSimClock evaluation window back by inputWindowMs to absorb OS touch delivery delay.", "Небольшой буфер времени, чтобы касания, приходящие из системы с небольшой задержкой, не обрезались по границе тика (0.0 - 20.0 мс).\n\nКак настроить: На современных Android 14+ обычно достаточно 0.0 мс. На Android 13 и ниже мод автоматически ставит 1.0 мс. Если тест волны показывает обрезание кликов или вы играете на высоком TPS (1000+), пройдите тест сенсора и введите его рекомендацию.\n\nТехнически: Смещает окно AndroidSimClock на inputWindowMs назад, компенсируя задержку доставки касания до GLThread." },
    { "This is NOT a built-in TPS bypass. It never changes TPS on its own - it only lets CBF calculate clicks accurately if another mod changes game TPS.\n\nWarning: Changing game TPS is banned on leaderboards and Demonlist. Keep OFF for normal 240 TPS gameplay.\n\nTechnical: CustomTpsTracker detects actual processCommands steps per frame (30-10000 TPS) or locks to your manual value from frame 0.", "Это НЕ встроенный TPS-байпас. Опция сама не меняет TPS - она лишь позволяет CBF точно считать клики, если TPS изменен другим модом.\n\nВнимание: Изменение TPS запрещено в рейтингах и списках (Demonlist). Для обычной игры на 240 TPS оставьте опцию выключенной.\n\nТехнически: CustomTpsTracker измеряет фактическое число тиков processCommands (30-10000 TPS) либо сразу фиксирует введенное вами значение." },
    { "Fixes rare CBF physics and trigger desyncs in complex levels when a mid-step click triggers a delayed Spawn trigger.\n\nRecommendation: Keep ON - it keeps Move/Rotate and Spawn triggers firing in the exact vanilla order.\n\nTechnical: Hooks GJEffectManager::updateSpawnTriggers(float) and defers newly queued mid-step m_spawnTriggerActions to the next tick.", "Исправляет редкие баги физики и триггеров в сложных уровнях, когда клик CBF между тиками ломает порядок срабатывания отложенных Spawn-триггеров.\n\nСовет: Держите включенным - Move/Rotate и Spawn-триггеры будут срабатывать в точном ванильном порядке.\n\nТехнически: Перехватывает GJEffectManager::updateSpawnTriggers(float) и переносит новые субтиковые m_spawnTriggerActions на следующий тик." },
    { "Writes continuous frame-pacing telemetry into the Geode log file during normal gameplay.\n\nNote: Results of completed tests are always saved to the Geode log automatically, even when this option is OFF.\n\nTechnical: Logs frame sync transitions, slow frames, and filter toggles via geode::log::info/warn.", "Постоянно записывает подробную телеметрию кадров и ввода в лог Geode во время обычной игры.\n\nПримечание: Результаты завершенных тестов всегда пишутся в лог автоматически, даже если эта опция выключена.\n\nТехнически: Выводит диагностику синхронизации, медленных кадров и переключений фильтра через geode::log::info/warn." },
    { "Improves how quickly and cleanly Android delivers your touches to Geometry Dash without touching game physics.\n\nTip: Keep both options ON for the cleanest touch delivery. The bottom card shows your current input status and last Sensor Test result.\n\nTechnical: Combines View.requestUnbufferedDispatch (API 30+) with the in-memory Java BmiTouchBridge (API 26+).", "Улучшает скорость и чистоту доставки ваших касаний из Android в Geometry Dash без какого-либо изменения физики.\n\nСовет: Держите обе опции включенными для максимально чистого отклика. Нижняя карточка показывает текущее состояние ввода.\n\nТехнически: Объединяет View.requestUnbufferedDispatch (API 30+) и Java-мост BmiTouchBridge в памяти (API 26+)." },
    { "Controls frame smoothness and visual display delay.\n\nBest setup: Keep Low-Latency FPS Limiter ON, Target FPS = 0 (Auto Hz), VSync Display Sync ON, and Disable System VSync ON. Use the Live Test to pick the smoothest VSync Safety Margin for your levels.\n\nTechnical: Uses eglSwapInterval(0), arm64 libEGL.so post-swap hook, EGL_ANDROID_get_frame_timestamps, and Android ADPF.", "Отвечает за плавность картинки и минимальную задержку вывода кадров на экран.\n\nОптимальная настройка: Ограничитель FPS без задержки = ВКЛ, Целевой FPS = 0 (авто Гц), Синхронизация VSync = ВКЛ и Отключить системный VSync = ВКЛ. Запас синхронизации удобно подобрать через Live-тест.\n\nТехнически: Использует eglSwapInterval(0), post-swap хук libEGL.so (arm64), EGL_ANDROID_get_frame_timestamps и Android ADPF." },
    { "Settings for the built-in Click Between Frames engine (by syzzi) with our Android precision fixes.\n\nTip: Keep Android Precision Fix and Spawn Trigger Fix ON. You can turn CBF OFF anytime for 100% vanilla physics and no watermark.\n\nTechnical: Built on syzzi/Click-Between-Frames v1.5.2 + AndroidSimClock, CustomTpsTracker, and MidStepSpawnSync.", "Настройки встроенного движка Click Between Frames (от syzzi) с нашими исправлениями точности под Android.\n\nСовет: Держите включенными Фикс точности на Android и Фикс Spawn-триггеров. Вы можете отключить CBF в любой момент ради 100% ванильной физики без метки.\n\nТехнически: Основан на syzzi/Click-Between-Frames v1.5.2 + AndroidSimClock, CustomTpsTracker и MidStepSpawnSync." },
    { "Measures your real touchscreen polling rate (Hz) and touch delivery delay over 5 seconds, then suggests a safe Input Window.\n\nHow to use: Open the test, touch the dark area, and slide your finger smoothly without lifting for 5 seconds. Enter the suggested Input Window in the CBF tab if needed.\n\nTechnical: Records up to 65536 MotionEvent samples inside BmiTouchBridge (getEventTimeNanos on API 34+, 1 ms on API 26-33).", "Измеряет реальную частоту опроса вашего экрана (Гц) и задержку доставки касания за 5 секунд, после чего подсказывает подходящее Окно ввода.\n\nКак пройти: Нажмите запуск, коснитесь темной области и плавно водите пальцем 5 секунд, не отрывая его. При желании перенесите рекомендованное значение во вкладку CBF.\n\nТехнически: Записывает до 65536 сэмплов MotionEvent в BmiTouchBridge (getEventTimeNanos на API 34+, 1 мс на API 26-33)." },
    { "Automatically sends exact test clicks inside an open wave level (do not touch the screen while the test runs) to check input precision and frame stability.\n\n1P and 2P modes:\n- 1P: Tests a single wave on level 154686609.\n- 2P: Tests two-player Dual Wave on level 154880959 (50% simultaneous clicks + 50% alternating multitouch) and checks Player 1 and Player 2 separately. Keep 'Flip 2-Player Controls' OFF in GD settings for UI-Thread 2P.\n\nDelivery modes:\n- UI Pipeline (Rec): Passes through Android's real touch pipeline. Because Android's synthetic touch API uses whole milliseconds, presets round cleanly to 37/37, 25/25 (exact 240 TPS), and 7/7 ms.\n- Ideal (0 ms): Sends clicks directly to the game engine (nanosecond precision on Android 14+) to test pure physics timing.\n\nImportant: The test evaluates real click accuracy strictly - with CBF OFF or Click on Steps on non-240 presets, a 2-4 ms spread is expected and shown honestly as a warning.\n\nTechnical: Measures wave leg duration (dx / vx) and peak scatter directly from HardStreak::addPoint (1 block = 30 units). 2P UI mode uses Android ACTION_POINTER_DOWN/UP multitouch.", "Автоматически подает эталонные нажатия в открытом коридоре волны (не касайтесь экрана во время теста) и проверяет точность ввода и стабильность кадров.\n\nРежимы 1P и 2P:\n- 1P: Проверяет обычную волну одного игрока (уровень 154686609).\n- 2P: Проверяет режим двух игроков (уровень 154880959, 50% синхронных нажатий + 50% в противофазе) и отдельно замеряет Игрока 1 и Игрока 2. Для UI-потока в 2P держите опцию GD 'Flip 2-Player Controls' выключенной.\n\nРежимы подачи:\n- UI-поток (рек.): Проходит через реальный конвейер касаний Android. Из-за ограничения API на целые миллисекунды пресеты округляются до 37/37, 25/25 (ровно под 240 TPS) и 7/7 мс.\n- Идеал (0 мс): Подает клики напрямую в движок игры (точность 1 нс на Android 14+) для проверки чистой математики физики.\n\nВажно: Тест строгий и оценивает реальную точность кликов без скидок - при выключенном CBF или в режиме Click on Steps на некратных пресетах разброс 2-4 мс является физическим следствием 240 TPS.\n\nТехнически: Измеряет длительность отрезков волны (dx / vx) и разброс пиков по HardStreak::addPoint (1 блок = 30 ед.). В 2P UI-режиме использует мультитач ACTION_POINTER_DOWN/UP." },
    { "Creates a full technical report with device info, settings, subsystem states, and your latest test results for bug reports or troubleshooting.\n\nExport: Copy Report puts the text in your clipboard; Save .txt saves a file to your chosen folder.\n\nTechnical: Save .txt uses Android SAF via Geode file::pick; test summaries are also written to the Geode log.", "Собирает подробный технический отчет с моделью устройства, настройками, статусом подсистем и результатами всех пройденных тестов.\n\nЭкспорт: Копировать отчет - в буфер обмена; Сохранить .txt - выбор папки через системное окно Android.\n\nТехнически: Сохранение использует Android SAF (Geode file::pick); итоги тестов дополнительно пишутся в лог Geode." },
    { "Custom TPS Value (0 = Auto)", "Значение TPS (0 = авто)" },
    { "0 / 30 - 10000", "0 / 30 - 10000" },
    { "Leave at 0 for automatic TPS detection, or type your exact external-mod TPS (30 - 10000) to lock from the very first frame.\n\nImportant: If your manual value does not match the game's real TPS, BMI will warn you on pause or exit.\n\nTechnical: Compares your manual value against measured processCommands steps per modifiedDelta.", "Оставьте 0 для автоопределения TPS или введите точное значение стороннего мода (30 - 10000) для фиксации с первого кадра.\n\nВажно: Если введенное вами значение не совпадет с реальным TPS игры, BMI предупредит вас на паузе или выходе.\n\nТехнически: Сверяет ручное значение с фактическим числом тиков processCommands на modifiedDelta." },
    { "BMI: Manual TPS (%.2f) != actual (%.2f). Check Auto mode", "BMI: ручной TPS (%.2f) != реальному (%.2f). Проверьте режим Авто" },
    { "BMI: Physics clock resynced %d times (check TPS / speedhack)", "BMI: рассинхрон часов физики (%d раз) - проверьте TPS / спидхак" },
    { "UI Pipeline (Rec)", "UI-поток (рек.)" },
    { "Other", "Прочее" },
    { "Other & Diagnostics", "Прочее и диагностика" },
    { "Warning notifications and diagnostic logging options.\n\nNote: Warning toasts never interrupt gameplay and only appear after pausing or exiting a level.", "Настройка предупреждающих уведомлений и подробных диагностических логов.\n\nПримечание: Предупреждения никогда не мешают во время игры и появляются только на паузе или выходе." },
    { "Notifications", "Уведомления" },
    { "Opens the list of warning toasts shown on pause or level exit. All warnings are enabled by default and can be toggled individually.\n\nNote: Notifications never appear during active gameplay.", "Открывает список предупреждающих уведомлений, которые показываются на паузе или при выходе из уровня. Вы можете отключить любое из них.\n\nПримечание: Уведомления никогда не мешают во время самой попытки." },
    { "Configure", "Настроить" },
    { "Notifications", "Уведомления" },
    { "Choose which warnings appear on pause or level exit.", "Выберите предупреждения, которые показываются на паузе или выходе." },
    { "Frame Sync Drift", "Сбой синхронизации кадров" },
    { "Warns if display sync drifted during your attempt.", "Предупреждает, если во время попытки сбилась синхронизация VSync." },
    { "Physics Clock Resyncs", "Рассинхрон часов физики" },
    { "Warns if the physics clock had to resync repeatedly (>= 5 times) in one attempt.", "Предупреждает, если часы физики часто пересинхронизировались (>= 5 раз за попытку)." },
    { "Manual Custom TPS Mismatch", "Несовпадение ручного TPS" },
    { "Warns if your manual TPS setting differs from the actual game TPS.", "Предупреждает, если введенный вами TPS отличается от реального TPS игры." },
    { "Hardware / Driver Fallback", "Откат аппаратных функций" },
    { "Warns if a display feature fell back to a safe mode due to GPU driver limits.", "Предупреждает, если аппаратная функция экрана перешла в запасной режим из-за драйвера." },
    { "Wave", "Волна" },
    { "Live", "Live" },
    { "Sensor", "Сенсор" },
    { "Help", "Справка" },
    { "37 / 37", "37 / 37" },
    { "25 / 25 (240)", "25 / 25 (240)" },
    { "7 / 7", "7 / 7" },
    { "Live Gameplay Test", "Live-тест реальной игры" },
    { "Records your real gameplay until you pause or exit the level.", "Записывает вашу реальную игру до паузы или выхода из уровня." },
    { "Official Test Level List (ID: 2822551)", "Список тестовых уровней (ID: 2822551)" },
    { "All specialized test levels (Wave, 2-Player, Timewarp, smoothness checks) are collected in one list. Copy the ID below and search in Geometry Dash -> Lists.", "Все тестовые уровни (волна, 2-Player, Timewarp, проверка плавности) собраны в одном списке. Скопируйте ID ниже и откройте Geometry Dash -> Lists." },
    { "1. Wave Test (Automatic Clicks)", "1. Волна (автоматический тест)" },
    { "Sends exact test clicks on a flat wave level (1P or 2P) to check click accuracy, wave stability, and frame pacing without human error.", "Подает эталонные клики на ровном уровне волны (1P или 2P), чтобы проверить точность ввода, ровность волны и стабильность кадров без влияния человеческого фактора." },
    { "2. Live Test (Your Real Gameplay)", "2. Live (ваша реальная игра)" },
    { "Records your actual play on any level until pause: real FPS, drops, touch or keyboard response delay, live wave click accuracy, and a suggested VSync Safety Margin.", "Записывает вашу обычную игру на любом уровне до паузы: реальный FPS и просадки, задержку касания или клавиатуры, точность ваших кликов на волне и совет по запасу VSync." },
    { "3. Sensor Test (5s Screen Check)", "3. Сенсор (проверка экрана за 5 с)" },
    { "No level needed. Slide your finger for 5 seconds to check your screen's polling rate (Hz), touch delay, and recommended Input Window.", "Не требует входа в уровень. Водите пальцем 5 секунд, чтобы узнать частоту опроса сенсора (Гц), задержку касания и рекомендуемое Окно ввода." },
    { "10s", "10 с" },
    { "20s", "20 с" },
    { "30s", "30 с" },
    { "Until Pause", "До паузы" },
    { "Start Live Test", "Начать Live-тест" },
    { "Cancel Test", "Отменить тест" },
    { "Apply Margin", "Применить запас" },
    { "Live test ready! Play any level - recording stops when you pause or exit.", "Live-тест готов! Играйте любой уровень - запись остановится на паузе или выходе." },
    { "Live test recorded! Open BMI -> Tests -> Live to view results.", "Live-тест записан! Откройте BMI -> Тесты -> Live." },
    { "VSync Safety Margin set to ", "Запас синхронизации установлен: " },
    { "READY: Enter any level or unpause. Recording runs until you pause or exit.", "ГОТОВ: зайдите в любой уровень или снимите паузу. Запись идет до паузы или выхода." },
    { "Recording: %.1f s of play | clicks: %d", "Запись: %.1f с игры | кликов: %d" },
    { "Recording: %.1f s of play | clicks: %d", "Запись: %.1f с игры | кликов: %d" },
    { "Player died - timer paused, resumes automatically on respawn.", "Смерть - таймер на паузе, продолжится после респауна." },
    { "check that motion looks smooth without micro-stutters.", "проверьте на глаз, что нет микрофризов." },
    { "Records your real gameplay on any level until you pause or exit. Works with finger taps as well as external keyboards, SayoDevice, or triggers.\n\nWhat it checks:\n- Frames & VSync Margin: Real average FPS, drops, VSync misses, and a suggested VSync Safety Margin matched to your level's actual load.\n- Real Input Delay: Detects if your input sends nanosecond, 1 ms, or missing timestamps, and measures real touch-to-screen response.\n- Live Wave Accuracy: Whenever you fly a steady wave section (any speed, big or mini, including gravity portals), compares your real clicks to the wave trail.\n\nImportant: If you die, the timer simply pauses and resumes after respawn so you can test hard levels naturally. Full technical metrics are always included in Copy Report / Save .txt.\n\nTechnical: Samples live VSync Anchor frame work (Work p50/p99), BmiTouchBridge DOWN/UP Kernel -> UI delay, SimClock clamps/resyncs, and HardStreak::addPoint leg durations.", "Записывает вашу реальную игру на любом уровне до паузы или выхода. Работает с касаниями экрана, а также с внешними клавиатурами, SayoDevice и триггерами.\n\nЧто проверяется:\n- Кадры и запас VSync: Реальный средний FPS, просадки, пропуски VSync и рекомендуемый Запас синхронизации под реальную нагрузку этого уровня.\n- Живой ввод: Определяет точность меток (наносекунды, 1 мс или отсутствуют у внешней клавиатуры) и измеряет реальную задержку от касания до экрана.\n- Точность на волне: Если вы летите ровный участок волны (любая скорость, большая или мини-волна, с порталами гравитации), сравнивает ваши клики с реальным следом волны.\n\nВажно: При смерти таймер ставится на паузу и автоматически продолжается после респауна - можно спокойно тестировать сложные уровни. Полные инженерные цифры всегда есть в Копировать отчет / Сохранить .txt.\n\nТехнически: Собирает время работы кадров из VSync Anchor (Work p50/p99), задержку DOWN/UP из BmiTouchBridge, обрезки/ресинки SimClock и отрезки HardStreak::addPoint." },
    { "1P", "1P" },
    { "2P", "2P" },
    { "Play any level naturally - recording runs until you pause or exit.", "Играйте любой уровень как обычно - запись идет до паузы или выхода." }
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
        return Mod::get()->expandSpriteName("bmi-ru-gold.fnt");
    }
    return "goldFont.fnt";
}

std::string buttonFont() {
    if (getLang() == Lang::RU) {
        return Mod::get()->expandSpriteName("bmi-ru-big.fnt");
    }
    return "bigFont.fnt";
}

std::string bodyFont() {
    if (getLang() == Lang::RU) {
        return Mod::get()->expandSpriteName("bmi-ru-body.fnt");
    }
    return "chatFont.fnt";
}

float headerFontMul() {
    return (getLang() == Lang::RU) ? 1.06f : 1.0f;
}

float buttonFontMul() {
    return (getLang() == Lang::RU) ? 1.05f : 1.0f;
}

float bodyFontMul() {
    // Boost EN chatFont.fnt so it matches RU bmi-ru-body.fnt visual readability
    return (getLang() == Lang::RU) ? 1.06f : 1.32f;
}

const char* tr(StrKey key) {
    ensureLangLoaded();
    const auto idx = static_cast<size_t>(key);
    if (idx >= kStrings.size()) return "";
    const char* s = (g_lang == Lang::RU) ? kStrings[idx].ru : kStrings[idx].en;
    return s ? s : (kStrings[idx].en ? kStrings[idx].en : "");
}

const char* trSubsystem(bmi::core::SubsystemId id) {
    if (getLang() == Lang::EN) return bmi::core::subsystemName(id);
    switch (id) {
        case bmi::core::SubsystemId::EglAsyncSwap:    return "Отключение системного VSync";
        case bmi::core::SubsystemId::PostSwapHook:    return "Ограничитель FPS без задержки";
        case bmi::core::SubsystemId::DisplayMonitor:  return "Монитор частоты экрана";
        case bmi::core::SubsystemId::VsyncAnchor:     return "Синхронизация с экраном (VSync)";
        case bmi::core::SubsystemId::UnbufferedTouch: return "Быстрый прямой ввод";
        case bmi::core::SubsystemId::TouchTimestamps: return "Точные метки касаний";
        case bmi::core::SubsystemId::TouchBridge:     return "Мост касаний и фильтр сдвига";
        case bmi::core::SubsystemId::AdpfHint:        return "Ускорение производительности CPU";
        case bmi::core::SubsystemId::SpawnSyncHook:   return "Фикс Spawn-триггеров";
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
