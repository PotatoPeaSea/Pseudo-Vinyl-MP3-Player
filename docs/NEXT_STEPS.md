# Next steps

_Updated 2026-12-16. Board: PCB v3, running the `pcbv3` firmware._

The v3 firmware is not committed yet. It is in the worktree `.claude/worktrees/agent-a13c832152e71e840`.

## Firmware

- [ ] **View a playlist without playing it.** Opening a playlist currently stops the music, because it replaces the loaded song list. Keep the list being browsed separate from the list being played, and only switch when a song is selected.
- [ ] **Change how shuffle is triggered.** Today it is hold Next on Now Playing, or `mode` over serial, and it steps through Normal, Shuffle, Repeat All and Repeat One. The replacement is not decided.
- [ ] **OTA updates (potential).** Not decided. See the notes below.

### OTA notes

- The current `huge_app` partition layout has one app slot, so it can't do OTA.
- The firmware is 1.65 MB. The flash is 4 MB, which could hold two slots of about 1.9 MB. Adding WiFi makes the firmware bigger, so it might not fit (unverified).
- WiFi and Bluetooth would also compete for RAM and the radio, so updates would probably need their own mode with Bluetooth off.
- Updating from a file on the SD card is an alternative that avoids WiFi. It still needs the two-slot layout.
- Changing the partition layout takes one more flash over USB.

## Wired headphones (on the v3 board, no respin)

Wanted because of board cost; headphone use is required. Candidate: Adafruit TLV320DAC3100 (product 6309), not bought.

- Planned wiring from J5 (untested): 3V3, GND, IO14 BCK, IO13 WSEL, IO15 DIN, IO0 SDA, IO1 SCL, EN to RST. Serial log is lost while SCL is on IO1.
- Fit check in Fusion (2026-12-16, board turned to run front to back, jack on the USB side): battery up to 40 x 40 x 7 mm (buy a listed length of 38 or less). The board clips both screw bosses at the knob end as placed.
- Proposed, not modelled: slide the board +0.3 mm in x and +3.3 mm in y. Its mounting hole then lands on the (103, -83) case screw and the jack is flush with the outer wall. Needs a jack hole, a 1.6 mm relief under that boss and the +y battery rib trimmed.
- Stock (2026-12-16): Adafruit, PiShop.ca and DigiKey Canada showed none; DigiKey expected some 2027-03-01. An eBay.ca listing may have stock (unverified).
- Not done: case changes, firmware. For a cell under about 600 mAh, raise R3 to lower the charge current.

## Next PCB

- [ ] **Flip the display header (J3).** The display's pin order is the reverse of the v3 header. From pad 1, the new order should be `RST CS DC SDA SCL GND VCC`. This removes the two bodge wires (GPIO 22 to GND, GPIO 27 to 3V3). The firmware will need a new board pin map.
- [ ] **Put the display's VCC on a MOSFET.** On v3 the backlight is always on and firmware can't turn it off. Switching VCC lets idle sleep turn off the whole display.
  - Use a P-channel MOSFET between 3V3 and display VCC, with a gate pull-up so the display is off by default.
  - It needs one GPIO. 22 or 27 would be free if CS stays tied to GND and RST stays tied high.
  - If RST is tied high, tie it to the switched VCC, not to 3V3.
  - Set the display's signal pins low while it is off, so they don't feed power into it. Initialize the display again after turning it on.

## Also found during bring-up

Not yet agreed as work to do.

- **Bluetooth auto-connect:** after a restart, the player only connects if the saved speaker shows up in a scan. Calling the saved speaker directly first should fix it.
- **Idle sleep:** there is none. The player stays fully on until SW1 is switched off.
- **Play mode:** it resets to Normal on restart, and the Normal icon looks like repeat.
- **Song limit:** at most 15 songs load per list (`MAX_SONGS`).
- **Taller case (2026-12-19):** the battery was too tall for the printed case, so floor-to-PCB went from 9.5 to 11.0 mm (8.5 mm cell + 2.5 mm gap). Print `CAD/Enclosure_v3_print_in_place_tall_90stop.stl` (with cover) or `CAD/Enclosure_v3_tall.stl`; M2x16 screws and the lid are unchanged. Not test-printed. The STLs were stretched from the older meshes; the Fusion scripts have the new values but the `.f3d` has not been rebuilt. The case 3MFs in `CAD/print/` still have only 8.5 mm.
- **Cover stop (2026-12-19):** the cover prints flat at 180 degrees, clicks past two flexing catches the first time it is folded up, then stops at about 86 degrees. Not test-printed: try `CAD/hinge_test_v3_tall_90stop.stl` first. Made as a mesh edit; the same catch is in `CAD/enclosure_v3_pip_fusion.py` but that code has not been run in Fusion.
- **Battery:** do not connect the LiPo until the charger holds a steady 4.15-4.25 V with a test load.
- **Heat:** not measured yet. Check U4, the ESP32 and the TP4056 after 20-30 minutes of playback.

## Found in use, 2026-12-18

- [ ] **Next and Prev are swapped** (confirmed in use). Pins swapped in the `lvgl-psram` worktree (`board_pcb_v3.h`). Flashed 2026-12-18; buttons not yet re-tested by hand.
- [ ] **Song shows as playing but is silent.** One cause found in the log: a song picked before the speaker connects fills the buffer, and the 4 s stall watchdog disconnects the speaker before the Bluetooth library's 10 s heartbeat starts the audio. Fix: playback waits for `BtMgr::isStreaming()` (`audio_manager.cpp`, `lvgl-psram` worktree). Flashed 2026-12-18: the speaker connected and the stream started 3 s later; sound not confirmed, log ended when USB was unplugged.
- [ ] **Reconnect to the saved speaker.** Discovery only finds speakers that are in pairing mode. `BtMgr::maintain()` now calls the saved speaker's address directly at start-up and after a dropout (`bt_manager.cpp`, `lvgl-psram` worktree). Flashed 2026-12-18, not yet seen reconnecting. The address is learned the first time the speaker is found by a scan.
- [ ] **Display sometimes stays dark at power-up.** Cause not found. Suspects (unverified): a bodge wire or header joint if there is no backlight at all; if the backlight glows, the panel missing its start-up commands, since CS is tied low and RST is tied high and firmware can't reset it.
- The player now runs the `lvgl-psram` worktree build (flashed 2026-12-18, uncommitted).
- Also flashed 2026-12-18, not yet confirmed by hand (`lvgl-psram` worktree): one volume curve instead of two, the speaker's reported volume no longer scales the audio, a volume bar on the right edge of Now Playing, "Waiting for speaker" while no audio stream is running, and an `[Audio] level` line in the serial log every 5 s.
- **Slow playback:** the songs are 48 kHz and A2DP is fixed at 44.1 kHz, so they played 8% slow and low. `audio_manager.cpp` now converts to 44.1 kHz stereo. Checked numerically, not yet by ear.
- **Knob was reversed** (`ENC_REVERSED 1` now). It had turned the volume down to 2/21, the likely reason songs seemed silent even once connected.
