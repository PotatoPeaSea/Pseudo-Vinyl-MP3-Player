"""Single source of truth for MP3PlayerPCB_v3: parts, nets, schematic and board placement.

Used by gen_sch.py (schematic), gen_pcb.py (board) and route.py (autorouter).
Board coordinates are millimetres from the board's top-left corner.
"""

PROJECT = "MP3PlayerPCB_v3"
BOARD_W, BOARD_H = 72.0, 40.5
CORNER_R = 1.0
ORIGIN = (100.0, 80.0)  # board top-left corner on the KiCad page

R0603 = "Resistor_SMD:R_0603_1608Metric_Pad0.98x0.95mm_HandSolder"
C0603 = "Capacitor_SMD:C_0603_1608Metric_Pad1.08x0.95mm_HandSolder"
C0805 = "Capacitor_SMD:C_0805_2012Metric_Pad1.18x1.45mm_HandSolder"
L0603 = "LED_SMD:LED_0603_1608Metric_Pad1.05x0.95mm_HandSolder"
SOT23 = "Package_TO_SOT_SMD:SOT-23"

G, V3 = "GND", "+3V3"

PARTS = []


def part(ref, sym, value, fp, lcsc, sch, pcb, pins, hand=False):
    """sch = (x, y, rot) on the sheet; pcb = (x, y, rot) on the board; pins = {pin: net or None}."""
    PARTS.append(dict(ref=ref, sym=sym, value=value, fp=fp, lcsc=lcsc, sch=sch, pcb=pcb,
                      pins=pins, hand=hand))


def R(ref, value, lcsc, a, b, sch, pcb):
    part(ref, "Device:R", value, R0603, lcsc, (sch[0], sch[1], 90), pcb, {"1": a, "2": b})


def C(ref, value, lcsc, a, b, sch, pcb, fp=C0603):
    part(ref, "Device:C", value, fp, lcsc, (sch[0], sch[1], 90), pcb, {"1": a, "2": b})


R10K, R100K, R1K = "C25804", "C25803", "C21190"
C100N, C10U = "C14663", "C15850"

# ── MCU ───────────────────────────────────────────────────────────────────────
WROVER_PINS = [
    ("1", "GND", G), ("2", "3V3", V3), ("3", "EN", "EN"), ("4", "SENSOR_VP/IO36", "BATT_ADC"),
    ("5", "SENSOR_VN/IO39", None), ("6", "IO34", "BTN_NEXT"), ("7", "IO35", "BTN_PREV"),
    ("8", "IO32", "ENC_A"), ("9", "IO33", "ENC_B"), ("10", "IO25", "SD_MISO"),
    ("11", "IO26", "ENC_SW"), ("12", "IO27", "TFT_RST"), ("13", "IO14/MTMS", "MTMS"),
    ("14", "IO12/MTDI", "MTDI"), ("15", "GND", G), ("16", "IO13/MTCK", "MTCK"),
    ("17", "NC", None), ("18", "NC", None), ("19", "NC", None),
    ("20", "NC", None), ("21", "NC", None), ("22", "NC", None), ("23", "IO15/MTDO", "MTDO"),
    ("24", "IO2", None), ("25", "IO0", "IO0"), ("26", "IO4", "SD_MOSI"), ("27", "NC", None),
    ("28", "NC", None), ("29", "IO5", "SD_CS"), ("30", "IO18", "SD_CLK"),
    ("31", "IO19", "TFT_SCLK"), ("32", "NC", None), ("33", "IO21", "TFT_DC"),
    ("34", "RXD0/IO3", "U0RXD"), ("35", "TXD0/IO1", "U0TXD"), ("36", "IO22", "TFT_CS"),
    ("37", "IO23", "TFT_MOSI"), ("38", "GND", G), ("39", "GND", G),
]
part("U1", "MP3Player_v3:ESP32-WROVER-E", "ESP32-WROVER-E-N4R8", "MP3Player_v3:ESP32-WROVER-E",
     "C967023", (180, 195, 0), (56.3, 19.5, -90), {n: net for n, _, net in WROVER_PINS})
R("R12", "10k", R10K, V3, "EN", (246, 150), (64.0, 8.6, 90))
C("C8", "1uF", "C15849", "EN", G, (246, 158), (62.2, 6.2, 0))
C("C6", "22uF", "C45783", V3, G, (246, 166), (66.9, 8.4, 90), fp=C0805)
C("C7", "100nF", C100N, V3, G, (246, 174), (65.3, 5.6, 0))

# ── USB-C input ───────────────────────────────────────────────────────────────
part("J1", "Connector:USB_C_Receptacle_USB2.0_16P", "USB-C", "Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12",
     "C165948", (40, 62, 0), (18.0, 3.2, 180),
     {"A1": G, "A12": G, "B1": G, "B12": G, "SH": G, "A4": "VBUS", "A9": "VBUS", "B4": "VBUS",
      "B9": "VBUS", "A5": "CC1", "B5": "CC2", "A6": "USB_DP", "B6": "USB_DP", "A7": "USB_DM",
      "B7": "USB_DM", "A8": None, "B8": None})
R("R1", "5.1k", "C23186", "CC1", G, (88, 40), (24.5, 7.4, 90))
R("R2", "5.1k", "C23186", "CC2", G, (88, 48), (13.4, 10.0, 0))
C("C1", "10uF", C10U, "VBUS", G, (88, 56), (27.0, 7.8, 90), fp=C0805)
# ESD on D+/D- (flow-through: 1/6 = D+, 3/4 = D-) and a clamp on VBUS for hot-plug overshoot
# (the TP4056 is rated 8 V absolute maximum on VCC).
part("U6", "Power_Protection:USBLC6-2SC6", "USBLC6-2SC6", "Package_TO_SOT_SMD:SOT-23-6", "C7519",
     (100, 100, 0), (20.6, 10.4, 0),
     {"1": "USB_DP", "6": "USB_DP", "3": "USB_DM", "4": "USB_DM", "2": G, "5": "VBUS"})
part("D4", "Device:D_Zener", "SMF5.0A (TVS)", "Diode_SMD:D_SOD-123F", "C151296", (88, 66, 0),
     (29.5, 15.15, 0), {"1": "VBUS", "2": G})

# ── LiPo charger ──────────────────────────────────────────────────────────────
part("U2", "Battery_Management:TP4056-42-ESOP8", "TP4056",
     "Package_SO:SOIC-8-1EP_3.9x4.9mm_P1.27mm_EP2.41x3.3mm", "C16581",
     (150, 52, 0), (35.5, 16.6, 90),
     {"1": G, "2": "CHG_PROG", "3": G, "4": "VBUS", "5": "VBAT", "6": "STDBY_N", "7": "CHRG_N",
      "8": "VBUS", "9": G})
R("R3", "2k", "C22975", "CHG_PROG", G, (195, 36), (38.6, 12.6, 0))
C("C2", "10uF", C10U, "VBAT", G, (195, 44), (38.9, 21.4, 0), fp=C0805)
R("R4", "1k", R1K, "VBUS", "LED_CHG_A", (195, 54), (28.3, 20.4, 0))
part("D2", "Device:LED", "RED (charging)", L0603, "C2286", (195, 62, 0), (28.3, 18.6, 0),
     {"1": "CHRG_N", "2": "LED_CHG_A"})
R("R5", "1k", R1K, "VBUS", "LED_STB_A", (195, 72), (31.9, 22.2, 0))
part("D3", "Device:LED", "GREEN (full)", L0603, "C12624", (195, 80, 0), (28.3, 22.2, 0),
     {"1": "STDBY_N", "2": "LED_STB_A"})

# ── Battery connector and cell protection ─────────────────────────────────────
# Battery leads soldered straight into two plated holes (no connector); pin 1 (square) = cell +.
part("J2", "Connector_Generic:Conn_01x02", "LiPo wires",
     "Connector_Wire:SolderWire-0.127sqmm_1x02_P3.7mm_D0.48mm_OD1mm", "",
     (250, 45, 0), (41.8, 37.5, 0), {"1": "VBAT", "2": "BAT_N"}, hand=True)
part("U3", "Battery_Management:DW01A", "DW01A", "Package_TO_SOT_SMD:SOT-23-6", "C351410",
     (285, 48, 0), (53.0, 37.0, 0),
     {"1": "DW_OD", "2": "DW_CS", "3": "DW_OC", "4": None, "5": "DW_VCC", "6": "BAT_N"})
part("Q2", "MP3Player_v3:FS8205A", "FS8205A", "Package_SO:TSSOP-8_4.4x3mm_P0.65mm", "C7419210",
     (285, 88, 0), (59.5, 37.0, 0),
     {"1": "FET_D", "8": "FET_D", "2": "BAT_N", "3": "BAT_N", "4": "DW_OD", "5": "DW_OC",
      "6": G, "7": G})
R("R6", "100R", "C22775", "VBAT", "DW_VCC", (322, 36), (50.6, 33.2, 0))
C("C3", "100nF", C100N, "DW_VCC", "BAT_N", (322, 44), (54.2, 33.2, 0))
R("R7", "1k", R1K, "DW_CS", G, (322, 52), (57.8, 33.2, 0))

# ── Power path, on/off switch, 3.3 V regulator ───────────────────────────────
part("Q1", "Transistor_FET:AO3401A", "AO3401A", SOT23, "C15127", (355, 45, 0), (30.6, 13.2, 0),
     {"1": "VBUS", "2": "VSYS", "3": "VBAT"})
part("D1", "Device:D_Schottky", "B5819W", "Diode_SMD:D_SOD-123", "C8598", (355, 66, 0),
     (30.3, 9.7, 180), {"1": "VSYS", "2": "VBUS"})
R("R8", "10k", R10K, "VBUS", G, (392, 40), (30.6, 16.4, 0))
part("SW1", "Switch:SW_SPDT", "Power", "Button_Switch_THT:SW_Slide_SPDT_Angled_CK_OS102011MA1Q",
     "C&K OS102011MA1Q", (355, 84, 0), (31.9, 2.1, 180), {"1": "VSYS", "2": "LDO_EN", "3": None},
     hand=True)
R("R9", "100k", R100K, "LDO_EN", G, (392, 84), (37.4, 7.0, 90))
part("U4", "Regulator_Linear:AP2112K-3.3", "AP2112K-3.3", "Package_TO_SOT_SMD:SOT-23-5", "C51118",
     (355, 106, 0), (36.2, 10.2, 180), {"1": "VSYS", "2": G, "3": "LDO_EN", "4": None, "5": V3})
C("C4", "10uF", C10U, "VSYS", G, (392, 100), (34.6, 6.9, 90), fp=C0805)
C("C5", "10uF", C10U, V3, G, (392, 108), (39.0, 9.3, 90), fp=C0805)

# ── USB-UART bridge with auto-reset ───────────────────────────────────────────
part("U5", "MP3Player_v3:CH340C", "CH340C", "Package_SO:SOIC-16_3.9x9.9mm_P1.27mm", "C84681",
     (45, 165, 0), (22.5, 14.4, 0),
     {"1": G, "2": "CH_TXD", "3": "U0TXD", "4": V3, "5": "USB_DP", "6": "USB_DM", "7": None,
      "8": None, "9": None, "10": None, "11": None, "12": None, "13": "DTR", "14": "RTS",
      "15": None, "16": V3})
C("C9", "100nF", C100N, V3, G, (92, 142), (27.6, 11.6, 90))
R("R15", "470R", "C23179", "CH_TXD", "U0RXD", (92, 152), (20.4, 20.9, 0))
part("Q3", "Transistor_BJT:MMBT3904", "MMBT3904", SOT23, "C20526", (50, 212, 0), (54.6, 3.0, 0),
     {"1": "DTR_B", "2": "RTS", "3": "EN"})
R("R13", "10k", R10K, "DTR", "DTR_B", (92, 206), (54.3, 6.2, 0))
part("Q4", "Transistor_BJT:MMBT3904", "MMBT3904", SOT23, "C20526", (50, 244, 0), (59.2, 3.0, 0),
     {"1": "RTS_B", "2": "DTR", "3": "IO0"})
R("R14", "10k", R10K, "RTS", "RTS_B", (92, 238), (58.2, 6.2, 0))

# ── Display, SD card ──────────────────────────────────────────────────────────
part("J3", "Connector_Generic:Conn_01x07", "GC9A01 1.28in round TFT", "MP3Player_v3:GC9A01_Header_1x07",
     "", (285, 150, 0), (16.66, 12.33, 0),
     {"1": V3, "2": G, "3": "TFT_SCLK", "4": "TFT_MOSI", "5": "TFT_DC", "6": "TFT_CS", "7": "TFT_RST"},
     hand=True)
C("C11", "100nF", C100N, V3, G, (322, 142), (19.6, 9.9, 0))
part("J4", "Connector:Micro_SD_Card_Det_Hirose_DM3AT", "microSD", "Connector_Card:microSD_HC_Hirose_DM3AT-SF-PEJM5",
     "C114218", (305, 215, 0), (31.0, 31.8, 0),
     {"1": "SD_DAT2", "2": "SD_CS", "3": "SD_MOSI", "4": V3, "5": "SD_CLK", "6": G, "7": "SD_MISO",
      "8": "SD_DAT1", "9": None, "10": None, "SH": G})
R("R16", "10k", R10K, V3, "SD_CS", (322, 170), (40.2, 25.6, 90))
R("R17", "10k", R10K, V3, "SD_MISO", (322, 178), (22.4, 26.6, 90))
R("R18", "10k", R10K, V3, "SD_DAT1", (322, 186), (20.6, 26.6, 90))
R("R19", "10k", R10K, V3, "SD_DAT2", (322, 194), (38.4, 25.6, 90))
C("C10", "100nF", C100N, V3, G, (322, 162), (24.4, 22.9, 0))

# ── Controls ──────────────────────────────────────────────────────────────────
part("SW2", "Device:RotaryEncoder_Switch", "EC11E encoder (vol / scroll / play)",
     "Rotary_Encoder:RotaryEncoder_Alps_EC11E-Switch_Vertical_H20mm", "Alps EC11E",
     (365, 150, 0), (9.8, 12.95, -90),
     {"A": "ENC_A", "B": "ENC_B", "C": G, "S1": "ENC_SW", "S2": G}, hand=True)
part("SW3", "Switch:SW_Push", "Next", "Button_Switch_THT:SW_PUSH_6mm_H13mm", "6x6 tact H13",
     (365, 172, 0), (3.9, 4.66, 0), {"1": "BTN_NEXT", "2": G}, hand=True)
R("R20", "10k", R10K, V3, "BTN_NEXT", (392, 166), (13.4, 8.2, 0))
part("SW4", "Switch:SW_Push", "Prev", "Button_Switch_THT:SW_PUSH_6mm_H13mm", "6x6 tact H13",
     (365, 188, 0), (3.9, 31.24, 0), {"1": "BTN_PREV", "2": G}, hand=True)
R("R21", "10k", R10K, V3, "BTN_PREV", (392, 182), (13.6, 31.2, 0))

# ── Debug header (UART + JTAG) and battery sense ──────────────────────────────
part("J5", "Connector_Generic:Conn_02x05_Odd_Even", "DEBUG (UART + JTAG)",
     "Connector_PinHeader_2.54mm:PinHeader_2x05_P2.54mm_Vertical", "", (365, 222, 0),
     (40.6, 4.4, 90),
     {"1": V3, "2": G, "3": "U0TXD", "4": "U0RXD", "5": "EN", "6": "IO0", "7": "MTMS", "8": "MTCK",
      "9": "MTDO", "10": "MTDI"}, hand=True)
R("R10", "220k", "C22961", "VBAT", "BATT_ADC", (392, 232), (62.0, 31.4, 0))
R("R11", "100k", R100K, "BATT_ADC", G, (392, 240), (65.6, 31.4, 0))
C("C12", "100nF", C100N, "BATT_ADC", G, (392, 248), (65.6, 33.2, 0))

# M2 holes in the four corners, 3 mm in from each edge. H2/H3 sit beside the antenna: nylon screws there.
HOLES = [(3.0, 3.0), (BOARD_W - 3.0, 3.0), (BOARD_W - 3.0, BOARD_H - 3.0), (3.0, BOARD_H - 3.0)]
for i, (x, y) in enumerate(HOLES):
    part("H%d" % (i + 1), "Mechanical:MountingHole", "M2", "MountingHole:MountingHole_2.2mm_M2", "",
         (250 + 14 * i, 275, 0), (x, y, 0), {}, hand=True)

# Nets drawn with power symbols in the schematic
POWER_SYMBOLS = {G: "power:GND", V3: "power:+3V3"}
# Nets that need a PWR_FLAG to satisfy ERC (fed through passives/connectors)
PWR_FLAG_NETS = [G, "VBUS", "VSYS", "DW_VCC", "BAT_N"]
# Wide (power) nets on the board
POWER_NETS = ["VBUS", "VBAT", "VSYS", V3, "BAT_N", "FET_D", G]

BLOCK_TITLES = [
    (20, 22, "USB-C input"), (125, 22, "LiPo charger (TP4056, ~580 mA)"),
    (232, 22, "Battery connector + cell protection"), (335, 22, "Power path, on/off, 3V3"),
    (20, 128, "USB-UART bridge + auto-reset"), (125, 128, "ESP32-WROVER-E"),
    (262, 128, "Display + microSD (SPI)"), (345, 128, "Controls, debug header, battery sense"),
]

NOTES = [
    (125, 262, "Strapping: IO12 must stay low at reset (JTAG probe only). IO0 low + reset = download mode\n"
               "(done automatically over USB by Q3/Q4). IO2 and IO39 are unused.\n"
               "SD card runs in SPI mode so IO12-15 stay free for JTAG."),
    (232, 112, "SW1 switches the regulator's EN pin, so the cell can\ncharge with the player switched off."),
    (125, 100, "R3 sets charge current: 2k = 580 mA, 3k = 400 mA,\n1.2k = 1 A. Keep it at or below 1C for your cell."),
]

# Extra GND stitching / thermal vias (board mm). Filled in after placement settles.
GND_VIAS = []

# Final board placement (overrides the rough positions given above): ref -> (x, y, rotation)
PLACE = {
    # row between the USB-C connector and the CH340C
    # buttons moved 3.15 mm right to clear the corner holes; USB-C and the power switch moved right with them
    "SW3": (7.05, 4.66, 0), "SW4": (7.05, 31.24, 0), "J1": (20.6, 3.2, 180), "SW1": (34.0, 2.1, 180),
    "R20": (1.3, 9.0, 90), "R2": (16.8, 10.3, 0), "R1": (24.4, 10.4, 0), "C11": (17.2, 29.55, 0),
    "U6": (20.6, 10.4, 0), "U5": (22.5, 17.5, 180), "C9": (28.2, 17.3, 0), "R15": (28.2, 19.9, 0),
    "D4": (29.5, 15.3, 0),
    # power path and regulator, under the power switch
    "C1": (27.9, 10.4, 90), "D1": (29.2, 6.3, 180), "C4": (32.6, 6.9, 270), "U4": (35.8, 7.2, 0),
    "C5": (38.95, 7.3, 90), "R9": (35.8, 9.9, 0), "Q1": (31.0, 10.7, 0), "R8": (30.9, 13.3, 180),
    # charger
    "U2": (35.4, 16.7, 90), "C2": (37.0, 11.8, 0), "R3": (34.3, 21.3, 0),
    "R21": (17.2, 34.6, 0), "D2": (17.2, 31.2, 0), "R4": (20.7, 31.2, 0), "D3": (17.2, 32.9, 0),
    "R5": (20.7, 32.9, 0),
    # SD card
    "J4": (30.5, 31.8, 0), "C10": (30.4, 22.1, 0), "R17": (21.8, 26.6, 90), "R18": (20.2, 26.6, 90),
    "R16": (39.25, 25.5, 90), "R19": (37.9, 21.3, 0),
    # debug header, auto-reset, module support parts
    # C6/C7/C8/R12 shifted west so no copper sits inside the antenna strip (x > 65.7)
    "J5": (41.8, 4.4, 90), "Q3": (56.0, 3.0, 0), "Q4": (60.4, 3.0, 0), "R13": (55.9, 6.4, 0),
    "R14": (59.6, 6.4, 0), "C8": (56.6, 8.3, 0), "R12": (60.2, 8.3, 0), "C7": (63.65, 8.3, 0),
    "C6": (63.5, 6.2, 0),
    # battery
    # battery divider moved out of the antenna strip: R10/R11 into the gap between J4 and J2
    "R6": (51.6, 33.2, 0), "C3": (55.1, 33.2, 0), "R7": (58.6, 33.2, 0), "C12": (62.1, 33.2, 0),
    "R10": (39.5, 31.4, 270), "R11": (39.5, 34.9, 270),
}
for _p in PARTS:
    if _p["ref"] in PLACE:
        _p["pcb"] = PLACE[_p["ref"]]

# Thermal / ground vias placed before routing. More GND stitching vias are added after routing by
# gen_pcb.py wherever they fit (see stitch()).
GND_VIAS = ([(35.8, 7.2)]                                                         # under the regulator
            + [(x, y) for x in (34.5, 35.4, 36.3) for y in (15.9, 16.7, 17.5)]     # TP4056 thermal pad, 3x3
            + [(x, y) for x in (55.36, 56.76, 58.16) for y in (16.6, 18.0, 19.4)]  # module ground pad, one per sub-pad
            + [(57.46, 17.3), (56.06, 17.3), (57.46, 18.7), (56.06, 18.7)]        # and between the sub-pads
            + [(35.5, 24.07)]                                                    # microSD shell pad (overlaps it)
            + [(46.77, 9.6)])                                                    # module GND pin 15

# GND pads that get their own via right beside them before routing (their ground otherwise tends to end up
# on a cut-off piece of pour)
GND_FANOUT = ["C10.2", "C11.2", "R8.2", "R11.2", "J4.6", "R9.2", "C2.2", "C9.2"]

# Copper-free strip for the module antenna: both layers, full board height, from the antenna's start to the
# right edge. No tracks, vias or pours inside; only the (copper-free) mounting holes H2/H3.
ANT_X0 = 56.3 + 9.385

# +3V3 feed from the regulator to the module is routed wide; the rest of the +3V3 net is 0.3 mm.
TRUNKS = {"+3V3": (("U4", "5"), ("U1", "2"), 0.6)}
