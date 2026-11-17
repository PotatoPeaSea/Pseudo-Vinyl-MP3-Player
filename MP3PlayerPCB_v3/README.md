# MP3PlayerPCB v3: ESP32-WROVER-E main board

v3 replaces the dev-board carrier with a bare **ESP32-WROVER-E-N4R8** module (4 MB flash, 8 MB PSRAM) and puts USB-C, charging, cell protection and a USB-UART bridge on the board. It is a separate KiCad 10 project; v1 and v2 are untouched.

![iso](renders/iso_board.png)

| Top | Bottom |
|---|---|
| ![top](renders/top_board.png) | ![bottom](renders/bottom_board.png) |

![schematic](renders/schematic.png)

## Status

Designed and checked in KiCad 10.0.3. **Not yet fabricated or tested on hardware.**

- ERC: 0 violations.
- DRC: 0 violations, 0 unconnected, 0 schematic-parity issues. The three silkscreen checks (`silk_overlap`, `silk_over_copper`, `silk_edge_clearance`) are switched off in the project, because reference text sits close to the hand-solder pads on a board this dense.
- 2 layers, 1.6 mm, **72.0 x 40.5 mm** (v2 was 68.4 x 38.5, same 16:9 proportion). 0.15 mm clearance, 0.2 mm signal tracks, 0.3 mm power tracks, 0.6/0.3 mm vias, GND pours on both sides. All parts are on the top side.

The board grew 3.6 x 2.0 mm over v2 to fit the charger, protection and USB bridge on one side. The enclosure needs rework for the new size and connector positions.

## What's on the board

| Ref | Part | Notes |
|---|---|---|
| U1 | ESP32-WROVER-E-N4R8 | Antenna overhangs nothing but sits at the right edge with a copper keep-out |
| J1 | USB-C (HRO TYPE-C-31-M-12) | Top edge. Charging and flashing. 5.1k on CC1/CC2 |
| U5 | CH340C | USB-UART, runs from 3V3. Q3/Q4 give esptool auto-reset, so no BOOT button is needed |
| U2 | TP4056 | Charger, R3 = 2k gives about 580 mA. Red LED = charging, green = full |
| U3, Q2 | DW01A + FS8205A | Over-charge, over-discharge and short-circuit protection for the cell |
| Q1, D1 | AO3401A + B5819W | Power path: runs from USB when plugged in, from the cell otherwise |
| SW1 | C&K OS102011MA1Q slide switch | Switches the regulator's enable pin, so the cell charges with the player off |
| U4 | AP2112K-3.3 | 600 mA LDO |
| J2 | JST-PH 2-pin, side entry | Bottom edge. **Pin 1 (marked +) is battery positive. Check your cell's lead polarity; it is not standardised.** |
| J4 | microSD (Hirose DM3AT) | Bottom edge, wired for SPI |
| J3 | GC9A01 display header, 1x7 | Same footprint as v2; fit a socket to keep the display pluggable |
| SW2 | Alps EC11E encoder with switch | Volume / scroll, push = play/pause |
| SW3 / SW4 | 6x6 tact, 13 mm | Next / Prev |
| J5 | 2x5 2.54 mm header | UART + JTAG, see below |
| H1-H3 | M2 holes | H2 and H3 are near the antenna: use nylon screws there |

## Pin map

| GPIO | Use | Change from current firmware |
|---|---|---|
| 23 / 19 / 22 / 21 / 27 | TFT MOSI / SCLK / CS / DC / RST | none |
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

The firmware in `firmware/` still targets the hand-wired board. To run on v3 it needs the pins above changed in `config.h` and the SD card moved from `SD_MMC` back to the `SD` (SPI) library on its own SPI bus. There is no separate Play button; the encoder push does that.

### J5 debug header

Looking at the top of the board, pin 1 is the square pad (bottom left):

| | col 1 | col 2 | col 3 | col 4 | col 5 |
|---|---|---|---|---|---|
| top row (even pins) | GND | RX (IO3) | IO0 | TCK (IO13) | TDI (IO12) |
| bottom row (odd pins) | 3V3 | TX (IO1) | EN | TMS (IO14) | TDO (IO15) |

The ESP32 has no SWD; its debug port is JTAG, which is what these pins are (use an ESP-Prog or FT2232 adapter). The same labels are on the back silkscreen. An external UART adapter on RX overrides the CH340C through R15 (470R). Shorting EN or IO0 to the GND pin gives a manual reset or boot-mode entry.

## Flashing

Plug in USB-C, switch the player on, and upload at up to 921600 baud. The CH340C only runs when the switch is on, because it is powered from 3V3.

## Ordering from JLCPCB

`fab/` has the Gerber zip, `bom_jlcpcb.csv` and `cpl_jlcpcb.csv`. Fitted by you: SW1-SW4, J3, J5.

Check these before paying:

- **Part rotations** in JLCPCB's placement preview. KiCad and JLCPCB disagree on the zero angle of some packages (SOT-23, SOIC, the USB-C and microSD connectors).
- **LCSC numbers and stock.** I confirmed C529587 (module), C351410 (DW01A), C114218 (microSD) and C295747 (JST) against LCSC listings. The rest are from memory of JLCPCB's common parts and were not looked up.
- **FS8205A (Q2, C16052)**: one listing shows it as discontinued at LCSC. Any TSSOP-8 8205A with the pinout D, S1, S1, G1, G2, S2, S2, D works; I could not confirm that pinout against a manufacturer datasheet, so compare it with the datasheet of the part you order.
- **Charge current**: 580 mA suits cells of about 600 mAh and up. For a smaller cell raise R3 (3k = 400 mA, 5k = 250 mA).
- The cell's ground goes through Q2, so never connect battery negative straight to board GND.

## Regenerating

The schematic, placement and routing are generated from `scripts/design.py`:

```
ROUTER_PY=/path/to/python-with-numba bash scripts/build.sh   # schematic, board, autoroute
kicad-cli pcb drc --refill-zones --save-board --schematic-parity MP3PlayerPCB_v3.kicad_pcb
python scripts/gen_fab.py                                      # fab/ outputs
```

`scripts/route.py` is a small grid autorouter with rip-up and retry written for this board. Editing the board by hand in KiCad is fine, but running the scripts again overwrites it.

The ESP32-WROVER-E footprint is from Espressif's `kicad-libraries`; its 3D model here is a simple block stand-in.
