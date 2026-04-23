# uReflow Oven (ESP-IDF + LVGL 9)

Reflow-soldering oven controller firmware for an **ESP32 Cheap Yellow Display**
(CYD), written in C against ESP-IDF v5.4.1 and LVGL 9.2. Drives a solid-state
relay from a PID loop that tracks a user-selectable solder paste temperature
profile, with a live chart of target vs. actual temperature, a MAX31855 (or
MAX6675) K-type thermocouple for temperature sensing, a passive piezo buzzer
for stage beeps, and single-button navigation via the BOOT button configured
as an LVGL encoder indev.

This is a ground-up C rewrite based on Kaiyuan Wang's
[uReflow Oven MicroPython project][upstream]. The hardware wiring,
config-file layout, reflow state machine, and solder-profile JSON format
come from the upstream project; the implementation, driver stack (esp_lcd,
bit-banged XPT2046, LEDC-driven buzzer), UI code, and build system are new.

---

## SAFETY

**This firmware switches a solid-state relay that controls mains-voltage
heating elements. Mains voltage can kill you. The oven element will reach
temperatures that will burn skin, ignite flammable materials, and melt
plastics.**

- Never work on the oven wiring while it is plugged in.
- Use an SSR and wiring rated well above the oven's maximum current draw.
- Keep a fire extinguisher near the oven during first runs.
- Do not leave a running reflow cycle unattended.
- Verify your heater-pin polarity in `config.json` before plugging the oven in.
  Getting this wrong means the heater can be energized at boot or when the
  firmware thinks it is off.
- The thermocouple bead must be electrically insulated from the oven chassis.
  A grounded probe will register as `X_GND` and the firmware will refuse to
  start a cycle; assume any reading other than a plain temperature means
  something is wrong.

**No warranty.** This software is provided "as is", with no warranty of any
kind. You use it at your own risk. The author is not responsible for any
injury, property damage, equipment damage, fire, or other harm that may
result from the use of this firmware, the associated hardware, or any
derivative works.

See [LICENSE](./LICENSE).

---

## Features

- PID-controlled reflow cycle with per-paste JSON profiles (Sn63/Pb37, Sn42/Bi57.6/Ag0.4, Sn96.5/Ag3.0/Cu0.5 ship out of the box).
- Live 240x220 chart on the right half of the display showing the target curve, the melting-point guide, and actual temperature as it develops.
- State-machine transitions (Ready → Start → Preheat → Soak → Reflow → Cool Down) with audible stage beeps (RTTTL ringtones on a piezo via LEDC).
- Settings dialog for adjusting PID parameters (Kp/Ki/Kd) and sensor offset at runtime, persisted back to `config.json` on SPIFFS.
- Back-panel RGB LED goes red while the heater is energized so you have out-of-case feedback even with the oven door closed.
- Built-in MAX31855 / MAX6675 support with runtime toggle to a **mock thermal model** for demoing the UI end-to-end without a real oven or probe.
- Optional XPT2046 resistive touch indev (bit-banged SPI) in addition to the BOOT-button encoder navigation — touch and button coexist automatically when present; the touch path quietly no-ops on CYDs where the panel is unreachable.

## Hardware

| Part | Notes |
| --- | --- |
| ESP32 CYD dev board | ILI9341 320x240 TFT + optional XPT2046 touch |
| K-type thermocouple | inside the oven chamber, insulated from chassis |
| MAX31855 (or MAX6675) breakout | amplifies the thermocouple on SPI |
| Solid-state relay | sized for your oven, e.g. 25A for a typical 1.2 kW toaster |
| Passive piezo buzzer | optional but gives you clear stage cues |
| AC-DC 5 V supply | to power the ESP32 once the oven timer is bypassed |

Default pin assignments are in `spiffs_data/config.json`. They mirror what the
upstream project used on the CYD.

## Required hardware modification: backlight bypass

This firmware repurposes **GPIO 21** (the CYD's LCD backlight gate) as the
SSR control line for the heater. Out of the box the CYD uses GPIO 21 to
PWM the backlight via an on-board transistor; if you leave that wiring
intact, enabling the heater from firmware will also cut the display's
backlight, and driving the SSR logically "on" will make the screen go
dark.

To free GPIO 21 for heater control you need the well-documented CYD
backlight-bypass mod: either short the backlight transistor (gate-to-
source, or emitter-to-collector depending on the revision) so the
backlight is permanently powered from 3V3, or remove the transistor
entirely and solder a jumper in its place. Step-by-step photos and
which specific component to bridge for each CYD revision live in
[Brian Lough's CYD repo][cyd-repo]; look for the
"Backlight PWM/enable" or equivalent section under hardware mods.

After the mod, the backlight is always on when the board is powered,
GPIO 21 is available as a regular output, and this firmware's heater
control works as intended.

[cyd-repo]: https://github.com/witnessmenow/ESP32-Cheap-Yellow-Display

## Prerequisites

- ESP-IDF v5.4.1 installed at `~/esp/v5.4.1/` (or override with
  `IDF_EXPORT=/path/to/export.sh` before running the scripts).
- A USB-serial connection to the CYD. The scripts default to
  `/dev/tty.usbserial-21410`; override with `PORT=/dev/tty.xxxx`.

## Build, flash, monitor

Helper scripts live in `scripts/`:

```bash
./scripts/build.sh            # incremental build (add --clean for fullclean)
./scripts/flash.sh            # build (if needed) + flash app + SPIFFS + bootloader
./scripts/monitor.sh          # attach serial monitor; Ctrl-] to exit
./scripts/flash-monitor.sh    # build + flash + monitor in one shot
./scripts/erase.sh            # full erase (use if you change partition layout)
```

Override port or ESP-IDF location inline:

```bash
PORT=/dev/tty.usbserial-XXXX ./scripts/flash-monitor.sh
IDF_EXPORT=~/esp/v5.5/esp-idf/export.sh ./scripts/build.sh
```

The first build will automatically fetch LVGL 9.2 and `esp_lcd_ili9341` via the
IDF component manager (see `main/idf_component.yml`).

## Configuration

`spiffs_data/config.json` is flashed as a separate `storage` SPIFFS partition.
Edit it, rebuild, and flash to change:

- Display / touch / thermocouple / heater / buzzer GPIO assignments
- Heater active-low polarity
- Portrait vs. landscape orientation (defaults to landscape with USB on left)
- `sensor_type`: `"MAX31855"`, `"MAX6675"`, or `"MOCK"`
- PID gains (`kp`, `ki`, `kd`) and sensor offset (both also editable from the
  on-device Settings dialog, which writes changes back to `config.json`)
- Advanced tuning: `preheat_until`, `previsioning`, `overshoot_comp`

## Solder profiles

Place additional paste profiles as JSON files under `spiffs_data/profiles/`.
Each profile carries the alloy name, reflow keypoints (preheat, soak, reflow,
cool), and a polyline of `[time_sec, temp_C]` points that the firmware
interpolates between to compute the PID setpoint. The three built-in profiles
show the format; the upstream [Adafruit EZ Make Oven][ezmake] docs describe
the stages in more detail.

## Architecture

See [CLAUDE.md](./CLAUDE.md) for the internal map (hardware pin tables, task
layout, state machine, file-by-file responsibilities). Short form: one
FreeRTOS task per concern (sensor read, control loop, LVGL timer, buzzer,
BOOT button), with a recursive LVGL mutex guarding UI mutation from any task.

## Mock mode for UI development

Settings → **Use Mock Sensor** flips `sensor_type` to `MOCK` in `config.json`
and reboots. The mock is a first-order thermal model that follows the SSR's
on/off chopping, so you can watch the full reflow state machine play out on
the chart without a probe or oven. Settings → **Use Real Sensor** flips back.

## Not implemented (relative to upstream)

- **Wi-Fi access point + FTP server.** The upstream MicroPython project
  brings up an ESP32 soft-AP and an FTP server at boot so you can edit
  `config.json` over the network. This port does not include that — the
  Settings dialog covers the PID / sensor-type fields at runtime, and
  everything else currently requires rebuilding and reflashing the SPIFFS
  image. Easy to add if someone wants it.
- **Touch calibration UI.** The XPT2046 driver ships with sensible defaults
  from the upstream Python driver but no on-device calibration wizard.
  Tweak the `DEFAULT_CAL_X0..Y1` constants in `main/touch.c` if taps land
  off on a working panel.

## Credits

- **Kaiyuan Wang (@dukeduck1984)** — original
  [uReflow Oven MicroPython project][upstream] (PID control, state machine,
  GUI layout, profile JSON format, hardware wiring). This firmware is a
  direct C port of that work.
- **Adafruit** — [EZ Make Oven][ezmake] was the earlier project Kaiyuan's
  fork is based on, and is also where the recommended Sn63/Pb37 temperature
  profile and the general "modify a toaster oven" approach originate.
- **LVGL** — graphics library.
- **Espressif** — ESP-IDF and the `esp_lcd_ili9341` managed component.

[upstream]: https://github.com/dukeduck1984/uReflowOven-Esp32-Micropython
[ezmake]: https://learn.adafruit.com/ez-make-oven?view=all

## License

MIT — see [LICENSE](./LICENSE).
