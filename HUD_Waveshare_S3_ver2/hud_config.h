/*
  hud_config.h — настройки сборки HUD
*/
#ifndef HUD_CONFIG_H
#define HUD_CONFIG_H

/* Версия прошивки: MAJOR.MINOR.PATCH. MAJOR растёт при несовместимых изменениях (формат/логика базы камер, оповещений) и при появлении новой платформы автомобиля. */
#define HUD_PROJECT_NAME "HUD_Waveshare_S3_ver2"
#define HUD_FW_VERSION "1.4.11"

/* ---- Источник данных ----
   HUD_SRC_BLE  — сырые CAN-кадры от сниффера / BLE-гейта по BLE (протокол ACL)
   HUD_SRC_TWAI — свой трансивер CAN Pal (TJA1051T/3) прямо на шине машины (I-CAN на MLB-Evo, Comfort CAN на MQB),
                  встроенный контроллер TWAI в режиме LISTEN_ONLY
   HUD_SRC_FAKE — встроенный генератор кадров, для проверки без машины
   HUD_SRC_AUTO — работают оба: если по своему трансиверу (TWAI) идут кадры —
                  используется он, BLE отключается; нет кадров по CAN дольше
                  HUD_AUTO_CAN_HOLD_MS — используется BLE от сниффера / гейта
   Декодер и экран одни и те же, меняется только откуда приходят кадры. */
#define HUD_SRC_BLE          0
#define HUD_SRC_TWAI         1
#define HUD_SRC_FAKE         2
#define HUD_SRC_AUTO         3

/* ---- Платформа автомобиля (карта CAN-сигналов) ----
   HUD_PLATFORM_MLB_EVO — Audi A4 B9 и другие MLB-Evo (I-CAN, 500 кбит/с), по умолчанию.
   HUD_PLATFORM_MQB     — VAG MQB, подключение к Comfort CAN (проверено только на Skoda Octavia A7 до рестайлинга с Virtual Cockpit):
                          ACC берётся из 0x30C; кадров ACC_12/ACC_14, ACC_15 и колёсика 0x64F на шине нет.
   Выбор: здесь или флагом сборки -DHUD_PLATFORM=HUD_PLATFORM_MQB. Без явного выбора сборка идёт как A4. */
#define HUD_PLATFORM_MLB_EVO 1
#define HUD_PLATFORM_MQB     2
/* ВНИМАНИЕ: по умолчанию выбрана MLB-Evo (Audi A4 B9 и родственные). Если у вас MQB (Octavia A7, Golf 7 и др.),
   замените значение на HUD_PLATFORM_MQB — иначе ACC, подсветка и часть сигналов не заработают:
   на MQB другие кадры ACC, а колёсика подсветки и pre sense на шине нет.
   Please note: the default is MLB-Evo (Audi A4 B9). On an MQB car set HUD_PLATFORM_MQB, or ACC will not work. */
#ifndef HUD_PLATFORM
#define HUD_PLATFORM         HUD_PLATFORM_MLB_EVO   /* ← по умолчанию MLB-Evo / default: MLB-Evo */
#endif
#define HUD_DATA_SOURCE      HUD_SRC_AUTO
#define HUD_AUTO_CAN_HOLD_MS 1000   /* AUTO: столько без кадров по CAN — переходим на BLE */

/* BLE-защита: код доступа задаётся в secrets.h (шаблон secrets.example.h).
   Столько неудач сопряжения подряд — на экране подсказка «сопряжение не принято» */
#define HUD_BLE_PAIR_MSG_AFTER 3

/* ---- TWAI (для HUD_SRC_TWAI и HUD_SRC_AUTO) ----
   Пины по таблице GPIO платы Waveshare ESP32-S3-Touch-LCD-3.49: GPIO1 и GPIO2
   выведены на разъём и не заняты ничем (LCD, SD, IMU/RTC, I2S, UART).
   RX CAN Pal -> GPIO1, TX CAN Pal -> GPIO2 (TWAI TX). В LISTEN_ONLY контроллер
   держит TX в рецессиве, передатчик трансивера выключен пином SLNT (на 3V3).
   TX на CAN Pal в воздухе не оставлять: не на каждом модуле он гарантированно
   остаётся рецессивным, и тогда шина не принимается. */
#define HUD_CAN_RX_PIN       1
#define HUD_CAN_TX_PIN       2
#define HUD_CAN_BITRATE_K    500    /* I-CAN MLB-Evo — 500 кбит/с */

/* совместимость со старым переключателем */
#ifdef HUD_FAKE_FRAMES
#if HUD_FAKE_FRAMES
#undef  HUD_DATA_SOURCE
#define HUD_DATA_SOURCE      HUD_SRC_FAKE
#endif
#endif

/* 1 = мигать строго по биту *_Kombi_Takt (фаза как на приборке).
   0 = бит такта используется только как признак "поворотник включён",
       мигаем своим таймером 500/500 мс (на случай рваного такта по BLE). */
#define HUD_BLINK_FROM_TAKT  1

/* Имя сниффера в эфире */
#define HUD_SNIFFER_NAME     "S3-CAN-Sniffer"

/* Lane Assist: LDW_02 0x397 (~80 мс). В ACL — интервал, а не onchange:
   при onchange стабильное состояние не присылается, и значок гас бы по таймауту. */
#define LKA_MIN_INTERVAL_MS  500

/* ---- Яркость подсветки дисплея (0..255): освещённость x колёсико ----
   Два входа, оба от машины:
     освещённость — датчик RLS_01: LS_Helligkeit_FW (до 6126 лк), выше — по
       RLS_Vorfeldhelligkeit_Boost (до ~30000 лк на прямом солнце);
     колёсико подсветки — BCM1_04.BCM1_Stellgroesse_Kl_58s (1..100).
   Четыре угла — подсветка при минимальной / максимальной освещённости и колёсике
   на минимуме / максимуме; между углами — плавно (по освещённости — логарифмически,
   как видит глаз; по колёсику — линейно). Ниже 90 экран не виден. */
#define HUD_BR_DARK_WHEEL_MIN     90     /* темно,  колёсико на минимуме  */
#define HUD_BR_DARK_WHEEL_MAX     110    /* темно,  колёсико на максимуме */
#define HUD_BR_BRIGHT_WHEEL_MIN   200    /* солнце, колёсико на минимуме  */
#define HUD_BR_BRIGHT_WHEEL_MAX   255    /* солнце, колёсико на максимуме */
#define HUD_LIGHT_LUX_DARK        0      /* «минимальная освещённость», лк  */
#define HUD_LIGHT_LUX_BRIGHT      30000  /* «максимальная» — прямое солнце, лк */
#define HUD_WHEEL_DEFAULT         100    /* колёсико, пока его положение не пришло, % */
#define HUD_BRIGHT_NO_DATA    170    /* пока нет данных о яркости (и без связи)       */
#define HUD_BRIGHT_STEP       4      /* плавность: шаг изменения за 50 мс             */

/* ---- Запасной датчик света: фоторезистор на GPIO5 (ADC1) ----
   Схема: фоторезистор 3V3 — GPIO5, резистор 10 кОм GPIO5 — GND, 100 нФ GPIO5 — GND.
   Используется, когда нет данных RLS_01 по CAN. Включается и калибруется из меню
   (Прочее → Датчик: закрыть датчик → «Темно», посветить фонариком → «Светло»). */
#define HUD_LDR_PIN           5      /* вход АЦП (только ADC1: GPIO1…10)               */
#define HUD_LDR_ON            0      /* первый запуск: 1 — датчик включён              */
#define HUD_LDR_DARK_MV       150    /* калибровка по умолчанию: «темно», мВ           */
#define HUD_LDR_BRIGHT_MV     2500   /* …и «светло», мВ                                */
#define HUD_LDR_MIN_SPAN_MV   300    /* минимальная разница «светло»−«темно» при калибровке, мВ */

/* ---- Обновление прошивки по Wi-Fi (OTA) ----
   Удержите BOOT HUD_OTA_HOLD_MS на стоящей машине: HUD перезагрузится в режим
   обновления (точка доступа Wi-Fi + страница http://192.168.4.1). Нужна таблица
   разделов с двумя приложениями — Инструменты → Partition Scheme →
   «16M Flash (3MB APP/9.9MB FATFS)». Пароль точки — HUD_OTA_PASS в secrets.h. */
#define HUD_OTA_BTN_PIN       0          /* кнопка BOOT (GPIO0)                              */
#define HUD_OTA_HOLD_MS       1500       /* сколько держать BOOT                              */
#define HUD_OTA_SSID          "HUD-Update"
#define HUD_OTA_TIMEOUT_MS    300000     /* режим обновления сам закрывается через 5 мин без загрузки */

/* ---- Язык и единицы ----
   Значения для самого первого запуска; дальше — из меню (сохраняются в NVS). */
#define HUD_LANG_RU    0
#define HUD_LANG_EN    1
#define HUD_UNITS_KM   0     /* км/ч, км, м                               */
#define HUD_UNITS_MI   1     /* mph, mi, ft (скорость ACC/лимитера тоже)  */

#define HUD_LANG       HUD_LANG_RU
#define HUD_UNITS      HUD_UNITS_KM

/* ---- Звук (кодек ES8311 + усилитель на плате) ----
   Играет в своей задаче, от отрисовки не зависит. Звуки — tools/sounds/,
   пересборка: python tools/make_sounds.py */
#define HUD_SOUND_ENABLE           1     /* 0 — звук полностью выключен (кодек не трогается) */
#define HUD_SOUND_STARTUP          1     /* стартовый звук при включении                     */
#define HUD_SOUND_STARTUP_DELAY_MS 300   /* пауза после запуска перед стартовым звуком        */
#define HUD_SOUND_VOLUME           25    /* громкость 0..100                                  */

/* Левостороннее движение: зеркальные кольца и развороты. */
#define HUD_LEFT_HAND_TRAFFIC 0

/* ---- Знаки ограничения и превышение ----
   Основной знак: PSD явный знак (прогноз маршрута MIB, 0x462-0x464) -> VZE_01
   -> PSD «по правилам». PSD работает и тогда, когда приборка знаков не показывает. */
#define HUD_PSD_LIMITS            1      /* знаки PSD при первом запуске (дальше — меню)      */
#define HUD_VZE_SIGNS             1      /* знаки VZE_01 при первом запуске (дальше — меню)   */
#define HUD_PSD_LEGAL_DELAY_MS    1000   /* задержка смены «явный знак» -> «по правилам»      */
#define HUD_SIGN_CYCLE_MS         1000   /* несколько знаков — по очереди, каждый столько мс  */
/* ---- Камеры фиксации скорости (GNSS машины из I-CAN: NavPos_01 0x486, NavData_01 0x484) ----
   Нужен файл базы cams.bin (tools/gen_cams.py) во флеше, раздел FATFS: заливается со
   страницы режима обновления (удержание BOOT -> http://192.168.4.1 -> «База камер»).
   Нет файла или нет раздела FATFS — функция молча не работает.
   Камера занимает место дорожного знака. Рядом показывается расстояние.
   В меню (основной экран) — кнопки «Камеры» и «Сигнал камер» (вкл/выкл); значения ниже — для первого запуска. */
#define HUD_CAMS                  1
#define HUD_CAMS_ON               1      /* камеры показываются при первом запуске (дальше — меню) */
#define HUD_CAM_TYPE_MASK         0x001  /* какие типы камер: бит = индекс типа в cams.bin.
                                            0 = код 510 (стационарные камеры), 8 = 760 (посты ДПС);
                                            остальные не расшифрованы (см. tools/gen_cams.py)  */
#define HUD_CAM_AHEAD_S           12     /* окно оповещения: секунд хода...                    */
#define HUD_CAM_MIN_M             200    /* ...но не меньше, м                                 */
#define HUD_CAM_MAX_M             600    /* ...и не больше, м                                  */
#define HUD_CAM_CROSS_M           22     /* допуск от оси движения, м                          */
#define HUD_CAM_DIR_DEG           35     /* допуск по направлению камеры, °                    */
#define HUD_CAM_MIN_SPEED_KMH     15     /* ниже — не оповещаем (курс GNSS неточен)            */
#define HUD_CAM_MAX_HDOP_X10      40     /* HDOP хуже 4.0 — позиции не верим                   */
#define HUD_CAM_BEEP              1      /* один сигнал при появлении камеры, если скорость выше её лимита
                                            (при первом запуске; дальше — кнопка «Сигнал камер») */
#define HUD_CAM_OVERSPEED_M       250    /* ближе — лимит камеры участвует в красной обводке скорости */
/* Допуск превышения, км/ч. Обводка цифр скорости начинает проявляться при
   превышении HUD_OVERSPEED_START % допуска и становится полностью красной
   на 100 % (по умолчанию: 15 км/ч сверх знака — появляется, 20 — красная). */
#ifndef HUD_TANK_L
#define HUD_TANK_L 54  /* объём бака в литрах для расчёта долива */
#endif

#define HUD_OVERSPEED_TOL_KMH     20
#define HUD_OVERSPEED_START       75     /* % допуска */
/* Знак ограничения мигает розовым, пока приборка предупреждает о превышении знака
   (VZE_Warnung_Verkehrszeichen_1) — повторяет мигающий знак с «!» на приборке.
   1 — мигает (по умолчанию), 0 — знак остаётся белым. */
#define HUD_SIGN_WARN_FLASH       1
/* ---- Side Assist (SWA_01, 0x30F) ----
   Полоски полос на значке ассистентов — красные, даже если Lane Assist и ACC
   выключены: машина в мёртвой зоне — полоска горит, попытка перестроения
   (поворотник при машине сбоку) — мигает и HUD пикает. */
#define HUD_SWA               1
#define HUD_SWA_BEEP          1      /* пикать при предупреждении                    */
#define HUD_SWA_BEEP_REPEAT_MS 1200  /* пока предупреждение держится — повторять    */

/* ---- Тачскрин и меню настроек ----
   Одиночное касание — режим крупной скорости с сохранением раскладки. Двойное касание — меню: язык, единицы, источник знаков (VZE / PSD),
   остальные параметры. Настройки меню сохраняются во флеше (NVS);
   значения HUD_LANG / HUD_UNITS / HUD_PSD_LIMITS / HUD_SOUND_VOLUME / HUD_OVERSPEED_TOL_KMH — только для
   самого первого запуска. Меню открывается по «касание + отпускание», поэтому
   залипшее касание его не открывает. 0 — тач не опрашивается, меню нет. */
#define HUD_TOUCH_ENABLE      1
#define HUD_MENU_TIMEOUT_MS   10000  /* меню закрывается само через 10 с без касаний */
#define HUD_DOUBLE_TAP_MS     400    /* окно для второго касания, мс                   */
#define HUD_MENU_ONLY_STOPPED 1      /* безопасность: меню только на стоящей машине;
                                        тронулись — открытое меню закрывается          */
#define HUD_MENU_MAX_KMH      0      /* «стоит» — скорость не больше этой, км/ч        */

/* ---- Журналы в Serial по типам: 1 — печатать, 0 — нет ---- */
#define HUD_LOG_BLE    1   /* [BLE]  подключение к снифферу, запись и проверка ACL, ошибки   */
#define HUD_LOG_TWAI   0   /* [TWAI] запуск контроллера, ошибки, восстановление шины        */
#define HUD_LOG_SRC    1   /* [src]  какой источник сейчас используется (AUTO)              */
#define HUD_LOG_STAT   0   /* [BLE]/[TWAI] раз в 10 с: кадров, потери, макс. пауза скорости   */
#define HUD_PERF_LOG   0   /* [perf] раз в HUD_PERF_LOG_MS: сколько раз LVGL перерисовал экран, время отрисовки+вывода, глубина очереди CAN */
#define HUD_PERF_LOG_MS 5000
#define HUD_LOG_FUEL   0   /* [FUEL][TWAI] диагностика объёма долива раз в 10 с */
#define HUD_LOG_CAN    0   /* [CAN]  раз в 10 с: счётчики и последние данные по каждому ID    */
#define HUD_LOG_DIM    0   /* [dim]  раз в 10 с: данные Dimmung_01 и выставленная подсветка   */
#define HUD_LOG_BAP    0   /* [nav]/[bap] смена манёвра, неизвестные коды, прочие функции навигации */
#define HUD_LOG_MEM    1   /* [mem]  раз в 10 с: память LVGL/кучи и запас стека задачи LVGL (поиск утечек и причин перезагрузки) */
#define HUD_LOG_HUD    1   /* [hud]  построение экрана, пропадание скорости по таймауту       */
#define HUD_LOG_LVGL   1   /* [LVGL] сообщения LVGL (нужен ещё LV_USE_LOG 1 в lv_conf.h)      */

#endif
