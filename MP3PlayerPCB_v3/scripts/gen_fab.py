"""Write JLCPCB fabrication + assembly files into fab/ and the simple module 3D model.

Run with any Python 3 after the board is final:  python scripts/gen_fab.py
"""
import csv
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
    groups = {}
    for p in D.PARTS:
        if p["ref"].startswith("H"):
            continue
        lcsc = p["lcsc"] if p["lcsc"].startswith("C") and p["lcsc"][1:].isdigit() else ""
        key = (p["value"], p["fp"].split(":")[1], lcsc, "" if lcsc else p["lcsc"])
        groups.setdefault(key, []).append(p["ref"])
    with open(os.path.join(FAB, "bom_jlcpcb.csv"), "w", newline="", encoding="utf8") as f:
        w = csv.writer(f)
        w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #", "Note"])
        for (value, fp, lcsc, mpn), refs in sorted(groups.items(), key=lambda kv: kv[1][0]):
            note = "" if lcsc else ("hand-solder: " + mpn if mpn else "hand-solder")
            w.writerow([value, ",".join(refs), fp, lcsc, note])


def positions():
    tmp = os.path.join(FAB, "pos_raw.csv")
    subprocess.run([CLI, "pcb", "export", "pos", "--format", "csv", "--units", "mm", "--side", "front",
                    "--exclude-dnp", "-o", tmp, PCB], check=True, capture_output=True)
    hand = {p["ref"] for p in D.PARTS if p["hand"]}
    rows = list(csv.DictReader(open(tmp, encoding="utf8")))
    os.remove(tmp)
    with open(os.path.join(FAB, "cpl_jlcpcb.csv"), "w", newline="", encoding="utf8") as f:
        w = csv.writer(f)
        w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        for r in rows:
            if r["Ref"] in hand:
                continue
            w.writerow([r["Ref"], r["PosX"] + "mm", r["PosY"] + "mm", "Top", r["Rot"]])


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
