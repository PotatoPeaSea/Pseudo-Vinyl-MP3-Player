"""Build MP3PlayerPCB_v3.kicad_pcb from design.py.

Run with KiCad's Python:
    "C:\\Program Files\\KiCad\\10.0\\bin\\python.exe" scripts/gen_pcb.py            # place + export route_in.json
    "C:\\Program Files\\KiCad\\10.0\\bin\\python.exe" scripts/gen_pcb.py --routes   # also add route_out.json + pours
"""
import json
import math
import os
import subprocess
import sys
import uuid

import pcbnew

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import design as D  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.dirname(HERE)
KICAD_FP = r"C:\Program Files\KiCad\10.0\share\kicad\footprints"
NS = uuid.UUID("6f1d3c52-3b0a-4f6e-9d57-0d4f6a1c7e33")
OX, OY = D.ORIGIN
MM = pcbnew.FromMM

# Module geometry on the board (U1 is rotated so the antenna points at the right edge)
U1 = next(p for p in D.PARTS if p["ref"] == "U1")
U1X, U1Y = U1["pcb"][0], U1["pcb"][1]
ANT_X0 = U1X + 9.385          # antenna area starts here and runs to the board edge
MOD_X0, MOD_X1 = U1X - 15.705, U1X + 9.385
MOD_Y0, MOD_Y1 = U1Y - 9.0, U1Y + 9.0


KICAD_CLI = os.path.join(os.path.dirname(os.path.dirname(KICAD_FP.rstrip(chr(92)))), '..', 'bin', 'kicad-cli.exe')


def read_netlist():
    """Export the schematic netlist so pad nets and fields match the schematic exactly."""
    from sexpr import find, findall, parse
    out = os.path.join(HERE, "netlist.tmp")
    subprocess.run([KICAD_CLI, "sch", "export", "netlist", "--format", "kicadsexpr", "-o", out,
                    os.path.join(OUT, D.PROJECT + ".kicad_sch")], check=True, capture_output=True)
    tree = parse(open(out, encoding="utf8").read())
    os.remove(out)
    pinnet, fields = {}, {}
    for n in findall(find(tree, "nets"), "net"):
        name = find(n, "name")[1]
        for node in findall(n, "node"):
            pinnet[(find(node, "ref")[1], find(node, "pin")[1])] = name
    for c in findall(find(tree, "components"), "comp"):
        f = {}
        for key, label in (("datasheet", "Datasheet"), ("description", "Description")):
            v = find(c, key)
            if v is not None and len(v) > 1 and v[1] not in ("", "~"):
                f[label] = v[1]
        fields[find(c, "ref")[1]] = f
    return pinnet, fields


def P(x, y):
    return pcbnew.VECTOR2I(MM(OX + x), MM(OY + y))


def write_project():
    path = os.path.join(OUT, D.PROJECT + ".kicad_pro")
    j = json.load(open(path))
    j["meta"]["filename"] = D.PROJECT + ".kicad_pro"
    base = dict(j["net_settings"]["classes"][0])
    base.pop("priority", None)
    default = dict(base, name="Default", clearance=0.15, track_width=0.2, via_diameter=0.6, via_drill=0.3)
    power = dict(base, name="Power", clearance=0.15, track_width=0.3, via_diameter=0.6, via_drill=0.3, priority=1)
    j["net_settings"]["classes"] = [default, power]
    j["net_settings"]["netclass_patterns"] = [{"netclass": "Power", "pattern": n} for n in D.POWER_NETS]
    r = j["board"]["design_settings"]["rules"]
    r.update(min_clearance=0.15, min_track_width=0.2, min_via_diameter=0.6, min_through_hole_diameter=0.3,
             min_copper_edge_clearance=0.3, min_hole_clearance=0.2, min_hole_to_hole=0.25,
             min_via_annular_width=0.13)
    sev = j["board"]["design_settings"].setdefault("rule_severities", {})
    # dense hand-solder footprints: reference text unavoidably sits near pads
    sev.update(silk_overlap="ignore", silk_over_copper="ignore", silk_edge_clearance="ignore")
    j["board"]["design_settings"]["defaults"]["zones"] = dict(
        j["board"]["design_settings"]["defaults"].get("zones", {}), min_clearance=0.25)
    json.dump(j, open(path, "w"), indent=2)


def load_fp(fpid):
    lib, name = fpid.split(":")
    libdir = os.path.join(OUT, lib + ".pretty") if lib == "MP3Player_v3" else os.path.join(KICAD_FP, lib + ".pretty")
    fp = pcbnew.FootprintLoad(libdir, name)
    if fp is None:
        raise SystemExit("footprint not found: " + fpid)
    fp.SetFPID(pcbnew.LIB_ID(lib, name))
    return fp


def text(board, s, x, y, size=0.8, layer=pcbnew.F_SilkS, rot=0, justify=None):
    t = pcbnew.PCB_TEXT(board)
    t.SetText(s)
    t.SetLayer(layer)
    t.SetTextSize(pcbnew.VECTOR2I(MM(size), MM(size)))
    t.SetTextThickness(MM(max(0.1, size * 0.15)))
    t.SetPosition(P(x, y))
    if rot:
        t.SetTextAngleDegrees(rot)
    if justify == "left":
        t.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_LEFT)
    elif justify == "right":
        t.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_RIGHT)
    if layer in (pcbnew.B_SilkS, pcbnew.B_Fab):
        t.SetMirrored(True)
    board.Add(t)


def edge(board):
    W, H, r = D.BOARD_W, D.BOARD_H, D.CORNER_R

    def line(a, b):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(P(*a)); s.SetEnd(P(*b)); s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(MM(0.1))
        board.Add(s)

    def arc(cx, cy, a0):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_ARC)
        pts = [(cx + r * math.cos(math.radians(a)), cy + r * math.sin(math.radians(a))) for a in (a0, a0 + 45, a0 + 90)]
        s.SetArcGeometry(P(*pts[0]), P(*pts[1]), P(*pts[2]))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(MM(0.1))
        board.Add(s)

    line((r, 0), (W - r, 0)); line((W, r), (W, H - r)); line((W - r, H), (r, H)); line((0, H - r), (0, r))
    arc(r, r, 180); arc(W - r, r, 270); arc(W - r, H - r, 0); arc(r, H - r, 90)


def zone(board, net, layer, pts, name=""):
    z = pcbnew.ZONE(board)
    z.SetLayer(layer)
    z.SetNet(net)
    o = z.Outline()
    o.NewOutline()
    for x, y in pts:
        o.Append(MM(OX + x), MM(OY + y))
    z.SetMinThickness(MM(0.25))
    z.SetLocalClearance(MM(0.25))
    z.SetPadConnection(pcbnew.ZONE_CONNECTION_THT_THERMAL)
    z.SetThermalReliefGap(MM(0.25))
    z.SetThermalReliefSpokeWidth(MM(0.4))
    z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
    z.SetZoneName(name)
    board.Add(z)
    return z


def build():
    write_project()
    path = os.path.join(OUT, D.PROJECT + ".kicad_pcb")
    if os.path.exists(path):
        os.remove(path)
    board = pcbnew.NewBoard(path)
    board.SetCopperLayerCount(2)
    nets = {}
    pinnet, fields = read_netlist()

    def net(name):
        if name not in nets:
            ni = pcbnew.NETINFO_ITEM(board, name)
            board.Add(ni)
            nets[name] = ni
        return nets[name]

    for p in D.PARTS:
        fp = load_fp(p["fp"])
        fp.SetReference(p["ref"])
        fp.SetValue(p["value"])
        x, y, rot = p["pcb"]
        fp.SetPosition(P(x, y))
        fp.SetOrientationDegrees(rot)
        fp.SetPath(pcbnew.KIID_PATH("/" + str(uuid.uuid5(NS, p["ref"]))))
        fp.SetSheetname("/")
        fp.SetSheetfile(D.PROJECT + ".kicad_sch")
        if p["lcsc"].startswith("C") and p["lcsc"][1:].isdigit():
            fp.SetField("LCSC", p["lcsc"])
            fp.GetField("LCSC").SetVisible(False)
        elif p["lcsc"]:
            fp.SetField("MPN", p["lcsc"])
            fp.GetField("MPN").SetVisible(False)
        for k, v in fields.get(p["ref"], {}).items():
            fp.SetField(k, v)
            fp.GetField(k).SetVisible(False)
        for pad in fp.Pads():
            n = pinnet.get((p["ref"], pad.GetNumber()))
            want = p["pins"].get(pad.GetNumber())
            if n:
                if want and n.lstrip("/") != want:
                    raise SystemExit("net mismatch %s.%s: %s vs %s" % (p["ref"], pad.GetNumber(), n, want))
                pad.SetNet(net(n))
        # keep reference text small and out of the way
        fp.Reference().SetTextSize(pcbnew.VECTOR2I(MM(0.7), MM(0.7)))
        fp.Reference().SetTextThickness(MM(0.1))
        board.Add(fp)

    edge(board)
    W, H = D.BOARD_W, D.BOARD_H
    outline = [(0, 0), (W, 0), (W, H), (0, H)]
    for x, y in D.GND_VIAS:
        via = pcbnew.PCB_VIA(board)
        via.SetPosition(P(x, y)); via.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
        via.SetDrill(MM(0.3)); via.SetWidth(pcbnew.F_Cu, MM(0.6)); via.SetNet(net(D.G))
        board.Add(via)
    zone(board, net(D.G), pcbnew.F_Cu, outline, "GND_F")
    zone(board, net(D.G), pcbnew.B_Cu, outline, "GND_B")
    return board, nets, path


def export_router_input(board):
    pads = []
    for fp in board.GetFootprints():
        for pad in fp.Pads():
            bb = pad.GetBoundingBox()
            pos = pad.GetPosition()
            attr = pad.GetAttribute()
            size = pad.GetSize(pcbnew.F_Cu) if pad.IsOnLayer(pcbnew.F_Cu) else pad.GetSize(pcbnew.B_Cu)
            lay = pcbnew.F_Cu if pad.IsOnLayer(pcbnew.F_Cu) else pcbnew.B_Cu
            circle = pad.GetShape(lay) == pcbnew.PAD_SHAPE_CIRCLE
            pads.append(dict(
                ref=fp.GetReference(), num=pad.GetNumber(), net=pad.GetNetname(),
                x=pcbnew.ToMM(pos.x) - OX, y=pcbnew.ToMM(pos.y) - OY,
                x0=pcbnew.ToMM(bb.GetLeft()) - OX, x1=pcbnew.ToMM(bb.GetRight()) - OX,
                y0=pcbnew.ToMM(bb.GetTop()) - OY, y1=pcbnew.ToMM(bb.GetBottom()) - OY,
                circle=bool(circle), r=pcbnew.ToMM(size.x) / 2,
                top=bool(pad.IsOnLayer(pcbnew.F_Cu)), bot=bool(pad.IsOnLayer(pcbnew.B_Cu)),
                drill=pcbnew.ToMM(pad.GetDrillSize().x),
                npth=attr == pcbnew.PAD_ATTRIB_NPTH, smd=attr == pcbnew.PAD_ATTRIB_SMD))
    for x, y in D.GND_VIAS:
        pads.append(dict(ref="VIA", num="", net=D.G, x=x, y=y, x0=x - 0.3, x1=x + 0.3, y0=y - 0.3, y1=y + 0.3,
                         circle=True, r=0.3, top=True, bot=True, drill=0.3, npth=False, smd=False))
    crt = []
    for fp in board.GetFootprints():
        lay = pcbnew.B_CrtYd if fp.IsFlipped() else pcbnew.F_CrtYd
        b = fp.GetCourtyard(lay).BBox()
        crt.append([fp.GetReference(), pcbnew.ToMM(b.GetLeft()) - OX, pcbnew.ToMM(b.GetTop()) - OY,
                    pcbnew.ToMM(b.GetRight()) - OX, pcbnew.ToMM(b.GetBottom()) - OY])
    keep = []
    for fp in board.GetFootprints():
        if fp.GetReference() == "U1":
            continue
        for z in fp.Zones():
            if z.GetIsRuleArea() and z.GetDoNotAllowTracks():
                b = z.GetBoundingBox()
                keep.append(dict(x0=pcbnew.ToMM(b.GetLeft()) - OX, y0=pcbnew.ToMM(b.GetTop()) - OY,
                                 x1=pcbnew.ToMM(b.GetRight()) - OX, y1=pcbnew.ToMM(b.GetBottom()) - OY,
                                 top=bool(z.IsOnLayer(pcbnew.F_Cu)), bot=bool(z.IsOnLayer(pcbnew.B_Cu))))
    data = dict(W=D.BOARD_W, H=D.BOARD_H, pads=pads, keepouts=keep, power=["/" + n if n not in (D.G, D.V3) else n for n in D.POWER_NETS], courtyards=crt,
                antenna=[ANT_X0 - 0.3, MOD_Y0 - 0.3, D.BOARD_W, MOD_Y1 + 0.3],
                module=[MOD_X0 + 0.2, MOD_Y0 + 1.5, MOD_X1 - 0.2, MOD_Y1 - 1.5])
    json.dump(data, open(os.path.join(HERE, "route_in.json"), "w"))


def add_routes(board, nets):
    data = json.load(open(os.path.join(HERE, "route_out.json")))
    layer = {0: pcbnew.F_Cu, 1: pcbnew.B_Cu}
    for s in data["segments"]:
        t = pcbnew.PCB_TRACK(board)
        t.SetStart(P(s["x1"], s["y1"])); t.SetEnd(P(s["x2"], s["y2"]))
        t.SetWidth(MM(s["w"])); t.SetLayer(layer[s["layer"]]); t.SetNet(nets[s["net"]])
        board.Add(t)
    for v in data["vias"]:
        via = pcbnew.PCB_VIA(board)
        via.SetPosition(P(v["x"], v["y"]))
        via.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
        via.SetDrill(MM(0.3))
        via.SetWidth(pcbnew.F_Cu, MM(0.6))
        via.SetNet(nets[v["net"]])
        board.Add(via)
    return data


def silk(board):
    text(board, "Pseudo Vinyl MP3 Player", 46.5, 21.0, 1.0, pcbnew.B_SilkS)
    text(board, "Main board v3 - ESP32-WROVER-E", 46.5, 23.0, 0.8, pcbnew.B_SilkS)
    j5 = next(p for p in D.PARTS if p["ref"] == "J5")
    x0, y0 = j5["pcb"][0], j5["pcb"][1]
    top = ["GND", "RX", "IO0", "TCK", "TDI"]      # even pins (upper row)
    bot = ["3V3", "TX", "EN", "TMS", "TDO"]       # odd pins (lower row)
    for i in range(5):
        text(board, top[i], x0 + 2.54 * i, y0 - 2.54 - 1.25, 0.55, pcbnew.B_SilkS)
        text(board, bot[i], x0 + 2.54 * i, y0 + 1.25, 0.55, pcbnew.B_SilkS)
    text(board, "DEBUG", x0 + 5.08, y0 + 2.2, 0.7, pcbnew.F_SilkS)
    j2 = next(p for p in D.PARTS if p["ref"] == "J2")
    text(board, "+", j2["pcb"][0] - 1.0, j2["pcb"][1] - 5.6, 1.0)
    text(board, "-", j2["pcb"][0] + 1.0, j2["pcb"][1] - 5.6, 1.0)
    text(board, "NEXT", 7.15, 10.6, 0.7)
    text(board, "PREV", 7.15, 29.6, 0.7)
    text(board, "ON >", 30.0, 5.6, 0.7)   # slider towards pin 1 (VSYS) = on


def main():
    board, nets, path = build()
    silk(board)
    export_router_input(board)
    if "--routes" in sys.argv:
        data = add_routes(board, nets)
        print("added %d segments, %d vias" % (len(data["segments"]), len(data["vias"])))
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    pcbnew.SaveBoard(path, board)
    print("saved", path)


if __name__ == "__main__":
    main()
