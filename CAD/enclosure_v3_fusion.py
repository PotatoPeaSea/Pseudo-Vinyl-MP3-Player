"""Fusion 360 script: enclosure for MP3PlayerPCB_v3.

Run in a Fusion design that already contains the v3 board imported from a KiCad
STEP export (kicad-cli pcb export step). The STEP keeps KiCad's page coordinates
with Y flipped, so the board sits at x 100..172, y -120.5..-80, bottom face z = 0.
All numbers below are in mm in that frame.

Creates (and replaces on re-run): Case v3, Lid v3, Button Next, Button Prev,
Knob, plus reference bodies for the generic EC11 encoder and the battery.
"""
import adsk.core, adsk.fusion, math

# ---- parameters (mm) -------------------------------------------------------
BATT_L, BATT_W, BATT_T = 60.0, 35.0, 8.5   # LiPo under the board; was 7.0 until 2026-12-19 (battery too tall)
BATT_GAP = 2.5          # board bottom -> battery top, clears THT pin tails (~1.9 mm)
WALL, FLOOR, CLR = 2.0, 2.0, 0.4
BOARD = (100.0, -120.5, 172.0, -80.0)       # x0, y0, x1, y1
BOARD_T = 1.6
LID_Z, LID_T = 12.1, 1.6                    # lid plate bottom (0.25 above display glass), thickness
LIP_H, LIP_T, LIP_CLR = 1.5, 1.2, 0.15
DISP_C, DISP_R, DISP_CHAMF = (141.99, -99.95), 16.5, 0.8   # active area is 32.4 dia
ENC_C, ENC_HOLE_R = (107.3, -100.45), 3.7   # M7 bushing passes through the lid
SW_NEXT, SW_PREV = (110.2, -86.91), (110.2, -113.49)
ACT_TOP = BOARD_T + 12.0                    # 6x6 tact, H12 actuator top (board 3D model shows H13)
HOLES = [(103, -83), (169, -83), (169, -117.5), (103, -117.5)]
# M2x16 screws go in from the bottom: case boss -> board hole (2.2 dia) -> lid standoff
BOSS_R, SCREW_R = 2.9, 1.2                  # case boss, clearance hole
HEAD_R, HEAD_H, HEAD_CONE = 2.1, 2.6, 0.9   # recessed head: straight part, then a 45 degree seat (no supports)
POST_R, PILOT_R, POST_GAP, PILOT_TOP = 2.4, 0.85, 0.1, 10.1   # lid standoff, self-tapping pilot, gap to the board
# USB-C wall (+y): thinner, less clearance, so the receptacle (front 0.47 mm past the board edge)
# ends up as close to the outer face as a drop-in case allows
WALL_USB, CLR_USB = 1.0, 0.2
# tight rounded rectangle around the receptacle shell (8.94 x 3.26); notch open to the top, lid tongue closes it
USB_XC, USB_ZC, USB_W, USB_H, USB_R = 120.6, 3.235, 9.3, 3.6, 0.9
SLIDE_X0, SLIDE_X1, SLIDE_Z0 = 129.25, 136.75, 2.7
# microSD: card entry measured on the DM3AT model at x 124.24..135.87, z ~2.1..3.1; slot starts at the board top
SD_X0, SD_X1, SD_Z0, SD_Z1 = 124.0, 136.1, BOARD_T, 3.45
# finger depression around the slot (capsule cut into the outer face, not through the wall)
SD_DIMPLE_R, SD_DIMPLE_DEPTH, SD_DIMPLE_LEN = 6.0, 1.3, 12.0
LEDS = [(117.2, -111.2), (117.2, -112.9)]   # D2 / D3 charge LEDs
LED_WIN_R, LED_SKIN = 1.0, 0.4               # closed window over both LEDs: pocket from inside, skin left
# generic EC11 (AliExpress "half handle"): body 6.5, M7 bushing 7, D shaft L15 above body, flat 4.5
EC_BODY_H, EC_BUSH_H, EC_SHAFT_L, EC_FLAT = 6.5, 7.0, 15.0, 4.5
BTN_W, BTN_H, BTN_PROUD = 9.0, 8.0, 2.0
# cap socket roof above ACT_TOP: the cap rests this much lower than modelled, so flange-to-lid free play is
# this + 0.05. Was 0.1 (button_*_v3.stl): the lid held the switches pressed. 0.7 = button_*_v3_low.stl, 1.1 = _xlow
BTN_SOCK_GAP = 0.7
KNOB_R, KNOB_GAP = 6.5, 0.8
KNOB_FIT = 0.125    # bore clearance per side on the 6 mm D shaft; 0.1 was slightly too tight (2026-12-19)

NAMES = ['Case v3', 'Lid v3', 'Button Next', 'Button Prev', 'Knob', 'EC11 encoder (ref)', 'Battery (ref)']

# ---- helpers ---------------------------------------------------------------
tbm = adsk.fusion.TemporaryBRepManager.get()
V = lambda v: adsk.core.ValueInput.createByReal(v / 10.0)


def P(x, y, z):
    return adsk.core.Point3D.create(x / 10.0, y / 10.0, z / 10.0)


def box(x0, y0, z0, x1, y1, z1):
    obb = adsk.core.OrientedBoundingBox3D.create(
        P((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2),
        adsk.core.Vector3D.create(1, 0, 0), adsk.core.Vector3D.create(0, 1, 0),
        abs(x1 - x0) / 10, abs(y1 - y0) / 10, abs(z1 - z0) / 10)
    return tbm.createBox(obb)


def cyl(x, y, z0, z1, r, r2=None):
    return tbm.createCylinderOrCone(P(x, y, z0), r / 10, P(x, y, z1), (r if r2 is None else r2) / 10)


def bop(a, b, kind):
    t = {'u': adsk.fusion.BooleanTypes.UnionBooleanType,
         'd': adsk.fusion.BooleanTypes.DifferenceBooleanType,
         'i': adsk.fusion.BooleanTypes.IntersectionBooleanType}[kind]
    assert tbm.booleanOperation(a, b, t), 'boolean failed'
    return a


def rrect(x0, y0, x1, y1, z0, z1, r):
    b = box(x0 + r, y0, z0, x1 - r, y1, z1)
    bop(b, box(x0, y0 + r, z0, x1, y1 - r, z1), 'u')
    for cx, cy in ((x0 + r, y0 + r), (x1 - r, y0 + r), (x1 - r, y1 - r), (x0 + r, y1 - r)):
        bop(b, cyl(cx, cy, z0, z1, r), 'u')
    return b


def new_comp(root, name):
    occ = root.occurrences.addNewComponent(adsk.core.Matrix3D.create())
    occ.component.name = name
    return occ.component


def add_body(comp, tb, name):
    bf = comp.features.baseFeatures.add()
    bf.startEdit()
    comp.bRepBodies.add(tb, bf)
    bf.finishEdit()
    b = bf.bodies.item(bf.bodies.count - 1)
    b.name = name
    return b


def combine(comp, target, tools, op):
    col = adsk.core.ObjectCollection.create()
    for t in tools:
        col.add(t)
    inp = comp.features.combineFeatures.createInput(target, col)
    inp.operation = op
    inp.isKeepToolBodies = False
    return comp.features.combineFeatures.add(inp)


def fillet(comp, edges, r):
    col = adsk.core.ObjectCollection.create()
    for e in edges:
        col.add(e)
    inp = comp.features.filletFeatures.createInput()
    inp.edgeSetInputs.addConstantRadiusEdgeSet(col, adsk.core.ValueInput.createByReal(r / 10), True)
    return comp.features.filletFeatures.add(inp)


def planar_face(body, z, nz):
    best = None
    for f in body.faces:
        g = f.geometry
        if g.surfaceType != adsk.core.SurfaceTypes.PlaneSurfaceType:
            continue
        if abs(g.normal.z) < 0.99 or abs(f.pointOnFace.z - z / 10) > 1e-4:
            continue
        ok, n = f.evaluator.getNormalAtPoint(f.pointOnFace)
        if n.z * nz <= 0:
            continue
        if best is None or f.area > best.area:
            best = f
    assert best, 'face not found at z=%s' % z
    return best


def outer_loop_edges(face):
    for lp in face.loops:
        if lp.isOuter:
            return [e for e in lp.edges]


def vertical_edges(body):
    out = []
    for e in body.edges:
        a, b = e.startVertex.geometry, e.endVertex.geometry
        if abs(a.x - b.x) < 1e-6 and abs(a.y - b.y) < 1e-6 and abs(a.z - b.z) > 1e-6:
            out.append(e)
    return out


def tri(c, up, w=BTN_W, h=BTN_H, off=0.0):
    cx, cy = c
    by, ay = cy - up * h / 3, cy + up * 2 * h / 3
    pts = [(cx - w / 2, by), (cx + w / 2, by), (cx, ay)]
    area = sum(pts[i][0] * pts[(i + 1) % 3][1] - pts[(i + 1) % 3][0] * pts[i][1] for i in range(3))
    if area < 0:
        pts.reverse()
    if off == 0:
        return pts
    lines = []
    for i in range(3):
        (x0, y0), (x1, y1) = pts[i], pts[(i + 1) % 3]
        dx, dy = x1 - x0, y1 - y0
        L = math.hypot(dx, dy)
        nx, ny = dy / L, -dx / L        # outward normal for CCW
        lines.append(((x0 + nx * off, y0 + ny * off), (dx, dy)))
    res = []
    for i in range(3):
        (p, d), (q, e) = lines[i - 1], lines[i]
        den = d[0] * e[1] - d[1] * e[0]
        t = ((q[0] - p[0]) * e[1] - (q[1] - p[1]) * e[0]) / den
        res.append((p[0] + t * d[0], p[1] + t * d[1]))
    return res


def prism(comp, pts, z0, z1, name):
    sk = comp.sketches.add(comp.xYConstructionPlane)
    sk.name = name
    L = sk.sketchCurves.sketchLines
    sp = [adsk.core.Point3D.create(x / 10, y / 10, 0) for x, y in pts]
    for i in range(len(sp)):
        L.addByTwoPoints(sp[i], sp[(i + 1) % len(sp)])
    ext = comp.features.extrudeFeatures
    inp = ext.createInput(sk.profiles.item(0), adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
    inp.startExtent = adsk.fusion.OffsetStartDefinition.create(V(z0))
    inp.setOneSideExtent(adsk.fusion.DistanceExtentDefinition.create(V(z1 - z0)),
                         adsk.fusion.ExtentDirections.PositiveExtentDirection)
    b = ext.add(inp).bodies.item(0)
    b.name = name
    return b


# ---- build -----------------------------------------------------------------
def run(_context: str):
    app = adsk.core.Application.get()
    des = adsk.fusion.Design.cast(app.activeProduct)
    root = des.rootComponent
    for i in range(root.occurrences.count - 1, -1, -1):
        o = root.occurrences.item(i)
        if o.component.name in NAMES:
            o.deleteMe()
    # hide the board's Alps EC11E model: the generic EC11 reference replaces it
    for o in root.allOccurrences:
        if 'EC11E' in o.name:
            o.isLightBulbOn = False

    CUT = adsk.fusion.FeatureOperations.CutFeatureOperation
    JOIN = adsk.fusion.FeatureOperations.JoinFeatureOperation
    cav = (BOARD[0] - CLR, BOARD[1] - CLR, BOARD[2] + CLR, BOARD[3] + CLR_USB)
    out = (cav[0] - WALL, cav[1] - WALL, cav[2] + WALL, cav[3] + WALL_USB)
    r_in, r_out = 1.0 + min(CLR, CLR_USB), 1.0 + CLR + WALL
    z_floor = -(BATT_GAP + BATT_T)
    z_bot = z_floor - FLOOR
    bcx, bcy = (BOARD[0] + BOARD[2]) / 2, (BOARD[1] + BOARD[3]) / 2

    # ---------------- case ----------------
    case = rrect(*out, z_bot, LID_Z, r_out)
    bop(case, rrect(*cav, z_floor, LID_Z + 1, r_in), 'd')
    for hx, hy in HOLES:                                    # bosses with through holes and recessed heads
        bop(case, cyl(hx, hy, z_floor - 0.1, 0.0, BOSS_R), 'u')
        bop(case, cyl(hx, hy, z_bot - 1, 0.1, SCREW_R), 'd')
        bop(case, cyl(hx, hy, z_bot - 1, z_bot + HEAD_H, HEAD_R), 'd')
        bop(case, cyl(hx, hy, z_bot + HEAD_H, z_bot + HEAD_H + HEAD_CONE, HEAD_R, HEAD_R - HEAD_CONE), 'd')
    by0, by1 = bcy - BATT_W / 2, bcy + BATT_W / 2            # battery side ribs, gap for leads
    bop(case, box(112, by1 + 0.3, z_floor - 0.1, 160, by1 + 1.5, z_floor + 1.5), 'u')
    bop(case, box(112, by0 - 1.5, z_floor - 0.1, 135, by0 - 0.3, z_floor + 1.5), 'u')
    bop(case, box(148, by0 - 1.5, z_floor - 0.1, 160, by0 - 0.3, z_floor + 1.5), 'u')
    # USB-C: the receptacle reaches into the wall, so the opening is a notch open to the top
    # (the board drops in), with a rounded bottom; a lid tongue forms the rounded top
    yw0, yw1 = cav[3] - 1.5, out[3] + 1.5
    ux0, ux1 = USB_XC - USB_W / 2, USB_XC + USB_W / 2
    uz0, uz1, r = USB_ZC - USB_H / 2, USB_ZC + USB_H / 2, USB_R

    def usb_stadium(ya, yb):        # rounded rectangle extruded along y
        s = box(ux0 + r, ya, uz0, ux1 - r, yb, uz1)
        bop(s, box(ux0, ya, uz0 + r, ux1, yb, uz1 - r), 'u')
        for sx in (ux0 + r, ux1 - r):
            for sz in (uz0 + r, uz1 - r):
                bop(s, tbm.createCylinderOrCone(P(sx, ya, sz), r / 10, P(sx, yb, sz), r / 10), 'u')
        return s
    bop(case, usb_stadium(yw0, yw1), 'd')
    bop(case, box(USB_XC - USB_W / 2, yw0, USB_ZC, USB_XC + USB_W / 2, yw1, LID_Z + 1), 'd')
    # power slide switch: U-slot open to the top so the board drops in; the lid tongue closes it
    bop(case, box(SLIDE_X0, yw0, SLIDE_Z0, SLIDE_X1, yw1, LID_Z + 1), 'd')
    # microSD: card-sized slot, bottom flush with the board top
    bop(case, box(SD_X0, out[1] - 1, SD_Z0, SD_X1, cav[1] + 1, SD_Z1), 'd')
    sdx, sdz = (SD_X0 + SD_X1) / 2, (SD_Z0 + SD_Z1) / 2
    dy = out[1] - SD_DIMPLE_R + SD_DIMPLE_DEPTH
    xa, xb = sdx - SD_DIMPLE_LEN / 2, sdx + SD_DIMPLE_LEN / 2
    dimple = tbm.createCylinderOrCone(P(xa, dy, sdz), SD_DIMPLE_R / 10, P(xb, dy, sdz), SD_DIMPLE_R / 10)
    for ex_ in (xa, xb):
        bop(dimple, tbm.createSphere(P(ex_, dy, sdz), SD_DIMPLE_R / 10), 'u')
    bop(case, dimple, 'd')
    cc = new_comp(root, 'Case v3')
    cb = add_body(cc, case, 'Case')
    fillet(cc, outer_loop_edges(planar_face(cb, z_bot, -1)), 1.0)

    # ---------------- lid ----------------
    top = LID_Z + LID_T
    lid = rrect(*out, LID_Z, top, r_out)
    lo = (cav[0] + LIP_CLR, cav[1] + LIP_CLR, cav[2] - LIP_CLR, cav[3] - LIP_CLR)
    li = (lo[0] + LIP_T, lo[1] + LIP_T, lo[2] - LIP_T, lo[3] - LIP_T)
    lip = rrect(*lo, LID_Z - LIP_H, LID_Z + 0.01, r_in - LIP_CLR)
    bop(lip, rrect(*li, LID_Z - LIP_H - 1, LID_Z + 1, 0.5), 'd')
    bop(lid, lip, 'u')
    # switch body pokes 0.1 mm past the board edge, so the tongue starts at the wall's inner face
    bop(lid, box(SLIDE_X0 + 0.15, cav[3], SLIDE_Z0 + 3.3, SLIDE_X1 - 0.15, out[3], LID_Z + 0.01), 'u')
    ut = box(USB_XC - USB_W / 2 + 0.15, cav[3], USB_ZC, USB_XC + USB_W / 2 - 0.15, out[3], LID_Z + 0.01)
    bop(ut, usb_stadium(cav[3] - 1, out[3] + 1), 'd')
    bop(lid, ut, 'u')
    bop(lid, cyl(*DISP_C, LID_Z - 0.1, top + 0.1, DISP_R), 'd')
    bop(lid, cyl(*DISP_C, top - DISP_CHAMF, top + 0.01, DISP_R, DISP_R + DISP_CHAMF + 0.01), 'd')
    bop(lid, cyl(*ENC_C, LID_Z - 0.1, top + 0.1, ENC_HOLE_R), 'd')
    (lx, ly0), (_, ly1) = LEDS
    for ly in (ly0, ly1):
        bop(lid, cyl(lx, ly, LID_Z - 0.1, top - LED_SKIN, LED_WIN_R), 'd')
    bop(lid, box(lx - LED_WIN_R, min(ly0, ly1), LID_Z - 0.1, lx + LED_WIN_R, max(ly0, ly1), top - LED_SKIN), 'd')
    for hx, hy in HOLES:                                    # standoffs the screws bite into
        bop(lid, cyl(hx, hy, BOARD_T + POST_GAP, LID_Z + 0.01, POST_R), 'u')
        bop(lid, cyl(hx, hy, BOARD_T, PILOT_TOP, PILOT_R), 'd')
    lc = new_comp(root, 'Lid v3')
    lb = add_body(lc, lid, 'Lid')
    fillet(lc, outer_loop_edges(planar_face(lb, top, 1)), 0.8)
    for c, up, nm in ((SW_NEXT, 1, 'Next'), (SW_PREV, -1, 'Prev')):
        t = prism(lc, tri(c, up, off=0.3), LID_Z, top + 0.1, 'hole ' + nm)
        fillet(lc, vertical_edges(t), 1.3)
        combine(lc, lb, [t], CUT)

    # ---------------- buttons ----------------
    for c, up, nm in ((SW_NEXT, 1, 'Button Next'), (SW_PREV, -1, 'Button Prev')):
        bc = new_comp(root, nm)
        cap = prism(bc, tri(c, up), LID_Z - 0.1, top + BTN_PROUD, nm)
        fillet(bc, vertical_edges(cap), 1.0)
        fillet(bc, outer_loop_edges(planar_face(cap, top + BTN_PROUD, 1)), 0.6)
        fl = cyl(*c, LID_Z - 1.2, LID_Z - 0.05, 4.0)
        bop(fl, cyl(*c, LID_Z - 1.3, ACT_TOP + BTN_SOCK_GAP, 1.95), 'd')
        fb = add_body(bc, fl, 'flange')
        combine(bc, cap, [fb], JOIN)
        sock = add_body(bc, cyl(*c, LID_Z - 1.3, ACT_TOP + BTN_SOCK_GAP, 1.95), 'socket')
        combine(bc, cap, [sock], CUT)

    # ---------------- encoder reference + knob ----------------
    ex, ey = ENC_C
    z_body = BOARD_T + EC_BODY_H
    z_bush = z_body + EC_BUSH_H
    z_tip = z_body + EC_SHAFT_L
    enc = box(ex - 5.9, ey - 6.2, BOARD_T, ex + 5.9, ey + 6.2, z_body)
    bop(enc, cyl(ex, ey, z_body - 0.01, z_bush, 3.5), 'u')
    sh = cyl(ex, ey, z_bush - 0.01, z_tip, 3.0)
    bop(sh, box(ex - 3 + EC_FLAT, ey - 4, z_tip - 7, ex + 4, ey + 4, z_tip + 1), 'd')
    bop(enc, sh, 'u')
    add_body(new_comp(root, 'EC11 encoder (ref)'), enc, 'EC11 15mm D-shaft')

    kz0, kz1 = top + KNOB_GAP, z_tip + 1.2
    knob = cyl(ex, ey, kz0, kz1, KNOB_R)
    for i in range(24):
        a = 2 * math.pi * i / 24
        bop(knob, cyl(ex + (KNOB_R + 0.25) * math.cos(a), ey + (KNOB_R + 0.25) * math.sin(a),
                      kz0 - 0.1, kz1 - 1.5, 0.7), 'd')
    bore = cyl(ex, ey, kz0 - 0.1, z_tip + 0.2, 3.0 + KNOB_FIT)
    dcut = box(ex - 3 + EC_FLAT + KNOB_FIT, ey - 4, z_tip - 6.8, ex + 4, ey + 4, z_tip + 0.3)
    bop(bore, dcut, 'd')
    bop(bore, cyl(ex, ey, kz0 - 0.1, z_tip - 6.8 + 0.01, 3.0 + KNOB_FIT), 'u')
    bop(knob, bore, 'd')
    # counterbore so the knob clears the M7 bushing (1.4 mm above the lid) plus the push travel
    bop(knob, cyl(ex, ey, kz0 - 0.1, z_bush + KNOB_GAP, 4.3), 'd')
    kc = new_comp(root, 'Knob')
    kb = add_body(kc, knob, 'Knob')
    fillet(kc, outer_loop_edges(planar_face(kb, kz1, 1)), 1.0)

    # ---------------- battery reference ----------------
    bat = box(bcx - BATT_L / 2, by0, z_floor, bcx + BATT_L / 2, by1, z_floor + BATT_T)
    add_body(new_comp(root, 'Battery (ref)'), bat, 'LiPo %gx%gx%g' % (BATT_L, BATT_W, BATT_T))

    print('case outer %.1f x %.1f x %.1f mm (with lid)' % (out[2] - out[0], out[3] - out[1], top - z_bot))
