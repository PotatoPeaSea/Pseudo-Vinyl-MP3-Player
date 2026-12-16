"""Fusion 360 script: print-in-place hinged enclosure for MP3PlayerPCB_v3.

Same outside size, cavity, ports and button caps as enclosure_v3_fusion.py (whose
parameters and helpers are reused), but split at mid height (z = 1.6, the board top)
with a hinge on the antenna end (+x) and a snap latch on the knob end (-x).
The hinge axis is at mid height, so with the lid opened 180 degrees both halves lie
flat on the bed and print in one go without supports.

Creates (and replaces on re-run) one component, 'Enclosure PIP', holding 'Case PIP'
and 'Lid PIP' joined by a revolute joint (0 = closed, 180 = open / print pose).
"""
import adsk.core, adsk.fusion, math, importlib.util, os

HERE = os.path.dirname(os.path.abspath(__file__))
_s = importlib.util.spec_from_file_location('encl_v3', os.path.join(HERE, 'enclosure_v3_fusion.py'))
E = importlib.util.module_from_spec(_s)
_s.loader.exec_module(E)
P, box, cyl, bop, rrect, tbm = E.P, E.box, E.cyl, E.bop, E.rrect, E.tbm

# ---- parameters (mm) -------------------------------------------------------
TOP_NAME = 'Enclosure PIP'
CAV = (E.BOARD[0] - E.CLR, E.BOARD[1] - E.CLR, E.BOARD[2] + E.CLR, E.BOARD[3] + E.CLR_USB)
OUT = (CAV[0] - E.WALL, CAV[1] - E.WALL, CAV[2] + E.WALL, CAV[3] + E.WALL_USB)
R_IN, R_OUT = 1.0 + min(E.CLR, E.CLR_USB), 1.0 + E.CLR + E.WALL
Z_FLOOR = -(E.BATT_GAP + E.BATT_T)
Z_BOT, Z_TOP = Z_FLOOR - E.FLOOR, E.LID_Z + E.LID_T
SPLIT = (Z_BOT + Z_TOP) / 2          # 1.6: equal halves, so both sit on the bed when open
RIM_GAP = 0.1                        # lid rim sits this far above the case rim
EDGE = 0.8                           # 45 degree chamfer on both bed faces
# hinge
HR, H_OFF = 3.0, 3.5                 # knuckle radius, axis distance from the wall (0.5 mm running gap)
H_N, H_GAP, H_LEN = 5, 0.5, 36.0     # knuckles (case, lid, case, lid, case), axial gap, total length
CONE_R, CONE_H = 2.2, 1.9            # 45 degree cone pins; 0.5 axial gap = 0.35 mm normal clearance
AX, AZ = OUT[2] + H_OFF, SPLIT
YC = (OUT[1] + OUT[3]) / 2
# latch: flexible arm on the lid, outside the case wall
L_W, L_T, L_GAP = 12.0, 1.4, 0.5     # width, thickness, gap to the wall
L_ROOT, L_HOOK, L_TIP = 9.5, -1.0, -3.6
L_BUMP = 0.9                         # bump height from the arm (0.4 mm past the wall face)
# tongues on the case rim, inside the lid wall
T_H, T_T, T_CLR = 1.5, 0.9, 0.2
ENC_SLOT = 2.6                       # encoder hole stretched this far away from the hinge
DRIFT = 0.19                         # sideways travel per mm of lift where the buttons are


def halfspace_cut(b, px, pz, nx, nz, y0, y1):
    """Remove everything on the +n side of the line through (px, pz) in the xz plane."""
    S = 60.0
    c = P(px + nx * S / 2, (y0 + y1) / 2, pz + nz * S / 2)
    obb = adsk.core.OrientedBoundingBox3D.create(
        c, adsk.core.Vector3D.create(nx, 0, nz), adsk.core.Vector3D.create(0, 1, 0),
        S / 10, (y1 - y0 + 2) / 10, 2 * S / 10)
    return bop(b, tbm.createBox(obb), 'd')


def prism_xz(pts, y0, y1):
    """Convex polygon in xz extruded along y."""
    cx, cz = sum(p[0] for p in pts) / len(pts), sum(p[1] for p in pts) / len(pts)
    xs, zs = [p[0] for p in pts], [p[1] for p in pts]
    b = box(min(xs), y0, min(zs), max(xs), y1, max(zs))
    for i in range(len(pts)):
        (x0, z0), (x1, z1) = pts[i], pts[(i + 1) % len(pts)]
        if abs(x0 - x1) < 1e-9 or abs(z0 - z1) < 1e-9:
            continue
        L = math.hypot(x1 - x0, z1 - z0)
        nx, nz = (z1 - z0) / L, -(x1 - x0) / L
        if (cx - x0) * nx + (cz - z0) * nz > 0:
            nx, nz = -nx, -nz
        halfspace_cut(b, x0, z0, nx, nz, y0, y1)
    return b


def ycyl(x, z, ya, yb, r, r2=None):
    return tbm.createCylinderOrCone(P(x, ya, z), r / 10, P(x, yb, z), (r if r2 is None else r2) / 10)


def usb_stadium(ya, yb):
    r = E.USB_R
    x0, x1 = E.USB_XC - E.USB_W / 2, E.USB_XC + E.USB_W / 2
    z0, z1 = E.USB_ZC - E.USB_H / 2, E.USB_ZC + E.USB_H / 2
    s = box(x0 + r, ya, z0, x1 - r, yb, z1)
    bop(s, box(x0, ya, z0 + r, x1, yb, z1 - r), 'u')
    for sx in (x0 + r, x1 - r):
        for sz in (z0 + r, z1 - r):
            bop(s, ycyl(sx, sz, ya, yb, r), 'u')
    return s


def sd_cut():
    s = box(E.SD_X0, OUT[1] - 1, E.SD_Z0, E.SD_X1, CAV[1] + 1, E.SD_Z1)
    xc, zc = (E.SD_X0 + E.SD_X1) / 2, (E.SD_Z0 + E.SD_Z1) / 2
    dy = OUT[1] - E.SD_DIMPLE_R + E.SD_DIMPLE_DEPTH
    xa, xb = xc - E.SD_DIMPLE_LEN / 2, xc + E.SD_DIMPLE_LEN / 2
    d = tbm.createCylinderOrCone(P(xa, dy, zc), E.SD_DIMPLE_R / 10, P(xb, dy, zc), E.SD_DIMPLE_R / 10)
    for x in (xa, xb):
        bop(d, tbm.createSphere(P(x, dy, zc), E.SD_DIMPLE_R / 10), 'u')
    return s, d


def knuckles(which):
    """Knuckles + 45 degree webs for 'case' (even, web below) or 'lid' (odd, web above)."""
    seg = (H_LEN - (H_N - 1) * H_GAP) / H_N
    s = -1 if which == 'case' else 1
    t = HR / math.sqrt(2)
    xw = OUT[2] - 0.5                                   # bite into the wall
    out = None
    for i in range(H_N):
        if (i % 2 == 0) != (which == 'case'):
            continue
        y0 = YC - H_LEN / 2 + i * (seg + H_GAP)
        y1 = y0 + seg
        k = ycyl(AX, AZ, y0, y1, HR)
        zr = AZ + s * (RIM_GAP if which == 'lid' else 0)
        # wall bite stays on its own side of the split; the polygon's far edge is tangent to the knuckle
        web = prism_xz([(xw, zr), (AX + t, zr), (AX + t, AZ + s * t),
                        (xw, AZ + s * (t + AX + t - xw))], y0, y1)
        bop(k, web, 'u')
        if which == 'case':                             # cones point into the lid knuckles
            if i > 0:
                bop(k, ycyl(AX, AZ, y0 + 0.01, y0 - CONE_H, CONE_R, CONE_R - CONE_H), 'u')
            if i < H_N - 1:
                bop(k, ycyl(AX, AZ, y1 - 0.01, y1 + CONE_H, CONE_R, CONE_R - CONE_H), 'u')
        else:                                           # sockets: the same cone shifted by the axial gap
            for yf, d in ((y0, 1), (y1, -1)):
                bop(k, ycyl(AX, AZ, yf - d * 0.1, yf + d * CONE_H, CONE_R + 0.1, CONE_R - CONE_H), 'd')
        out = k if out is None else bop(out, k, 'u')
    return out


def tongues(grow):
    """Rim tongues on the -x and -y walls; grow > 0 gives the matching lid pockets."""
    g = grow
    z0, z1 = SPLIT - 0.8, SPLIT + T_H + g
    t = box(CAV[0] - T_T - g, YC - 11 - g, z0, CAV[0] + (0.5 if g else 0), YC + 11 + g, z1)
    for xa, xb in ((106, 116), (145, 168)):
        bop(t, box(xa - g, CAV[1] - T_T - g, z0, xb + g, CAV[1] + (0.5 if g else 0), z1), 'u')
    return t


def latch_arm():
    y0, y1 = YC - L_W / 2, YC + L_W / 2
    xi = OUT[0] - L_GAP                  # inner face of the arm
    xo = xi - L_T
    a = prism_xz([(OUT[0] + 1.0, Z_TOP), (xo + EDGE, Z_TOP), (xo, Z_TOP - EDGE),
                  (xo, L_ROOT), (OUT[0] + 1.0, L_ROOT)], y0, y1)
    bop(a, box(xo, y0, L_TIP, xi, y1, L_ROOT + 0.5), 'u')
    bop(a, prism_xz([(xi - 0.1, L_HOOK - L_BUMP - 0.1), (xi, L_HOOK - L_BUMP), (xi + L_BUMP, L_HOOK),
                     (xi, L_HOOK + L_BUMP), (xi - 0.1, L_HOOK + L_BUMP + 0.1)], y0, y1), 'u')
    # finger flare at the tip
    bop(a, prism_xz([(xo + 0.1, L_TIP), (xo - 1.0, L_TIP), (xo, L_TIP + 1.6), (xo + 0.1, L_TIP + 1.6)], y0, y1), 'u')
    return a


def latch_groove():
    c = 0.12
    a = OUT[0] - L_GAP + L_BUMP + c * 1.414     # V apex
    h = a - (OUT[0] - 0.2)
    return prism_xz([(OUT[0] - 0.2, L_HOOK - h), (a, L_HOOK), (OUT[0] - 0.2, L_HOOK + h)],
                    YC - L_W / 2 - 0.4, YC + L_W / 2 + 0.4)


def chamfer(comp, edges, d):
    col = adsk.core.ObjectCollection.create()
    for e in edges:
        col.add(e)
    inp = comp.features.chamferFeatures.createInput2()
    inp.chamferEdgeSets.addEqualDistanceChamferEdgeSet(col, adsk.core.ValueInput.createByReal(d / 10), True)
    return comp.features.chamferFeatures.add(inp)


def oblique_tri(comp, c, up, za, zb, name):
    """Button opening that leans with the lid's swing: offset 0 at zb (cap top), drifting -x below."""
    prof = []
    for z, dx in ((zb, 0.0), (za, -DRIFT * (zb - za))):
        pi = comp.constructionPlanes.createInput()
        pi.setByOffset(comp.xYConstructionPlane, E.V(z))
        pl = comp.constructionPlanes.add(pi)
        pl.isLightBulbOn = False
        sk = comp.sketches.add(pl)
        sk.name = name
        pts = [adsk.core.Point3D.create((x + dx) / 10, y / 10, 0) for x, y in E.tri(c, up, off=0.3)]
        for i in range(3):
            sk.sketchCurves.sketchLines.addByTwoPoints(pts[i], pts[(i + 1) % 3])
        sk.isLightBulbOn = False
        prof.append(sk.profiles.item(0))
    li = comp.features.loftFeatures.createInput(adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
    for p in prof:
        li.loftSections.add(p)
    li.isSolid = True
    b = comp.features.loftFeatures.add(li).bodies.item(0)
    side = [e for e in b.edges
            if abs(e.startVertex.geometry.z - e.endVertex.geometry.z) > 0.01]
    E.fillet(comp, side, 1.3)
    return b


def build():
    app = adsk.core.Application.get()
    des = adsk.fusion.Design.cast(app.activeProduct)
    root = des.rootComponent
    for i in range(root.occurrences.count - 1, -1, -1):
        if root.occurrences.item(i).component.name == TOP_NAME:
            root.occurrences.item(i).deleteMe()
    JOIN = adsk.fusion.FeatureOperations.JoinFeatureOperation
    CUT = adsk.fusion.FeatureOperations.CutFeatureOperation
    I = adsk.core.Matrix3D.create()
    top_occ = root.occurrences.addNewComponent(I)
    tc = top_occ.component
    tc.name = TOP_NAME
    yw0, yw1 = CAV[3] - 1.5, OUT[3] + 1.5
    slot, dimple = sd_cut()

    # ---------------- case (lower half) ----------------
    case = rrect(*OUT, Z_BOT, SPLIT, R_OUT)
    bop(case, rrect(*CAV, Z_FLOOR, SPLIT + 1, R_IN), 'd')
    for hx, hy in E.HOLES:                              # M2 bosses, self-tapping pilot
        bop(case, cyl(hx, hy, Z_FLOOR - 0.1, 0.0, 2.5), 'u')
        bop(case, cyl(hx, hy, -6.0, 0.1, 0.85), 'd')
    bcy = (E.BOARD[1] + E.BOARD[3]) / 2
    by0, by1 = bcy - E.BATT_W / 2, bcy + E.BATT_W / 2   # battery ribs, as in the two-part case
    for xa, xb, ya, yb in ((112, 160, by1 + 0.3, by1 + 1.5), (112, 135, by0 - 1.5, by0 - 0.3),
                           (148, 160, by0 - 1.5, by0 - 0.3)):
        bop(case, box(xa, ya, Z_FLOOR - 0.1, xb, yb, Z_FLOOR + 1.5), 'u')
    bop(case, tongues(0), 'u')
    # sill under the slide switch, fills the lid's open notch
    bop(case, box(E.SLIDE_X0 + 0.15, CAV[3], SPLIT - 0.5, E.SLIDE_X1 - 0.15, OUT[3], E.SLIDE_Z0), 'u')
    bop(case, usb_stadium(yw0, yw1), 'd')
    bop(case, slot, 'd')
    bop(case, dimple, 'd')
    bop(case, latch_groove(), 'd')
    co = tc.occurrences.addNewComponent(I)
    cc = co.component
    cc.name = 'Case PIP'
    cb = E.add_body(cc, case, 'Case PIP')
    chamfer(cc, E.outer_loop_edges(E.planar_face(cb, Z_BOT, -1)), EDGE)
    E.combine(cc, cb, [E.add_body(cc, knuckles('case'), 'case hinge')], JOIN)

    # ---------------- lid (upper half) ----------------
    z0 = SPLIT + RIM_GAP
    lid = rrect(*OUT, z0, Z_TOP, R_OUT)
    bop(lid, rrect(*CAV, z0 - 1, E.LID_Z, R_IN), 'd')
    bop(lid, tongues(T_CLR), 'd')
    bop(lid, usb_stadium(yw0, yw1), 'd')                # straight-sided below centre, so it drops over the shell
    bop(lid, box(E.USB_XC - E.USB_W / 2, yw0, z0 - 1, E.USB_XC + E.USB_W / 2, yw1, E.USB_ZC), 'd')
    bop(lid, box(E.SLIDE_X0, yw0, z0 - 1, E.SLIDE_X1, yw1, E.SLIDE_Z0 + 3.3), 'd')
    slot, dimple = sd_cut()
    bop(lid, slot, 'd')
    bop(lid, dimple, 'd')
    bop(lid, cyl(*E.DISP_C, E.LID_Z - 0.1, Z_TOP + 0.1, E.DISP_R), 'd')
    bop(lid, cyl(*E.DISP_C, Z_TOP - E.DISP_CHAMF, Z_TOP + 0.01, E.DISP_R, E.DISP_R + E.DISP_CHAMF + 0.01), 'd')
    ex, ey = E.ENC_C                                    # slot: the 15 mm shaft leans as the lid swings
    bop(lid, cyl(ex, ey, E.LID_Z - 0.1, Z_TOP + 0.1, E.ENC_HOLE_R), 'd')
    bop(lid, cyl(ex - ENC_SLOT, ey, E.LID_Z - 0.1, Z_TOP + 0.1, 3.4), 'd')
    bop(lid, box(ex - ENC_SLOT, ey - 3.4, E.LID_Z - 0.1, ex, ey + 3.4, Z_TOP + 0.1), 'd')
    for lx, ly in E.LEDS:
        bop(lid, cyl(lx, ly, E.LID_Z - 0.1, Z_TOP + 0.1, E.LED_HOLE_R), 'd')
    lo = tc.occurrences.addNewComponent(I)
    lc = lo.component
    lc.name = 'Lid PIP'
    lb = E.add_body(lc, lid, 'Lid PIP')
    chamfer(lc, E.outer_loop_edges(E.planar_face(lb, Z_TOP, 1)), EDGE)
    for c, up, nm in ((E.SW_NEXT, 1, 'Next'), (E.SW_PREV, -1, 'Prev')):
        t = E.prism(lc, E.tri(c, up, off=0.3), E.LID_Z - 0.5, Z_TOP + E.BTN_PROUD, 'hole ' + nm)
        E.fillet(lc, E.vertical_edges(t), 1.3)
        o = oblique_tri(lc, c, up, E.LID_Z - 0.5, Z_TOP + E.BTN_PROUD, 'swing ' + nm)
        E.combine(lc, lb, [t, o], CUT)
    E.combine(lc, lb, [E.add_body(lc, knuckles('lid'), 'lid hinge')], JOIN)
    E.combine(lc, lb, [E.add_body(lc, latch_arm(), 'latch')], JOIN)

    return top_occ


def add_hinge(top_occ):
    """Revolute joint about the knuckle axis: 0 = closed, 180 = open flat (print pose)."""
    tc = top_occ.component
    co, lo = tc.occurrences.item(0), tc.occurrences.item(1)
    face = None
    for f in co.bRepBodies.item(0).faces:
        g = f.geometry
        if g.surfaceType == adsk.core.SurfaceTypes.CylinderSurfaceType and abs(g.radius - HR / 10) < 1e-5 \
                and abs(g.origin.x - AX / 10) < 1e-4 and abs(g.origin.z - AZ / 10) < 1e-4:
            face = f
            break
    assert face, 'hinge face not found'
    geo = adsk.fusion.JointGeometry.createByNonPlanarFace(face, adsk.fusion.JointKeyPointTypes.MiddleKeyPoint)
    inp = tc.asBuiltJoints.createInput(lo, co, geo)
    inp.setAsRevoluteJointMotion(adsk.fusion.JointDirections.ZAxisJointDirection)
    j = tc.asBuiltJoints.add(inp)
    j.name = 'Lid hinge'
    co.isGroundToParent = True
    lim = j.jointMotion.rotationLimits          # setting limits resets the angle, so pose the lid afterwards
    lim.isMinimumValueEnabled = lim.isMaximumValueEnabled = True
    lim.minimumValue, lim.maximumValue = 0.0, math.pi
    return j


def export_print(des, top_occ, path):
    """Open the lid flat and export both halves as one STL (leaves the lid open)."""
    motion = top_occ.component.asBuiltJoints.itemByName('Lid hinge').jointMotion
    motion.rotationValue = math.pi
    adsk.doEvents()
    # the occurrence's own bounding box is cached, so check the lid body
    q = top_occ.childOccurrences.item(1).bRepBodies.item(0).boundingBox
    assert q.maxPoint.x * 10 > OUT[2] + 70, 'lid did not open'
    opt = des.exportManager.createSTLExportOptions(top_occ, path)
    opt.meshRefinement = adsk.fusion.MeshRefinementSettings.MeshRefinementHigh
    opt.sendToPrintUtility = False
    assert des.exportManager.execute(opt), 'STL export failed'


def run(_context: str):
    occ = build()
    add_hinge(occ)
    des = adsk.fusion.Design.cast(adsk.core.Application.get().activeProduct)
    export_print(des, occ, os.path.join(HERE, 'Enclosure_v3_print_in_place.stl'))
    occ.component.asBuiltJoints.itemByName('Lid hinge').jointMotion.rotationValue = 0.0
    for o in occ.childOccurrences:
        for b in o.bRepBodies:
            q = b.boundingBox
            print(b.name, b.isSolid, 'lumps', b.lumps.count, 'vol mm3 %.0f' % (b.volume * 1000),
                  [round(v * 10, 2) for v in (q.minPoint.x, q.minPoint.y, q.minPoint.z,
                                              q.maxPoint.x, q.maxPoint.y, q.maxPoint.z)])
