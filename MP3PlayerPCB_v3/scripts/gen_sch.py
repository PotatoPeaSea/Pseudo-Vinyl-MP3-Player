"""Generate MP3PlayerPCB_v3.kicad_sch and the project symbol library from design.py.

Run with any Python 3:  python scripts/gen_sch.py
"""
import copy
import os
import uuid

import design as D
from sexpr import Q, dump, find, findall, parse

KICAD_SYMBOLS = r"C:\Program Files\KiCad\10.0\share\kicad\symbols"
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.dirname(HERE)
NS = uuid.UUID("6f1d3c52-3b0a-4f6e-9d57-0d4f6a1c7e33")
ROOT_UUID = str(uuid.uuid5(NS, "root"))
_n = [0]


def uid(tag=None):
    if tag is None:
        _n[0] += 1
        tag = "auto%d" % _n[0]
    return Q(str(uuid.uuid5(NS, tag)))


def font(size=1.27, hide=False, justify=None, bold=False):
    f = ["font", ["size", size, size]]
    if bold:
        f.append(["bold", "yes"])
    e = ["effects", f]
    if justify:
        e.append(["justify"] + justify)
    if hide:
        e.append(["hide", "yes"])
    return e


# ── project symbol library ────────────────────────────────────────────────────
def box_symbol(name, ref, footprint, descr, left, right, width):
    """left/right: lists of (number, name, type); None entries leave a gap."""
    rows = max(len(left), len(right))
    h = (rows + 1) * 2.54
    top = h / 2
    s = ["symbol", Q(name), ["pin_names", ["offset", 1.016]], ["exclude_from_sim", "no"],
         ["in_bom", "yes"], ["on_board", "yes"],
         ["property", Q("Reference"), Q(ref), ["at", -width / 2, top + 1.27, 0], font(justify=["left"])],
         ["property", Q("Value"), Q(name), ["at", -width / 2, -top - 1.27, 0], font(justify=["left"])],
         ["property", Q("Footprint"), Q(footprint), ["at", 0, 0, 0], font(hide=True)],
         ["property", Q("Datasheet"), Q(""), ["at", 0, 0, 0], font(hide=True)],
         ["property", Q("Description"), Q(descr), ["at", 0, 0, 0], font(hide=True)],
         ["symbol", Q(name + "_0_1"),
          ["rectangle", ["start", -width / 2, top], ["end", width / 2, -top],
           ["stroke", ["width", 0.254], ["type", "default"]], ["fill", ["type", "background"]]]]]
    u = ["symbol", Q(name + "_1_1")]
    for side, pins in ((0, left), (1, right)):
        for i, p in enumerate(pins):
            if p is None:
                continue
            num, pname, ptype = p
            y = top - 2.54 * (i + 1)
            x = -width / 2 - 5.08 if side == 0 else width / 2 + 5.08
            u.append(["pin", ptype, "line", ["at", x, y, 0 if side == 0 else 180], ["length", 5.08],
                      ["name", Q(pname), font()], ["number", Q(num), font()]])
    s.append(u)
    return s


def load_lib_symbol(lib, name):
    tree = parse(open(os.path.join(KICAD_SYMBOLS, lib + ".kicad_sym"), encoding="utf8").read())
    syms = {s[1]: s for s in findall(tree, "symbol")}
    s = copy.deepcopy(syms[name])
    ext = find(s, "extends")
    if ext:
        base = copy.deepcopy(syms[ext[1]])
        props = {p[1]: p for p in findall(s, "property")}
        out = []
        for c in base[2:]:
            if isinstance(c, list) and c[0] == "property":
                out.append(props.pop(c[1]) if c[1] in props else c)
                continue
            if isinstance(c, list) and c[0] == "embedded_fonts":
                continue
            if isinstance(c, list) and c[0] == "symbol":
                c[1] = Q(name + c[1][len(ext[1]):])
            out.append(c)
        s = ["symbol", Q(name)] + out + list(props.values())
    return s


def project_symbols():
    def ptype(name, net):
        if name in ("GND", "3V3"):
            return "power_in"
        return "no_connect" if name == "NC" else "bidirectional"

    wp = [(n, nm, ptype(nm, net)) for n, nm, net in D.WROVER_PINS]
    wrover = box_symbol("ESP32-WROVER-E", "U", "MP3Player_v3:ESP32-WROVER-E",
                        "ESP32-WROVER-E module, 4 MB flash + 8 MB PSRAM (N4R8). IO16/IO17 are used by the PSRAM.",
                        wp[:19], wp[19:38][::-1] + [wp[38]], 45.72)
    fs = box_symbol("FS8205A", "Q", "Package_SO:TSSOP-8_4.4x3mm_P0.65mm",
                    "Dual N-MOSFET, common drain, for Li-ion protection (TSSOP-8)",
                    [("4", "G1", "input"), ("2", "S1", "passive"), ("3", "S1", "passive"), ("1", "D", "passive")],
                    [("5", "G2", "input"), ("6", "S2", "passive"), ("7", "S2", "passive"), ("8", "D", "passive")],
                    15.24)
    ch = load_lib_symbol("Interface_USB", "CH340C")
    for u in findall(ch, "symbol"):
        for p in findall(u, "pin"):
            if find(p, "number")[1] == "4":
                p[1] = "passive"  # V3 is tied to VCC for 3.3 V operation
    return [wrover, fs, ch]


def write_symbol_lib(symbols):
    lib = ["kicad_symbol_lib", ["version", 20231120], ["generator", Q("gen_sch")],
           ["generator_version", Q("8.0")]] + symbols
    with open(os.path.join(OUT, "MP3Player_v3.kicad_sym"), "w", encoding="utf8", newline="\n") as f:
        f.write(dump(lib) + "\n")


# ── schematic ─────────────────────────────────────────────────────────────────
MATS = {0: (1, 0, 0, -1), 90: (0, -1, -1, 0), 180: (-1, 0, 0, 1), 270: (0, 1, 1, 0)}


def xf(rot, px, py):
    a, b, c, d = MATS[rot]
    return a * px + b * py, c * px + d * py


def r2(v):
    return round(v, 4)


def snap(v):
    return round(round(v / 2.54) * 2.54, 4)


class Sheet:
    def __init__(self):
        self.items = []
        self.libsyms = {}
        self.pwr = 0
        self.flg = 0
        self.seen = set()

    def lib(self, lib_id):
        if lib_id not in self.libsyms:
            lib, name = lib_id.split(":")
            if lib == "MP3Player_v3":
                s = copy.deepcopy(PROJECT_SYMS[name])
            else:
                s = load_lib_symbol(lib, name)
            s[1] = Q(lib_id)
            self.libsyms[lib_id] = s
        return self.libsyms[lib_id]

    def pins(self, lib_id):
        out = []
        for u in findall(self.lib(lib_id), "symbol"):
            unit = int(u[1].rsplit("_", 2)[1])
            if unit not in (0, 1):
                continue
            for p in findall(u, "pin"):
                at = find(p, "at")
                out.append((find(p, "number")[1], float(at[1]), float(at[2]), int(float(at[3])), p[1]))
        return out

    def place(self, lib_id, ref, value, x, y, rot, props=None, tag=None, hide_value=False):
        ls = self.lib(lib_id)
        sym = ["symbol", ["lib_id", Q(lib_id)], ["at", x, y, rot], ["unit", 1],
               ["exclude_from_sim", "no"], ["in_bom", "no" if lib_id.startswith("Mechanical:") else "yes"],
               ["on_board", "yes"], ["dnp", "no"], ["uuid", uid(tag or ref)]]
        lp = {p[1]: p for p in findall(ls, "property")}
        two_pin = lib_id in ("Device:R", "Device:C", "Device:LED", "Device:D_Schottky", "Device:D_Zener")
        for key, val in (("Reference", ref), ("Value", value)):
            at = find(lp[key], "at")
            if lib_id.startswith("power:"):
                dx, dy = xf(rot, 0, 3.6 if key == "Value" else 0)
                p = ["property", Q(key), Q(val), ["at", r2(x + dx * (1 if rot in (0, 180) else 1.6)), r2(y + dy), 0],
                     font(1.0, hide=(key == "Reference"))]
            elif two_pin:
                p = ["property", Q(key), Q(val), ["at", x, r2(y - 2.6 if key == "Reference" else y + 2.9), rot if rot in (90, 270) else 0],
                     font(hide=hide_value and key == "Value")]
            else:
                p = ["property", Q(key), Q(val), ["at", r2(x + float(at[1])), r2(y - float(at[2])), 0],
                     font(justify=["left"])]
            sym.append(p)
        allprops = {"Footprint": "", "Datasheet": ""}
        for k in ("Footprint", "Datasheet", "Description"):
            if k in lp:
                allprops[k] = lp[k][2]
        allprops.update(props or {})
        for k, v in allprops.items():
            sym.append(["property", Q(k), Q(v), ["at", x, y, 0], font(hide=True)])
        for num in sorted({p[0] for p in self.pins(lib_id)}):
            sym.append(["pin", Q(num), ["uuid", uid((tag or ref) + "/pin" + num)]])
        sym.append(["instances", ["project", Q(D.PROJECT),
                                  ["path", Q("/" + ROOT_UUID), ["reference", Q(ref)], ["unit", 1]]]])
        self.items.append(sym)

    def wire(self, x1, y1, x2, y2):
        self.items.append(["wire", ["pts", ["xy", r2(x1), r2(y1)], ["xy", r2(x2), r2(y2)]],
                           ["stroke", ["width", 0], ["type", "default"]], ["uuid", uid()]])

    def label(self, net, x, y, ox, oy):
        ang = {(1, 0): 0, (-1, 0): 180, (0, -1): 90, (0, 1): 270}[(ox, oy)]
        just = ["right", "bottom"] if ang in (180, 270) else ["left", "bottom"]
        self.items.append(["label", Q(net), ["at", r2(x), r2(y), ang], font(justify=just), ["uuid", uid()]])

    def power(self, net, x, y, ox, oy):
        lib_id = D.POWER_SYMBOLS[net]
        if net == D.G:
            rot = {(0, 1): 0, (-1, 0): 270, (1, 0): 90, (0, -1): 180}[(ox, oy)]
        else:
            rot = {(0, -1): 0, (-1, 0): 90, (1, 0): 270, (0, 1): 180}[(ox, oy)]
        self.pwr += 1
        self.place(lib_id, "#PWR%03d" % self.pwr, net, r2(x), r2(y), rot, tag="pwr%d" % self.pwr)

    def flag(self, net, x, y):
        self.flg += 1
        self.place("power:PWR_FLAG", "#FLG%02d" % self.flg, "PWR_FLAG", x, y, 0, tag="flg%d" % self.flg)
        self.wire(x, y, x, y + 2.54)
        if net in D.POWER_SYMBOLS:
            self.power(net, x, y + 2.54, 0, 1 if net == D.G else -1) if net == D.G else self.label(net, x, y + 2.54, 0, 1)
        else:
            self.label(net, x, y + 2.54, 0, 1)

    def add_part(self, p):
        x, y, rot = p["sch"]
        x, y = snap(x), snap(y)
        props = {"Footprint": p["fp"]}
        if p["lcsc"].startswith("C") and p["lcsc"][1:].isdigit():
            props["LCSC"] = p["lcsc"]
        elif p["lcsc"]:
            props["MPN"] = p["lcsc"]
        self.place(p["sym"], p["ref"], p["value"], x, y, rot, props)
        for num, px, py, ang, ptype in self.pins(p["sym"]):
            dx, dy = xf(rot, px, py)
            ex, ey = r2(x + dx), r2(y + dy)
            if (p["ref"], ex, ey) in self.seen:
                continue
            self.seen.add((p["ref"], ex, ey))
            if num not in p["pins"]:
                raise SystemExit("%s: pin %s has no net assignment" % (p["ref"], num))
            net = p["pins"][num]
            if net is None:
                if ptype != "no_connect":
                    self.items.append(["no_connect", ["at", ex, ey], ["uuid", uid()]])
                continue
            import math
            lx, ly = -math.cos(math.radians(ang)), -math.sin(math.radians(ang))
            ox, oy = xf(rot, lx, ly)
            ox, oy = int(round(ox)), int(round(oy))
            sx, sy = ex + 2.54 * ox, ey + 2.54 * oy
            self.wire(ex, ey, sx, sy)
            if net in D.POWER_SYMBOLS:
                self.power(net, sx, sy, ox, oy)
            else:
                self.label(net, sx, sy, ox, oy)

    def text(self, x, y, s, size=1.27, bold=False):
        self.items.append(["text", Q(s), ["exclude_from_sim", "no"], ["at", x, y, 0],
                           font(size, justify=["left", "bottom"], bold=bold), ["uuid", uid()]])


def check_pins(sheet):
    for p in D.PARTS:
        have = {x[0] for x in sheet.pins(p["sym"])}
        extra = set(p["pins"]) - have
        if extra:
            raise SystemExit("%s: pins %s not in symbol %s" % (p["ref"], sorted(extra), p["sym"]))


PROJECT_SYMS = {}


def main():
    syms = project_symbols()
    write_symbol_lib(syms)
    for s in syms:
        PROJECT_SYMS[s[1]] = s
    sh = Sheet()
    check_pins(sh)
    for p in D.PARTS:
        sh.add_part(p)
    for i, net in enumerate(D.PWR_FLAG_NETS):
        sh.flag(net, snap(30 + 14 * i), snap(268))
    sh.text(20, 262, "Power flags (ERC)", 1.8, True)
    for x, y, s in D.BLOCK_TITLES:
        sh.text(x, y, s, 2.2, True)
    for x, y, s in D.NOTES:
        sh.text(x, y, s, 1.27)
    doc = ["kicad_sch", ["version", 20231120], ["generator", Q("eeschema")], ["generator_version", Q("8.0")],
           ["uuid", Q(ROOT_UUID)], ["paper", Q("A3")],
           ["title_block", ["title", Q("Pseudo Vinyl MP3 Player - Main Board")], ["date", Q("2026-11-16")],
            ["rev", Q("v3")], ["company", Q("Matthew Lin")],
            ["comment", 1, Q("ESP32-WROVER-E-N4R8, USB-C charging + CH340C UART, microSD (SPI), GC9A01 display")]],
           ["lib_symbols"] + list(sh.libsyms.values())] + sh.items + [
        ["sheet_instances", ["path", Q("/"), ["page", Q("1")]]]]
    with open(os.path.join(OUT, D.PROJECT + ".kicad_sch"), "w", encoding="utf8", newline="\n") as f:
        f.write(dump(doc) + "\n")
    print("wrote schematic: %d parts" % len(D.PARTS))


if __name__ == "__main__":
    main()
