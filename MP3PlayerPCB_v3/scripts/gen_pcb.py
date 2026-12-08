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
ANT_X0 = D.ANT_X0            # antenna area starts here and runs to the board edge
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
        j["board"]["design_settings"]["defaults"].get("zones", {}), min_clearance=0.2)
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
    z.SetMinThickness(MM(0.2))
    z.SetLocalClearance(MM(0.2))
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
    ALL_GND_VIAS[:] = list(D.GND_VIAS) + fanout_vias(board, D.GND_FANOUT)
    for x, y in ALL_GND_VIAS:
        via = pcbnew.PCB_VIA(board)
        via.SetPosition(P(x, y)); via.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
        via.SetDrill(MM(0.3)); via.SetWidth(pcbnew.F_Cu, MM(0.6)); via.SetNet(net(D.G))
        board.Add(via)
    zone(board, net(D.G), pcbnew.F_Cu, outline, "GND_F")
    zone(board, net(D.G), pcbnew.B_Cu, outline, "GND_B")
    antenna_keepout(board)
    return board, nets, path


ALL_GND_VIAS = []


def fanout_vias(board, which):
    """A GND via beside each listed SMD GND pad ("REF.PAD"), 0.1 mm off the pad edge so the pour always
    joins pad and via (no track fits between them). Used for the pads whose ground the routing tends to
    cut off; doing it for every GND pad crowds the router."""
    toMM = pcbnew.ToMM
    holes = [p["pcb"][:2] for p in D.PARTS if p["ref"].startswith("H")]
    allpads = []
    for fp in board.GetFootprints():
        for pd in fp.Pads():
            bb = pd.GetBoundingBox()
            allpads.append((fp, pd, toMM(bb.GetLeft()) - OX, toMM(bb.GetTop()) - OY,
                            toMM(bb.GetRight()) - OX, toMM(bb.GetBottom()) - OY))
    vias = list(D.GND_VIAS)
    out = []

    def bdist(x, y, x0, y0, x1, y1):
        return math.hypot(max(x0 - x, 0, x - x1), max(y0 - y, 0, y - y1))

    def ok(x, y, own):
        if x < 0.9 or y < 0.9 or x > D.BOARD_W - 0.9 or y > D.BOARD_H - 0.9 or x > ANT_X0 - 0.7:
            return False
        if any(math.hypot(x - hx, y - hy) < 3.2 for hx, hy in holes):
            return False
        for fp, pd, x0, y0, x1, y1 in allpads:
            if pd is own:
                continue
            gap = 0.05 if pd.GetNetname() == D.G else 0.35
            if bdist(x, y, x0, y0, x1, y1) < 0.3 + gap:
                return False
        for fp in board.GetFootprints():
            for z in fp.Zones():
                if z.GetIsRuleArea() and z.GetDoNotAllowVias():
                    bb = z.GetBoundingBox()
                    if (toMM(bb.GetLeft()) - OX - 0.3 <= x <= toMM(bb.GetRight()) - OX + 0.3 and
                            toMM(bb.GetTop()) - OY - 0.3 <= y <= toMM(bb.GetBottom()) - OY + 0.3):
                        return False
        return all(math.hypot(x - vx, y - vy) >= 0.9 for vx, vy in vias)

    for fp, pd, x0, y0, x1, y1 in allpads:
        if "%s.%s" % (fp.GetReference(), pd.GetNumber()) not in which:
            continue
        cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
        fx, fy = toMM(fp.GetPosition().x) - OX, toMM(fp.GetPosition().y) - OY
        d = 0.4                                   # via radius 0.3 + 0.1 gap
        cands = [(cx, y0 - d), (cx, y1 + d), (x0 - d, cy), (x1 + d, cy),
                 (x0, y0 - d), (x1, y0 - d), (x0, y1 + d), (x1, y1 + d),
                 (x0 - d, y0), (x0 - d, y1), (x1 + d, y0), (x1 + d, y1)]
        cands.sort(key=lambda e: -((e[0] - cx) * (cx - fx) + (e[1] - cy) * (cy - fy)))   # outward first
        for x, y in cands:
            x, y = round(x, 3), round(y, 3)
            if ok(x, y, pd):
                vias.append((x, y))
                out.append((x, y))
                break
        else:
            print("WARNING: no fan-out via spot for %s.%s" % (fp.GetReference(), pd.GetNumber()))
    return out


def antenna_keepout(board):
    """Full-height copper-free strip beside the module antenna, on both layers."""
    z = pcbnew.ZONE(board)
    z.SetIsRuleArea(True)
    ls = pcbnew.LSET()
    ls.AddLayer(pcbnew.F_Cu)
    ls.AddLayer(pcbnew.B_Cu)
    z.SetLayerSet(ls)
    z.SetDoNotAllowTracks(True)
    z.SetDoNotAllowVias(True)
    z.SetDoNotAllowZoneFills(True)
    z.SetDoNotAllowPads(False)
    z.SetDoNotAllowFootprints(False)
    z.SetZoneName("ANTENNA_KEEPOUT")
    o = z.Outline()
    o.NewOutline()
    for x, y in ((ANT_X0, -0.5), (D.BOARD_W + 0.5, -0.5), (D.BOARD_W + 0.5, D.BOARD_H + 0.5), (ANT_X0, D.BOARD_H + 0.5)):
        o.Append(MM(OX + x), MM(OY + y))
    board.Add(z)


def usb_jumpers(board):
    """D+ (B6/A6) and D- (A7/B7) alternate on the USB-C footprint, so each pair needs a jumper loop.
    D+ loops just below the pad row, D- just above it (under the connector body). Fixed here so the router
    treats each pair as already connected instead of fighting over the space."""
    j1 = board.FindFootprintByReference("J1")
    pad = {p.GetNumber(): p for p in j1.Pads()}

    def xy(n):
        bb = pad[n].GetBoundingBox()
        return (pcbnew.ToMM(pad[n].GetPosition().x) - OX, pcbnew.ToMM(bb.GetTop()) - OY,
                pcbnew.ToMM(bb.GetBottom()) - OY)
    out = []
    for net, (a, b), below in (("/USB_DP", ("B6", "A6"), True), ("/USB_DM", ("A7", "B7"), False)):
        xa, top, bot = xy(a)
        xb = xy(b)[0]
        ya, yl = (bot - 0.35, bot + 0.48) if below else (top + 0.35, top - 0.47)
        pts = [(xa, ya), (xa, yl), (xb, yl), (xb, ya)]
        segs = [dict(net=pad[a].GetNetname(), layer=0, w=0.2, x1=p[0], y1=p[1], x2=q[0], y2=q[1])
                for p, q in zip(pts[:-1], pts[1:])]
        out.append(dict(net=pad[a].GetNetname(), pads=[["J1", a], ["J1", b]], segs=segs))
    return out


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
    for x, y in ALL_GND_VIAS:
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
                antenna=[ANT_X0 - 0.3, 0, D.BOARD_W, D.BOARD_H],
                trunks={n: [list(a), list(b), w] for n, (a, b, w) in D.TRUNKS.items()},
                fixed=usb_jumpers(board),
                module=[MOD_X0 + 0.2, MOD_Y0 + 1.5, MOD_X1 - 0.2, MOD_Y1 - 1.5])
    json.dump(data, open(os.path.join(HERE, "route_in.json"), "w"))


def add_routes(board, nets):
    data = json.load(open(os.path.join(HERE, "route_out.json")))
    layer = {0: pcbnew.F_Cu, 1: pcbnew.B_Cu}
    fixed = [s for g in usb_jumpers(board) for s in g["segs"]]
    for s in fixed + data["segments"]:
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
    text(board, "+", j2["pcb"][0] + 0.2, j2["pcb"][1] - 1.5, 1.0)   # over pad 1 (VBAT)
    text(board, "-", j2["pcb"][0] + 3.7, j2["pcb"][1] - 1.5, 1.0)   # over pad 2 (BAT_N)
    pos = {p["ref"]: p["pcb"] for p in D.PARTS}
    text(board, "NEXT", pos["SW3"][0] + 3.25, 10.6, 0.7)
    text(board, "PREV", pos["SW4"][0] + 3.25, 29.6, 0.7)
    text(board, "ON >", pos["SW1"][0] - 1.9, 5.6, 0.7)   # slider towards pin 1 (VSYS) = on


def _seg_dist(px, py, ax, ay, bx, by):
    vx, vy = bx - ax, by - ay
    l2 = vx * vx + vy * vy
    t = 0.0 if l2 == 0 else max(0.0, min(1.0, ((px - ax) * vx + (py - ay) * vy) / l2))
    return math.hypot(px - (ax + t * vx), py - (ay + t * vy))


def gnd_islands(board):
    """GND pour islands on both layers and which connected group each belongs to (joined by vias,
    through-hole GND pads and GND tracks)."""
    isl = {}
    for z in board.Zones():
        if z.GetIsRuleArea() or z.GetNetname() != D.G:
            continue
        L = z.GetLayer()
        ps = z.GetFilledPolysList(L)
        for i in range(ps.OutlineCount()):
            sp = pcbnew.SHAPE_POLY_SET()
            sp.AddOutline(ps.Outline(i))
            isl[(L, i)] = sp
    parent = {k: k for k in isl}

    def root(k):
        while parent[k] != k:
            k = parent[k]
        return k

    def hits(layers, pt, r=0):
        return [k for k, sp in isl.items() if k[0] in layers and sp.Collide(pt, r)]
    both = (pcbnew.F_Cu, pcbnew.B_Cu)
    links = []
    for t in board.GetTracks():
        if t.GetNetname() != D.G:
            continue
        if t.GetClass() == "PCB_VIA":
            links.append(hits(both, t.GetPosition()))
        else:
            links.append(hits((t.GetLayer(),), t.GetStart(), t.GetWidth() // 2) +
                         hits((t.GetLayer(),), t.GetEnd(), t.GetWidth() // 2))
    for fp in board.GetFootprints():
        for pd in fp.Pads():
            if pd.GetNetname() == D.G and pd.GetAttribute() == pcbnew.PAD_ATTRIB_PTH:
                links.append(hits(both, pd.GetPosition(), MM(1.3)))
    for ks in links:
        for k in ks[1:]:
            parent[root(k)] = root(ks[0])
    return isl, {k: root(k) for k in isl}


def stitch(board, gnd):
    """Add GND stitching vias wherever they fit after routing, then keep only those that land in the
    GND pour on both layers. Candidates: a 2 mm grid over the board, a denser grid around the regulator,
    the charger and the module's ground pins, and a row along the antenna keep-out edge."""
    toMM = pcbnew.ToMM
    VR, CLR = 0.3, 0.3          # via radius; clearance to other copper (zone clearance is 0.25)
    W, H = D.BOARD_W, D.BOARD_H
    holes = [p["pcb"][:2] for p in D.PARTS if p["ref"].startswith("H")]
    pads, keep = [], []
    for fp in board.GetFootprints():
        for pad in fp.Pads():
            bb = pad.GetBoundingBox()
            pads.append((pad.GetNetname() == D.G, toMM(bb.GetLeft()) - OX, toMM(bb.GetTop()) - OY,
                         toMM(bb.GetRight()) - OX, toMM(bb.GetBottom()) - OY))
        for z in fp.Zones():
            if z.GetIsRuleArea() and z.GetDoNotAllowVias():
                bb = z.GetBoundingBox()
                keep.append((toMM(bb.GetLeft()) - OX, toMM(bb.GetTop()) - OY,
                             toMM(bb.GetRight()) - OX, toMM(bb.GetBottom()) - OY))
    tracks, vias = [], []
    for t in board.GetTracks():
        if t.GetClass() == "PCB_VIA":
            vias.append((toMM(t.GetPosition().x) - OX, toMM(t.GetPosition().y) - OY))
        else:
            tracks.append((t.GetNetname() == D.G, toMM(t.GetWidth()) / 2, toMM(t.GetStart().x) - OX,
                           toMM(t.GetStart().y) - OY, toMM(t.GetEnd().x) - OX, toMM(t.GetEnd().y) - OY))

    def fits(x, y):
        if x < 0.9 or y < 0.9 or x > W - 0.9 or y > H - 0.9 or x > ANT_X0 - 0.7:
            return False
        if any(math.hypot(x - hx, y - hy) < 3.2 for hx, hy in holes):
            return False
        if any(k[0] - VR <= x <= k[2] + VR and k[1] - VR <= y <= k[3] + VR for k in keep):
            return False
        for g, x0, y0, x1, y1 in pads:
            dx, dy = max(x0 - x, 0, x - x1), max(y0 - y, 0, y - y1)
            if math.hypot(dx, dy) < VR + (0.1 if g else CLR):
                return False
        for g, hw, ax, ay, bx, by in tracks:
            if _seg_dist(x, y, ax, ay, bx, by) < VR + hw + (0.05 if g else CLR):
                return False
        return all(math.hypot(x - vx, y - vy) >= 1.0 for vx, vy in vias)

    pos = {p["ref"]: p["pcb"] for p in D.PARTS}
    cands = []
    for ref, r in (("U4", 3.0), ("U2", 4.0)):          # hot parts first
        cx, cy = pos[ref][:2]
        cands += [(cx + i * 0.8, cy + j * 0.8) for i in range(-int(r / 0.8), int(r / 0.8) + 1)
                  for j in range(-int(r / 0.8), int(r / 0.8) + 1)]
    u1 = board.FindFootprintByReference("U1")
    for pad in u1.Pads():                               # module ground pins 1, 15, 38
        if pad.GetNumber() in ("1", "15", "38"):
            px, py = toMM(pad.GetPosition().x) - OX, toMM(pad.GetPosition().y) - OY
            cands += [(px + i * 0.7, py + j * 0.7) for i in range(-3, 4) for j in range(-3, 4)]
    cands += [(ANT_X0 - 0.8, 0.9 + 1.2 * k) for k in range(int((H - 1.8) / 1.2) + 1)]
    cands += [(1.0 + 2.0 * i, 1.0 + 2.0 * j) for i in range(int(W / 2)) for j in range(int(H / 2) + 1)]
    added = []
    for x, y in cands:
        x, y = round(x, 3), round(y, 3)
        if fits(x, y):
            v = pcbnew.PCB_VIA(board)
            v.SetPosition(P(x, y)); v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
            v.SetDrill(MM(0.3)); v.SetWidth(pcbnew.F_Cu, MM(0.6)); v.SetNet(gnd)
            board.Add(v)
            vias.append((x, y))
            added.append(v)
    # keep only vias that the pour reaches on both layers
    filler = pcbnew.ZONE_FILLER(board)
    for _ in range(4):
        filler.Fill(board.Zones())
        fills = [(z.GetLayer(), z.GetFilledPolysList(z.GetLayer())) for z in board.Zones()
                 if not z.GetIsRuleArea() and z.GetNetname() == D.G]
        bad = [v for v in added if not all(poly.Contains(v.GetPosition()) for _, poly in fills)]
        if not bad:
            break
        for v in bad:
            board.Remove(v)
            added.remove(v)
    # repair pass: join any group of GND pour islands that is cut off from the main ground with one more
    # via, placed where the other layer's pour belongs to a different group (inside a GND pad if need be)
    drills = [(toMM(pd.GetPosition().x) - OX, toMM(pd.GetPosition().y) - OY, toMM(pd.GetDrillSize().x) / 2)
              for fp in board.GetFootprints() for pd in fp.Pads() if pd.GetDrillSize().x > 0]

    RCLR = 0.2      # repair vias: 0.2 mm to other copper (design rule 0.15, pour clearance 0.2)

    def fits_in_pad(x, y):
        if any(math.hypot(x - hx, y - hy) < hr + 0.15 + 0.3 for hx, hy, hr in drills):
            return False
        for g, x0, y0, x1, y1 in pads:
            if not g and math.hypot(max(x0 - x, 0, x - x1), max(y0 - y, 0, y - y1)) < VR + RCLR:
                return False
        for g, hw, ax, ay, bx, by in tracks:
            if not g and _seg_dist(x, y, ax, ay, bx, by) < VR + hw + RCLR:
                return False
        if x < 0.9 or y < 0.9 or x > W - 0.9 or y > H - 0.9 or x > ANT_X0 - 0.7:
            return False
        if any(math.hypot(x - hx, y - hy) < 3.2 for hx, hy in holes):
            return False
        return all(math.hypot(x - vx, y - vy) >= 0.8 for vx, vy in vias)

    fixed = 0
    for _ in range(10):
        isl, comp = gnd_islands(board)
        sizes = {}
        for k, c in comp.items():
            sizes[c] = sizes.get(c, 0) + abs(isl[k].Area())
        main = max(sizes, key=sizes.get)
        lost = [k for k in isl if comp[k] != main]
        if not lost:
            break
        spot = None
        for L, i in lost:
            sp = isl[(L, i)]
            OL = pcbnew.B_Cu if L == pcbnew.F_Cu else pcbnew.F_Cu
            others = [(k, isl[k]) for k in isl if k[0] == OL and comp[k] != comp[(L, i)]]
            bb = sp.BBox()
            x0, y0 = toMM(bb.GetLeft()) - OX, toMM(bb.GetTop()) - OY
            x1, y1 = toMM(bb.GetRight()) - OX, toMM(bb.GetBottom()) - OY
            for k in range(int((y1 - y0) / 0.1) + 1):
                for j in range(int((x1 - x0) / 0.1) + 1):
                    x, y = round(x0 + j * 0.1, 3), round(y0 + k * 0.1, 3)
                    c = P(x, y)
                    if sp.Contains(c) and any(o.Contains(c) for _, o in others) and fits_in_pad(x, y):
                        spot = (x, y)
                        break
                if spot:
                    break
            if spot:
                break
        if not spot:
            print("WARNING: could not join GND islands at", [(board.GetLayerName(k[0]), k[1]) for k in lost])
            break
        v = pcbnew.PCB_VIA(board)
        v.SetPosition(P(*spot)); v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
        v.SetDrill(MM(0.3)); v.SetWidth(pcbnew.F_Cu, MM(0.6)); v.SetNet(gnd)
        board.Add(v)
        vias.append(spot)
        fixed += 1
        filler.Fill(board.Zones())
    # and every pour island that still has no via (e.g. one fed only by a through-hole pad's thermal spokes,
    # which DRC reports as a starved thermal) gets one wherever it fits
    isl, comp = gnd_islands(board)
    gvp = [t.GetPosition() for t in board.GetTracks() if t.GetClass() == "PCB_VIA" and t.GetNetname() == D.G]
    for (L, i), sp in isl.items():
        if any(sp.Collide(v) for v in gvp):
            continue
        OL = pcbnew.B_Cu if L == pcbnew.F_Cu else pcbnew.F_Cu
        others = [o for k, o in isl.items() if k[0] == OL]
        bb = sp.BBox()
        x0, y0 = toMM(bb.GetLeft()) - OX, toMM(bb.GetTop()) - OY
        x1, y1 = toMM(bb.GetRight()) - OX, toMM(bb.GetBottom()) - OY
        spot = None
        for k in range(int((y1 - y0) / 0.1) + 1):
            for j in range(int((x1 - x0) / 0.1) + 1):
                x, y = round(x0 + j * 0.1, 3), round(y0 + k * 0.1, 3)
                c = P(x, y)
                if sp.Contains(c) and any(o.Contains(c) for o in others) and fits_in_pad(x, y):
                    spot = (x, y)
                    break
            if spot:
                break
        if spot:
            v = pcbnew.PCB_VIA(board)
            v.SetPosition(P(*spot)); v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
            v.SetDrill(MM(0.3)); v.SetWidth(pcbnew.F_Cu, MM(0.6)); v.SetNet(gnd)
            board.Add(v)
            vias.append(spot)
            gvp.append(v.GetPosition())
            fixed += 1
    filler.Fill(board.Zones())
    print("stitching vias: %d (+%d to join isolated GND islands)" % (len(added), fixed))


def main():
    board, nets, path = build()
    silk(board)
    export_router_input(board)
    if "--routes" in sys.argv:
        data = add_routes(board, nets)
        print("added %d segments, %d vias" % (len(data["segments"]), len(data["vias"])))
        stitch(board, nets[D.G])
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    pcbnew.SaveBoard(path, board)
    print("saved", path)


if __name__ == "__main__":
    main()
