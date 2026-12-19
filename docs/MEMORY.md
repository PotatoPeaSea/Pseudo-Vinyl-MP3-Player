# Memory Findings — ESP32-WROOM-32 Bring-up

Findings, issues, and fixes from getting Bluetooth A2DP, the SD library, and
the LVGL UI to coexist on the WROOM-32. Everything here comes from hardware
bring-up on the `feature/bt-only-lowmem` branch (July 2026), plus the
RAM-minimization pass on `feature/ram-squeeze` (see the section at the end).

> [!IMPORTANT]
> **Superseded in part — the board moved to an ESP32-WROVER N4R8 (8MB PSRAM)
> on `feature/wrover-n4r8`, 2026-07-23.** Everything below describes the
> WROOM-32 and its ~250–290KB total budget. The failure *mechanisms* (heap
> fragmentation, Bluedroid's lazy allocation, LVGL 8 not checking its own
> allocations, allocation ordering) all still apply — PSRAM raises the
> ceiling, it does not change the physics. The specific numbers do not.
> See "Board change: WROOM-32 → WROVER N4R8" at the end.

## The core problem

The ESP32-WROOM-32 has **520KB of SRAM, no PSRAM**. After the ROM, Wi-Fi/BT
controller reservations, static data, and FreeRTOS overhead, the Arduino
sketch starts with roughly **~250–290KB of free heap** — and that must hold
*everything* dynamic:

| Consumer | Approx. cost | Notes |
|---|---|---|
| Classic BT + A2DP (Bluedroid) | **~120KB to initialize**, ~108KB retained | The single biggest consumer; non-negotiable for BT audio |
| A2DP connection handshake | **~50KB contiguous, transient** | Only ~5KB retained once connected — but the 50KB must be available *as one block* at connect time |
| SD / FATFS mount | ~80KB retained while mounted | Also badly fragments the heap (largest free block drops to ~20KB) |
| LVGL draw buffers | 9.6KB (was 28.8KB) | 10 rows × 2 buffers, DMA-capable internal RAM |
| LVGL widget tree | ~700 bytes per song-list button | Scales with library size |
| BT audio ring buffer | 10KB (8KB stuttered, 16KB broke the budget) | ~58ms of 44.1kHz stereo PCM |
| Bluedroid media path (post-connect) | ~0.5KB once serialized | Earlier ~28KB reading was the concurrently racing FATFS mount. Still must not race FATFS: SD mount gates on `isStreaming()` |
| MP3 decode (helix) | ~25KB | Chosen because it runs from internal SRAM |
| Task stacks | 3KB + 8KB + 6KB | input / ui / audio — each needs a *contiguous* block |

Two distinct failure modes kept recurring:

1. **Total exhaustion** — an allocation simply fails (or Bluedroid aborts
   during init).
2. **Fragmentation** — plenty of total free heap, but no single block large
   enough. `ESP.getFreeHeap()` looks fine; `ESP.getMaxAllocHeap()` tells the
   real story. FATFS is the main fragmenter.

## Issues found and fixed

### 1. Bluetooth OOM boot loop (black screen on every boot)

**Symptom:** Device boot-looped before the UI rendered — appeared as a dead
display. **Cause:** SD was mounted before Bluetooth started. FATFS retained
~80KB, leaving ~82KB free; Bluedroid needs ~120KB to initialize and aborted.
**Fix:** Reordered boot so BT initializes first, while ~190KB is still free
(`ccbe576`).

### 2. No room for a second audio path — wired I2S output removed

The PCM5102 wired output couldn't fit next to the BT stack. Output is now
**Bluetooth-only**; the I2S pipeline and its buffers were deleted
(`ccbe576`). The pins were reclaimed for the rewired display/SD (see
`config.h` pin map).

### 3. LVGL buffers and BT ring buffer shrunk

- LVGL draw buffers: 28.8KB → **9.6KB** (10 rows × 2 buffers), with a static
  single-buffer fallback if even that allocation fails
  (`display_manager.cpp`).
- BT PCM ring buffer: 16KB → 8KB (~46ms of audio) in `config.h`.
  **Reverted to 16KB** after hardware playback stuttered — see "BT ring
  buffer" under the ram-squeeze section.

### 4. Song list could NULL-deref LVGL allocations

Building the song list ran the heap dry, and LVGL (which uses system malloc)
returned NULLs that were dereferenced. **Fixes:** `MAX_SONGS` cap (20, later
15), plus a runtime guard in `UI::setSongList` that stops building buttons
when `getMaxAllocHeap()` drops below a 20KB floor — the list truncates
gracefully instead of crashing (`ccbe576`, `cce2c12`).

### 5. Silent input-task failure — all controls dead

**Symptom:** Neither hardware buttons nor the serial debug console did
anything. **Cause:** The input task's 4KB stack could not be allocated from
the heap left fragmented by BT + FATFS (~20KB largest block), and the
`xTaskCreatePinnedToCore` result was unchecked, so the failure was invisible.
**Fixes** (`cce2c12`):

- Create the **input task first**, before the larger UI/audio tasks fragment
  what's left.
- Trim stacks: input 4096→3072, audio 8192→6144 (UI stays 8192).
- Check and loudly log every task-creation result.
- `MAX_SONGS` 20→15 for extra headroom.

### 6. A2DP handshake starved by FATFS fragmentation — SD mount now deferred

**Symptom:** With SD mounted at boot, the speaker connection never completed
even though BT initialized fine. **Cause:** The A2DP *connection handshake*
transiently needs a **~50KB contiguous block**; after a FATFS mount the
largest free block is ~20KB. Once connected, A2DP retains only ~5KB — the
spike is temporary. **Fix:** SD mount + song scan are **deferred until a
speaker is connected** (`maybeMountStorage()` in `main.cpp`, run on the UI
task so LVGL access stays single-threaded). Boot order is now:

```
display/UI → input → BT init + A2DP start → tasks → (speaker connects) → SD mount + song scan
```

### 7. Bluetooth connection fixes (behavioral, found while debugging memory)

- **`set_auto_reconnect(false)`** — with a saved address the library hammers
  a direct connect (×1000 retries) and never runs an inquiry scan, so the UI
  device list stayed empty. Discovery + the `ssid_callback` now handles
  auto-connect while keeping the scan list populated.
- **`set_ssp_enabled(true)`** — modern speakers (JBL etc.) require Secure
  Simple Pairing; without it the ESP32 falls back to legacy PIN pairing and
  the connection fails.
- `setTarget()` skips redundant NVS writes; connection-state changes log
  heap (`free` / `largest`) for diagnosis.

## Instrumentation

Heap is logged at every boot stage and every BT state change as
`free=<total> largest=<biggest contiguous block>`. **Always watch `largest`,
not just `free`** — every fragmentation bug above looked healthy by total
free heap. Current key checkpoints: boot start, after display+UI, before/after
BT+audio, before task creation, at SD mount, after song-list build.

## Current state (as of `feature/bt-only-lowmem`)

- Boots stably; all three tasks verified started; BT connects to a speaker.
- ~33KB free / ~20KB largest block after BT init; ~22KB free at idle.
- Song library capped at 15 tracks; album art capped at 120×120 RGB565
  (28.8KB) scaled onto the 90px vinyl label — a full 240×240 frame (113KB)
  can never fit.

## Known remaining risks

- **Headroom is razor-thin.** ~22KB free at idle means any new feature must
  be budgeted; assume fragmentation halves what's usable.
- **Playback under load is not fully verified** — decode + ring buffer + UI
  + a populated song list all running at once is the worst case.
- If the speaker disconnects and reconnects *after* SD is mounted, the
  handshake's ~50KB transient need may fail against the post-FATFS heap
  (~20KB largest). Reconnect behavior needs testing; unmounting SD around
  reconnects may become necessary.
- A song library over 15 tracks (or long filenames/metadata) will truncate.

## RAM-minimization pass (`feature/ram-squeeze`, July 2026)

A deliberate everything-for-RAM pass; UX regressions (slower screen changes,
slower play-start after a full stop, smaller art) were accepted by design.
Not yet verified on hardware.

### What changed

| Change | Saving | UX cost |
|---|---|---|
| Arduino loopTask deleted at end of `setup()` (`vTaskDelete(nullptr)`) | ~8KB stack + TCB | none — all work is in our tasks |
| **Lazy screen lifecycle**: only the active screen's LVGL tree exists; built on show, deleted on switch | ~10–15KB idle (song list alone is ~700B × 15 buttons) | screen switches rebuild widgets (slower, no fade) |
| Album art freed when leaving Now Playing; re-read from SD on return | up to 16.2KB while browsing | SD read on each return to Now Playing |
| `ART_MAX_SIDE` 120 → **90** (the vinyl label is 90px — larger was downscaled anyway) | 28.8KB → 16.2KB max art buffer | old 120px `.art` files rejected; re-run prescale_art |
| Single song library vector; AudioMgr/UI hold pointers (were full copies) | ~2× library cost | none |
| `SongInfo` slimmed: title derived from filename on demand, `artist` dropped (was always "Unknown") | ~1KB at 15 songs | artist line gone from Now Playing |
| ~~Helix decoder freed on full stop / playlist end~~ **REVERTED** — the "low risk" realloc failure happened on hardware (see "Play-start helix allocation" below); decoder is now allocated once at boot and kept forever | ~~~25KB while idle~~ 0 | none (25KB is a permanent budget line) |
| Single LVGL draw buffer (10 rows) instead of double | 4.8KB | slower rendering (render waits for SPI flush) |
| Static display-buffer fallback removed (was always-resident .bss) | 7.7KB | none — `Display::init` runs first, alloc can't fail |
| LVGL: basic theme (default theme heap-allocates dozens of styles), circle cache 4 → 2, unused widgets/fonts off | ~2–4KB heap + flash | slightly plainer unstyled-widget look |
| BT discovery list capped at `MAX_BT_DEVICES` (8) | unbounded → bounded | busy environments show first 8 devices |
| Per-frame UI setters early-return when unchanged | kills 60Hz `lv_label_set_text` realloc churn (fragmentation!) | none |
| `CORE_DEBUG_LEVEL` 3 → 1 | mostly flash | fewer IDF logs |

Also fixed while in there: screen switches are now deferred to the UI task
(`pendingScreen`), because with delete-on-switch a click callback must never
delete the screen it is running inside, and the input task must never touch
the LVGL tree directly.

### Deliberately NOT shrunk

- **BT PCM ring buffer: 10KB** (~58ms cushion). The squeeze to 8KB (46ms)
  stuttered on hardware once real playback worked; the first fix attempt
  (16KB) overshot the budget and killed the stream entirely (next section).
  The data callback and `writeAudio` log underruns / send-timeouts
  (rate-limited) so buffer-health is measurable, not guessed.

### The heap budget must close: 16KB buffer + resident decoder killed the stream

**Symptom:** After the resident-decoder fix and a 16KB ring buffer, the
telemetry showed the Bluedroid media path made exactly ONE data request
(512 bytes, zero-filled) after `audio state=2` and then went permanently
silent — play produced only `ringbuf send timeout (consumer stalled)`. On
the same run: `[UI] Song list truncated at 0/15` — the 20KB list floor
could never pass.

**Cause:** The two fixes added **+33KB of permanent residents** (decoder
25KB + buffer growth 8KB) without rebalancing. Media start then ran with a
12.3KB largest block — and it *raced the FATFS mount*, since both were
triggered by the same connect event. (A later serialized run showed the
media path itself only takes ~0.5KB after `state=2` — the ~28KB seen
vanishing in the racing run was the concurrent FATFS mount. The kill
mechanism was the race under a 12KB-largest heap, not a large media
allocation.) The stream stalls with no error at `CORE_DEBUG_LEVEL=1` —
the audio state still says "started".

**Fixes:**

- **Sequencing:** the SD mount now waits for `BtMgr::isStreaming()` (audio
  state STARTED, tracked from the audio-state callback) instead of
  `isConnected()` — Bluedroid finishes ALL its allocations against a clean
  heap before FATFS fragments it.
- **Rebalance:** ring buffer 16KB → 10KB; song-list floor 20KB → 11KB
  (largest sits ~12–16KB in steady state now, and LVGL's per-button allocs
  are small — the old floor assumed a roomier heap).
- Underrun telemetry only counts when the producer wrote within the last
  second, so idle silence-streaming doesn't spam the log — and a healthy
  idle consumer is now visible as the *absence* of noise.

**Lesson:** every "fix" that pins memory must re-close the whole budget.
The order of allocation matters as much as the amount: same totals, but
media-start-then-FATFS works where the race dies. Connected ≠ streaming;
gate on the state you actually need.

### Stutter root cause is NOT memory: L2CAP congestion oscillation

After the budget closed, playback still stuttered — with **zero** ring
buffer underruns, **zero** send timeouts, and a clean Bluedroid log at
info level. A generated 440Hz tone (no SD, no decoder — `tone` serial
command) reproduced the *dead-stream* variant: media state STARTED,
consumer pulling nothing, constant send timeouts. Diagnosis: Bluedroid's
A2DP source stops requesting data while its L2CAP TX path is congested
and resumes on the un-congest event. Oscillating congestion = the
0.5s-play/0.5s-silence stutter (buffer stays full, so *our* telemetry
shows nothing); a lost un-congest event = a permanently dead stream that
only a reconnect fixes.

**Countermeasures** (not memory fixes, recorded here because the trail
ran through every memory theory first):

- **The connect-time media kick was itself the prime dead-stream suspect
  and was removed.** Kicking `CHECK_SRC_RDY` from the connection callback
  races the library's state machine (the connecting-state handler
  re-issues a CHECK on any media ACK); the two overlapping CHECK→START
  sequences intermittently left btc_a2dp_source "started" with a dead
  data path — 3 of 4 kicked boots, vs sound on the unkicked boot. Media
  start is back on the library's 10s heartbeat; safe now because the SD
  mount gates on `isStreaming()`, so the start always sees the clean
  pre-FATFS heap (the kick's original reason).
- Stall watchdog in `writeAudio`: ~4s of continuous send timeouts while
  connected → force `a2dp.disconnect()` → restart discovery (the library
  does NOT rescan on its own with auto-reconnect off) → ssid callback
  reconnects → fresh media stream. NOTE: the data callback must
  NULL-check its buffer — the stack fires one last request with a NULL
  buffer during disconnect teardown (crashed StoreProhibited @0 before
  the guard).
- Audio task moved core 0 → core 1: Bluetooth (controller + host + SBC)
  now owns core 0 outright; SD/decode flash-cache pressure on core 0
  contributed to congestion. Decode (prio 3) preempts LVGL (prio 1) on
  core 1 — dropped frames beat dropped audio.
- Earlier link-side knobs kept: modem sleep disabled, BR/EDR TX power
  at +9dBm.
- **Task stacks unchanged** (3K/8K/6K) — no hardware high-water-mark data to
  justify trims; a stack overflow is a crash, not a slowdown.
- BLE controller memory: already released — the ESP32-A2DP library runs the
  controller in `ESP_BT_MODE_CLASSIC_BT` and calls
  `esp_bt_controller_mem_release(ESP_BT_MODE_BLE)` itself.

### Crash found in hardware testing: OOM during screen switch at play start

**Symptom:** `StoreProhibited` (write to `0x14`) on Core 1 the moment a song
started, in `lv_obj_class_create_obj` ← `lv_label_create` ← `doShowScreen`.
**Diagnosis (addr2line + LVGL source):** LVGL 8 does not check the
`lv_mem_realloc` of a parent's child array; offset `0x14` is exactly
`children[5]` through a NULL pointer — the heap was fully exhausted while
building the Now Playing screen. Three costs coincided:

1. `doShowScreen` originally built the new screen *before* deleting the old
   one — song list (15 buttons) + new tree resident together;
2. `AudioMgr::play()` had just run the SD open + helix decoder init (~25KB)
   — and it ran directly on whichever task called it (here the 3KB input
   task, also a stack-overflow and cross-core race risk);
3. album art loading had no heap guard and would have been next.

**Fixes:**

- `doShowScreen` now deletes the outgoing tree **before** building the new
  one — peak is max(old, new), not the sum. LVGL can't have its active
  screen deleted, so a bare placeholder screen (~150B) bridges the gap (one
  blank frame). Heap is logged at every switch.
- `AudioMgr::play()/stop()` are now deferred requests executed by
  `AudioMgr::loop()` on the audio task (6KB stack, same task as the decode
  loop — no cross-core pipeline races, nothing heavy on the input task).
- `Storage::loadArtFile` skips the art (with a log) when
  `getMaxAllocHeap() < artSize + 12KB` — a missing cover beats an OOM crash.

**Lesson:** LVGL 8 with `LV_MEM_CUSTOM` malloc does NOT survive allocation
failure — `lv_obj_class_create_obj`'s realloc is unchecked. Any LVGL tree
construction must be preceded by enough guaranteed headroom; guards like the
song-list `HEAP_FLOOR` are load-bearing, not defensive fluff.

### Silent playback #2: A2DP media-start starved by the play-start heap crunch

**Symptom:** Speaker connected, decode running, but no sound; serial spammed
`libhelix - Could not write result to out: 0 of 4608 written` — the PCM ring
buffer filled once and never drained. (Distinct from silent-playback #1, the
unwired `meter.out` pipeline link, fixed just before.)

**Diagnosis (ESP32-A2DP library source):** The A2DP stack only pulls from the
data callback after a media-start handshake (`CHECK_SRC_RDY` → `START`), and
the library triggers that from a **10-second heartbeat timer** — not from the
connect event. Play was pressed within that window, and `doPlay()` (helix
decoder ~25KB + Now Playing screen build) had already crushed the heap to
`largest=12276` by the time the first handshake ran. Bluedroid allocates its
media task + SBC encode buffers at START; the attempt fails, the library
falls back to IDLE, and every 10s retry fails against the same starved heap
— permanently, and invisibly at `CORE_DEBUG_LEVEL=1` (the failure logs at
INFO level).

**Fixes:**

- `connectionStateChanged` now calls
  `esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY)` the moment the
  connection completes — the handshake runs while the largest block is still
  ~73KB, before any play can fragment it. The heartbeat stays as the retry.
- `set_on_audio_state_changed` registered with a heap log: if
  `[BT] audio state=2 (streaming)` never appears after a connect, this
  failure mode is back.

**Lesson:** Bluedroid allocates lazily — connect ≠ ready to stream. Every
deferred allocation inside the BT stack is a landmine on a heap this tight;
force them to happen at the moments heap is known-good (same principle as
the deferred SD mount, but in the opposite direction).

### Play-start helix allocation failed → watchdog reboot

**Symptom:** `libhelix - allocateation failed for 5120 bytes` at play start,
then a task-watchdog abort ~5s later (`CPU 0: audio` starving `IDLE0`) and
reboot. **Cause:** The ram-squeeze pass freed the helix decoder while idle
(rated "low risk" to re-allocate — wrong). At play start, `decoder.begin()`
on the audio task raced the Now Playing screen build on the UI task for the
last large blocks (largest was 29.7KB before, 12.3KB after) and lost one
5KB chunk. Playback then proceeded with a half-initialized decoder, whose
internal retry loop never yields — tripping the watchdog.

**Fixes:**

- Helix decoder is allocated **once in `AudioMgr::init()` at boot** (heap
  ~98KB largest) and never freed. The idle-RAM saving is given back: playing
  music is the device's core function, so its ~25KB is a permanent budget
  line, not a reclaimable one.
- `doPlay()` checks `decoder.begin()`'s result and aborts the track cleanly
  on failure instead of feeding a broken decoder. (Per-track `begin()` is
  still a free+realloc of the ~25KB — `CommonHelix::begin` calls `end()` on
  an active decoder — but re-filling just-freed holes has proven reliable
  even at 12KB largest; it's the *first* allocation under pressure that
  loses races.)

**Lesson:** "We can re-allocate it later" is only true if *later* has a
known heap state. Later turned out to be the single worst moment in the
whole runtime (decoder + screen build + art, three tasks racing). Allocate
core-function memory at boot, when the heap is deterministic.

### Static RAM (build-time, `pio run -e esp32dev`)

- Before: 59,892 bytes (18.3%) static, 1,638,825 flash.
- After: **51,996 bytes (15.9%)** static, 1,605,833 flash — **−7.9KB static
  RAM** (mostly the removed display fallback buffer + trimmed LVGL .bss).
- The bigger wins are on the heap at runtime (loopTask stack, three screens'
  widget trees, duplicate song vectors, theme styles, second draw buffer,
  off-screen art, idle decoder) and show up in the `free=/largest=` boot
  logs, not the build-time number.
- Boot now builds ONE screen instead of four, so the heap is also healthier
  at the moment Bluedroid initializes.

---

## Board change: WROOM-32 → WROVER N4R8 (`feature/wrover-n4r8`, 2026-07-23)

The module changed to an **ESP32-WROVER N4R8**: same classic ESP32 die (so
Bluetooth Classic / A2DP still works — the reason the S3 was rejected), 4MB
flash, plus **8MB PSRAM**. Flashed and part-verified on hardware
(2026-07-23) — see "Hardware bring-up results" below.

### Why the pins moved

On a WROVER, **GPIO 16 and 17 are the PSRAM CS/CLK lines** and are no longer
free. The old map had display SCLK on 16 and SD MOSI on 17, so the whole
display/SD wiring was reassigned:

| Signal | Old | New |
|---|---|---|
| TFT MOSI (SDA) | 4 | **0** |
| TFT SCLK (SCL) | 16 | **5** |
| TFT CS | 2 | 2 |
| TFT DC | 21 | **23** |
| TFT RST | 15 | 15 |
| SD SCLK | 18 | **21** |
| SD MOSI | 17 | **18** |
| SD MISO | 19 | **22** |
| SD CS | 5 | **19** |
| Btn PREV | 23 | **4** |

Encoder (32/33/27), PLAY (13), NEXT (14) and battery ADC (34) are unchanged.
PREV moved because 23 became TFT DC; it took GPIO 4, freed when TFT MOSI left.

**GPIO 0 is a boot-mode strapping pin** and is now TFT MOSI. It must read
HIGH at reset or the chip enters serial download instead of running the app.
Fine as an SPI output once booted, but if boots are unreliable this is the
first suspect — pull GPIO 0 up to 3V3 with 10k, or move SDA to 25/26.

Both SPI buses are now fully GPIO-matrix routed (no IOMUX-native pins). If
the panel tears or shows garbage, drop `SPI_FREQUENCY` from 40MHz to 27MHz
before suspecting anything else.

### PSRAM

`board` stays `esp32dev` — it is the generic classic-ESP32 definition and is
what a third-party WROVER module wants. `esp-wrover-kit` was deliberately
**not** used: it contributes no PSRAM flags of its own and hard-codes
FTDI/460800 upload for Espressif's official kit. PSRAM is enabled explicitly:

```
-DBOARD_HAS_PSRAM            ; makes initArduino() call psramInit()
-mfix-esp32-psram-cache-issue ; matches the prebuilt framework
```

The prebuilt Arduino framework ships `CONFIG_SPIRAM_USE_MALLOC=y` with
`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096` and
`CONFIG_SPIRAM_CACHE_WORKAROUND=y`. Consequences:

- **Ordinary `malloc`/`new` over 4KB lands in PSRAM automatically**, so the
  LVGL widget trees, art buffer, song vector and decoder stop competing for
  internal SRAM. Nothing had to be rewritten to get this.
- Allocations that *must* be internal already request it by capability, so
  they are unaffected: Bluedroid (internal by default), and the LVGL draw
  buffer (`MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL`).
- **The LVGL draw buffer must stay internal.** ESP32 SPI DMA cannot read
  from external RAM; a PSRAM draw buffer would flush garbage to the panel.
  That capability request in `display_manager.cpp` is load-bearing.
- Only ~4MB of the 8MB is directly mappable; the rest needs the himem
  bank-switch API and is not used.
- `-mfix-esp32-psram-cache-issue` is only strictly needed on ESP32 silicon
  rev <3. It can be dropped for a small speed win *if* this module is
  confirmed rev 3+.

`setup()` now logs `[PSRAM] ok: size=… free=… largest=…`, or shouts
`[PSRAM] *** NOT FOUND ***`. If that warning appears, every heap number
reverts to the WROOM budget and the failures documented above come straight
back — treat it as a hard failure, not a warning.

### What was deliberately NOT changed

The ram-squeeze limits (`MAX_SONGS` 15, `ART_MAX_SIDE` 90, 10KB ring buffer,
single LVGL draw buffer, deferred SD mount, lazy screen lifecycle) are all
**kept as-is** for this pass. Rationale: the pin change needs to be verified
on hardware in isolation, and several of those values were tuned against
observed hardware failures rather than theory. Relaxing them is the obvious
follow-up once the board boots — likely candidates, cheapest first:

1. Double LVGL draw buffer again (+4.8KB internal, faster rendering).
2. `MAX_SONGS` and the song-list `HEAP_FLOOR` guard.
3. `ART_MAX_SIDE` — only worth it alongside drawing the vinyl label larger.
4. Reconsider the deferred SD mount: it exists because the A2DP handshake
   needed a ~50KB contiguous block that FATFS fragmentation destroyed. With
   PSRAM absorbing the large allocations this may no longer be necessary,
   but Bluedroid allocates from *internal* RAM, so verify before removing.

Note that the A2DP stutter investigated at the end of the previous section
was diagnosed as **L2CAP congestion, not memory** — PSRAM should not be
expected to fix it.

### Build size

`pio run -e esp32dev`: static RAM **54,100 bytes (16.5%)**, flash 1,650,857.
Up ~2.1KB static from the WROOM build (51,996) — the PSRAM HAL and cache
workaround. Both `esp32dev` and `esp32dev-debug` compile clean.

### Hardware bring-up results (2026-07-23, CH340 board on COM10)

Flashed and booted. **The PSRAM change is transformative — this is the
headline number:**

| Checkpoint | WROOM-32 (before) | WROVER N4R8 (now) |
|---|---|---|
| Boot start | — | free=212332 largest=110580 |
| After display+UI | — | free=205308 largest=110580 |
| **After BT init** | **~33KB free / ~20KB largest** | **free=116136 largest=106484** |
| After tasks launched | — | free=97600 |
| SD mounted + 15-song list | list truncated at 0/15 | free=92972 **largest=81908** |

The largest contiguous block after BT init went from ~20KB to ~106KB, and
~82KB survives a mounted SD plus a full song list. Every failure in the
sections above — the A2DP handshake's 50KB transient, the media-start
starvation, the LVGL NULL-deref, the helix 5KB allocation loss, the input
task's stack — was a symptom of that number being 12–20KB. It is now 4–5×
larger, with 4MB of PSRAM still untouched behind it.

**Verified working:**

- Normal boot: `rst:0x1 (POWERON_RESET), boot:0x1b (SPI_FAST_FLASH_BOOT)`.
  **The GPIO 0 strapping hazard did not materialize** on this hardware —
  the board boots to the app, and esptool's download-mode entry (which
  drives GPIO 0 low) also works with the panel attached. Keep the caution
  note anyway; this is one board, and a marginal pull is exactly the kind
  of thing that fails intermittently or on a different panel.
- `psramInit(): PSRAM enabled`, `[PSRAM] ok: size=4192107` — ~4MB mapped,
  as expected for an 8MB part (the rest is behind himem).
- SD on the **new** pins (SCLK 21 / MOSI 18 / MISO 22 / CS 19): mounted a
  7645MB card, found 15 MP3s, built all 15 list buttons with no truncation.
  One benign `sd_diskio.cpp: sdCommand(): no token received` warning during
  init retry; the mount succeeded regardless.
- Display + LVGL init, all three tasks started on core 1.

**NOT verified — still open:**

- **The panel image itself.** `Display::init()` succeeding only proves the
  driver ran; it does not prove pixels are correct. Both SPI buses are
  GPIO-matrix routed at 40MHz now, so tearing/garbage is plausible and
  needs eyes on the screen. Drop `SPI_FREQUENCY` to 27000000 if it looks
  wrong.
- **Physical buttons/encoder**, in particular PREV on its new GPIO 4.
  Init ran, but no press was ever observed.
- **Audio playback.** No speaker was paired during the test — discovery ran
  and repeatedly logged `Device discovery failed, continue to discover...`
  with nothing to find. A2DP streaming, the L2CAP congestion stutter, and
  the stall watchdog are all completely untested on this board.

### Spinning album art never actually rotated (LVGL 8 transform semantics)

**Symptom:** `UI::update()` had spin logic since early on (`vinyl_angle` +=
`VINYL_SPIN_SPEED_DEG` each frame) and the code compiled and ran, but the art
would never visibly rotate on the panel — it would look like a static Now
Playing screen.

**Cause:** The rotation was applied via `lv_obj_set_style_transform_angle()`
to `np_art_holder`, which is a plain `lv_obj_create()` container (used only
to clip the art into a circle via `clip_corner`) — **not** an `lv_img`.
LVGL 8's rectangle draw path (`lv_draw_rect.c`) never reads
`transform_angle`/`transform_zoom` at all; those style props are only
honored by `lv_draw_img.c`. Separately, and independent of that: LVGL does
not propagate a parent's transform to its children's rendering regardless of
widget type — each child draws in its own laid-out box. So even if the
container type were rotatable, the child `np_art_img` (the actual art) would
still have sat still.

**Fix:** Rotate `np_art_img` itself (an `lv_img`) via `lv_img_set_angle()`
(0.1° units), not the holder. Pivot doesn't need manual bookkeeping —
`lv_img_set_src()` resets `img->pivot` to `header.w/2, header.h/2` (the
source image's own center, pre-zoom) every time art loads, and
`_lv_img_buf_get_transformed_area` applies pivot before zoom scaling, so
rotation stays centered regardless of the source `.art` file's side length.

**Lesson:** in LVGL 8, `transform_angle`/`transform_zoom` only ever rotate an
object's own `lv_img` content — never a rectangle background, and never a
subtree. Any "rotate this whole visual assembly" idea needs the rotated
part to *be* the image widget, not a container wrapping it.

Testing SD required temporarily removing the `isStreaming()` gate in
`maybeMountStorage()`, since the deferred mount otherwise never runs without
a speaker. That patch was reverted; the device was reflashed with the
committed firmware. Worth noting the gate now costs more than it buys —
the mount ran at largest=86004 with no ill effect, which is the follow-up
item about reconsidering the deferred mount.

### `ART_MAX_SIDE` raised 90 → 240 (item 3 from the relax list, above)

A user hit the exact upgrade trap the docs warned about: pre-existing
`.art` files (120×120 or 240×240, from before the ram-squeeze pass) were
silently rejected by `Storage::loadArtFile`'s size check, showing the plain
gold label instead of art. Rather than force everyone to regenerate art,
`ART_MAX_SIDE` went to **240** — the display's native resolution and the
largest size the pre-scaler tool can ever produce, so no `.art` file is
rejected on size grounds again. The vinyl label still renders at 90px;
larger sources are just downscaled at display time via `lv_img_set_zoom`
(already parameterized by source side length, so this needed no change).

**Found while making the change — the art heap-guard was checking the wrong
heap region for a PSRAM board.** `loadArtFile`'s guard compared
`ESP.getMaxAllocHeap()` (internal SRAM only — this is the same figure
logged throughout this doc as "largest", confirmed by the bring-up numbers:
internal largest sits ~80-90KB after BT+SD, nowhere near the ~4MB PSRAM
total) against the art buffer size. That guard predates PSRAM, when
internal SRAM was the only heap and genuinely where the allocation would
land. On the WROVER, `malloc()` for anything over the 4KB
`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL` threshold lands in PSRAM automatically
(see the WROOM→WROVER section above) — every art buffer here clears that
threshold (min is 90×90×2=16.2KB). Left unchanged, raising `ART_MAX_SIDE`
to 240 (112.5KB) would have made the guard reject art on *every* load, since
internal-heap headroom was never enough to hold it even though PSRAM had
room to spare — the cap bump would have fixed nothing.

**Fix:** the guard now checks `heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM)`
instead — the same PSRAM-specific call already used for the boot-time
`[PSRAM]` log in `main.cpp`.

**Lesson:** `ESP.getMaxAllocHeap()`/`ESP.getFreeHeap()` report **internal
SRAM only**, even with PSRAM enabled and merged into the default malloc
capability set. Any guard sized against a PSRAM-destined allocation must
query `MALLOC_CAP_SPIRAM` explicitly — checking the internal figure just
because "that's the heap function we've always used" silently reintroduces
the exact ceiling PSRAM was added to remove.

### SD mount moved from connect-gated to unconditional-at-boot (2026-07-23)

Follow-up item #4 from the "deliberately NOT changed" relax list, above —
verified now instead of just proposed. The library must be browsable at
boot, not only after a speaker connects (product requirement), so
`maybeMountStorage()`'s `BtMgr::isStreaming()` gate in `main.cpp` was
removed: SD now mounts and scans once in `setup()`, right after
`BtMgr::init()`/`AudioMgr::init()` (unchanged position — Bluedroid still
gets first claim on the heap), unconditionally, before any speaker has
connected.

**Why this is safer than it sounds, not just more convenient:** the old
design's danger was FATFS *racing* a live A2DP connect event — mounting
after a connect could contend with Bluedroid's post-connect allocations for
the same heap. Moving the mount to a fixed point in `setup()`, before any
connection can possibly happen, removes the race entirely rather than just
relocating it: by the time a speaker connects later, FATFS has already
settled into its steady state and stays there.

**Verified on hardware (2026-07-23, same COM10 board, no speaker in
range):**

| Checkpoint | free | largest |
|---|---|---|
| After BT/audio init | 81632 | 69620 |
| After SD mount + scan (15 songs, 2 playlists) | 67748 | 59380 |
| After all 3 tasks launched | 49212 | — |

`largest=59380` after the full boot sequence (SD mounted, 15-song list
built, all tasks running) is comfortably clear of the ~50KB the A2DP
handshake needs later when a speaker actually connects — and discovery/
connect logic ran cleanly afterward (target device just wasn't powered on
during this test, so the actual pairing handshake itself is still
unverified — that needs a real connect attempt).

### Playlists = top-level SD folders (2026-07-23)

New feature, not a bug fix: `Storage::scanPlaylists()` (`sd_manager.cpp`)
lists top-level directories under the SD root as `PlaylistInfo{name, path}`,
capped at `MAX_PLAYLISTS` (8, `config.h`) with a synthesized "All Songs"
(root) entry always first — cheap, since it only reads directory names, not
song contents. Selecting one on the new Playlists screen re-runs the
existing (already recursive) `Storage::scanMusic()` scoped to that folder's
path, reusing the single shared `songs` vector in `main.cpp` (same
RAM-conscious "one app-lifetime vector, everything else holds a pointer"
pattern as the rest of this project) — no new per-song RAM cost, no
duplicate storage.

`AudioMgr::stop()` is called before the rescan+swap (`maybeSwitchPlaylist()`
in `main.cpp`): `AudioMgr::setPlaylist()` alone resets `currentIdx` but
doesn't close the open file, and since `songs` is reassigned in place (same
vector object, new contents), a still-playing index from the old playlist
would otherwise dereference an unrelated song in the new one.

Verified on hardware: card has 2 playlists (root "All Songs" + 1 folder),
found and scanned correctly at boot. Playlist *switching* (selecting a
folder on-device, confirming the correct subset of songs loads and the
previous selection's playback stops cleanly) was not exercised in this
session — no physical button/encoder input or debug-console interaction was
driven during the flash-and-watch check, only the boot sequence.

---

## Board variant: ESP32-CAM + CST816S touch (`feature/esp32cam-touch`, 2026-11-25)

AI-Thinker ESP32-CAM (same classic ESP32 die, **4MB PSRAM** instead of 8MB,
camera removed). Pin map from `MP3PlayerPCB_v2`. Touch replaces the buttons
and encoder. Wiring and controls are in `docs/ESP32CAM_TOUCH.md`.

Memory-relevant differences (build-verified only, not yet on hardware):

- Static RAM: **54,324 bytes** (`pio run -e esp32cam`), up from ~52KB. The
  increase is the I2C driver and the gesture/touch state. The touch LVGL
  pointer driver is static (~60B), and there is no new heap allocation
  apart from the Wire driver's small buffers.
- PSRAM is half the WROVER's. Nothing here uses more than ~200KB of it
  (album art is 112.5KB max), so the >4KB-to-PSRAM malloc rule still holds
  with plenty of room.
- Touch is polled at 100Hz from the existing 3KB input task, which has no
  new stack-heavy calls. The I2C read is a 6-byte burst with a 10ms Wire
  timeout, so a wedged bus can't stall input for long.
- The serial console and the touch bus share GPIO 1/3, so **heap logs stop
  once `Input::init()` runs** (the last step before task spawn). Runtime
  heap telemetry needs the `esp32cam-debug` build (touch off).

---

## Board variant: PCB v3, ESP32-WROVER-E (`pcbv3` environment, 2026-12-15)

Same module family as the hand-wired WROVER above, so its heap figures should
carry over. It now runs on a v3 board; measurements are in the next section.
Pins are in `firmware/src/board/board_pcb_v3.h`.

- Static RAM **54,196 bytes (16.5%)**, flash 1,643,113 (52.2%).
- SD is back on SPI (`SD.h`, HSPI host, 20MHz with a 4MHz retry), as on the
  2026-07-23 WROVER wiring that mounted and listed a card. SPI reads are
  CPU-polled in the audio task, where SDMMC used DMA. At 320kbps that is
  about 40KB/s, so it should cost little, but watch for `[BT] underrun`.
- The encoder now counts clicks in its interrupt. The old WROVER code cleared
  the count on every 5ms poll and needed 2 steps within one poll, so a slow
  turn could be missed.

---

## LVGL heap in PSRAM (`feature/lvgl-psram`, 2026-12-19)

LVGL's allocations are under 4KB, so the framework's `ALWAYSINTERNAL` rule
kept every widget in internal RAM, at about 700 bytes per song button. That
is why `MAX_SONGS` was 15. (Statements above that LVGL trees and the song
vector already landed in PSRAM were wrong for these small blocks.)

- `lv_conf.h` points LVGL at `display/lv_mem_psram.c`: PSRAM first, internal
  RAM only if PSRAM is full. `lv_fallback` in the `[Heap]` lines counts those
  and should stay 0. `-DLV_MEM_PSRAM=0` goes back to plain malloc.
- The display draw buffer is still internal DMA RAM. It must stay there.
- `SongInfo.filepath` is now a `const char *` into a PSRAM path pool. There
  are two pools, so a path is valid until the scan after the next one. Don't
  keep the pointer longer than that; copy the text.
- `MAX_SONGS` is 100. The song list stops early if the largest PSRAM block is
  under 64KB or the largest internal block is under 11KB.
- Console command `heap` prints both heaps and UI frame timing.

**Measured on a v3 board, 79 songs, 5 playlists:**

| Checkpoint | internal free | internal largest | PSRAM free |
|---|---|---|---|
| After BT/audio init | 81376 | 69620 | 4139859 |
| After SD mount + 79-button list | 79720 | 65524 | 4046423 |
| Tasks launched | 61020 | 51188 | 4046087 |

Building 79 buttons takes about 320ms and costs no measurable internal RAM.
Eight playlist switches in a row, with song starts and screen changes between
them, ended at the same free figures, with `lv_fallback=0` and no reset.

**Watch:** the largest internal block is 45-49KB at runtime, just under the
~50KB this document gives for the A2DP handshake. A JBL Go 3 connected and
reconnected at 49140. 45044 is not proven.
