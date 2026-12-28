# ESP32-S3 Switch RCM Payload Injector — Waveshare ESP32-S3-LCD-0.85 port

Firmware for the **Waveshare ESP32-S3-LCD-0.85** (ESP32-S3-PICO-1-N8R8, 8 MB flash + 8 MB PSRAM) that injects RCM payloads into a Nintendo Switch over USB Host and exposes a USB Mass Storage (`USB MSC`) drive so you can copy or update `PAYLOAD.BIN` directly from your computer.

## Firmware variants

The default PlatformIO environment uses the original firmware in `src/main.cpp`. The [modular firmware guide (Spanish)](MODULAR.md) covers the separate menu, application layout and controls.

In the modular menu, use **+** and **−** to select an item, tap **PWR** to open it and hold **PWR** for 1.5 seconds to power off on battery. **−** returns to the menu when the application allows it. The header shows estimated battery charge. In **Sistema**, press **+** to cycle through board information, microSD usage and battery voltage.

The sections below describe the original firmware. Some historical instructions refer to MINUS as a disk selector. Those references are obsolete. MINUS is the GPIO0 boot strap and holding it during reset can start the hardware bootloader.

## Based on

This project is an adaptation of [toxxic407/ESP32-RCM-Loader](https://github.com/toxxic407/ESP32-RCM-Loader), originally written for the ESP32-S3-DevKitC-1 (N16R8V). All the heavy lifting of the Fusee Gelee RCM protocol lives in that project and is preserved here under the same **GPL-2.0** license.

### What changed in this port

* **Target board**: ESP32-S3-PICO-1-N8R8 (8 MB flash + 8 MB octal PSRAM) on the Waveshare 0.85 LCD board.
* **Flash layout** rebuilt for 8 MB (`partitions.csv`).
* **PSRAM mode**: `qio_opi` for octal PSRAM instead of QIO.
* **New button layout** using the Waveshare keys (`PWR`/`+`/`-`):
  * `PWR` short press powers off via the battery latch (`BAT_EN` on GPIO2, true 0 mA on battery).
  * `+` toggles USB MSC mode (at boot or at runtime; also exits MSC mode).
  * `-` is reserved for hardware BOOT only (firmware never consumes it).
* **Independent FreeRTOS task** for `PWR`/`+` so the buttons stay responsive while the USB Host stack is blocked.
* **`RTC_NOINIT_ATTR` token** across soft-resets to enter USB MSC on the next boot without holding any button.
* **Host-side eject detection**: Windows' "Safely Remove" automatically returns the board to normal mode.
* **GC9107 128x128 LCD driver** (`src/display.*`) with on-screen status panel.
* **8x WS2812 chain on GPIO48** (`src/leds.*`) via the RMT TX peripheral.
* The RCM exploit's final control transfer is treated as success-always (the Switch disconnects mid-transfer when hekate takes over; the library returning an error on that was a false negative in the upstream).

## What It Does

* **Payload Injection:** On normal boot with `PAYLOAD.BIN` present, the ESP32-S3 switches to USB Host mode, waits for a Nintendo Switch in RCM mode, patches and uploads the payload, triggers the exploit, and then resets itself for further injections.
* **USB Mass Storage Mode (`−` button):** Hold the `−` button (GPIO0, which is also the hardware BOOT strap) during startup to mount the board as a USB mass storage drive and place/update `PAYLOAD.BIN` in the root directory.
* **Automatic Fallback to USB MSC Mode:** If `PAYLOAD.BIN` is missing or cannot be read on normal boot, the board automatically enters USB MSC mode so you can transfer the file.
* **RGB Status Feedback:** Uses the **first LED** of the 8-LED WS2812 chain (GPIO48) to indicate current status:
  * **White:** USB Host ready — connect Switch in RCM mode
  * **Yellow:** Executing RCM exploit / uploading payload
  * **Green:** Payload injected
  * **Blue:** USB Mass Storage mode active (`PAYLOAD.BIN` transfer)
  * **Red:** Error

## Board pinout used

| Function             | GPIO  | Waveshare label         |
|----------------------|-------|-------------------------|
| Status LED (WS2812)  | 48    | `WS2812_DI`             |
| **MINUS / BOOT** button (hardware boot) | 0  | `KEY_MINUS` (−) |
| **PWR** button (power off)              | 5  | `KEY_PWR`       |
| Battery-latch enable | 2     | `BAT_EN` (driven HIGH)  |
| USB D− / D+          | 19/20 | `USB_N` / `USB_P`       |
| UART debug TX / RX   | 43/44 | `ESP_TXD` / `ESP_RXD`   |

The board has a **single USB-C port** (unlike the DevKitC's dual-USB layout), so the same port is used for flashing, USB MSC transfers, and connecting the Switch. Power the board from a battery or a USB-C data+power splitter when you want to inject while leaving the serial side disconnected.

## Button map

| Button                 | What it does                                                                      |
|------------------------|-----------------------------------------------------------------------------------|
| **PWR** (while running) | A short press switches off battery power after the initial two-second startup delay. |
| **PWR** (while off)  | Power the board on (hardware latch).                                              |
| **MINUS (−) at boot** | GPIO0 selects the hardware bootloader when held low at reset. |
| **MINUS (−) at runtime** | No effect (reserved).                                                           |
| **PLUS (+) at runtime** | Reboot **into USB MSC mode** on the next boot, without having to hold MINUS.     |
| **PLUS (+) at boot**   | Ignored during the first ~4 s (debounce), no effect afterwards.                   |

### How priority is guaranteed

PWR and PLUS are handled by an **independent FreeRTOS task** (`buttonTask`) running in parallel with the rest of the firmware. Thanks to that:

- A short PWR press turns the board off **even while the USB Host stack is blocked waiting for a Switch** (that is, during `RCM.detect_device()` or in the middle of the exploit) — the main thread doesn't need to be responsive.
- A PLUS press stores a token in **`RTC_NOINIT_ATTR` RAM** (`next_mode = NEXT_MODE_DISK`) and triggers `esp_restart()`. The token survives the soft reset, so the next boot skips the "wait 3 s for MINUS" window and jumps straight to USB MSC. This is handy for iterating payloads without having to time the MINUS press at power-up.
- The RTC token is **only trusted after a software reset** (`esp_reset_reason() == ESP_RST_SW`); after a cold power-on the RAM contents are undefined, so an unplug/replug cycle starts normally.

## Setup

1. Install the firmware and partition table (see [platformio.ini](platformio.ini) and [partitions.csv](partitions.csv)).
2. Hold **MINUS (−)** and then plug the ESP into the computer with a USB-C cable (keep MINUS held for the first ~3 s). The LED should turn **blue**.
3. Windows / macOS / Linux will mount a 1 MB drive labeled `RCM-JIG`.
4. Copy your payload into it and name it `payload.bin` or `PAYLOAD.BIN`.
5. **Eject the drive safely** (right-click → Eject on Windows, drag-to-trash on macOS, `sync && umount` on Linux). Skipping this step will corrupt the FAT image.
6. Unplug the device.

## Usage (RCM injection)

1. Power the ESP (via the USB-C port or the battery connector) **without pressing any button**.
2. The LED should turn **white** after a couple of seconds. If it is **blue** instead, either MINUS was pressed during startup or the payload could not be found — plug into a PC and copy the payload again.
3. Put your Switch into RCM mode.
4. Plug the Switch into the ESP's USB-C port via a USB-C to USB-C cable.
5. The LED should turn **yellow**. If it stays white, the Switch is either not in RCM mode or not connected properly.
6. The LED should turn **green** when the exploit has finished.
7. The Switch should now be launching the payload. The ESP reboots on its own after 3 s so it is ready for the next injection.

## How to enter USB disk mode and transfer a payload

Step by step, assuming the board is off (or you can reset it):

1. **Press and hold MINUS (−).**
2. While still holding MINUS, plug the ESP into your computer with a USB-C cable (or press the PWR button to power it on if it already has a cable).
3. Keep MINUS held for the first ~3 s after power-up. Release it when the on-board LED turns **blue**.
4. Your OS mounts a 1 MB drive called `RCM-JIG`.
5. Copy `payload.bin` (any Switch RCM payload) into the root of that drive, replacing the previous one if any. The filename must be `payload.bin` or `PAYLOAD.BIN`.
6. **Eject the drive safely from the OS** (not just unplug). Skipping eject can corrupt the FAT.
7. Unplug the ESP. Next time it boots without MINUS held, it will try to inject the new payload.

If the LED turns white instead of blue, you didn't catch the 3 s window — press RESET (or long-press PWR to power off, then short-press PWR back on) and repeat while holding MINUS.

**Tip:** when you want to iterate payloads and the board is already running (white LED, waiting for a Switch), you don't need to repeat the MINUS-at-boot dance. Just **press PLUS (+)**: the firmware stores a token in RTC RAM and reboots itself straight into USB MSC mode (LED blue).

## Entering flash / download mode (reprogramming the firmware)

Because `-DARDUINO_USB_CDC_ON_BOOT=0` is required for USB Host + USB MSC to work, there is **no USB CDC during boot**, so `esptool` / PlatformIO / the Arduino IDE **cannot auto-reset the board**. You have to put it into download mode by hand before every flash.

GPIO0 (which is the MINUS button) is also the hardware `BOOT` strap on the ESP32-S3, so:

1. Unplug the board from the PC (and disconnect the battery if attached).
2. **Press and hold MINUS (−).**
3. While still holding MINUS, plug the USB-C cable into the PC. If the board does not power on by itself, short-press **PWR** while still holding MINUS.
4. Keep MINUS held for ~1 s more, then release it.
5. The PC enumerates a new "USB JTAG/serial debug unit" (new COM port on Windows, `/dev/ttyACM*` on Linux, `/dev/cu.usbmodem*` on macOS). The LED stays off — the ROM bootloader is waiting.

Now you can flash:

```sh
pio run -t upload                  # auto-detects the port
pio run -t upload --upload-port COM5   # or specify it
```

When flashing finishes, `esptool` tries to reset via RTS/DTR but on this board that line is not wired, so **cycle power manually**: unplug + replug the USB cable (or on battery, PWR tap to turn off → PWR tap to turn on).

### Arduino IDE board settings

- *Board:* `ESP32S3 Dev Module`
- *Flash Size:* `8MB (64Mb)`
- *PSRAM:* `OPI PSRAM`
- *USB CDC On Boot:* `Disabled`
- *USB Mode:* `Hardware CDC and JTAG`
- *Upload Mode:* `UART0 / Hardware CDC`
- *Partition Scheme:* `Custom` (point it at `partitions.csv`)


## Powering off

- **With a battery connected:** tap **PWR** after the first two seconds. The firmware drops `BAT_EN` and the board powers off. The LED blinks off briefly before the latch opens.
- **With only USB connected:** holding PWR still drops `BAT_EN`, but USB keeps the ESP alive. To fully power off, unplug the USB-C cable.
- **If the firmware hangs** (e.g. mid-injection while waiting for a Switch that never arrives): PWR button still works, because the button task runs in its own FreeRTOS thread independent of the USB Host blocking call. If that ever stops responding too, unplug USB (and the battery if attached). The next boot is clean.

## Build notes

* PlatformIO environment: `waveshare-esp32-s3-lcd-085`.
* Flash: 8 MB QIO. PSRAM: 8 MB **Octal** (`memory_type = qio_opi`) — the N8R8 module uses octal PSRAM; do not switch to `qio_qspi` unless you have a different variant.
* Partition map fits a 1 MB FAT disk and still leaves room for OTA (`app0` + `app1`, 2 MB each) and ~3 MB of SPIFFS.
* Only the first of the 8 WS2812 LEDs is driven. Driving all 8 would need a NeoPixel library and is not required for status feedback.

## Credit

* [toxxic407](https://github.com/toxxic407) for the original [ESP32-RCM-Loader](https://github.com/toxxic407/ESP32-RCM-Loader) project (ESP32-S3-DevKitC-1 version) that this port is based on.
* Kate Temkin (@ktemkin) and shuffle2 from fail0verflow for independently discovering the exploit.
* [dylwedma11748](https://github.com/dylwedma11748) — dynamic relocation is largely based off [JTegraNX](https://github.com/dylwedma11748/JTegraNX).
* [tanakamasayuki](https://github.com/tanakamasayuki) for [EspUsbHost](https://github.com/tanakamasayuki/EspUsbHost), which is used for USB communication with the Switch.
