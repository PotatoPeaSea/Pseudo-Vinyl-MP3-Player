"""Write JLCPCB fabrication + assembly files into fab/ and the simple module 3D model.

Run with any Python 3 after the board is final:  python scripts/gen_fab.py
"""
import csv
import math
import os
import shutil
import subprocess

import design as D

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.dirname(HERE)
CLI = r"C:\Program Files\KiCad\10.0\bin\kicad-cli.exe"
PCB = os.path.join(OUT, D.PROJECT + ".kicad_pcb")
FAB = os.path.join(OUT, "fab")


def module_model():
    """Blocky VRML stand-in for the ESP32-WROVER-E (KiCad VRML units are 0.1 inch)."""
    u = 2.54

    def box(cx, cy, cz, sx, sy, sz, rgb):
        return ("Transform { translation %.4f %.4f %.4f children [ Shape { appearance Appearance { material "
                "Material { diffuseColor %s specularColor 0.3 0.3 0.3 shininess 0.4 } } geometry Box { size "
                "%.4f %.4f %.4f } } ] }\n") % (cx / u, -cy / u, cz / u, rgb, sx / u, sy / u, sz / u)

    w = "#VRML V2.0 utf8\n"
    w += box(0, 0.005, 0.4, 18.0, 31.4, 0.8, "0.08 0.08 0.10")          # module PCB
    w += box(0, 3.4, 1.95, 15.8, 23.0, 2.3, "0.55 0.56 0.58")            # shield can
    w += box(0, -12.5, 0.82, 16.0, 5.0, 0.04, "0.80 0.62 0.20")          # antenna trace area
    os.makedirs(os.path.join(OUT, "3d"), exist_ok=True)
    open(os.path.join(OUT, "3d", "ESP32-WROVER-E.wrl"), "w").write(w)


def bom():
    """bom_jlcpcb.csv: only the parts JLCPCB places (matches cpl_jlcpcb.csv).
    bom_hand_solder.csv: everything marked hand=True, for buying and fitting yourself."""
    groups = {True: {}, False: {}}
    for p in D.PARTS:
        if p["ref"].startswith("H"):
            continue
        lcsc = p["lcsc"] if p["lcsc"].startswith("C") and p["lcsc"][1:].isdigit() else ""
        key = (p["value"], p["fp"].split(":")[1], lcsc, "" if lcsc else p["lcsc"])
        groups[p["hand"]].setdefault(key, []).append(p["ref"])
    for hand, name in ((False, "bom_jlcpcb.csv"), (True, "bom_hand_solder.csv")):
        with open(os.path.join(FAB, name), "w", newline="", encoding="utf8") as f:
            w = csv.writer(f)
            w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #", "Note"])
            for (value, fp, lcsc, mpn), refs in sorted(groups[hand].items(), key=lambda kv: kv[1][0]):
                note = "" if lcsc else ("hand-solder: " + mpn if mpn else "hand-solder")
                w.writerow([value, ",".join(refs), fp, lcsc, note])


# JLCPCB's zero-rotation differs from KiCad's for these footprint families (same table KiBot ships:
# https://kibot.readthedocs.io/en/latest/notes_position.html). Degrees added to the KiCad angle for top-side parts.
# Still confirm every polarised part in JLCPCB's placement preview before paying.
# First matching prefix wins. SOT-23-5/-6 and TSSOP-8 corrected against JLCPCB's viewer on 2026-12-03 (KiBot's
# values left U3/U4/U6 (C351410, C51118, C7519) and Q2 (C7419210) turned 90 degrees clockwise); SOT-23, SOIC and the
# USB-C entries looked right there. The correction depends on JLCPCB's model for the exact part number.
JLC_ROTATION = [("SOT-23-5", 270), ("SOT-23-6", 270), ("SOT-23", 180), ("SOIC-", 270), ("TSSOP-", 0),
                ("USB_C_Receptacle_HRO_TYPE-C-31-M-12", 180)]


# JLCPCB's part model origin differs from the KiCad footprint origin for these footprints: (dx, dy) in mm in the
# footprint's own frame (KiCad, y down), added before rotation. ESP32-WROVER-E: our origin is the module body centre,
# JLCPCB's model (C967023) is centred on the pads, which sit 3.18 mm away from the antenna end. Checked in
# JLCPCB's placement viewer: without this the module lands 2.5 pad pitches towards the antenna.
JLC_OFFSET = {"ESP32-WROVER-E": (0.0, 3.18)}


def jlc_offset(fp_name, rot):
    """Board-frame (dx, dy) to add to a part's position, y down."""
    dx, dy = JLC_OFFSET.get(fp_name, (0.0, 0.0))
    a = math.radians(rot)
    return dx * math.cos(a) + dy * math.sin(a), -dx * math.sin(a) + dy * math.cos(a)


def jlc_rotation(fp_name, rot):
    for prefix, add in JLC_ROTATION:
        if fp_name.startswith(prefix):
            return (rot + add) % 360
    return rot


def positions():
    tmp = os.path.join(FAB, "pos_raw.csv")
    subprocess.run([CLI, "pcb", "export", "pos", "--format", "csv", "--units", "mm", "--side", "front",
                    "--exclude-dnp", "-o", tmp, PCB], check=True, capture_output=True)
    hand = {p["ref"] for p in D.PARTS if p["hand"]}
    fpname = {p["ref"]: p["fp"].split(":")[1] for p in D.PARTS}
    rows = list(csv.DictReader(open(tmp, encoding="utf8")))
    os.remove(tmp)
    with open(os.path.join(FAB, "cpl_jlcpcb.csv"), "w", newline="", encoding="utf8") as f:
        w = csv.writer(f)
        w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        for r in rows:
            if r["Ref"] in hand:
                continue
            fpn = fpname.get(r["Ref"], "")
            rot = jlc_rotation(fpn, float(r["Rot"]))
            dx, dy = jlc_offset(fpn, float(r["Rot"]))
            x, y = float(r["PosX"]) + dx, float(r["PosY"]) - dy    # the pos file's Y axis points up
            w.writerow([r["Ref"], "%.6fmm" % x, "%.6fmm" % y, "Top", "%.6f" % rot])


def gerbers():
    g = os.path.join(FAB, "gerbers")
    shutil.rmtree(g, ignore_errors=True)
    os.makedirs(g)
    subprocess.run([CLI, "pcb", "export", "gerbers", "-o", g + os.sep, "--layers",
                    "F.Cu,B.Cu,F.Paste,B.Paste,F.SilkS,B.SilkS,F.Mask,B.Mask,Edge.Cuts",
                    "--subtract-soldermask", "--no-protel-ext", PCB], check=True, capture_output=True)
    subprocess.run([CLI, "pcb", "export", "drill", "-o", g + os.sep, "--format", "excellon",
                    "--excellon-units", "mm", "--excellon-separate-th", "--generate-map", "--map-format", "gerberx2",
                    PCB], check=True, capture_output=True)
    shutil.make_archive(os.path.join(FAB, D.PROJECT + "_gerbers"), "zip", g)


if __name__ == "__main__":
    import sys
    module_model()
    if "--model-only" not in sys.argv:
        os.makedirs(FAB, exist_ok=True)
        gerbers()
        bom()
        positions()
        print("wrote", FAB)
