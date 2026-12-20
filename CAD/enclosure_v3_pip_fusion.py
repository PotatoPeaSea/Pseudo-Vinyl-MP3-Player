"""Fusion 360 script: print-in-place turntable-style dust cover for the v3 enclosure.

Run after enclosure_v3_fusion.py, in the same design. The electronics stay enclosed by
the case and 'Lid v3', screwed together from below. This adds a cover that folds down over the screen,
hinged on the back (antenna end, +x) of a copy of the 'Case v3' body. The knob and
buttons stay clear of it. The hinge sits halfway between the case bottom and the
cover's top face, so with the cover opened 180 degrees both lie flat on the bed and
print in one go without supports.

Also exports every printable part as STL, turned to its print orientation.

Creates (and replaces on re-run) one component, 'Enclosure PIP', holding 'Case PIP' and
'Cover PIP' joined by a revolute joint (0 = closed, 180 = open / print pose).
"""
import adsk.core, adsk.fusion, math, importlib.util, os, struct

HERE = os.path.dirname(os.path.abspath(__file__))
_s = importlib.util.spec_from_file_location('encl_v3', os.path.join(HERE, 'enclosure_v3_fusion.py'))
E = importlib.util.module_from_spec(_s)
_s.loader.exec_module(E)
P, box, bop, rrect, tbm = E.P, E.box, E.bop, E.rrect, E.tbm

# ---- parameters (mm) -------------------------------------------------------
TOP_NAME = 'Enclosure PIP'
STL = 'Enclosure_v3_print_in_place.stl'
OUT = (E.BOARD[0] - E.CLR - E.WALL, E.BOARD[1] - E.CLR - E.WALL,
       E.BOARD[2] + E.CLR + E.WALL, E.BOARD[3] + E.CLR_USB + E.WALL_USB)
Z_BOT, DECK = -(E.BATT_GAP + E.BATT_T) - E.FLOOR, E.LID_Z + E.LID_T
YC = (OUT[1] + OUT[3]) / 2
# cover plate
C_X0, C_T, C_GAP = 120.0, 2.5, 0.1   # front edge (clears knob, buttons and LEDs), thickness, gap to the deck
C_Z0, C_Z1 = DECK + C_GAP, DECK + C_GAP + C_T
C_R, EDGE = 3.4, 0.8
B_GAP, B_T, B_Z = 0.5, 2.4, 6.85     # back panel: gap to the case, thickness, lower edge
# hinge
HR, H_OFF = 3.0, 3.5                 # knuckle radius, axis distance from the wall (0.5 mm running gap)
H_N, H_GAP, H_LEN = 5, 0.5, 36.0     # knuckles (case, cover, case, cover, case), axial gap, total length
CONE_R, CONE_H = 2.2, 1.9            # 45 degree cone pins; 0.5 axial gap = 0.35 mm normal clearance
AX, AZ = OUT[2] + H_OFF, (Z_BOT + C_Z1) / 2
# one-way stop: printed open at 180, folded up past a click once, then the cover stops at ST_A.
# Two blades on the case back flex sideways; ST_* are x from the axis / distance from the hinge centre
ST_A = 86.0                          # stop angle (deg); about 3 deg either way from hinge play
ST_KN, ST_PANEL = 14.7, 16.3         # outer knuckles and back panel end here to make room
ST_U0, ST_U1, ST_BARB = 16.8, 18.0, 15.5   # blade inner / outer face, barb tip (0.8 mm overlap with the panel)
ST_X0, ST_X1, ST_LAND = 5.2, 7.7, 0.8      # barb start / end, barb tip height
# side clips: flexible tabs that snap into grooves in the case walls
K_X0, K_X1, K_T, K_GAP = 146.0, 156.0, 1.2, 0.3
K_HOOK, K_TIP, K_BUMP, K_GROOVE = 6.0, 4.4, 0.6, 0.45
N = math.sqrt(0.5)


def obox(c, lv, wv, l, w, h):
    return tbm.createBox(adsk.core.OrientedBoundingBox3D.create(
        P(*c), adsk.core.Vector3D.create(*lv), adsk.core.Vector3D.create(*wv), l / 10, w / 10, h / 10))


def web(xw, s, y0, y1):
    """Block from x = xw to the knuckle, below (s=-1) or above (s=1) the axis, with a 45 degree outer face."""
    t = HR * N
    zfar = AZ + s * (t + AX + t - xw)
    b = box(xw, y0, min(AZ, zfar), AX + t, y1, max(AZ, zfar))
    S = 60.0
    cut = obox((AX + t + N * S / 2, (y0 + y1) / 2, AZ + s * (t + N * S / 2)),
               (N, 0, s * N), (0, 1, 0), S, y1 - y0 + 2, 2 * S)
    return bop(b, cut, 'd')


def ycyl(x, z, ya, yb, r, r2=None):
    return tbm.createCylinderOrCone(P(x, ya, z), r / 10, P(x, yb, z), (r if r2 is None else r2) / 10)


def knuckles(which):
    seg = (H_LEN - (H_N - 1) * H_GAP) / H_N
    res = []
    for i in range(H_N):
        if (i % 2 == 0) != (which == 'case'):
            continue
        y0 = YC - H_LEN / 2 + i * (seg + H_GAP)
        y1 = y0 + seg
        y0, y1 = max(y0, YC - ST_KN), min(y1, YC + ST_KN)
        k = ycyl(AX, AZ, y0, y1, HR)
        if which == 'case':
            bop(k, web(OUT[2] - 0.5, -1, y0, y1), 'u')
            if i > 0:                                   # cones point into the cover knuckles
                bop(k, ycyl(AX, AZ, y0 + 0.01, y0 - CONE_H, CONE_R, CONE_R - CONE_H), 'u')
            if i < H_N - 1:
                bop(k, ycyl(AX, AZ, y1 - 0.01, y1 + CONE_H, CONE_R, CONE_R - CONE_H), 'u')
        else:
            bop(k, web(OUT[2] + B_GAP, 1, y0, y1), 'u')
            for yf, d in ((y0, 1), (y1, -1)):           # sockets: the same cone shifted by the axial gap
                bop(k, ycyl(AX, AZ, yf - d * 0.1, yf + d * CONE_H, CONE_R + 0.1, CONE_R - CONE_H), 'd')
        res.append(k)
    return res


def catch(side):
    """Stop blade with an inward barb: flat top holds the cover at ST_A, 45 degree underside lets it click past."""
    t, S = math.radians(ST_A), 60.0
    top = lambda x: 0.6 * math.sin(t) + (x + 0.6 * math.cos(t)) / math.tan(t)   # underside of the open back panel
    zl = min(top(ST_X0), top(ST_X1)) - ST_LAND - (ST_U0 - ST_BARB)
    ys = lambda a, b: sorted((YC + side * a, YC + side * b))
    def half(px, py, pz, n, w):      # half space outside the plane through a point, normal n
        return obox((px + n[0] * S / 2, py + n[1] * S / 2, pz + n[2] * S / 2), n, w, S, 2 * S, 2 * S)
    ya, yb = ys(ST_U0, ST_U1)
    c = box(OUT[2] - 0.4, ya, AZ + zl - 12, AX + ST_X1, yb, AZ + 3)
    bop(c, half(AX + ST_X1, YC, AZ + zl, (N, 0, -N), (0, 1, 0)), 'd')
    ya, yb = ys(ST_BARB, ST_U0 + 0.05)
    b = box(AX + ST_X0, ya, AZ + zl - 1, AX + ST_X1, yb, AZ + 3)
    bop(b, half(AX, YC + side * ST_U0, AZ + zl, (0, -side * N, -N), (1, 0, 0)), 'd')
    bop(c, b, 'u')
    return bop(c, half(AX - 0.6 * math.cos(t), YC, AZ + 0.6 * math.sin(t), (-math.cos(t), 0, math.sin(t)), (0, 1, 0)), 'd')


def vbar(y_face, depth, x0, x1):
    """45 degree V ridge along x, apex 'depth' either side of the plane y = y_face."""
    r = depth / N
    return obox(((x0 + x1) / 2, y_face, K_HOOK), (0, N, N), (1, 0, 0), r, x1 - x0, r)


def clip(side):
    """side = -1 for the -y wall, 1 for the +y wall."""
    wall = OUT[1] if side < 0 else OUT[3]
    yi, yo, yr = wall + side * K_GAP, wall + side * (K_GAP + K_T), wall - side * 2
    c = box(K_X0, min(yi, yo), K_TIP, K_X1, max(yi, yo), C_Z1 - EDGE)
    # root joins the tab to the plate, with the same 45 degree edge as the plate
    root = box(K_X0, min(yr, yo), C_Z0, K_X1, max(yr, yo), C_Z1)
    S = 20.0
    bop(root, obox(((K_X0 + K_X1) / 2, yo + side * N * S / 2, C_Z1 - EDGE + N * S / 2),
                   (0, side * N, N), (1, 0, 0), S, 30, 2 * S), 'd')
    bop(c, root, 'u')
    return bop(c, vbar(yi, K_BUMP, K_X0, K_X1), 'u')


def chamfer(comp, edges, d):
    col = adsk.core.ObjectCollection.create()
    for e in edges:
        col.add(e)
    inp = comp.features.chamferFeatures.createInput2()
    inp.chamferEdgeSets.addEqualDistanceChamferEdgeSet(col, adsk.core.ValueInput.createByReal(d / 10), True)
    return comp.features.chamferFeatures.add(inp)


def build():
    des = adsk.fusion.Design.cast(adsk.core.Application.get().activeProduct)
    root = des.rootComponent
    for i in range(root.occurrences.count - 1, -1, -1):
        if root.occurrences.item(i).component.name == TOP_NAME:
            root.occurrences.item(i).deleteMe()
    src = [o for o in root.occurrences if o.component.name == 'Case v3']
    assert src, "run enclosure_v3_fusion.py first ('Case v3' not found)"
    I = adsk.core.Matrix3D.create()
    top_occ = root.occurrences.addNewComponent(I)
    tc = top_occ.component
    tc.name = TOP_NAME

    # ---------------- case: the existing body plus hinge and clip grooves ----------------
    case = tbm.copy(src[0].component.bRepBodies.item(0))
    for k in knuckles('case') + [catch(-1), catch(1)]:
        bop(case, k, 'u')
    for wall in (OUT[1], OUT[3]):
        bop(case, vbar(wall, K_GROOVE, K_X0 - 0.6, K_X1 + 0.6), 'd')
    cc = tc.occurrences.addNewComponent(I).component
    cc.name = 'Case PIP'
    E.add_body(cc, case, 'Case PIP')

    # ---------------- cover ----------------
    xb0, xb1 = OUT[2] + B_GAP, OUT[2] + B_GAP + B_T
    lc = tc.occurrences.addNewComponent(I).component
    lc.name = 'Cover PIP'
    plate = rrect(C_X0, OUT[1], xb1, OUT[3], C_Z0, C_Z1, C_R)
    bop(plate, ycyl(C_X0 - 1.0, C_Z0 - 2.0, YC - 9, YC + 9, 3.7), 'd')   # thumb scoop under the front edge
    lb = E.add_body(lc, plate, 'Cover PIP')
    chamfer(lc, E.outer_loop_edges(E.planar_face(lb, C_Z1, 1)), EDGE)
    rest = box(xb0, YC - ST_PANEL, B_Z, xb1, YC + ST_PANEL, C_Z0 + 0.5)
    for k in knuckles('cover'):
        bop(rest, k, 'u')
    tools = [E.add_body(lc, rest, 'hinge arms')]
    tools += [E.add_body(lc, clip(s), 'clip') for s in (-1, 1)]
    E.combine(lc, lb, tools, adsk.fusion.FeatureOperations.JoinFeatureOperation)
    return top_occ


def add_hinge(top_occ):
    """Revolute joint about the knuckle axis: 0 = closed, 180 = open flat (print pose).
    In use the catch stops it at ST_A; the limit stays 180 so the print pose can be exported."""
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
    j.name = 'Cover hinge'
    co.isGroundToParent = True
    lim = j.jointMotion.rotationLimits          # setting limits resets the angle, so pose the cover afterwards
    lim.isMinimumValueEnabled = lim.isMaximumValueEnabled = True
    lim.minimumValue, lim.maximumValue = 0.0, math.pi
    return j


def export_print(des, top_occ, path):
    """Open the cover flat and export case + cover as one STL (leaves the cover open)."""
    motion = top_occ.component.asBuiltJoints.itemByName('Cover hinge').jointMotion
    motion.rotationValue = math.pi
    adsk.doEvents()
    # the occurrence's own bounding box is cached, so check the cover body
    q = top_occ.childOccurrences.item(1).bRepBodies.item(0).boundingBox
    assert q.maxPoint.x * 10 > OUT[2] + 50 and abs(q.minPoint.z * 10 - Z_BOT) < 0.01, 'cover is not flat on the bed'
    opt = des.exportManager.createSTLExportOptions(top_occ, path)
    opt.meshRefinement = adsk.fusion.MeshRefinementSettings.MeshRefinementHigh
    opt.sendToPrintUtility = False
    assert des.exportManager.execute(opt), 'STL export failed'


def write_stl(path, bodies):
    """Write transient or design bodies to one binary STL."""
    tris = []
    for b in bodies:
        calc = b.meshManager.createMeshCalculator()
        calc.setQuality(adsk.fusion.TriangleMeshQualityOptions.HighQualityTriangleMesh)
        m = calc.calculate()
        co, ix = m.nodeCoordinatesAsFloat, m.nodeIndices
        tris += [[co[3 * k + j] * 10 for k in ix[i:i + 3] for j in range(3)] for i in range(0, len(ix), 3)]
    with open(path, 'wb') as f:
        f.write(b'mm'.ljust(80) + struct.pack('<I', len(tris)))
        for t in tris:
            f.write(struct.pack('<12fH', 0, 0, 0, *t, 0))


def turned(body, deg, x, z):
    """Copy of body rotated about the y-parallel line through (x, z)."""
    c = tbm.copy(body)
    m = adsk.core.Matrix3D.create()
    m.setToRotation(math.radians(deg), adsk.core.Vector3D.create(0, 1, 0), P(x, 0, z))
    tbm.transform(c, m)
    return c


def export_parts(des, top_occ):
    comps = {o.component.name: o.component.bRepBodies.item(0) for o in des.rootComponent.occurrences
             if o.component.bRepBodies.count}
    for name, fn, flip in (('Case v3', 'Enclosure_v3', 0), ('Lid v3', 'EnclosureLid_v3', 180),
                           ('Button Next', 'button_next_v3', 0), ('Button Prev', 'button_prev_v3', 0),
                           ('Knob', 'knob_v3', 180)):
        write_stl(os.path.join(HERE, fn + '.stl'), [turned(comps[name], flip, AX, AZ)])
    # hinge test piece: the print pose cut down to 16 mm either side of the axis
    case, cover = [top_occ.component.occurrences.item(i).component.bRepBodies.item(0) for i in (0, 1)]
    piece = [bop(turned(b, a, AX, AZ), box(AX - 16, OUT[1] - 5, -50, AX + 16, OUT[3] + 5, 50), 'i')
             for b, a in ((case, 0), (cover, 180))]
    write_stl(os.path.join(HERE, 'hinge_test_v3.stl'), piece)


def run(_context: str):
    des = adsk.fusion.Design.cast(adsk.core.Application.get().activeProduct)
    occ = build()
    add_hinge(occ)
    export_print(des, occ, os.path.join(HERE, STL))
    export_parts(des, occ)
    occ.component.asBuiltJoints.itemByName('Cover hinge').jointMotion.rotationValue = 0.0
    for o in occ.childOccurrences:
        for b in o.bRepBodies:
            q = b.boundingBox
            print(b.name, b.isSolid, 'lumps', b.lumps.count, 'vol mm3 %.0f' % (b.volume * 1000),
                  [round(v * 10, 2) for v in (q.minPoint.x, q.minPoint.y, q.minPoint.z,
                                              q.maxPoint.x, q.maxPoint.y, q.maxPoint.z)])
    # the hinged copy replaces 'Case v3'; the deck ('Lid v3') stays
    for o in des.rootComponent.occurrences:
        o.isLightBulbOn = o.component.name != 'Case v3'
