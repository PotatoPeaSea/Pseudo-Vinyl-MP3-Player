# Handoff — spin/shadow follow-ups + an open duration-display bug

Items 1 and 2 were implemented and flashed 2026-07-23 (same COM10 board as
the WROVER bring-up). Item 3 is a new bug found by the user after flashing
item 1's fix and is **not yet root-caused** — that's the next thing to pick
up.

---

## 1. True 60fps vinyl spin

**Status:** implemented, flashed, AND visually confirmed by the user on the
panel — smoother than before.

Two changes were needed, in this order:

1. `firmware/src/lv_conf.h`:
   ```c
   #define LV_DISP_DEF_REFR_PERIOD  16   // ms — match UI_REFRESH_MS for a real 60fps redraw
   ```
   This was previously unset, silently falling back to LVGL's default 30ms
   (~33fps) — `vinyl_angle` advanced at 60Hz but only ~33 of those steps/sec
   ever reached the screen.
2. Even with a genuine 60Hz redraw, the user reported it still looked
   jittery — the redraw rate was never the whole problem. `VINYL_SPIN_SPEED_DEG`
   in `firmware/src/config.h` was **2°/frame** (120°/s, one rotation every
   3s); each per-frame jump was large enough to look stepped/strobed even
   at a confirmed 60Hz redraw. Halved to **1°/frame** (60°/s, one rotation
   every 6s) — user confirmed this looks better. If it's still not smooth
   enough, keep lowering this value (tradeoff: slower apparent rotation)
   rather than looking for another redraw-rate problem — the redraw rate
   itself is now confirmed fine.

Zero RAM cost either way (both are timing/step constants, not buffers).
Builds clean on both `esp32dev` and `esp32dev-debug`.

**Still open:** if a USB power meter is available, comparing idle-playback
current at 30ms vs. 16ms `LV_DISP_DEF_REFR_PERIOD` would answer the "is the
power cost noticeable" question raised in the original analysis — still
unmeasured.

---

## 2. Drop shadow on the Now Playing title text

**Status:** implemented (stacked dual-label technique), flashed. Visual
legibility and — critically — the scrolling title's shadow staying in sync
over a long scroll are NOT yet verified on hardware.

Implementation, in `firmware/src/display/ui_manager.cpp`:

- `COL_TEXT_SHADOW` (near-black) added to the color block.
- `np_title_label_shadow` and `np_time_label_shadow` — duplicate labels,
  same text/font/width/alignment as the real ones, offset `+1,+1`,
  `COL_TEXT_SHADOW` at `LV_OPA_60`, created *before* (so behind, in z-order)
  their real counterparts.
- `UI::setNowPlaying` / `UI::setProgress` write both the real and shadow
  label in the same call, guarded by the existing change caches so this
  doesn't add extra 60Hz label churn.
- `clearWidgetRefs()` nulls both shadow pointers on screen teardown.

**Known risk, called out in the original analysis and still unverified:**
`np_title_label` scrolls (`LV_LABEL_LONG_SCROLL_CIRCULAR`); its shadow copy
was built with identical properties so LVGL's scroll animation should track
in lockstep, but this needs eyes on the device over *several full scroll
loops*, not a glance — small creation-order/timing differences are the
likely failure mode if it drifts. `np_time_label` doesn't scroll, so its
shadow is much lower-risk and was done first per the original recommendation
to prove the technique.

**Fallback, if the title shadow is seen to drift on hardware:** replace the
dual-label pair for `np_title_label` with a low-opacity dark backing plate
(a plain `lv_obj` sized to the label's bounding box, `bg_opa`+`bg_color`,
same pattern `np_art_holder` already uses for circular clipping) — simpler
to keep in sync, though not a true per-glyph shadow. Not implemented; only
worth doing if the dual-label title is confirmed broken on hardware.

---

## 3. Now Playing total-duration is wrong — four fix attempts, latest flashed NOT yet confirmed

**Status:** the "keeps changing" symptom (attempts 1–3) and the "wrong
value" symptom (attempt 4) turned out to be two separate bugs, found in
sequence because fixing the first one is what exposed the second — freezing
the estimate (attempt 3) made it stop flickering, which is when the user
confirmed the *frozen* number itself didn't match the song's actual length.
Attempt 4 (ID3v2 tag accounting, below) is flashed as of 2026-07-23 but
**not yet confirmed on hardware.**

**Background:** `AudioMgr::durationSec()` (`firmware/src/audio/audio_manager.cpp`)
has never parsed an ID3/Xing header for the real duration. It estimates:
`decoded seconds so far × file size ÷ compressed bytes consumed so far`
(exact for CBR, should converge for VBR). The original hypothesis was that
this raw instantaneous ratio is too noisy frame-to-frame — SD reads land in
bursts (`consumed` jumps, then sits flat) while decoded output grows
smoothly, so the ratio swings, worst early in a track when the denominator
is small.

**First fix attempt (superseded):** added a low-pass filter (90/10
exponential smoothing) plus a warm-up threshold, reset per track. Confirmed
insufficient on hardware.

**Root cause found by re-reading the call pattern, not by guessing again:**
`AudioMgr::durationSec()` is called every UI frame — 60Hz, from
`main.cpp`'s `uiTask` (`UI::setProgress(AudioMgr::positionSec(),
AudioMgr::durationSec())`) — but `positionSec()`, the ratio's *numerator*,
only advances once per whole **decoded** second (integer division of
`meter.bytes` by the byte rate). The *denominator*, `curFile.position()`
(compressed bytes consumed), keeps growing continuously as SD reads land
throughout that ~1-second window. So within any single decoded second, the
ratio `posSec * fileSize / consumed` sawtooths downward as `consumed` grows
against a frozen `posSec`, then snaps back up when the next second ticks
over — a real, deterministic ~1-second-period oscillation, not noise. The
first fix's 90/10 filter, reapplied on every 16ms frame, decays to near-zero
memory within ~150ms — far shorter than the 1s period it needed to average
across — so it tracked the sawtooth almost exactly instead of damping it.
That matches the user's report precisely: the ratio itself is in the right
ballpark ("the estimate is correct"), but the display never settles
("changing... not static").

**Second fix attempt (flashed, confirmed still broken by the user):** only
take a new sample when `positionSec()` actually advances (once per decoded
second) instead of every UI frame, to remove the intra-second sawtooth by
construction. User's follow-up report: still not static.

**Third fix attempt — the actual root cause was the design, not the
sampling.** Both prior attempts kept the same premise: durationSec() is a
*live* value, continuously recomputed and refined for as long as the track
plays. That premise is wrong. A song's duration is fixed — it doesn't
change over time, so nothing about *displaying* it needs to keep updating.
The estimation method genuinely can't produce a perfect number in one shot
without parsing MP3 metadata (no ID3 `TLEN`, no Xing/VBRI frame-count
parsing — deliberately out of scope, see the README's Audio Pipeline
section), but there's no requirement that an imperfect estimate be
continuously re-sampled forever. Whatever residual noise is in the
sampling (never fully diagnosed — see the two abandoned root-cause threads
below), it stops being visible the moment the number simply isn't
recalculated anymore.

**Fix (attempt 3):** `durationSec()` now computes the estimate **once per
track** — after waiting for a larger, more reliable sample (`consumed >=
64KB` and `posSec >= 2`) — caches it in a `frozen` static, and returns that
cached value unconditionally afterward. Reset only on a `currentIdx` change
(new track). Before the freeze point, returns 0 ("0:00 / 0:00" briefly at
track start). **Confirmed this stopped the flickering** — user's follow-up:
the frozen number no longer changes, but it's the wrong number.

---

### Attempt 4: the frozen value itself was wrong — ID3v2 tag not accounted for

**Root cause:** `curFile.position()` (the ratio's denominator, "bytes
consumed") counts *every* byte physically read from the file, including any
ID3v2 tag at the front — helix silently skips the tag via its frame sync
without reporting how much it skipped, so `positionSec()` (the numerator,
decoded audio) doesn't start counting until real audio frames begin. Tags
carrying embedded album art (common on MP3s whose *source* files were never
stripped — this project's `prescale_art` tool writes a separate `.art`
file, it doesn't touch the original MP3's tag) can run tens to hundreds of
KB. That inflates "consumed" relative to actual decoded audio and
systematically biases the ratio toward too-short, regardless of when or how
often it's sampled — which is exactly why attempts 1–3 (all focused on
*when* to sample) never touched it.

**Fix:** `doPlay()` (`firmware/src/audio/audio_manager.cpp`) now reads the
first 10 bytes on file open and checks for the `"ID3"` magic. If present, it
decodes the syncsafe 4-byte size field (7 bits/byte, per the ID3v2 spec) to
get `id3TagSize`, then seeks back to 0 before handing the file to the decode
pipeline (which still needs to see and skip the tag itself). `durationSec()`
now computes the ratio using `consumed - id3TagSize` over
`curFileSize - id3TagSize` instead of the raw file-relative byte counts, so
the tag no longer dilutes the audio-only bitrate estimate.

**Known gap, not implemented:** this only handles an ID3v2 tag at the
*front* of the file. A trailing ID3v1 tag (fixed 128 bytes, ancient format)
or APEv2 tag at the *end* would very slightly inflate `curFileSize` the same
way — not corrected for, but 128 bytes is noise-level next to a multi-MB
file, unlike a multi-hundred-KB ID3v2 tag, so this wasn't judged worth the
complexity. Revisit only if durations are still measurably short after this
fix.

**If STILL wrong after this fix**, the value literally cannot change mid-
track anymore (frozen), so a wrong number now means the *one-shot
computation itself* is off — check next, in order of likelihood:

- Whether the file actually has a Xing/VBRI header the sample window is
  landing inside of, or a genuinely non-uniform bitrate profile (e.g. a
  quiet intro encoded at a much lower bitrate than the rest of a VBR file) —
  the 2-second/64KB sample point is still just an extrapolation from
  whatever the first few seconds of *audio* happen to look like, which for
  true VBR isn't necessarily representative of the whole file.
- Add a temporary `Serial.printf` in `doPlay()` logging `id3TagSize` and
  `curFileSize` per track, and one in `durationSec()`'s freeze branch
  logging `posSec`, `audioConsumed`, `audioTotal`, and the resulting
  `frozen` value — compare against the file's actual known duration (e.g.
  from a PC media player) rather than guessing further from source alone.
- A cross-task read race: `curFile` is opened/read/closed exclusively by
  the audio task, but `durationSec()` runs on the UI task and reads
  `curFile.position()`/`curFileSize`/`id3TagSize` without synchronization.
  Nothing in this codebase currently protects that.

---

## 4. Power-efficiency pass — flashed and running; no crashes, no power measurement yet

Four changes. Flashed to the COM3 board 2026-09-02 and left running through
boot, SD mount, BT discovery, and simulated playback/navigation (see item 6
below for the full session) with no crash, no watchdog reset, no `[BT]
underrun`/`ringbuf send timeout` messages — so at minimum the 160MHz clock
and 8KB SD chunk aren't breaking anything outright. Still NOT confirmed:
no USB power meter used, so the actual power savings are unmeasured, and
no real BT sink was connected during this session (target speaker wasn't
in range) so audio-under-160MHz-load specifically hasn't been exercised —
only silent/held playback (see item 6). Builds clean on both `esp32dev`
and `esp32dev-debug`. In rough order of risk:

1. **Halved the LVGL redraw rate** (`firmware/src/lv_conf.h`
   `LV_DISP_DEF_REFR_PERIOD` 16→32ms, `firmware/src/config.h`
   `UI_REFRESH_MS` 16→32ms, kept in lockstep on purpose — see the mismatch
   bug this exact pairing already caused once, item 1 above). Vinyl spin
   still advances exactly 1°/rendered frame (`VINYL_SPIN_SPEED_DEG`,
   unchanged), so the per-frame jump that was confirmed non-jittery is
   preserved — the visible effect should be a slower rotation (~12s/rev
   instead of ~6s), not choppiness. **Watch for:** if it looks jittery
   anyway, the redraw-rate assumption above is wrong and needs revisiting;
   if the rotation speed itself is undesirable, adjust
   `VINYL_SPIN_SPEED_DEG` rather than reverting the redraw rate.
2. **SD read chunk size** (`firmware/src/audio/audio_manager.cpp`
   `AudioMgr::init()`, `SD_READ_CHUNK_BYTES` in `config.h`) grown from the
   `audio_tools::StreamCopy` library default of 1KB to 8KB — fewer, larger
   SD reads per second of playback. Applied via `copier.resize()` after
   `decoder.begin()` in `AudioMgr::init()` (i.e. after `psramInit()` has
   run, per the static-init-order caution already documented for this
   project), not at `copier`'s static construction. >4KB allocations land
   in PSRAM automatically per the project's existing malloc config, so this
   is not competing with the internal-SRAM budget the WROOM-32 era fought
   over. **Watch for:** `[BT] underrun` / `ringbuf send timeout` messages
   in serial — a bigger read could in theory make SD-read latency spikes
   larger (fewer but longer blocking reads), though the BT ring buffer
   should absorb it same as before.
3. **CPU clock dropped 240MHz → 160MHz** (`firmware/platformio.ini`,
   `board_build.f_cpu`). A fixed boot-time clock, not runtime dynamic
   scaling — deliberately avoided given how timing-sensitive this project's
   audio/BT path has proven (helix decode watchdog, A2DP stall watchdog).
   160MHz is Espressif's documented floor for full BT Classic support (only
   sub-80MHz drops it), so there's real margin, but decode headroom at
   160MHz vs. 240MHz has never been measured on this hardware. **This is
   the riskiest of the four changes — if audio stutters or drops after
   flashing, revert this line first** before touching anything else, then
   re-test in isolation from items 1–2 above.
4. **Backlight dimming was investigated and is NOT possible on this
   hardware** — `firmware/src/display/display_manager.cpp` confirms the
   GC9A01 module's backlight is hardwired on-board with no control pin
   (`Display::setBacklight()` is already a documented no-op). Not
   implemented; would need a hardware mod (cut the BL trace, wire it to a
   spare GPIO) to ever be possible.

**Not changed, investigated and found already optimal:**
- **BT discovery/scanning power**: confirmed via the `ESP32-A2DP` library
  source (`BluetoothA2DPSource.cpp`, `ESP_BT_GAP_DISC_RES_EVT` handler) that
  discovery is cancelled (`esp_bt_gap_cancel_discovery()`) the moment the
  saved target device is seen, and only restarts on disconnect. Matches
  `bt_manager.h`'s documented behavior ("discovery runs continuously while
  unconnected"). No continuous-scan-while-connected drain exists to fix.
- **Decoder re-init frequency**: `decoder.begin()` (the ~25KB helix
  free+realloc) only runs at boot and once per track start — never per
  frame or per UI tick — and the per-track call is load-bearing (resets the
  parser for the new file's byte stream), not incidental. Nothing to trim
  without reintroducing the exact watchdog-spin failure mode already
  documented for this decoder (`AudioMgr::init()`'s comment,
  `doPlay()`'s).

---

## 5. Display sleep on idle — flashed 2026-09-02, sleep+wake confirmed working

`Display::sleep()`/`wake()` (`firmware/src/display/display_manager.cpp`)
send the GC9A01's `DISPOFF`+`SLPIN` / `SLPOUT`+`DISPON` command sequence
over SPI to put the panel driver into low-power mode. Driven from
`uiTask` (`main.cpp`) off a new idle timer: `Input::msSinceActivity()`
(`input_manager.cpp`, timestamped on every real/injected button or encoder
event) compared against `DISPLAY_IDLE_SLEEP_MS` (30s, `config.h`). Sleeps
regardless of playback state — audio keeps streaming over Bluetooth with
the panel asleep. `UI::update()`/`Display::update()` (vinyl-spin math +
LVGL flush) are skipped entirely while asleep to avoid burning CPU/SPI on
an invisible screen.

**Known limitation, not a bug:** this module's backlight is hardwired to
3.3V on-board with no GPIO in the loop (`Display::setBacklight()` has
always been a no-op — see item 4 above). Sleep therefore stops the panel
driver but the backlight stays lit — expect a dim/blank glow, not a
visually black screen, until/unless the backlight is rewired through a
GPIO-driven MOSFET (discussed with the user, not yet done — see the wiring
notes below for what's needed if that mod happens).

**UX tradeoff, not yet reconsidered:** the button press that wakes the
panel also performs its normal action (e.g. pressing Next while asleep
both wakes the screen and skips a track) — it is not swallowed as a
wake-only tap. Revisit if that proves annoying on hardware.

**Confirmed on hardware (COM3 board, 2026-09-02):** after 30s with no
serial input, log showed `[Display] Sleeping (panel driver only...)` right
on schedule, board kept running normally afterward (BT discovery continued
uninterrupted, no crash/reset). Sending an injected input afterward
produced `[Display] Woke` immediately, also with no crash. `SLPIN`/`SLPOUT`
work on this GC9A01 module and don't hang the SPI bus either direction.

**Still not verified:** whether waking leaves visible garbage before the
next full-screen redraw (needs eyes on the panel — this session only had
serial access, no camera), whether 30s feels right in practice, and the
backlight-stays-lit limitation above is unconfirmed by eye (expected from
the hardware docs, not yet actually looked at).

---

## 6. Full pin rewiring — display + SD moved, SD now SDMMC not SPI — flashed and mounting

User-directed rewiring, done live over chat pin-by-pin (including one
mid-message correction to the display RST pin). Flashed to the COM3 board
2026-09-02 (`pio run -t upload --upload-port COM3`) and boot-tested over
serial — **the actual hardware this was wired for has not been confirmed
to physically match `config.h` yet** (this session flashed whatever board
was on COM3; if that's not the freshly-rewired board, none of the
confirmations below mean anything — verify it's the right board first).
Builds clean on both `esp32dev` and `esp32dev-debug`.

**Confirmed from the boot log on COM3:**
- `[SD] Mounted — 187 MB used / 7645 MB total`, `[SD] Found 3 playlist(s)`,
  `[SD] Loaded 15 MP3 files` — `SD_MMC.begin()` on the fixed IOMUX pins
  (14/15/2) mounted successfully and read the existing card correctly.
- `[Display] TFT + LVGL initialized`, `[UI] Screen 1 shown` — the GC9A01
  initializes on its new SPI pins (23/19/22/21/27) without error.
- `[PSRAM] ok: size=4192107 ...`, heap figures in the expected range
  through boot, storage mount, and BT init — no allocation failures.
- Debug-console-injected input (`cw`/`ccw`/`next`/`prev`/`press`/`play`)
  exercised the full event path — track change, screen navigation
  (Playlists→Song List), `.art` file load (90×90, 16200 bytes) — cleanly,
  repeatedly, no crash or heap regression across the sequence.
- Ran for several minutes total (BT continuously discovering, since the
  saved target speaker wasn't in range) with no watchdog reset, no crash,
  no `[BT] underrun`/`ringbuf send timeout`.

**NOT confirmed — debug-console injection bypasses the actual GPIO reads:**
whether the *physical* encoder switch (now GPIO 5) and Next button (now
GPIO 18) actually respond to a real press — `Input::inject()` pushes
straight into the event queue, never touching `Input::poll()`'s
`digitalRead()` calls, so a solder bridge, a swapped wire, or a pin left
unconnected on the physical rewiring would not show up in this test. **A
real physical press on every button/the encoder is still needed** before
trusting the new wiring. Also unconfirmed: actual BT audio to a real
speaker (none was in range this session — only silent/held playback was
exercised, per `AudioMgr::loop()`'s no-sink hold path), and anything
requiring eyes on the panel (colors, orientation, rotation — GC9A01
`setRotation(0)` is unchanged from before, but was never re-verified
against the new wiring).

**Display** (`firmware/src/config.h`, `firmware/platformio.ini` TFT_eSPI
flags — kept in sync, both updated): MOSI 0→23, SCLK 5→19, CS 2→22,
DC 23→21, RST 15→27. Still GPIO-matrix routed, still no strapping-pin
exposure (none of the new five are boot-strap pins — the old GPIO 0/MOSI
strapping caution no longer applies and was removed from the comments).

**SD card**: switched from SPI (`SD.h`, HSPI, pins 21/18/22/19) to the
ESP32's dedicated SDMMC peripheral in 1-bit mode (`SD_MMC.h`), pins
CLK=14, CMD=15, D0=2 — per the user's Freenove WROVER board reference
(`Sketch_03.1_SDMMC_Test.ino`). This is not a pin *preference*: on classic
ESP32 the SDMMC peripheral's pins are fixed in the IOMUX and not
GPIO-matrix routable, so 14/15/2 are the only values that work in 1-bit
mode — `SD_MMC.begin()` uses them as the hardware default, no `setPins()`
call needed (that API only does anything on GPIO-matrix-capable chips like
S3, per the framework header). Touched files:
`firmware/src/storage/sd_manager.cpp` (mount + every `SD.`→`SD_MMC.` call)
and `firmware/src/audio/audio_manager.cpp` (`doPlay()`'s file open). The
`File`/`fs::FS` API surface is identical between the two libraries, so no
other call sites needed changes.

**Two pin collisions surfaced by the SD/display move, resolved by moving
the conflicting peripheral, not the new SD/display pins** (both in
`config.h`):
- New display RST (27) collided with the existing `PIN_ENC_SW`. Moved the
  encoder switch to GPIO 5 (freed when display SCLK moved off it).
- New SD CLK (14) collided with the existing `PIN_BTN_NEXT`. Moved the
  Next button to GPIO 18 (freed when SD MOSI moved off it, no longer used
  now that SD is SDMMC not SPI).

**Side effect worth knowing:** GPIO 12's old strapping caution (a pull-up
there at boot selects the wrong flash voltage) is now moot — 1-bit SDMMC
mode never drives D1/D2/D3 (GPIO 4/12/13), so nothing touches GPIO 12 at
all anymore. Left the pin unused anyway (no reason to reclaim it).
**Update (section 7):** GPIO 12 is now configured as an unconnected input
by `TFT_MISO=12` — still never driven, so the strapping argument holds.

**Verify next, in order:** that `SD_MMC.begin()` actually mounts the card
on real hardware (never tested — the SPI path was the only one ever
flashed), that the display initializes correctly on its new SPI pins
(GC9A01 init sequence itself is unchanged, only which GPIOs drive it), and
that the two reassigned controls (encoder press, Next button) still
register — same debounce/poll code, new pins, should be transparent, but
unverified.

---

## 7. Blank display ROOT CAUSE found and fixed — SCLK was killed by TFT_MISO=-1 (2026-11-23)

**Symptom:** panel fully blank on the rewired pins (section 6); dropping
SPI_FREQUENCY to 20MHz (2026-09-02) made no difference.

**Root cause:** `TFT_MISO=-1`. TFT_eSPI calls
`spi.begin(TFT_SCLK=19, TFT_MISO=-1, TFT_MOSI=23, -1)`. The Arduino core
(`esp32-hal-spi.c`) attaches SCLK to GPIO 19 as an output, then
`spiAttachMISO(-1)` substitutes the VSPI default MISO — **GPIO 19** — and
calls `pinMode(19, INPUT)`, disabling the clock driver. MOSI/CS/DC/RST were
all fine, so the init data went out with **no clock** and the panel never
latched anything. Frequency and wiring were never the problem.

**Found with a Kingst LA2016 (sigrok), 100 MHz, ch0=SCLK19 ch1=MOSI23
ch2=DC21 ch3=RST27 ch4=CS22:** before the fix SCLK had 0 transitions while
CS/DC/MOSI were fully active (49k MOSI edges per 240x240 fill). SCLK at the
ESP32 pad and at the display's SCL pin were both flat, ruling out the
trace/connector. After the fix: ~789k SCLK edges per fill (~40 MHz), and
decoding MOSI on SCLK rising edges gave valid CASET/RASET/RAMWR followed by
solid colour fills (F800 red, 07E0 green) from the disptest build. Panel
confirmed working by the user.

**Fix:** `-DTFT_MISO=12` in `firmware/platformio.ini` (comment there + note
in `config.h`). GPIO 12 is unconnected (the display has no MISO), so it is
just a floating input — never driven, and it is only a strapping pin at
reset. Do NOT set it back to -1. (`-DUSE_HSPI_PORT` would also work — its
default MISO is also 12.)

**Flashed/verified:** `disptest` env only (COM25, CH340). The shared flag
means `esp32dev`/`esp32dev-debug` get the fix but have NOT been rebuilt or
flashed with it yet — do that and confirm the real UI renders.

**Test-rig notes:** the board used for this was an ESP32-WROOM module, not
the WROVER the firmware targets (`-DBOARD_HAS_PSRAM` is WROVER-only) — the
display fix is identical on both, but PSRAM/full-firmware behaviour was not
tested on it. To capture the init, hold EN low, arm a triggered capture
(CS falling), then release EN; the LA2016 only supports r/f/0/1 triggers,
not "any edge", and its buffer is ~2M samples (20 ms at 100 MHz).

---

## 8. Speaker reconnect, resampling and v3 controls (`feature/lvgl-psram`, 2026-12-19)

**Working on a v3 board:** the saved speaker (JBL Go 3) is called by address
about 2s after start, connects and streams; a 48kHz file plays (serial log,
2026-12-18). The user also confirmed Bluetooth playback by hand. Encoder
direction and Next/Prev were set to match the assembled player.

**Not re-tested before the merge:** no speaker was available on 2026-12-19.
The Bluetooth and audio code is unchanged since that log. With the speaker
off, the 15s call/scan cycle runs without resets or a frozen UI.

**Two reconnect bugs found by reading the code, fixed on `fix/bt-reconnect`
but not merged, because the fixes need a test with a speaker:**

- `callDevice()` connects directly when no scan is running. The ESP32-A2DP
  library then stays in `UNCONNECTED`, ignores the connection and never starts
  audio. The window is short (scans run almost all the time).
- If the speaker suspends the stream but stays connected, playback waits
  forever: nothing is written, so the stall watchdog in `writeAudio()` cannot
  fire. Switching the speaker off and on gets out of it.

**To check with a speaker:** switch it off and on during a song (music should
resume by itself), and listen for stutter over a few songs.

**Known small issue:** when the first song after boot, or after a song with
another sample rate, starts, its first moment is still converted at the old
rate, because the rate is only read after the first decoded chunk.

---

## 9. Ring UI and focus timer (`feature/ring-ui`, 2026-12-19)

Spec: `docs/ui-mocks/a-ring.html`. How it is built: README, "Display & UI".

**Tested on a PC** (`firmware/test/host/run.sh`): timer, navigation, library,
settings, chime mix (44.1 and 48kHz), and every screen, with the real sources
against stand-ins for the hardware.

**To check on the player, without a speaker:**

- Controls: one click of the knob is one row; hold (0.65s) feels right; Next
  and Prev work on every screen.
- Fast turning in a long list: does it jump too far or too little?
- Text is readable at arm's length, above all the 12px lines.

**To check with a speaker:**

- Connects and plays as before; then the points in section 8.
- Browse playlists while a song plays, and skip quickly through several songs
  with covers: no dropouts.
- The record turns smoothly while a song plays.
- Let a focus session and a break end with music playing, with music paused,
  and with "Music in breaks" on Pause. The chime is loud enough at low and at
  high volume, the music dips and returns without a click.
- Switch the speaker off during a phase end: the screen says "no speaker".
- Stutter over a few songs with the timer screen open.

**Known gaps:**

- Battery level is estimated from the voltage only (NOTES.md, Battery gauge).
  No brightness (backlight is wired on) and no auto-sleep.
- "First song at the wrong rate" from section 8 is unchanged.
- `tools/prescale_art/spotify_sync/limits.py` still assumes the old limits
  (15 songs per playlist, 7 playlists). The firmware now takes 1000 songs and
  31 folders.
