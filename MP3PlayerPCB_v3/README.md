# MP3PlayerPCB v3: ESP32-WROVER-E main board

v3 replaces the dev-board carrier with a bare **ESP32-WROVER-E-N4R8** module (4 MB flash, 8 MB PSRAM) and puts USB-C, charging, cell protection and a USB-UART bridge on the board. It is a separate KiCad 10 project; v1 and v2 are untouched.

![iso](renders/iso_board.png)

| Top | Bottom |
|---|---|
| ![top](renders/top_board.png) | ![bottom](renders/bottom_board.png) |

![schematic](renders/schematic.png)

## Status

Designed and checked in KiCad 10.0.3. First boards arrived from JLCPCB 2026-12-15. Built and working: it runs the `pcbv3` firmware and plays music over Bluetooth.

- ERC: 0 violations.
- DRC: 0 violations, 0 unconnected, 0 schematic-parity issues. The three silkscreen checks (`silk_overlap`, `silk_over_copper`, `silk_edge_clearance`) are switched off in the project, because reference text sits close to the hand-solder pads on a board this dense.
- 2 layers, 1.6 mm, **72.0 x 40.5 mm** (v2 was 68.4 x 38.5, same 16:9 proportion). 0.15 mm clearance, 0.2 mm signal tracks, 0.3 mm power tracks, 0.6/0.3 mm vias, GND pours on both sides (0.2 mm clearance, 0.2 mm minimum width). All parts are on the top side.
- The regulator-to-module +3V3 feed is a 0.6 mm track; the rest of +3V3 is 0.3 mm.
- GND: 3x3 thermal vias under the TP4056, a via in every sub-pad of the module's ground pad, and stitching vias placed by `gen_pcb.py` after routing wherever they fit (only ones the pour reaches on both layers are kept).
- Antenna: a copper-free strip on both layers runs the full board height from where the antenna starts (x > 65.7 mm) to the right edge. No tracks, vias, pours or parts in it; only the copper-free mounting holes H2/H3.

The board grew 3.6 x 2.0 mm over v2 to fit the charger, protection and USB bridge on one side.

**Enclosure (2026-12-09, not yet printed):** `../CAD/enclosure_v3_fusion.py` builds a v3 case, lid, Next/Prev caps and knob around a STEP export of this board; STLs are `../CAD/*_v3.stl`, the Fusion archive is `../CAD/Music Player v3 Enclosure.f3d`. Outer size 76.8 x 44.1 x 25.2 mm. The USB-C wall is 1.0 mm thick with 0.2 mm board clearance, so the receptacle sits 0.74 mm behind the outer face in a tight opening; the opening is a notch, and a lid tongue closes the top (true flush would need a case split at the board). The microSD slot is card-sized (12.1 x 1.85 mm), starts at the board top, and sits in a 1.3 mm deep finger depression (0.7 mm of wall left) so the card can be pushed and pulled. The button caps are sized for **12 mm (H12) tact switches**; the board's 3D model still shows H13 (same footprint). It assumes a generic EC11 encoder (15 mm D shaft above the body, 6.5 mm body, 7 mm M7 bushing; footprint-compatible with the EC11E) and a 60 x 35 x 7 mm LiPo under the board with 2.5 mm clearance (`BATT_T`, raised from 6 mm on 2026-12-16). Four M2 x 16 mm screws go in from the bottom, through the case bosses and the board's mounting holes, into standoffs on the lid (4.1 mm of thread, 0.85 mm radius pilot), so they hold case, board and lid together (2026-12-16). Use nylon for the two beside the antenna (H2/H3); cut the thread with a steel screw first. Two constraints come from the board: J5 can't be fitted on the bottom side, because the battery sits there; and D2 (red, charging) sits under the edge of the display board, so only D3 (green) shows clearly; both LEDs now sit under one closed 0.4 mm thick window in the lid instead of holes. The corner mounting holes pushed SW3/SW4 3.15 mm right and J1/SW1 about 2 mm right compared with the first v3 layout.

**Button caps lowered (2026-12-18, not yet test-fitted):** on the printed unit the fully screwed-down lid held NEXT/PREV pressed; the cap flange had only 0.15 mm of modelled free play under the lid. `../CAD/button_next_v3_low.stl` and `button_prev_v3_low.stl` have a 0.6 mm deeper socket (`BTN_SOCK_GAP`), so they sit 0.6 mm lower: 0.75 mm free play, 1.3 mm above the lid. The `_xlow` spares (notch in the flange rim) sit another 0.4 mm lower. Print `../CAD/print/4_buttons_low_profile_PLA.3mf`; the older `button_*_v3.stl`, `.3mf` files and `.f3d` still have the old caps.

**Knob fit (2026-12-19, not yet test-fitted):** the printed `knob_v3.stl` (6.2 mm bore) was slightly too tight on the encoder shaft. `../CAD/knob_v3_plus005.stl` has a 6.25 mm bore (`KNOB_FIT = 0.125` in the script). Looser fallbacks: `knob_v3_loose.stl` (6.35 mm) and `knob_v3_looser.stl` (6.45 mm).

**Print-in-place screen cover (2026-12-16, not yet printed):** `../CAD/enclosure_v3_pip_fusion.py` adds a turntable-style cover that folds down over the screen; the electronics stay enclosed by the case and `EnclosureLid_v3.stl`. `../CAD/Enclosure_v3_print_in_place.stl` replaces `Enclosure_v3.stl`: case plus cover in one print, cover open flat, 138.2 x 47.1 x 23.6 mm, no supports. The hinge is on the antenna end (0.35 mm clearance); two side clips snap 0.3 mm into grooves in the case walls (0.55 mm of wall left on the USB side). Knob, buttons and charge LEDs stay uncovered. Checked in CAD through 0-180 degrees: only the clips touch. Run the script after `enclosure_v3_fusion.py`, since it copies the `Case v3` body. Ready-to-slice Bambu Studio projects (A1, 0.4 mm nozzle) are in `../CAD/print/`: all PLA; print `1_hinge_test_PLA.3mf` first. Those `.3mf` files predate the 7 mm battery change and need the new STLs. The script also re-exports every `*_v3.stl`, already turned print-side down.

## What's on the board

| Ref | Part | Notes |
|---|---|---|
| U1 | ESP32-WROVER-E-N4R8 | Antenna sits flush with the right edge, inside the full-height keep-out strip |
| J1 | USB-C (HRO TYPE-C-31-M-12) | Top edge. Charging and flashing. 5.1k on CC1/CC2 |
| U6 | USBLC6-2SC6 | ESD protection on D+/D- (and VBUS), between J1 and the CH340C |
| D4 | SMF5.0A TVS | Clamps VBUS hot-plug overshoot; the TP4056 is rated 8 V absolute maximum |
| U5 | CH340C | USB-UART, runs from 3V3. Q3/Q4 give esptool auto-reset, so no BOOT button is needed |
| U2 | TP4056 | Charger, R3 = 2k gives about 580 mA. Red LED = charging, green = full |
| U3, Q2 | DW01A + FS8205A | Over-charge, over-discharge and short-circuit protection for the cell |
| Q1, D1 | AO3401A + B5819W | Power path: runs from USB when plugged in, from the cell otherwise. R8 (10k) pulls Q1's gate low when USB is absent |
| SW1 | C&K OS102011MA1Q slide switch | Switches the regulator's enable pin, so the cell charges with the player off |
| U4 | AP2112K-3.3 | 600 mA LDO |
| J2 | Two plated solder holes (0.7 mm drill) for the battery leads, no connector | Bottom edge. **Pin 1 (square pad, marked +) is battery positive.** Solder the cell's red lead there and black to the round pad; add strain relief (glue or a tie) since there is no plug. |
| J4 | microSD (Hirose DM3AT) | Bottom edge, wired for SPI |
| J3 | GC9A01 display header, 1x7 | Same footprint as v2; fit a socket to keep the display pluggable |
| SW2 | Alps EC11E encoder with switch | Volume / scroll, push = play/pause |
| SW3 / SW4 | 6x6 tact, 13 mm | Next / Prev |
| J5 | 2x5 2.54 mm header | UART + JTAG, see below. **It sits under the display board** (see the note under the J5 table) |
| H1-H4 | M2 holes | One per corner, 3 mm in from each edge. H2 (top right) and H3 (bottom right) are beside the antenna: use nylon screws there |

## Pin map

| GPIO | Use | Change from the hand-wired WROVER |
|---|---|---|
| 23 / 21 / 19 | TFT MOSI / SCLK / DC, for the **reversed display** (see below) | SCLK and DC swapped |
| 22 / 27 | J3 pads 6 / 7, wired to GND / 3V3. **Never drive these** | were CS / RST |
| 18 / 4 / 25 / 5 | SD SCK / MOSI / MISO / CS (SPI) | was SDMMC on 14 / 15 / 2 |
| 32 / 33 | Encoder A / B | none |
| 26 | Encoder switch | was 5 |
| 34 | Next (10k pull-up on board) | was 18 |
| 35 | Prev (10k pull-up on board) | was 4 |
| 36 (SENSOR_VP) | Battery sense, 220k / 100k divider (4.2 V reads 1.31 V) | was 34 |
| 1 / 3 | UART0 TX / RX to the CH340C and J5 | none |
| 14 / 13 / 15 / 12 | JTAG TMS / TCK / TDO / TDI on J5 | new |
| 0 | Boot strap, driven by auto-reset, on J5 | |
| 2, 39 | Unused | |

The firmware's copy of this map is `firmware/src/board/board_pcb_v3.h` (checked against the board netlist 2026-12-15), used by the `pcbv3*` PlatformIO environments.

### Reversed display (found 2026-12-15)

The display's pin order is the reverse of J3: pads 1-7 meet display pins RST, CS, DC, SDA, SCL, GND, VCC. Fix without a new board: wire **J3 pad 6 to pad 2 (GND)** and **pad 7 to pad 1 (3V3)**, then plug the display in normally. RST is then held at 3V3 and CS at GND, and the firmware uses SCLK 21, DC 19, MOSI 23. Not yet tested on hardware.

Flash the updated firmware **before** adding the wires. Firmware built before this change drives GPIO 22 and 27 and would short them to the rails. The next board revision should reverse J3 instead.

### J5 debug header

Looking at the top of the board, pin 1 is the square pad (bottom left):

| | col 1 | col 2 | col 3 | col 4 | col 5 |
|---|---|---|---|---|---|
| top row (even pins) | GND | RX (IO3) | IO0 | TCK (IO13) | TDI (IO12) |
| bottom row (odd pins) | 3V3 | TX (IO1) | EN | TMS (IO14) | TDO (IO15) |

The ESP32 has no SWD; its debug port is JTAG, which is what these pins are (use an ESP-Prog or FT2232 adapter). The same labels are on the back silkscreen. An external UART adapter on RX overrides the CH340C through R15 (470R). Shorting EN or IO0 to the GND pin gives a manual reset or boot-mode entry.

**Clearance:** the display board covers roughly x 15-61 mm of the main board, about 7 mm up, and J5 is inside that area. A standard pin header is about 8.5 mm tall, so it does not fit under the display, and a probe cannot be plugged in from the top while the display is fitted. Either solder the header on the **bottom** side (the holes and the back-silkscreen labels are the same; that is why the labels are on the back), or leave it unpopulated and use it only with the display unplugged. Check SW1 and the JST plug against your display's actual standoff height too.

## Flashing and bring-up

Plug in USB-C, switch the player on, and upload at up to 921600 baud. The CH340C only runs when the switch is on, because it is powered from 3V3.

**A board straight from JLCPCB stays off**: SW1 is not fitted, and R9 holds the regulator's enable low. Solder SW1 first, or bridge its square pad (1) to the middle pad (2).

From `firmware/`, in this order. Always name the environment, and add `--upload-port COMx` if other boards are plugged in. None of this has been run on a v3 board yet (unverified).

1. `pio run -e pcbv3-pintest -t upload`, then `pio device monitor`. It reports flash, PSRAM and battery voltage, checks the TFT, SD and button lines, and shows the encoder and buttons live. Send `t` for the short/bridge test and `m` to try an SD card. Nothing else needs to be fitted. Commands are listed in `src/debug/pin_test_v3.cpp`.
2. `pio run -e pcbv3-disptest -t upload` with the display in J3: colour fills and a test card.
3. `pio run -e pcbv3 -t upload`: the full player. Controls are in the [user guide](../docs/USER_GUIDE.md#3-controls).

If one encoder click shows 2 steps in the pin test instead of 4, set `ENC_COUNTS_PER_DETENT` to 2 in `board_pcb_v3.h`. If clockwise reads as anticlockwise, set `ENC_REVERSED` to 1.

## Ordering from JLCPCB

`fab/` has the Gerber zip, `bom_jlcpcb.csv` and `cpl_jlcpcb.csv`. Fitted by you: SW1-SW4, J3, J5.

Check these before paying:

- **Part rotations** in JLCPCB's placement preview. KiCad and JLCPCB disagree on the zero angle of some packages. `gen_fab.py` already adds the usual corrections to `cpl_jlcpcb.csv` for SOT-23/-5/-6 (+180), SOIC and TSSOP (+270) and the USB-C connector (+180); these come from KiBot's published table and have not been checked against a JLCPCB preview. U1, J4 and the diodes/LEDs are exported unchanged (J2 is hand-soldered wires, not placed). Check pin 1 / polarity of every one of them in the preview.
- **LCSC numbers and stock.** Every LCSC number in the BOM has been matched to the intended part and package on its LCSC listing. Stock and Basic/Extended status were not checked (the module, C529587, is Extended).
- **FS8205A (Q2, C16052)**: one listing shows it as discontinued at LCSC, so check stock. The board's pinout (1 D, 2-3 S1, 4 G1, 5 G2, 6-7 S2, 8 D) matches Fortune's FS8205A datasheet (rev 1.2, TSSOP-8). If you substitute another 8205A, it must be TSSOP-8 with that same pinout; parts with the same name also exist in SOT-23-6.
- **Charge current**: 580 mA suits cells of about 600 mAh and up. For a smaller cell raise R3 (3k = 400 mA, 5k = 250 mA).
- The cell's ground goes through Q2, so never connect battery negative straight to board GND.
- There is no reverse-polarity protection on J2. A cell plugged in backwards will damage the charger.
- If the board is dead on battery right after the cell is first connected, plug in USB once: a DW01A can start up latched off until it sees a charger.

## Regenerating

The schematic, placement and routing are generated from `scripts/design.py`:

```
ROUTER_PY=/path/to/python-with-numba bash scripts/build.sh   # schematic, board, autoroute
kicad-cli pcb drc --refill-zones --save-board --schematic-parity MP3PlayerPCB_v3.kicad_pcb
python scripts/gen_fab.py                                      # fab/ outputs
```

`scripts/route.py` is a small grid autorouter with rip-up and retry written for this board. Editing the board by hand in KiCad is fine, but running the scripts again overwrites it.

A few things the scripts do that are easy to miss when changing the design:

- The USB-C footprint alternates D+/D- (B6, A7, A6, B7), so `gen_pcb.py` draws fixed jumper loops for them (D+ just below the pad row, D- just above it) and the router treats each pair as joined.
- `TRUNKS` in `design.py` routes the regulator-to-module +3V3 connection at 0.6 mm.
- After routing, `gen_pcb.py` adds GND stitching vias wherever they fit, then a repair pass adds a via to any piece of pour that is cut off from the main ground. `GND_FANOUT` lists pads that get a via beside them before routing because the routing kept cutting their ground off. If DRC reports an unconnected GND item after a change, add that pad to `GND_FANOUT`, or try another router via cost (`ROUTE_VIA_COST=30 python scripts/route.py`; the default is 40).

The ESP32-WROVER-E footprint is from Espressif's `kicad-libraries`; its 3D model here is a simple block stand-in.
