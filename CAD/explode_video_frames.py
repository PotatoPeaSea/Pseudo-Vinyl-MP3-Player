import adsk.core, adsk.fusion, math, json, os

OUT = r'C:/Users/matth/AppData/Local/Temp/claude/s/353453521192/scratchpad/frames'
STATE = os.path.join(OUT, 'state.json')
W, H = 1200, 1400
FPS = 30
N_HOLD0, N_EXPL, N_HOLD1 = 18, 96, 54
N = N_HOLD0 + N_EXPL + N_HOLD1
# groups in launch order; final z offset in mm
GROUPS = [   # top pieces leave first so nothing passes through anything else
    [('Knob', 94), ('Case v3', -48)],
    [('Button Next', 84), ('Button Prev', 84), ('Battery (ref)', -20)],
    [('Lid v3', 72)],
    [('GC9A01_Teyleten_placed', 58)],
    [('SW_PUSH_6mm_H13mm', 34), ('EC11 encoder (ref)', 34)],
    [('ESP32-WROVER-E (1)', 20)],
]
FINAL = {k: v for g in GROUPS for k, v in g}
DUR = 0.44
STEP = (1.0 - DUR) / (len(GROUPS) - 1)
AZ0, AZ1, EL = -68.0, -38.0, 14.0


def ease(u):
    u = max(0.0, min(1.0, u))
    return 4 * u ** 3 if u < 0.5 else 1 - (-2 * u + 2) ** 3 / 2


def occs(des):
    res = []
    for o in des.rootComponent.allOccurrences:
        if o.name.startswith('ESP32-WROVER-E:'):
            continue
        for k in FINAL:
            if o.name.startswith(k):
                res.append((o, k))
    return res


def set_offsets(des, base, frac_fn):
    for o, k in occs(des):
        m = o.transform2
        t = m.translation
        t.z = (base[o.fullPathName] + FINAL[k] * frac_fn(k)) / 10.0
        m.translation = t
        o.transform2 = m


def camera(vp, st, i):
    az = math.radians(AZ0 + (AZ1 - AZ0) * i / (N - 1))
    el = math.radians(EL)
    p = ease(min(1.0, max(0.0, (i - N_HOLD0) / (N_EXPL - 1))))
    tx, ty, tz = [a + (b - a) * p for a, b in zip(st['target0'], st['target'])]
    R = st['dist']
    cam = vp.camera
    cam.isFitView = False
    cam.target = adsk.core.Point3D.create(tx, ty, tz)
    cam.eye = adsk.core.Point3D.create(tx + R * math.cos(el) * math.cos(az),
                                       ty + R * math.cos(el) * math.sin(az),
                                       tz + R * math.sin(el))
    cam.upVector = adsk.core.Vector3D.create(0, 0, 1)
    cam.viewExtents = st['extents0'] + (st['extents'] - st['extents0']) * p
    vp.camera = cam


def setup(des, vp):
    os.makedirs(OUT, exist_ok=True)
    base = {}
    for o, k in occs(des):    # resting z: root components 0, parts inside the board import sit at 1.59
        base[o.fullPathName] = 1.59 if o.assemblyContext else 0.0
    set_offsets(des, base, lambda k: 1.0)
    bb = des.rootComponent.boundingBox
    target = [(bb.minPoint.x + bb.maxPoint.x) / 2, (bb.minPoint.y + bb.maxPoint.y) / 2,
              (bb.minPoint.z + bb.maxPoint.z) / 2]
    # fit at the mid azimuth to get the extents, then lock them
    mid = (AZ0 + AZ1) / 2
    st = {'target': target, 'dist': 60.0, 'extents': 1.0}
    cam = vp.camera
    az, el = math.radians(mid), math.radians(EL)
    cam.target = adsk.core.Point3D.create(*target)
    cam.eye = adsk.core.Point3D.create(target[0] + 60 * math.cos(el) * math.cos(az),
                                       target[1] + 60 * math.cos(el) * math.sin(az),
                                       target[2] + 60 * math.sin(el))
    cam.upVector = adsk.core.Vector3D.create(0, 0, 1)
    vp.camera = cam
    vp.fit()
    st['extents'] = vp.camera.viewExtents * 1.08
    st['base'] = base
    set_offsets(des, base, lambda k: 0.0)
    bb = des.rootComponent.boundingBox
    st['target0'] = [(bb.minPoint.x + bb.maxPoint.x) / 2, (bb.minPoint.y + bb.maxPoint.y) / 2,
                     (bb.minPoint.z + bb.maxPoint.z) / 2]
    cam = vp.camera
    cam.target = adsk.core.Point3D.create(*st['target0'])
    cam.eye = adsk.core.Point3D.create(st['target0'][0] + 60 * math.cos(el) * math.cos(az),
                                       st['target0'][1] + 60 * math.cos(el) * math.sin(az),
                                       st['target0'][2] + 60 * math.sin(el))
    vp.camera = cam
    vp.fit()
    st['extents0'] = vp.camera.viewExtents * 1.6
    json.dump(st, open(STATE, 'w'))
    return st


def frac_for(i):
    if i < N_HOLD0:
        p = 0.0
    elif i >= N_HOLD0 + N_EXPL:
        p = 1.0
    else:
        p = (i - N_HOLD0) / (N_EXPL - 1)
    out = {}
    for gi, g in enumerate(GROUPS):
        f = ease((p - gi * STEP) / DUR)
        for k, _ in g:
            out[k] = f
    return out


def render(i0, i1):
    app = adsk.core.Application.get()
    ws = app.userInterface.workspaces.itemById('FusionSolidEnvironment')
    if not ws.isActive:
        ws.activate()
    des = adsk.fusion.Design.cast(app.activeDocument.products.itemByProductType('DesignProductType'))
    vp = app.activeViewport
    if not os.path.exists(STATE):
        setup(des, vp)
    st = json.load(open(STATE))
    for i in range(i0, min(i1, N)):
        fr = frac_for(i)
        set_offsets(des, st['base'], lambda k: fr[k])
        camera(vp, st, i)
        adsk.doEvents()
        vp.refresh()
        opt = adsk.core.SaveImageFileOptions.create(os.path.join(OUT, 'f%04d.png' % i))
        opt.width, opt.height = W, H
        opt.isBackgroundTransparent = True
        opt.isAntiAliased = True
        assert vp.saveAsImageFileWithOptions(opt)
    print('rendered', i0, min(i1, N), 'of', N)
