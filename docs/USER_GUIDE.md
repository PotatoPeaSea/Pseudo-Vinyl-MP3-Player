# Pseudo Vinyl MP3 Player — User Guide

Everything you need to load music, pair your earbuds, and use the player day-to-day. For build instructions and internals, see the [README](../README.md); for hardware wiring, see the [README's Wiring section](../README.md#wiring) (the authoritative source is `firmware/src/board/` — the [PRD](PRD.md) wiring table predates the current board and is out of date).

---

## 1. What You Need

- The player (or a breadboard prototype), charged or on USB power
- A **microSD card, formatted FAT32** (up to 32 GB)
- MP3 files (any sample rate; 44.1 kHz needs no conversion)
- Bluetooth earbuds or a speaker — audio output is Bluetooth-only, there's no wired jack
- A PC with Python for preparing album art (optional but recommended)

---

## 2. Preparing the SD Card

1. **Format** the card as FAT32.
2. **Prepare album art on your PC** (optional). The player can't decode JPEG — art is pre-converted to a device-native format:

   ```bash
   cd tools/prescale_art
   pip install -r requirements.txt
   python prescale_art.py "D:\My Music"
   ```

   For each `song.mp3` with embedded cover art this creates a small `song.art` file next to it. Prefer clicking to typing? Run `prescale_art_gui.py` instead and drop your music folder onto the window.

3. **Copy your music** (the `.mp3` *and* `.art` files together) onto the card. Any folder layout works — the player scans all folders. **Top-level folders become playlists**: put an album or mood in its own folder (e.g. `/Road Trip/song.mp3`) and it shows up as "Road Trip" in the Songs menu. Loose files at the card's root, and everything nested inside every folder, are always browsable together under "All Songs".
4. Insert the card **before powering on**. The library (up to 1000 songs) and playlist list load automatically at boot — no need to connect a speaker first.

> **Upgrading from an older version?** Art files made before July 2026 may be 240×240 or 120×120 — both work directly with the current firmware, no regeneration needed.

---

## 3. Controls

A knob you can turn, push and hold, plus Next and Previous buttons. The same rule holds on every screen:

| Control | What it does |
|---|---|
| **Turn** | Moves: volume on the record, otherwise the highlight or the value |
| **Push** | Does it: play / pause on the record, otherwise open, choose or save |
| **Hold** (0.65 s) | Goes back one level. On the record it opens the ring menu |
| **Next / Previous** | Next / previous track, on every screen. Nothing else |

Previous restarts the song if it has played for more than 3 seconds. Turning faster moves faster in lists of more than 30 songs. Looking through songs never stops or changes the music; only pushing on a song does.

For the ESP32-CAM touch version, see [its controls](ESP32CAM_TOUCH.md#touch-controls).

---

## 4. The Screens

```
Record ──hold──> Ring ──push──> Songs (playlists) ──push──> songs in it ──push──> plays, back to the record
                             ├> Timer
                             ├> Bluetooth
                             ├> Settings ──push──> Timer settings
                             └  Play mode (push changes it in place)
```

### The record (start screen)
Your album art spins like a record while sound is going out. The gold ring at the edge is the position in the song. Title and artist are near the bottom, with the time below them. A play mode other than Normal shows as a small icon at the top. If the timer runs, a second ring and a label show the time left. Turning the knob shows the volume for a moment.

The artist comes from the file name, if it is `Artist - Title.mp3`. Otherwise the folder name is shown.

### The ring
Five items in a circle: **Play mode**, **Timer**, **Bluetooth**, **Settings**, **Songs**. Turn to move, push to open. Play mode changes with each push: Normal → Shuffle → Repeat all → Repeat one. From the record, *hold, push* turns shuffle on.

### Songs
First the playlists: "All Songs" plus one for every top-level folder that has music in it. Push one to see its songs, push a song to play it. The gold dot marks what is playing. The music then continues through that playlist.

### Timer
A focus timer (pomodoro). Turn to set the length of a focus session, push to start. Leaving the screen does not stop it.

- **Focus over:** a chime sounds over the turned-down music, the screen flashes, and the break starts by itself.
- **Break over:** another chime. The next focus session waits until you push.
- Any control closes the flashing screen and does nothing else. The exception is a push at "push: start", which starts the focus session.
- After 4 focus sessions the break is a long one.
- While the timer runs, turn on the timer screen to choose: pause, skip phase, end timer, or pause the music.

The music **keeps playing in breaks**. In *Settings → Timer* you can change that to Pause; the music then comes back with the next focus session, unless you paused it yourself. There you can also set the lengths, the chime, and a playlist that starts with the first focus session.

The chime needs a connected speaker. Without one the screen says "no speaker".

### Settings
**Timer** (see above), **Battery** (charge left and the cell voltage, or "charging") and **About**. Push a timer setting to change it, turn, then push to save or hold to cancel.

### Bluetooth
Your speaker and the devices found nearby. See the next section.

---

## 5. Pairing Bluetooth Earbuds

1. Put your earbuds/speaker in **pairing mode**.
2. Hold the knob, turn to **Bluetooth** and push. (While the record says "Waiting for speaker", a push goes straight there.) The player scans continuously — nearby devices appear in the list within a few seconds.
3. Turn the knob to your device and push. Below its name it says "Connecting…", then "Connected".
4. Play a song. Audio now streams to your earbuds.

**Auto-reconnect:** the player remembers your device and reconnects to it automatically on every boot and after a dropout — you only pair once. The speaker only needs to be switched on, not in pairing mode. It can take 10–20 seconds for sound to start. To switch to different earbuds, just pick another device from the Bluetooth list.

**No sink connected?** Playback politely waits (it won't silently burn through your playlist) until a device connects.

---

## 6. Tips & Limitations

- **Other sample rates are converted.** The Bluetooth link runs at a fixed 44.1 kHz; files at 48 kHz or other rates are converted while playing, so they play at the right speed.
- **Song length shows "-:--" for the first second or two of a track**, then settles on a number and stays there. It's estimated from how much of the compressed file has been read so far (not read from the file's tags), computed once early in the track and held fixed afterward rather than continuously refined.
- **Volume, play mode and timer settings are remembered**, as is your paired device.
- **Album art without the tool:** songs without an `.art` file show a gold record label instead — everything else works normally.
- **The library is capped at 1000 songs** for the whole card and 31 folders. Songs past that are not listed.
- **Titles in Chinese, Japanese or Korean** show as boxes: the fonts only cover Latin, Greek and Cyrillic letters.

---

## 7. Charging & Power

- Charge via the **USB-C** port (about 0.6 A on PCB v3). Charging works while powered off.
- The **slide switch** turns the player off. On PCB v3 the battery stays connected to the charger, so it still charges.
- **Idle saving:** with no music and no running timer, the screen goes off after 30 seconds (its backlight stays lit). Any control brings it back; that first press or turn does nothing else.
- After 5 minutes the player goes into deep sleep (PCB v3). **Push the knob** to wake it. It starts up again and returns to the same song and timer, paused.
- The battery level shows in the middle of the ring when you hold the knob. When it is low (15% or less) a red battery appears at the top of the record. While USB is plugged in it says "charging" instead of a percentage.
- Battery life target is ≥4 hours of Bluetooth playback (depends on the cell fitted).

---

## 8. Troubleshooting

| Symptom | Likely cause / fix |
|---|---|
| **"no songs on the card" / empty song list** | Card not FAT32, not inserted fully, or inserted after boot. Power-cycle with the card in. |
| **Board won't boot at all with SD module wired** | If your SD module has a pull-up wired to GPIO 12, it must not be connected there. See the wiring notes in the [README](../README.md#wiring) (`firmware/src/board/` is the authoritative pin source). |
| **My earbuds never appear in the list** | Make sure they're in *pairing* mode (not just on), and close to the player. Some devices only advertise for ~60s — re-enter pairing mode. |
| **Connected, but no sound** | Check a song is actually playing (the record spins) and volume isn't at 0. |
| **Music sounds too fast/slow** | The player converts other sample rates itself, so check the `[Audio] Format` line in the serial log and try re-encoding the file. |
| **Songs play but art shows a plain gold label** | No `.art` file next to the MP3, or the art file is larger than 240×240 / corrupt. Re-run the pre-scaler tool (`--force` to regenerate); check the serial log for the exact reason. |
| **Playback "frozen" ("Waiting for speaker")** | No Bluetooth sink connected — playback holds until your earbuds connect. |
| **Wrong/garbled colors on screen** | SPI wiring issue on the display (check MOSI/SCLK/DC against `firmware/src/board/`), or drop `SPI_FREQUENCY` from 40MHz to 27MHz — both display and SD are GPIO-matrix routed on this board, which makes 40MHz more marginal than an IOMUX-native pin would be. |
| **Volume knob scrolls instead of changing volume** | You're in a menu — hold until you are back on the record. |

Still stuck? Connect USB and open a serial monitor at **115200 baud** — the firmware logs every boot step (`[SD]`, `[BT]`, `[Audio]`, `[UI]`) and most failures are named explicitly there.
