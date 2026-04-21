# uReflow Oven (ESP-IDF port)

ESP-IDF v5.4.1 / LVGL 9.2 firmware for a reflow-soldering oven built around an
ESP32 "Cheap Yellow Display" (CYD) board. It is a line-for-line C port of the
original MicroPython project at `../uReflowOven-Esp32-CYD-Micropython/MAIN/`.
Behavior is intended to match the Python version; only the runtime stack is
different (native ESP-IDF tasks and drivers instead of MicroPython + LittlevGL).

## Toolchain

This project builds against **ESP-IDF v5.4.1** installed at `~/esp/v5.4.1/`.

```bash
. ~/esp/v5.4.1/esp-idf/export.sh
idf.py set-target esp32
idf.py build
idf.py -p /dev/cu.usbserial-XXX flash monitor
```

The LVGL 9.2 dependency is pulled from the IDF Component Manager via
`main/idf_component.yml` the first time you build — no manual checkout needed.

## Hardware / wiring

Target defaults (overrideable through `spiffs_data/config.json`):

| Function            | GPIO       |
| ------------------- | ---------- |
| TFT MISO / MOSI / SCK | 12 / 13 / 14 |
| TFT CS / DC         | 15 / 2     |
| TFT RST / backlight | none       |
| XPT2046 (unused, open) | 39/32/25/33, IRQ 36 |
| MAX31855 MISO/SCK/CS | 35 / 27 / 22 |
| Heater SSR         | 21         |
| Buzzer (LEDC)       | 26         |
| BOOT button (nav)   | 0          |

On the CYD the touch chip is electrically open, so navigation is driven by the
BOOT button configured as an LVGL encoder indev (single-press = +1, double =
-1, long-press = click).

## Source layout

- `main/main.c` — app entry, SPIFFS mount, module init, background tasks.
- `main/config.[ch]` — `/spiffs/config.json` loader + saver (cJSON).
- `main/profiles.[ch]` — loads reflow profiles from `/spiffs/profiles/*.json`
  and computes chart polyline + melting-temp Y.
- `main/pid.[ch]` — identical PID control logic to `pid.py`.
- `main/thermocouple.[ch]` — MAX31855 / MAX6675 SPI driver plus MOCK sensor
  that models a first-order thermal system for bench testing.
- `main/heater.[ch]` — GPIO driver for the SSR.
- `main/oven_control.[ch]` — state machine (`ready → wait → start → preheat
  → soak → reflow → cool`) running in its own FreeRTOS task at `sampling_hz`.
- `main/buzzer.[ch]`, `main/rtttl.[ch]`, `main/songs.[ch]` — RTTTL ring-tone
  player backed by an LEDC PWM channel.
- `main/boot_button.[ch]` — BOOT-button poll task with debounce and
  single/double/long-press dispatch.
- `main/display.[ch]` — ILI9341 bring-up via `esp_lcd`, LVGL 9.2 display
  registration, tick task, and LVGL timer task.
- `main/gui.[ch]` — the UI: title, profile drop-down, timer, temperature,
  chart with ideal-profile overlay and melting dashed line, Start/Stop button,
  Settings popup, PID params popup.
- `main/lv_conf.h` — LVGL configuration (RGB565, Montserrat fonts, encoder).
- `spiffs_data/` — flashed as the `storage` SPIFFS partition; contains
  `config.json` and `profiles/*.json`.

## Architecture

1. **Sensor task** (`sensor_display_task` in `main.c`) reads the thermocouple
   at `display_refresh_hz` and pushes the reading to the GUI label.
2. **Oven control task** (`control_task` in `oven_control.c`) ticks at
   `sampling_hz`, drives the state machine, the PID, and the SSR. It emits
   stage / timer / chart / finished / emergency callbacks that the main module
   forwards into the GUI.
3. **LVGL task** (`lv_loop_task` in `display.c`) owns LVGL. Every update from
   another task takes `display_get_mutex()` so it is safe to build the UI
   from one thread and mutate it from many.
4. **Buzzer task** (`buzzer.c`) owns the LEDC channel and consumes a small
   FreeRTOS queue of song-name strings.
5. **BOOT-button task** (`boot_button.c`) polls GPIO0 and dispatches the three
   click types into `gui.c`, which forwards them to the LVGL encoder indev.

## Configuration

Edit `spiffs_data/config.json` before flashing, or edit it live on the device
by rebuilding the SPIFFS image (it is flashed as a separate partition and the
build system injects it automatically).

PID parameters and the sensor offset are also mutable from the Settings →
Set PID Params popup at runtime; the updated values are written back to
`config.json`.

## Partition layout

See `partitions.csv`. Factory app gets 2.5 MB; SPIFFS gets 1.4 MB for config
and profiles. Total flash target is 4 MB.
