# Pseudo Vinyl MP3 Player: notes

## Build and bring-up (recorded 2026-12-18)

- v3 board: had one assembled by the fab (PCBA), and also assembled one by hand using a DIY reflow oven and hand-soldered THT components.
- Debugged with a logic analyzer during bring-up to discover an SPI configuration issue. Full write-up: [docs/logic-captures/writeup.html](docs/logic-captures/writeup.html).

## UI redesign and Pomodoro timer (2026-12-19)

- Status: three clickable mocks made, direction not chosen, no firmware changed: [Ring](docs/ui-mocks/a-ring.html), [Crate](docs/ui-mocks/b-crate.html), [Faces](docs/ui-mocks/c-faces.html).
- The v3 backlight is hard-wired on, so any "dim" or brightness setting in the mocks can only darken colours.

## Sync tool song limit (2026-12-19)

- Raised the converter's per-playlist cap from 15 to 100 to match `MAX_SONGS` in the `lvgl-psram` firmware. The firmware on `master` still caps at 15, so the player needs the `lvgl-psram` build to show more.
- Playlists of 100 tracks now get 3-digit filename prefixes so track 100 sorts last.
- The sync now runs 4 songs at once (`PARALLEL_SONGS` in `sync_pipeline.py`), shows each active song with its stage, and retries dropped connections. Measured on 8 songs: 104-142 s, vs 218 s one at a time (with 1 failure).
- Fixed: titles containing a period ("ft.", "Mr.") were reported as failed and left without tags or `.art`. Songs synced before 2026-12-19 may need re-syncing.

## Branches (2026-12-19)

- Active: `feature/lvgl-psram`, `fix/bt-reconnect`, `feature/ring-ui`. Merge to `master` once functionality is confirmed.
- Archived, renamed locally from `feature/<name>` to `archive/<name>`: `esp32cam-touch`, `wrover-n4r8`, `ram-squeeze`, `bt-only-lowmem`, `debug-console`. Older docs use the `feature/` names. Branches on GitHub were not renamed.
- `master` has the v3 board, CAD, sync tool and v3 firmware, but deliberately not the `feature/lvgl-psram` work. The main folder is on `master`. `fix/bt-reconnect` and `feature/ring-ui` are built on top of `feature/lvgl-psram`, so merging either one brings it in too.
- The sync tool in `master` allows 100 songs per playlist, but the `master` firmware still loads 15 until `feature/lvgl-psram` is merged.
