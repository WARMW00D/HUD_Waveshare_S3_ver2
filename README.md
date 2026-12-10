# HUD_Waveshare_S3_ver2

Firmware **1.4.11** for the Waveshare ESP32-S3-Touch-LCD-3.49 V2. The default platform is the Audi A4 B9 (MLB-Evo, I-CAN). For MQB (Comfort CAN), select `HUD_PLATFORM_MQB` in `hud_config.h`.

[Русская версия](README_ru.md)

The HUD receives vehicle data **directly over CAN through its own transceiver** or **over BLE from an external CAN sniffer or gateway**. [Data source settings](#data-sources).

## 640×172 display

The HUD shows the upcoming maneuver as an anti-aliased white arrow. Gray marks the other branches and the rest of the roundabout. OffRoad uses a directional arrow based on BAP `Direction`. When several lanes are available, a row of smaller arrows shows recommended directions in white and alternatives in gray. The distance appears beside the maneuver when the lane row is visible.

Lane guidance stays visible if BAP sends the lane layout only once or repeats the same maneuver description. Explicit cancellation or a navigation reset clears the lane row. When the maneuver changes, the HUD clears the previous layout and can retain new lane guidance that arrived just before the new maneuver description.

If the HUD cannot draw the active maneuver, it shows a driving instruction in the arrow area in the street-name font. Long instructions scroll horizontally. Distance and lane guidance remain visible when available. If the maneuver direction is missing, the HUD tells the driver to follow the navigator.

When BAP sends a follow-up maneuver, a small white arrow appears to the right of the distance. The arrow matches the height of the distance digits in both modes. In full-height speed mode, lane guidance sits above the distance.

### Standard mode

- Left side. Maneuver arrow, distance, next street and lane guidance.
- Center. Vehicle speed and its unit. The speed-limit sign is centered below the digits. A camera alert shows the camera icon and distance. A red outline indicates excess speed.
- Right side. ACC, Lane Assist, speed limiter and Side Assist. Lane Assist lines remain visible with the limiter active. The assistant panel uses the outlined cars and radar arcs from version 1.1.4. During an ACC distance warning, the lead car outline turns red.
- Turn indicators are green and hazards are red. Pre sense and open doors, hood or tailgate occupy the navigation area. Brightness follows ambient light and the vehicle dimmer.

### Full-height speed mode

Tap the display once at any speed to switch modes. The HUD stores the selected layout in NVS and restores it at startup. In the Windows simulator, click the HUD display once.

- Left side. Maneuver arrow, distance and lane guidance.
- Center. Speed digits fill the display height, with a red outline for excess speed. The speed unit, sign and camera icon are hidden.
- Right side. ACC, Lane Assist, speed limiter and Side Assist fit within 135 px.
- Camera audio alerts remain available when cameras and their alerts are enabled. The active camera limit continues to affect the red outline.

### Side Assist

Under **Side Assist** in settings, select **Triangles** or **Gradient**. In the gradient mode, the edge on the side where a vehicle is detected glows red and fades toward the center. The corresponding edge flashes during a warning. The HUD remembers the selection and defaults to triangles. In standard mode the triangles sit closer to the lane lines, with a visible gap.

## Fuel to fill up

At a standstill the HUD shows a gray fuel pump and the estimated amount to fill up in liters. The readout is to the left of the speed, on the same baseline and in the same font as the speed unit. The calculation uses the cluster fuel level and `HUD_TANK_L` (54 L by default) in `hud_config.h`.

![Refill readout at a standstill](preview/hud-1.4.9-refill.png)

On MLB-Evo the fuel level comes from the instrument cluster via `Kombi_03` (`0x6B8`). If this value is unavailable, the HUD uses a fresh BAP_BC fuel level when available.

## Lane guidance when a follow-up maneuver becomes active

Lane guidance remains visible when “continue straight, then turn” changes to the same turn as the active maneuver. An explicit lane-guidance cancellation or a route reset still clears the lanes.

![Eight lanes remain visible after the right turn becomes active](preview/hud-1.4.8-lane-handoff.png)

## Follow-up maneuver in 1.4.7

![Follow-up turn after the distance](preview/hud-1.4.7-next-maneuver.png)

![Follow-up turn in full-height speed mode](preview/hud-1.4.7-next-maneuver-compact.png)

## Simulator screenshots for 1.4.5

The 640×172 screenshots show replay from the October 18 and November 21 CAN logs alongside demonstration scenes. Street names are hidden in the replay screenshots.

![Right turn and a centered speed-limit sign](preview/hud-1.4.5-turn.png)

![Five lanes before a maneuver, with the recommended lane highlighted in white](preview/hud-1.4.5-five-lanes.png)

![Active ACC, green lanes and Side Assist triangles](preview/hud-1.4.5-triangle-assist.png)

![Roundabout with lane guidance](preview/hud-1.4.5-roundabout.png)

![Full-height speed mode with a roundabout, three lanes and a right-side Side Assist indicator](preview/hud-1.4.5-full-speed-replay.png)

![Full-height speed mode and left-side Side Assist gradient](preview/hud-1.4.5-full-speed.png)

![U-turn](preview/hud-1.4.5-uturn.png)

![Exit](preview/hud-1.4.5-exit.png)

![OffRoad direction arrow](preview/hud-1.4.5-offroad.png)

![Text guidance in standard mode](preview/hud-1.4.5-fallback-standard.png)

![Text guidance in full-height speed mode](preview/hud-1.4.5-fallback-compact.png)

![Speed camera, distance to it and red overspeed outline](preview/hud-1.4.5-camera.png)

![Red lead-vehicle outline during an ACC warning](preview/hud-1.4.5-acc-warning.png)

![Open driver door and hood](preview/hud-1.4.5-open-panels.png)

## Settings menu

Double-tap while stationary. The first page contains volume, overspeed margin, VZE signs, PSD limits, cameras and camera alerts. The second page has language, km/miles, light sensor calibration and the firmware version. Settings are stored in NVS.

## Data sources

```mermaid
flowchart LR
    CAN["Vehicle CAN bus"] --> PAL["Transceiver on the HUD"]
    CAN --> GW["External sniffer or gateway"]
    PAL -->|TWAI| HUD["HUD decoder"]
    GW -->|BLE| HUD
```

Set `HUD_DATA_SOURCE` in [`hud_config.h`](HUD_Waveshare_S3_ver2/hud_config.h) before building.

| Value | How the HUD receives data |
|---|---|
| `HUD_SRC_TWAI` | Directly from the vehicle bus through a transceiver wired to the HUD, such as the Adafruit CAN Pal. The display and transceiver are sufficient. [Transceiver wiring](#own-transceiver-adafruit-can-pal-5708-tja1051t3). |
| `HUD_SRC_BLE` | An external sniffer or gateway reads the vehicle CAN bus and sends filtered frames to the HUD over BLE. The HUD itself only needs a power connection. [Sniffer and BLE gateway](https://github.com/WARMW00D/esp32-CAN-sniffer-logger-screener). |
| `HUD_SRC_AUTO` **(default)** | Direct CAN takes priority. While frames arrive over TWAI, the HUD uses them and disconnects BLE. If local CAN traffic stops, the HUD connects to an available external sniffer or gateway over BLE. |
| `HUD_SRC_FAKE` | Built-in frame generator for bench testing. |

Both paths share the `can_decode_frame()` decoder. CAN reception on the vehicle is passive (`LISTEN_ONLY`). On each BLE connection, the HUD sends its ACL filter list again and the gateway forwards matching raw frames. Signal decoding and BAP reassembly take place on the HUD.

### Threads inside the HUD

| Where | What it does |
|---|---|
| TWAI task | Receives frames directly from the HUD transceiver and passes them to `can_decode_frame()` |
| `ble_can` task (core 1) | Scan, connect, write the ACL. The notify callback parses batches and calls `can_decode_frame()` |
| `can_decode.c` | Extracts signals and reassembles BAP into `HudData` under a `portMUX`, with a timestamp per field |
| LVGL task (core 0) | An `lv_timer` takes a `hud_data_snapshot()` every 50 ms and updates the widgets |
| `loop()` | Does nothing. **LVGL is touched only from the `lv_timer`**, otherwise the two cores race |

Freshness bits (`valid`) are computed from timeouts when the snapshot is taken. The current
time is read **inside** the critical section; otherwise a frame arriving on the other core
could produce a "negative" age and make a field flicker.

---

## Hardware

| Part | What |
|---|---|
| Display | Waveshare **ESP32-S3-Touch-LCD-3.49 V2**, 172×640, used in landscape as 640×172 |
| Own CAN transceiver | Adafruit CAN Pal (5708, TJA1051T/3) — for a direct CAN connection at the HUD |
| Sniffer | ESP32-S3 (Super Mini or WROOM) + TJA1051T/3 transceiver, sniffer firmware **2.6.0+** (ACL protocol) — [esp32-CAN-sniffer-logger-screener](https://github.com/WARMW00D/esp32-CAN-sniffer-logger-screener) |
| BLE gateway | Simplified HUD-only version of the sniffer: ESP32-S3 Super Mini + TJA1051T/3, no SD or RTC, powered from ACC. Same BLE protocol — described in the same [repository](https://github.com/WARMW00D/esp32-CAN-sniffer-logger-screener) |
| Power | DC-DC 12 V → 5 V (3 A or more) from an ACC-switched line, through a 1–2 A fuse |
| Bench | Log player on ESP32-S3-WROOM CAM: replays a recorded log from SD over BLE with the same UUIDs and ACL as the sniffer |


### Own transceiver: Adafruit CAN Pal (5708, TJA1051T/3)

Source `HUD_SRC_TWAI`: the HUD listens to the car bus (I-CAN on MLB-Evo, Comfort CAN on MQB) itself with the built-in TWAI controller, no BLE gateway needed.

| CAN Pal | To | Why |
|---|---|---|
| **Vcc** | board 3V3 | the CAN Pal has its own 5 V charge pump for the transceiver |
| **GND** | board GND | |
| **RX** | **GPIO1** (`HUD_CAN_RX_PIN`) | the only data wire |
| **TX** | **GPIO2** (`HUD_CAN_TX_PIN`) | wire it; in `LISTEN_ONLY` the controller holds it recessive. Do not leave it floating |
| **SLNT** | **3V3** | TJA1051 transmitter disabled (silent mode) |
| **H / L** (terminal block) | CAN-H / CAN-L of the car bus (MLB-Evo **I-CAN**: CAN-H = purple wire, CAN-L = orange/brown; MQB **Comfort CAN**: CAN-H = orange/green, CAN-L = orange/brown) | twisted pair |
| middle terminal | not needed | it is already tied to the CAN Pal's own GND |
| **Termination** switch | **OFF** | the car bus is already terminated; an extra 120 Ω degrades it |

Two layers of protection against transmitting: `LISTEN_ONLY` mode and SLNT tied to 3V3 (the transceiver's transmitter is off).

The TWAI driver requires a TX pin (`HUD_CAN_TX_PIN` = **GPIO2**); in `LISTEN_ONLY` it always stays recessive. Connect it to the CAN Pal TX pin: a floating TX is not guaranteed to stay recessive on every module and can break reception.

Pin choice follows the board's GPIO table: used are LCD (9–14, 17, 18, 21, 42), SD (38–41), IMU/RTC/audio I²C (47, 48), I2S (6, 7, 15, 45, 46), battery (4), EXIO (8), SYS_OUT (16), USB (19, 20), UART0 (43, 44); strapping pins are 0, 3, 45, 46. Fully free: GPIO1, 2, 5. GPIO1 is the CAN RX, GPIO2 the TWAI TX; **GPIO5 (ADC1) is used by the optional photoresistor** (see below).

### Optional photoresistor (light sensor)

A backup light sensor for the case when `RLS_01` does not arrive over CAN (for example on the bench or with a different gateway). Build a divider: **LDR** between 3V3 and **GPIO5**, **10 kΩ** between GPIO5 and GND, **100 nF** from GPIO5 to GND. Any polarity works — the calibration works out the direction.

Switch on and calibrate in the menu: **More → Sensor**. Cover the sensor completely and tap "1", then shine a bright torch at it and tap "2", then "Save" (the sensor turns on automatically; if the difference is below `HUD_LDR_MIN_SPAN_MV` the calibration is rejected). The same panel has an on / off button. Calibration and the on / off state are stored in flash. Pin and defaults: `HUD_LDR_*` in `hud_config.h`. The reading is in mV (ADC1, 11 dB, 8-sample average, smoothed); light between "dark" and "bright" is mapped linearly and then fed into the same logarithmic brightness formula as `RLS_01`.

![Photoresistor divider](schematic/HUD_light_sensor_divider_en.svg)

Russian version: [`schematic/HUD_light_sensor_divider_ru.svg`](schematic/HUD_light_sensor_divider_ru.svg).

### Wiring diagram

Power (12 V → 5 V DC-DC), CAN Pal, the optional light sensor and the display board:

![Wiring diagram](schematic/HUD_wiring_CAN_DCDC_en.svg)

Russian version: [`schematic/HUD_wiring_CAN_DCDC_ru.svg`](schematic/HUD_wiring_CAN_DCDC_ru.svg).
The CAN Pal TX wire goes to GPIO2 (`HUD_CAN_TX_PIN`).

### Case

A 3D-printable case is in [`case/`](case): `hud_front` and `hud_rear` as `.step` and `.stl`.
The USB port cut-out is shown in `case/hud_usb_port.png`.

![Case](case/hud_preview.png)

> **Tip:** remove all unnecessary LEDs from boards installed in the cabin — at night they
> reflect in the windscreen and are distracting.

---

## Building the firmware

### 1. Libraries

| Library | Version | Notes |
|---|---|---|
| ESP32 Arduino core | as used by the Waveshare example package | board settings per the Waveshare wiki for this model |
| **lvgl** | **8.x** (tested with 8.4.0) | via Library Manager |
| **NimBLE-Arduino** | **2.x** (API checked against 2.5.1) | 1.x has different callback signatures |
| SensorLib | from the Waveshare package | required by the BSP |

### 2. `lv_conf.h`

The sketch includes its own `lv_conf.h` next to `HUD_Waveshare_S3_ver2.ino`.
It is a minimal file: everything it does not mention takes the LVGL default. Critical settings in it:

- `LV_COLOR_16_SWAP 1` and `LV_COLOR_SCREEN_TRANSP 1` (panel byte order, transparency);
- `LV_MEM_SIZE` 96 KB in PSRAM: with 48 KB the pool runs out sporadically, and LVGL freezes the display until
  the watchdog reboots the board. Memory use is logged every 10 s as `[mem]` (`HUD_LOG_MEM`);
- `LV_USE_FONT_COMPRESSED 1` is **required**; `LV_ASSERT_HANDLER` is `esp_restart()` (fast reboot instead of a hang).

### 3. BSP

Based on `Arduino/examples/09_LVGL_V8_Test` from the Waveshare `ESP32-S3-Touch-LCD-3.49-V2`
archive. Changes compared to the example:

- `user_config.h`: `Rotated = USER_DISP_ROT_90` (landscape);
- `lvgl_port.c`: calls `build_hud_mockup()` instead of `lv_demo_widgets()`,
  `#include "demos/lv_demos.h"` removed.

### 4. Partition scheme (needed for OTA)

In the Arduino IDE: **Tools → Partition Scheme → "16M Flash (3MB APP/9.9MB FATFS)"** (two 3 MB application slots). Without two app slots OTA cannot work. Changing the scheme needs one flash over USB; the settings stored in flash (NVS) may be reset by it.

### 5. Build

Open `HUD_Waveshare_S3_ver2/HUD_Waveshare_S3_ver2.ino` in the Arduino IDE, select the board and port, build and
flash. Serial runs at 115200.

If you use the BLE source with pairing, first copy `HUD_Waveshare_S3_ver2/secrets.example.h` to `secrets.h` in the same folder and set `BLE_PASSKEY` (see the sniffer settings). Without `secrets.h` the sketch still builds; pairing protection is off.

---

### 6. Updating over Wi-Fi (OTA)

1. In the Arduino IDE: **Sketch → Export Compiled Binary**. Take the file `HUD_Waveshare_S3_ver2.ino.bin` from the sketch's `build` folder (not the `bootloader`, `partitions` or `merged` files).
2. Stop the car, hold **BOOT** on the HUD for 1.5 s (a beep, then a reboot). Pressing BOOT while driving is ignored.
3. On the HUD screen: Wi-Fi network `HUD-Update`, password and address. Connect a phone or a PC to this network and open `http://192.168.4.1` (the page also opens on any address, the HUD redirects to it).
4. Choose the `.bin`, press Upload. Progress is shown on the page and on the HUD. After a successful upload the HUD reboots into the new firmware.
5. To leave without updating: press BOOT again; update mode also closes itself after 5 minutes without an upload.

The Wi-Fi password is `HUD_OTA_PASS` from `secrets.h` (default `hud12345` — change it). In update mode CAN, BLE and sound are off, so it is only for the parked car. An interrupted upload does not break anything: the new image becomes active only after it is fully written, the old firmware stays. A wrong file (not a firmware image) is rejected by the updater.

### Logs from the SD card (on the same page)

If the board's SD card holds logs (`HUD_LOG_TO_SD 1`, `/logs/YYYY-MM-DD/log_HH_N.txt`), the update page has a **Logs** link (`http://192.168.4.1/logs`), the same way as on the sniffer portal: folders by date (newest first), expand a folder to see its files and sizes. A single file downloads by its link; tick folders and press **Download TAR** to get them as one archive, or **Delete selected** to remove the ticked folders with everything in them (with a confirmation, cannot be undone). The card is mounted by the page itself, so logging does not have to be on at that moment. Only paths of the form `/logs/YYYY-MM-DD[/file]` are accepted. Downloading keeps the update-mode timeout from running out.

### Camera database (`cams.bin`)

1. Recommended source: the open 7Ways+ extended+ base from openSpeedcam.net (`7Ways+_RU.txt`, `7Ways+_BL.txt`): `python3 tools/gen_cams.py 7Ways+_RU.txt 7Ways+_BL.txt -o cams.bin` (the direction is rotated by 180° automatically; false cameras on your route can be removed with `--exclude tools/cams_exclude.txt`, see [cams/ru/README.md](cams/ru/README.md)). Alternatively download the camera list from speedcamonline.ru, iGo extended without mobile units (`https://speedcamonline.ru/igoext/Rus/nomobile/`, a CSV; check that the download was not cut off) and convert it: `python3 tools/gen_cams.py igo.csv -o cams.bin`. A Datakam base (`speedcam_*.bin`) can be added after it as a supplement: `python3 tools/gen_cams.py igo.csv speedcam_D6.bin -o cams.bin`. Optional `--bbox lat0 lon0 lat1 lon1` cuts a region. The format and the type codes found so far are described in [docs/cams_format.md](docs/cams_format.md).
2. Arduino IDE: **Tools → Partition Scheme → "16M Flash (3MB APP/9.9MB FATFS)"** (the same scheme OTA needs) and **PSRAM: OPI**; the database is read into PSRAM at start.
3. Hold **BOOT** (update mode), open `http://192.168.4.1`, in the "Camera database" block choose `cams.bin` and upload; the HUD reboots. The file lives in the flash FATFS partition as `/cams.bin`.
4. Check without the car: `gcc -O2 -o cam_replay tools/cam_replay.c HUD_Waveshare_S3_ver2/cam_alert.c -IHUD_Waveshare_S3_ver2 -lm && ./cam_replay cams.bin can_log_0004.txt` replays a sniffer log against the database and prints where the HUD would show cameras. `cam_replay` is a PC-only debugging tool (not part of the firmware): it takes position (0x486), heading (0x484) and speed (0x30B) from the log, calls the same `cam_query()` as the HUD and prints each alert with the distance. Use it to check the database on your own drives and to tune `HUD_CAM_*` without reflashing; an optional third argument is the type mask in hex (default `1` = code 510).

Mobile cameras / tripods are not in the Datakam base and are not supported (they do not stay in place).

---

## CAN frames

The table describes vehicle CAN frames. The HUD decoder uses the same signals over direct CAN and BLE. [ICAN 8.21.01 cross-reference](docs/CAN_signals_MLB_vs_MQB_LDW_Motor_ACC_SWA_EN.md).

| ID | Message | Purpose |
|---|---|---|
| `0x30B` | `Kombi_01` | Cluster speed |
| `0x2A6`, `0x2A8` | `ACC_12`, `ACC_14` | MLB-Evo ACC set speed, lead vehicle and display status |
| `0x30C` | MQB `ACC_02` | MQB ACC |
| `0x31E` | — | Speed limiter, identified in logs |
| `0x397` | `LDW_02` (opendbc) | Lane Assist |
| `0x30F` | `SWA_01` | Side Assist |
| `0x2A9` | `ACC_15` | Pre sense (MLB-Evo) |
| `0x181`, `0x462–0x464` | `VZE_01`, `PSD_04–PSD_06` | Traffic signs and speed limits |
| `0x486`, `0x484` | `NavPos_01`, `NavData_01` | GNSS position and heading |
| `0x366`, `0x583`, `0x65A` | `Blinkmodi_02`, `ZV_02`, `BCM_01` | Indicators, doors, tailgate and hood |
| `0x5F0`, `0x5A0`, `0x64F` | `Dimmung_01`, `RLS_01`, `BCM1_04` | Illumination, light sensor and dimmer (last ID for MLB-Evo) |
| `0x6B2` | `Diagnose_01` | Vehicle clock |
| `0x17333210`, `0x17333211` | `BAP_Navigation_FSG_01`, `BAP_Navigation_FSG_02` | BAP Navigation_SD (29-bit IDs) |

BAP Navigation_SD (LSG `0x32`) uses `0x11` for route guidance, `0x12` for distance to the maneuver, `0x14` for the next street, `0x17` for maneuver geometry and side streets, and `0x18` and `0x3D` for Lane Guidance and Lane Guidance V2 as decoded by HUD P4.

## Simulator and checks

The Windows simulator is included at `tools/hud_sim_win/hud_sim.exe`. To rebuild it, run `build_win.bat`. The simulator uses the firmware renderer and CAN decoders. See the [simulator guide](tools/hud_sim_win/README.md) for log playback, screenshots, maps and platform selection. [Build checks (Russian)](BUILD_CHECKS_RU.md).

## Troubleshooting

| Symptom | Cause | Fix |
|---|---|---|
| Custom-font text is not drawn, no errors | `LV_USE_FONT_COMPRESSED 0` | enable it in `lv_conf.h` |
| `lvgl/lvgl.h` not found when building a font | missing `#define LV_LVGL_H_INCLUDE_SIMPLE` | add it at the top of the font `.c` |
| Box instead of a character | character not in the font | regenerate with the needed `--symbols` |
| Image is a black square / black silhouette | `img_recolor_opa = 0` | create it through `car_img()` |
| A field flickers occasionally | race between cores | never touch LVGL outside the `lv_timer` |
| A field disappears while its value is steady | `ONCHANGE` in the ACL | use an interval instead of `ONCHANGE` |
| `printf` output missing from the serial monitor | on the S3 a bare `printf` may go to UART0 instead of USB CDC | use `Serial` / `arduino_printf()` |
| No connection to the sniffer | sniffer firmware below 2.6.0 — no `…0007/…0008` | update the sniffer |
| Lane Assist lines are yellow although the cluster shows green | line value 1 = "not seen" | expected: each line follows its own `LDW_02` value (2 = green); check the sign convention with `HUD_LOG_CAN` |
| `i2s_channel_disable … has not been enabled yet` in the log | the codec driver closes an already stopped I²S channel | harmless; the firmware re-enables the channel after `close()` |

---

## Safety and legal notes

### Disclaimer and responsibility

This section supplements the MIT licence in [LICENSE](LICENSE) and does not replace it. It is not legal advice.

1. **"As is", no warranty.** The hardware designs, firmware, tools, documentation and other materials in this repository (the "Project") are provided "as is" and "as available", without warranties of any kind, express or implied, including merchantability, fitness for a particular purpose, accuracy, completeness, non-infringement and uninterrupted or error-free operation.
2. **Limitation of liability.** To the maximum extent permitted by applicable law, the authors and contributors are not liable for any direct, indirect, incidental, special, consequential or other damages or losses arising from the Project or its use, including but not limited to: damage to or failure of a vehicle, its electrical system, control units, bus or other equipment; loss of the manufacturer's or seller's warranty or of type approval / roadworthiness; fire, personal injury or death; traffic accidents; fines, penalties, confiscation of equipment or other legal consequences; loss of data. Nothing in this notice excludes or limits liability that cannot be excluded or limited under applicable law.
3. **Responsibility of the user.** Everyone who builds, installs, modifies, connects to a vehicle or uses the Project or any part of it does so **solely at their own risk and bears all responsibility** for the result, including correct wiring and power supply, safe installation and compliance with the law. The authors have not verified the Project on every vehicle, model year, equipment variant or software version, and the descriptions of signals and wiring may be incomplete or wrong. If you are not sure what you are doing, do not connect anything to the vehicle.
4. **Not a safety system.** The HUD is an auxiliary display. Displayed values (speed, speed limits and signs, camera warnings, ACC / Lane Assist / Pre Sense states, navigation, fuel and others) may be wrong, delayed, missing or misleading. The driver remains fully responsible for driving, for observing traffic signs and rules, and must rely on the vehicle's own instruments and on the road situation, not on this device. Install and set it up so that it does not distract and does not obstruct the view or airbag zones.
5. **Speed-camera warnings and local law.** In some countries and regions the use, possession or installation of devices, software or data that warn about speed cameras or police checkpoints (or that show their positions) is restricted or prohibited. The camera feature (`HUD_CAMS`) is optional and can be disabled at compile time and in the menu. **You alone are responsible for checking and complying with the laws of every country you drive in.** The camera database is **not** part of this repository: the files you load come from third parties, their terms of use apply, and the data may be incomplete, outdated or wrong. The same applies to other regulations (vehicle modification and approval rules, rules on devices in the driver's field of view, privacy, radio / electronic equipment rules).
6. **Vehicle data and third parties.** The Project only listens to the vehicle bus; the signal descriptions come from public sources and from the author's own observations for interoperability and personal use. Check that you are entitled to access and modify your vehicle and that doing so does not breach your agreements (warranty, leasing, insurance) or the law. Do not use the Project on vehicles you do not own or have no permission to modify.
7. **Trademarks.** Audi, Volkswagen, VAG, MIB, MLB and other names and marks belong to their owners and are used only to describe compatibility. The Project is independent and is not affiliated with, endorsed or approved by them.
8. **Compensation.** To the extent permitted by applicable law, a person who builds or uses the Project and passes it on to others is responsible for it towards those others, and agrees not to make claims against the authors and contributors for damage arising from the Project and, if such claims are made by third parties because of that person's use, to compensate the authors and contributors for the resulting losses.
9. **Third-party materials** (fonts, icons, libraries, data) are covered by their own licences and terms, see below.

If you do not agree with these terms, do not build or use the Project.

### Notes

- The sniffer and the HUD's own TWAI controller run in **LISTEN_ONLY** mode and never transmit on the bus (SLNT is tied to 3V3, so the transceiver's transmitter is off). Do not switch them
  to normal mode while connected to a car.
- Update mode (OTA) runs only on a parked car: BOOT is ignored above `HUD_MENU_MAX_KMH`. Change the default Wi-Fi password in `secrets.h`.
- The HUD must not distract: night brightness, placement, no stray LEDs.
- This is a hobby project, not affiliated with AUDI AG or Volkswagen AG. Signal names come
  from public sources and our own logs.
- Fonts are Montserrat and Roboto Condensed (both SIL OFL 1.1); licences in `tools/fonts/OFL.txt` and `tools/fonts/OFL_RobotoCondensed.txt`. No Audi
  fonts are used.
- The ACC set-speed icon (`tools/icons/acc_set.png`) comes from a third-party source. Check
  its status before publishing, or replace it with your own. The 1.2.0 vehicle artwork was generated with OpenAI image tools and processed into sprites by a project script.

---

## Credits

- Developed with the help of **Claude** (Anthropic).
- **ChatGPT (OpenAI)** contributed to the HUD graphics, assistant indicators, shared renderer and simulator verification.
- [esp32-CAN-sniffer-logger-screener](https://github.com/WARMW00D/esp32-CAN-sniffer-logger-screener) — sniffer, logger and BLE gateway for connecting the HUD over Bluetooth.
- [opendbc](https://github.com/commaai/opendbc) — layouts of `LDW_02` and other
  VW MLB/MQB frames.
- openpilot — meaning of the Lane Assist signals.
- revag-bap — BAP framing.
- [Montserrat](https://github.com/JulietaUla/Montserrat) and [Roboto Condensed](https://github.com/googlefonts/roboto-classic) — fonts (SIL OFL 1.1).
- Waveshare — BSP and examples for the ESP32-S3-Touch-LCD-3.49.
- LVGL, NimBLE-Arduino, [esp_codec_dev](https://components.espressif.com/components/espressif/esp_codec_dev) (Espressif, Apache-2.0).
- [chefranov](https://github.com/chefranov/mhi2-au37x-carplay) — source artwork for the embedded navigation symbols.
