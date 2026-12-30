# Pseudo Vinyl MP3 Player: notes

## Build and bring-up (recorded 2026-12-18)

- v3 board: had one assembled by the fab (PCBA), and also assembled one by hand using a DIY reflow oven and hand-soldered THT components.
- Debugged with a logic analyzer during bring-up to discover an SPI configuration issue. Full write-up: [docs/logic-captures/writeup.html](docs/logic-captures/writeup.html).

## UI redesign and Pomodoro timer (2026-12-19)

- Status: three clickable mocks made, direction not chosen, no firmware changed: [Ring](docs/ui-mocks/a-ring.html), [Crate](docs/ui-mocks/b-crate.html), [Faces](docs/ui-mocks/c-faces.html).
- The v3 backlight is hard-wired on, so any "dim" or brightness setting in the mocks can only darken colours.

## Sync tool song limit (2026-12-19)

- Raised the converter's per-playlist cap from 15 to 100 to match `MAX_SONGS` in the `lvgl-psram` firmware. The merged firmware (2026-12-19) now takes 1000 songs and 31 folders; the sync tool still stops at 100 songs per playlist and 7 playlists.
- Playlists of 100 tracks now get 3-digit filename prefixes so track 100 sorts last.
- The sync now runs 4 songs at once (`PARALLEL_SONGS` in `sync_pipeline.py`), shows each active song with its stage, and retries dropped connections. Measured on 8 songs: 104-142 s, vs 218 s one at a time (with 1 failure).
- Fixed: titles containing a period ("ft.", "Mr.") were reported as failed and left without tags or `.art`. Songs synced before 2026-12-19 may need re-syncing.

## Branches (2026-12-19)

- `feature/lvgl-psram`, `fix/bt-reconnect` and `feature/ring-ui` are merged into `master`. Both boards build and the PC tests pass; the merged build has not been flashed or tried with a speaker. Checks to do: [docs/HANDOFF.md](docs/HANDOFF.md), sections 8 and 9.
- `master` before that merge was `43a9e33`.
- Archived, renamed locally from `feature/<name>` to `archive/<name>`: `esp32cam-touch`, `wrover-n4r8`, `ram-squeeze`, `bt-only-lowmem`, `debug-console`. Older docs use the `feature/` names. Branches on GitHub were not renamed.

## Low power (2026-12-20, branch `feature/low-power`)

- Status: flashed to the v3 board 2026-12-20. Seen over serial: screen off and on, and one full deep sleep cycle ended by the short timer wake (PSRAM and SD fine after it; song choice and paused timer restored; JBL Go 3 reconnected in about 2 s, stream about 8 s later). Bluetooth shutdown takes about 6 s, wake to controls about 2 s. **Not yet tested: waking by the knob, the picture after waking, the resume position by ear, current.**
- Idle means no sound going out, no timer running, no control used. After 30 s the screen goes off; after 5 min (v3 only) the ESP32 enters deep sleep. Times are in `firmware/src/config.h`, code in `firmware/src/power/`.
- Pushing the knob wakes it. That is a reboot; song, position and timer come back, paused.
- Decision: deep sleep, because the prebuilt Arduino framework has no automatic light sleep.
- Decision: the CPU stays at 240 MHz. Going to 80 or 160 reprograms the PLL that Bluetooth also uses, so it isn't safe while connected.
- The v3 backlight is wired to 3V3 and stays lit, probably the largest drain left. Fix: a P-channel MOSFET in the display's 3V3 wire, with display RST moved to the switched side.
- To test on the player (console `blank` and `sleep` skip the waiting):
  - wakes by the knob, and the display comes up every time (try 10 or more)
  - `[PSRAM] ok` after a wake-up, and the SD card mounts
  - song carries on at the right place; speaker reconnects; time from push to usable
  - no crash while Bluetooth shuts down, with and without a speaker connected
  - current at the battery connector from a bench supply at about 4.0 V: idle, screen off, deep sleep

## Battery gauge (2026-12-20, branch `feature/low-power`)

- Status: flashed to the v3 board 2026-12-20. On USB at the end of a charge it read 4.20 V steady and showed 100%. Replugging USB was seen as "charging" by itself. Multimeter check 2026-12-20, on USB: meter 4.134 V, ADC 4.171 V, so the ADC read about 0.9% high (on battery: meter 3.94 V, screen 78% where 72% was expected). Calibrated with `batt 4134`, correction x0.9875 (perhaps about 15 mV too strong, since the cell rose while charging; redo on battery at rest). Not yet tried: a full discharge.
- No gauge chip, and the TP4056's CHRG/STDBY pins and VBUS don't reach the ESP32. The firmware reads the GPIO 36 divider every 2 s (6 dB ADC range, smoothed over about 16 s). Code: `firmware/src/power/battery_gauge.h` (logic, PC-tested) and `battery.cpp` (ADC).
- Decision: "charging" comes from the voltage. A rise of 40 mV from the lowest value seen means USB went in; a 40 mV fall from the highest means it came out. At 4.25 V or more it is always USB. Limit: switched on with USB already in, it shows a percentage until the cell has risen 40 mV (a full cell shows 100%).
- While charging there is no percentage, only "charging". On battery the percentage comes from a typical LiPo curve plus 25 mV for the load sag (estimate), and never goes up.
- Shown: ring menu (icon and %), Settings > Battery (% and volts), and a red icon on the record at 15% or less.
- Calibration: console `batt <mV>` takes a fresh raw reading and stores meter / raw as the correction in NVS (`battcal`, 10000 = x1.0, allowed 0.9-1.1). It is a setting, not code: no reflash needed, and it survives reboots and uploads (not a full flash erase). `batt 0` undoes it, `batt` prints. Measure from J2's square pad (+) to board GND, not to J2's other pad: the divider is referenced to board GND, and the protection FET sits between that and the cell's negative wire.
- The math, step by step:
  1. Pin mV: average of 32 `analogReadMilliVolts(36)` (factory eFuse calibration, 6 dB range up to about 1.75 V).
  2. Cell mV = pin mV x 3.2 (R10 220k / R11 100k), then x `battcal` / 10000. 4.20 V at the cell is 1.3125 V at the pin.
  3. Smoothing, every 2 s: `filtered += (new - filtered) / 8`. `batt` prints the smoothed value first, then "now" (this reading, corrected) and "uncorrected".
  4. On battery only: % = curve(filtered + 25 mV), straight lines between points, rounded down, and it never rises. Curve (V:%): 3.27:0, 3.61:5, 3.69:10, 3.71:15, 3.73:20, 3.75:25, 3.77:30, 3.79:35, 3.80:40, 3.82:45, 3.84:50, 3.85:55, 3.87:60, 3.91:65, 3.95:70, 3.98:75, 4.02:80, 4.08:85, 4.11:90, 4.15:95, 4.20:100.
  5. Example: 3.94 V + 25 mV = 3.965 V, between 3.95 (70) and 3.98 (75): 70 + 15 x 5 / 30 = 72%.
- Why the % is meaningless on USB: Q1 disconnects the cell from VSYS while VBUS is present, so the cell sees only the charger. In the 580 mA phase the cell's internal resistance adds about 100-150 mV; in the last phase the TP4056 holds 4.20 V whatever the charge.
- Next board (v4) ideas: VBUS divider into GPIO 39 (68k from VBUS, 100k to GND, about 3.0 V at 5 V; it could also be bodged onto v3 at module pin 5, unverified), so USB is known instead of guessed. CHRG/STDBY to a GPIO through a Schottky (cathode at the TP4056 pin, 3V3 pull-up on the GPIO side), since their LEDs pull them toward VBUS. A real % while charging needs current sensing (a gauge chip).
- Not done: shutting down at low battery. The DW01A cuts off at about 2.4 V.
- Decided 2026-12-20: build only `pcbv3`, not the `esp32cam` envs (that build took almost 2 hours).
