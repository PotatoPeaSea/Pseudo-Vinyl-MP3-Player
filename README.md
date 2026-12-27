# Pseudo Vinyl MP3 Player

A portable, battery-powered MP3 player built on the **ESP32-WROVER N4R8** that streams audio wirelessly to Bluetooth earbuds and features a **vinyl-style spinning album art** animation on a circular display.

![Status](https://img.shields.io/badge/status-in%20development-yellow)
![Platform](https://img.shields.io/badge/platform-ESP32--WROVER--N4R8-blue)
![Framework](https://img.shields.io/badge/framework-Arduino%20%2B%20PlatformIO-teal)

<p align="center">
  <img src="docs/images/player-with-speaker.jpg" alt="The assembled player on a desk beside a Bluetooth speaker: black case with the screen cover folded up, album art and song title on the round display, a knob between two arrow buttons" width="640">
</p>

> [!NOTE]
> **Why the classic ESP32 and not the S3?** The project originally targeted the ESP32-S3, but the S3 only has BLE — **no Bluetooth Classic**, which A2DP audio streaming requires. The original ESP32 is the only chip in the family that can act as an A2DP source. The board started on a **WROOM-32** (no PSRAM, a hard ~250–290KB working-heap budget — see [`docs/MEMORY.md`](docs/MEMORY.md) for everything that constraint drove) and later moved to a **WROVER N4R8**, same classic-ESP32 die plus **8MB PSRAM**, which is now the current hardware target. Audio output is **Bluetooth-only** — the wired PCM5102 DAC path from early prototyping was removed once the BT stack needed the RAM it occupied, and hasn't come back now that PSRAM is available (out of scope, not a technical blocker).

## Features

- **Bluetooth Audio** — Streams to wireless earbuds/speakers via A2DP, with on-device scanning, pairing, and auto-reconnect. Bluetooth is the only output — there is no wired jack.
- **Circular Display** — 1.28" GC9A01 240×240 IPS round screen
- **Vinyl Spin Animation** — Album art spins like a vinyl record during playback at a true 60fps, with a progress ring around the display edge
- **Physical Controls** — a knob (turn = move, push = do, hold = back) + Next and Previous buttons that always change the track
- **Shuffle & Repeat** — Normal / Shuffle / Repeat All / Repeat One, in the ring menu
- **Focus Timer** — pomodoro sessions with breaks and a chime mixed over the music
- **SD Card Storage** — Recursively scans a FAT32 SD card for MP3s; the library and playlist list load automatically at boot, before any speaker connects
- **Folder Playlists** — Top-level SD card folders are selectable playlists, alongside an always-available "All Songs" library
- **Persistent Settings** — Volume, play mode, timer settings and paired Bluetooth device survive power cycles (NVS)
- **Battery Powered** — LiPo battery with TP4056 USB-C charging

## Documentation

| Document | Contents |
|---|---|
| [User Guide](docs/USER_GUIDE.md) | Getting started, controls, pairing, troubleshooting |
| [PRD](docs/PRD.md) | Original requirements/pins/risks — WROOM-32 prototype era, not updated for the WROVER pin move |
| [MEMORY.md](docs/MEMORY.md) | Canonical hardware bring-up log — every RAM/BT/audio failure found on real hardware, root cause, and fix |
| [HANDOFF.md](docs/HANDOFF.md) | What's implemented-but-not-yet-hardware-verified right now |
| This README | System architecture, build instructions |

---

## Hardware

| Component | Model | Interface |
|---|---|---|
| MCU | ESP32-WROVER N4R8 (4MB flash, 8MB PSRAM) | — |
| Display | GC9A01 1.28" Round IPS, 240×240 | SPI (GPIO-matrix routed) |
| Storage | microSD socket, FAT32 | SPI (HSPI) |
| Encoder | EC11 rotary encoder with push switch | GPIO |
| Buttons | 2× tactile switches (Next, Previous) | GPIO |
| Battery | 3.7V LiPo + TP4056 USB-C charger | — |

### Enclosure and PCB

The v3 enclosure is a 3D print designed in Fusion 360: a case with a hinged cover that folds down over the screen, a lid with a window for the round display, two arrow button caps and a knob. The Fusion files, the scripts that build the parts and the printable STLs are in [`CAD/`](CAD/).

<p align="center">
  <img src="docs/images/player-open.jpg" alt="The player with its lid off: the black v3 PCB in the printed case, with the round display, encoder, buttons, USB-C port and ESP32-WROVER module visible" width="420">
</p>

<p align="center">
  <img src="docs/images/enclosure-v3-assembled.png" alt="CAD render of the v3 enclosure, assembled, without the screen cover" width="420">
  <img src="docs/images/enclosure-v3-exploded.png" alt="Exploded CAD view of the v3 player: knob, button caps, lid, display, encoder and switches, ESP32 module, PCB, battery and case" width="300">
</p>

The renders leave out the screen cover. There is also an [animation of the exploded view](docs/images/enclosure-v3-explode.mp4).

The custom PCB is designed in KiCad 10. **[`MP3PlayerPCB_v3/`](MP3PlayerPCB_v3/)** is the current board and the one the firmware targets. It has been built and plays music over Bluetooth. It carries a bare ESP32-WROVER-E-N4R8 module with on-board USB-C charging, cell protection, a CH340C USB-UART bridge with auto-reset, a microSD socket and a UART/JTAG debug header, on 2 layers (72.0 x 40.5 mm). Its [README](MP3PlayerPCB_v3/README.md) has the pin map and the bring-up steps.

<p align="center">
  <img src="MP3PlayerPCB_v3/renders/iso_board.png" alt="3D render of the v3 PCB, isometric view" width="640">
</p>
<p align="center">
  <img src="MP3PlayerPCB_v3/renders/top_board.png" alt="v3 PCB top side" width="420">
  <img src="MP3PlayerPCB_v3/renders/bottom_board.png" alt="v3 PCB bottom side" width="420">
</p>

<p align="center">
  <img src="MP3PlayerPCB_v3/renders/schematic.png" alt="KiCad schematic of the v3 main board" width="860">
</p>

Earlier boards are kept for reference: [`MP3PlayerPCB_v2/`](MP3PlayerPCB_v2/) (ESP32-CAM carrier) and [`MP3PlayerPCB/`](MP3PlayerPCB/) (v1).

### Wiring

**The board headers in [`firmware/src/board/`](firmware/src/board/) are the source of truth for pins**; the PlatformIO environment picks one. The table below is PCB v3 (`board_pcb_v3.h`). The ESP32-CAM touch variant is in [`docs/ESP32CAM_TOUCH.md`](docs/ESP32CAM_TOUCH.md). [PRD §5](docs/PRD.md) still documents the original WROOM-32 prototype wiring and has not been updated for the WROVER pin move below; treat it as historical background, not a wiring reference.

| Peripheral | Pins |
|---|---|
| Display (fitted reversed) | MOSI 23, SCLK 21, DC 19; CS and RST not driven. **Never drive GPIO 22 or 27**: they are wired to GND and 3V3 |
| SD card (SPI) | SCK 18, MOSI 4, MISO 25, CS 5 |
| Encoder | A 32, B 33, push 26 |
| Buttons | Next 35 (SW4), Prev 34 (SW3): swapped from the schematic names |
| Battery sense | GPIO 36 (ADC1), 220k/100k divider |

Wiring rules worth knowing (all enforced by this pin map):

1. **GPIO 16/17 are reserved for PSRAM** (CS/CLK) on the WROVER and can't be used for anything else.
2. **SD card is on its own SPI host (HSPI)**, because TFT_eSPI uses VSPI. The socket is not on the SDMMC pins, so `SD_MMC` cannot be used on this board. GPIO 12 stays free for JTAG: a pull-up there at boot selects 1.8V flash voltage and the board will not start.
3. **Battery sense must be on ADC1** (GPIO 32–39). ADC2 is unusable while Bluetooth is running.
4. **Display is on its own SPI bus**, GPIO-matrix routed (no IOMUX-native pins were free) — if the panel tears or shows garbage, drop `SPI_FREQUENCY` from 40MHz to 27MHz before suspecting anything else. It does not share a bus with the SD card, so display refresh never contends with audio streaming from the card. `TFT_MISO` must be an unused pin (GPIO 2), never -1: -1 turns SCLK into an input and the panel stays blank.

---

## System Architecture

### Module layout

```
firmware/src/
├── main.cpp                  # Boot sequence + FreeRTOS tasks
├── config.h                  # Shared buffer sizes and tunables; includes the board header
├── board/                    # Pins and features per board (PCB v3, ESP32-CAM)
├── audio/audio_manager.*     # MP3 decode (helix), playlist, output routing
├── audio/chime.*             # Timer chime mixed into the PCM, ducking (no Arduino)
├── bluetooth/bt_manager.*    # A2DP source, discovery, PCM ring buffer, NVS
├── display/display_manager.* # TFT_eSPI + LVGL glue, draw buffers
├── display/ui_manager.*      # Connects the UI to the player: inputs, art, settings
├── ui/ring_nav.*             # What each control does on each screen (no Arduino/LVGL)
├── ui/ring_view.*            # Draws the screens
├── ui/scene.*, gfx.*         # List of shapes, partial redraw, pixel drawing
├── ui/icons.*, fonts/        # Icons; Fraunces, DM Mono, Noto Sans (OFL, licences alongside)
├── timer/pomodoro.*          # Focus timer (no Arduino/LVGL)
├── settings/app_settings.*   # Timer settings and play mode in NVS
├── input/                    # Event queue; buttons + encoder ISR (v3), touch gestures (ESP32-CAM)
├── storage/library.*         # The one scan of the card, split into playlists
└── storage/sd_manager.*      # SD mount, recursive MP3 scan, playlist folders, .art loading
```

Each module is a namespace with a small public API (`AudioMgr::`, `BtMgr::`, `UI::`, …); `main.cpp` is the only place that wires them together.

### Task model (dual-core FreeRTOS)

```mermaid
graph LR
    subgraph Core 0
        BT["BT Classic stack<br/>(controller + Bluedroid host + SBC encode)"]
    end
    subgraph Core 1
        AUDIO["audio task (prio 3)<br/>SD read → helix MP3 decode<br/>→ volume → BT ring buffer"]
        INPUT["input task (prio 2)<br/>5ms poll, debounce,<br/>events into a queue"]
        UI["ui task (prio 1)<br/>LVGL refresh @ true 60Hz<br/>navigation, timer, BT status"]
    end
    AUDIO -- "PCM ring buffer (10KB)" --> BT
    INPUT -- "event queue" --> UI
    UI -- "play / skip / chime requests" --> AUDIO
```

Core 0 is Bluetooth-only by design: SD/decode flash-cache pressure sharing a core with the BT stack was a measured source of L2CAP congestion (audio stutter), so all three of this project's own tasks — audio, input, UI — run on core 1, with audio at the highest priority of the three (dropped frames beat dropped audio).

- **Audio task (core 1, prio 3)** runs the decode loop: one `StreamCopy` step per iteration reads MP3 bytes from SD, decodes via helix, applies volume, and writes PCM into the ring buffer that feeds Bluetooth. Decode preempts LVGL rendering, which shares the core at a lower priority.
- **UI task (core 1, prio 1)** takes the input events, runs the navigation and the timer, draws, and polls Bluetooth state a few times per second (not every frame).
- **Input task (core 1, prio 2)** polls the buttons every 5ms with 20ms debounce, collects encoder clicks from its interrupt, and only queues events.

### Audio pipeline

```
              ┌────────────────────────── audio task (core 1) ──────────────────────────┐
SD card ──> MP3 file ──> StreamCopy ──> helix MP3 decoder ──> meter ──> VolumeStream ──> BtPrint
                                                                                             │
                                                                                             ▼
                                                                        PCM ring buffer (10KB, BtMgr)
                                                                                             │ (pulled by BT task, core 0)
                                                                                             ▼
                                                                              A2DP source → earbuds
```

Key decisions:

- **helix MP3 (arduino-audio-tools)** instead of ESP32-audioI2S: the latter requires PSRAM as of v3.x, which the original WROOM-32 target didn't have. Helix decodes in ~25KB and is now allocated once at boot and kept resident for the app's lifetime (re-allocating it at play time raced other allocations and lost, on hardware — see `docs/MEMORY.md`).
- **Bluetooth is the only output.** A wired PCM5102 I2S path existed during early prototyping and was removed once it couldn't fit next to the BT stack on the no-PSRAM board; it hasn't been reinstated now that the WROVER has PSRAM to spare (possible follow-up, not implemented).
- **Position/duration are derived, not parsed from ID3/Xing headers.** Position = decoded PCM bytes ÷ byte rate. Duration is an estimate — position × file size ÷ compressed bytes consumed so far — computed **once** after a brief warm-up (enough decoded seconds + bytes consumed to get a reliable sample) and then held static for the rest of the track, rather than continuously recomputed: a song's duration doesn't change while it plays, so freezing the estimate once trumps chasing a "more accurate" live number. Two earlier attempts at keeping it live and smoothing the noise both proved visibly unstable on hardware — see `docs/HANDOFF.md` for that history if this needs revisiting.
- **Playback holds until the BT stream is running** (connected is not enough) rather than racing through the file. Now Playing shows "Waiting for speaker".
- A2DP is fixed at 44.1kHz stereo, so `BtPrint` converts other sample rates and mono with linear interpolation.

### Bluetooth design

`BtMgr` wraps `BluetoothA2DPSource` (pschatzmann/ESP32-A2DP):

- While unconnected, the library continuously discovers nearby A2DP sinks; every device seen is collected for the UI list.
- Selecting a device sets it as the **target** — the next discovery hit on that name connects, and the name is persisted to NVS so the player auto-reconnects on later boots. Its address is saved too, and the player calls it directly every 15s, because a paired speaker that is merely switched on does not show up in a scan.
- The BT stack pulls PCM from the ring buffer on its own task; underruns are zero-filled so the stream never stalls.

### Display & UI

- **TFT_eSPI** drives the GC9A01 at 40MHz (GPIO-matrix routed, see the wiring notes above); **LVGL 8** renders into a single 240×80 draw buffer (38.4KB) in internal DMA-capable RAM. Single-buffered on purpose: the flush callback is a blocking SPI write with no DMA handoff, so a second buffer would cost RAM with nothing to render into concurrently — the available headroom went into one bigger buffer (fewer flush strips per frame) instead.
- `LV_DISP_DEF_REFR_PERIOD` is pinned to 16ms to match the UI task's own refresh cadence — left unset, LVGL's internal default (30ms/~33fps) silently drops half the vinyl-spin animation's angle steps even though the app-level state updates at 60Hz.
- `LV_COLOR_16_SWAP=1` produces SPI byte order directly, so the flush callback pushes pixels without a per-frame swap.
- **One object, no widgets.** The UI is a single LVGL object. Every tick `RingView` lists the shapes of the current screen (`ui/scene.*`), the list is compared with the one before, and only the parts that differ are redrawn. Changing screens allocates nothing and shows no blank frame, and a list of 1000 songs costs the same as one of three.
- **Navigation** is a small state machine without hardware or LVGL code (`ui/ring_nav.*`). Turn moves, push does, hold goes back, Next/Prev change the track. Spec: [`docs/ui-mocks/a-ring.html`](docs/ui-mocks/a-ring.html).
- **The card is scanned once, at boot.** Each playlist is a selection from that scan (`storage/library.*`) that never changes afterwards, so browsing reads nothing from the card, cannot disturb the stream, and cannot pull a list out from under the audio task.
- **The record** is the `.art` file turned into a 212×212 texture in PSRAM and rotated per pixel while the music plays. See the art tool below.
- **PC tests.** `sh firmware/test/host/run.sh <scratch folder>` compiles the UI, timer, chime and audio manager against small stand-ins with g++, runs through every screen, and writes a picture of each.

### Memory budget (PSRAM-backed, but Bluetooth still lives in internal SRAM)

The board moved from a no-PSRAM WROOM-32 (~250–290KB usable internal SRAM, every allocation fighting for the same pool) to a WROVER N4R8 with 8MB PSRAM. The Arduino framework here is built with `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096`, so **ordinary `malloc`/`new` over 4KB lands in PSRAM automatically** — album art buffers stop competing with Bluetooth for internal RAM without any code changes. LVGL widgets and song paths are smaller than that, so LVGL's allocator (`display/lv_mem_psram.c`) and the song library (`storage/psram_alloc.h`) ask for PSRAM explicitly. Allocations that must stay internal (Bluedroid, the LVGL draw buffer — ESP32 SPI DMA can't read PSRAM) request that capability explicitly.

| Consumer | Heap | ~Size |
|---|---|---|
| BT Classic stack (controller + Bluedroid) | internal | ~120KB to initialize, ~108KB retained |
| helix MP3 decoder (resident from boot) | internal | ~25KB |
| LVGL draw buffer (single, 240×80) | internal (DMA) | 38.4KB |
| BT PCM ring buffer | internal | 10KB |
| Album art (≤240×240 RGB565, `ART_MAX_SIDE`) | PSRAM | ≤112.5KB |
| Record textures (212×212, two) | PSRAM | 180KB |
| Shape lists, song library (up to `MAX_SONGS` = 1000) | PSRAM | ~20KB, plus ~100 bytes per song |

Measured on real hardware (`docs/MEMORY.md` has the full bring-up log): after BT init + SD mount + a 79-song library on PCB v3, internal SRAM has **~80KB free, largest block ~65KB**; once the tasks are running that is **~61KB free, largest ~49KB**. Speakers connected and streamed at that level. Measured at build: **18.2% static RAM, 54.3% flash**.

---

## Building the Firmware

Requires [PlatformIO](https://platformio.org/).

```bash
cd firmware
pio run -e pcbv3               # build
pio run -e pcbv3 -t upload     # flash over USB
pio device monitor             # serial log @ 115200
```

Always name the environment: a plain `pio run -t upload` flashes every one in turn. `pcbv3` is the player for PCB v3, `pcbv3-pintest` and `pcbv3-disptest` are its [bring-up tests](MP3PlayerPCB_v3/README.md#flashing-and-bring-up), and the `esp32cam*`, `pintest`, `disptest` and `touchtest` environments are for the [ESP32-CAM variant](docs/ESP32CAM_TOUCH.md) (see [`firmware/platformio.ini`](firmware/platformio.ini)). Libraries: TFT_eSPI, LVGL 8.3, arduino-audio-tools, arduino-libhelix, ESP32-A2DP. The 3MB `huge_app` partition is used (no OTA) because BT Classic + LVGL + codecs don't fit the default scheme.

### Serial console

On PCB v3 the serial console is always on: type `help` in the monitor to drive the UI (`push`, `hold`, `cw 5`, `next`, ...) alongside the real controls. `goto <screen>`, `state`, `speed <n>` and `endphase` help with testing the timer. On the ESP32-CAM it needs the `esp32cam-debug` build, because touch uses the serial pins.

## Album Art Pre-Scaler Tool

MP3 album art is prepared on your PC before copying music to the SD card — the device never decodes JPEG/PNG.

```bash
cd tools/prescale_art
pip install -r requirements.txt
python prescale_art.py /path/to/music
```

For each `song.mp3` with embedded art, this writes `song.art` alongside it: a raw 90×90 RGB565 bitmap by default (16,200 bytes, big-endian to match the firmware's `LV_COLOR_16_SWAP`) — 90px matches the on-screen vinyl label, so larger art is just downscaled at display time and 90px keeps files small. A GUI version (`prescale_art_gui.py`) is also available. The firmware accepts anything up to 240×240 (`ART_MAX_SIDE`, the display's native resolution); `--size` is capped at 240 since nothing larger is ever useful.

## Project Structure

```
Pseudo-Vinyl-MP3-Player/
├── README.md                # This file — architecture + build guide
├── docs/
│   ├── PRD.md               # Product Requirements Document (WROOM-32 prototype era — pins/memory table not updated for the WROVER move)
│   ├── USER_GUIDE.md        # End-user guide (controls, pairing, troubleshooting)
│   ├── MEMORY.md            # Canonical hardware bring-up log: every RAM/BT/audio failure found and fixed, with root causes
│   ├── HANDOFF.md           # Status of in-flight / recently-implemented-but-not-hardware-verified work
│   └── images/              # Photos, enclosure renders and v1 schematic
├── CAD/                     # Fusion 360 files, build scripts and printable STLs
├── firmware/                # PlatformIO project (PCB v3 and ESP32-CAM)
│   ├── platformio.ini
│   └── src/                 # Modules described above
├── tools/
│   └── prescale_art/        # Album art pre-scaler (CLI + GUI)
├── MP3PlayerPCB/            # KiCad PCB design, v1
├── MP3PlayerPCB_v2/         # KiCad PCB design, v2 (ESP32-CAM main board, routed)
└── MP3PlayerPCB_v3/         # KiCad PCB design, v3 (ESP32-WROVER-E module, USB-C, charger)
```

## License

TBD
