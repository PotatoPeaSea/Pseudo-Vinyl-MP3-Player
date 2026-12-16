# ESP32-CAM + touch display build (`feature/esp32cam-touch`)

This firmware variant runs on an **AI-Thinker ESP32-CAM** with the camera
removed. It uses a **1.28" GC9A01 round display with a CST816S capacitive
touch controller**. The pin map is the one from `MP3PlayerPCB_v2`. The
touch panel takes over the I2C pins that the PCF8574 button expander used
on that board, so there are no buttons or encoder.

## Wiring

| Display pin | Function | ESP32-CAM pin | Notes |
|---|---|---|---|
| VCC | 3.3 V | **3V3** | Not 5V |
| GND | ground | **GND** | |
| SCL / SCK / CLK | SPI clock | **IO13** | |
| SDA / MOSI / DIN | SPI data | **IO12** | Strapping pin: nothing on the display side may pull it high |
| DC / RS | data/command | **IO0** | Strapping pin: needs a 10k pull-up to 3V3 (the v2 board has one plus the BOOT button) |
| CS | chip select | **GND** | Tied low. There's no spare GPIO for it. |
| RST / RES | reset | **3V3** | Or a 10k-to-3V3 / 1µF-to-GND RC. The firmware also sends a software reset. |
| BL / LED | backlight | **3V3** | Always on |
| TP_SDA | touch I2C data | **U0R (IO3)** | 4.7k pull-up to 3V3 if the module has none |
| TP_SCL | touch I2C clock | **U0T (IO1)** | 4.7k pull-up to 3V3 if the module has none |
| TP_RST | touch reset | **3V3** | Or share the display's RC reset |
| TP_INT | touch interrupt | **not connected** | The firmware polls instead |

The onboard microSD slot uses IO2, IO14 and IO15 (SDMMC 1-bit mode). Leave
IO4 unconnected: it drives the white flash LED, and the firmware holds it
low. Leave IO16 unconnected too, because it is the PSRAM chip select.

**The panel must be wired for 4-wire SPI.** An 8-bit parallel (8080) hookup
needs 11 or more GPIOs: D0–D7, WR, DC and CS. Only 5 are left after the SD
card. If your module breaks out D0–D7 and has interface-select (IM) pads,
set them to 4-wire SPI.

## Serial port and touch share IO1/IO3

* **Normal build (`esp32cam`).** Boot logs print over serial as usual. Once
  setup finishes, `Input::init()` ends Serial and turns IO1/IO3 into the
  touch I2C bus. After that the port is silent.
* **Flashing.** Connect the USB-UART adapter to U0R/U0T, hold IO0 low
  through a reset, then upload. **Then disconnect the adapter's TX wire
  (the one going to IO3)**, because it holds SDA high and touch stops
  working. You can leave the adapter's RX on IO1 to read the boot log.
* **`esp32cam-debug` build.** Touch is turned off and the serial console
  stays on. The console commands simulate the gestures (type `help`).

## Touch controls

| Where | Gesture | Action |
|---|---|---|
| Now Playing | tap | play / pause |
| | tap the top bar | cycle play mode |
| | swipe left / right | next / previous track |
| | drag up / down | volume (one step per ~14 px) |
| | long press | song list |
| Menus | tap an item | select |
| | drag up / down | scroll the list |
| | swipe left / right | next / previous screen |
| | long press | back (from the song list: Now Playing) |

You can tune the thresholds in `src/board/board_esp32cam.h` (`TOUCH_*`). If taps land in the
wrong place, run the touch test and set `TOUCH_SWAP_XY` or
`TOUCH_INVERT_X/Y`.

## Bring-up order

1. `pio run -e disptest -t upload` checks the display alone (colour fills
   and a test card).
2. `pio run -e touchtest -t upload`, then unplug the adapter's TX wire and
   reset. The screen shows the CST816 chip ID (or "NO ACK" in red) and
   draws a dot under your finger with its x,y.
3. `pio run -e esp32cam -t upload` flashes the full player.
