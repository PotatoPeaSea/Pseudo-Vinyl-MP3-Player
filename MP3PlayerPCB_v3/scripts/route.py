"""Grid autorouter for MP3PlayerPCB_v3 (2 layers, 45-degree tracks).

Reads scripts/route_in.json (written by gen_pcb.py) and writes scripts/route_out.json.
Needs numpy + numba:  python scripts/route.py [passes]
"""
import heapq
import json
import math
import os
import sys
import time

import numpy as np
from numba import njit

HERE = os.path.dirname(os.path.abspath(__file__))
G = 0.05                     # grid pitch, mm
CLEAR = 0.2                  # routed clearance incl. grid margin (design rule is 0.15)
HW_SIG = 0.1                 # half width of a signal track (0.2 mm)
W_SIG, W_PWR = 0.2, 0.3
VIA_R = 0.3
EDGE = 0.45                  # keep track centres this far from the board edge
VIA_COST = float(os.environ.get("ROUTE_VIA_COST", "40"))
BLOCK = -1
PROTECTED = ("+3V3", "/VBUS", "/VBAT", "/VSYS", "/BAT_N")


@njit(cache=True)
def mark(occ, L, x, y, net):
    c = occ[L, y, x]
    if net < 0:
        occ[L, y, x] = -1
    elif c == 0:
        occ[L, y, x] = net
    elif c != net:
        occ[L, y, x] = -1


@njit(cache=True)
def stamp_rect(occ, L, x0, y0, x1, y1, infl, net, g):
    ny, nx = occ.shape[1], occ.shape[2]
    ix0 = max(0, int(math.floor((x0 - infl) / g)))
    ix1 = min(nx - 1, int(math.ceil((x1 + infl) / g)))
    iy0 = max(0, int(math.floor((y0 - infl) / g)))
    iy1 = min(ny - 1, int(math.ceil((y1 + infl) / g)))
    for iy in range(iy0, iy1 + 1):
        py = iy * g
        dy = max(y0 - py, 0.0, py - y1)
        for ix in range(ix0, ix1 + 1):
            px = ix * g
            dx = max(x0 - px, 0.0, px - x1)
            if dx * dx + dy * dy <= infl * infl + 1e-9:
                mark(occ, L, ix, iy, net)


@njit(cache=True)
def stamp_seg(occ, L, ax, ay, bx, by, infl, net, g):
    ny, nx = occ.shape[1], occ.shape[2]
    ix0 = max(0, int(math.floor((min(ax, bx) - infl) / g)))
    ix1 = min(nx - 1, int(math.ceil((max(ax, bx) + infl) / g)))
    iy0 = max(0, int(math.floor((min(ay, by) - infl) / g)))
    iy1 = min(ny - 1, int(math.ceil((max(ay, by) + infl) / g)))
    vx, vy = bx - ax, by - ay
    l2 = vx * vx + vy * vy
    for iy in range(iy0, iy1 + 1):
        py = iy * g
        for ix in range(ix0, ix1 + 1):
            px = ix * g
            t = 0.0
            if l2 > 0:
                t = ((px - ax) * vx + (py - ay) * vy) / l2
                t = min(1.0, max(0.0, t))
            dx = px - (ax + t * vx)
            dy = py - (ay + t * vy)
            if dx * dx + dy * dy <= infl * infl + 1e-9:
                mark(occ, L, ix, iy, net)


@njit(cache=True)
def legal(occ, L, x, y, net, rad):
    ny, nx = occ.shape[1], occ.shape[2]
    if x < rad or y < rad or x >= nx - rad or y >= ny - rad:
        return False
    if rad == 0:
        c = occ[L, y, x]
        return c == 0 or c == net
    r2 = rad * rad
    for dy in range(-rad, rad + 1):
        for dx in range(-rad, rad + 1):
            if dx * dx + dy * dy > r2:
                continue
            c = occ[L, y + dy, x + dx]
            if c != 0 and c != net:
                return False
    return True


@njit(cache=True)
def via_ok(occ, novia, x, y, net, vrad):
    if novia[y, x] != 0:
        return False
    return legal(occ, 0, x, y, net, vrad) and legal(occ, 1, x, y, net, vrad)


@njit(cache=True)
def astar(occ, novia, thru, target, tboxes, src, net, rad, vrad, via_cost, lcost, gs, par, stamp_id, stamp,
          trk, soft_cost):
    """Multi-source A*. Returns the index of the reached target cell or -1."""
    ny, nx = occ.shape[1], occ.shape[2]
    plane = ny * nx
    heap = [(0.0, 0)]
    heap.pop()
    nb = tboxes.shape[0]
    for i in range(src.shape[0]):
        s = src[i]
        gs[s] = 0.0
        par[s] = -1
        stamp[s] = stamp_id
        heapq.heappush(heap, (0.0, s))
    DX = (1, -1, 0, 0, 1, 1, -1, -1)
    DY = (0, 0, 1, -1, 1, -1, 1, -1)
    while len(heap) > 0:
        f, cur = heapq.heappop(heap)
        L = cur // plane
        rem = cur - L * plane
        y = rem // nx
        x = rem - y * nx
        gcur = gs[cur]
        if target[L, y, x] != 0:
            return cur
        # heuristic recomputed lazily: skip stale entries
        hbest = 1e18
        for b in range(nb):
            ddx = max(tboxes[b, 0] - x, 0, x - tboxes[b, 1])
            ddy = max(tboxes[b, 2] - y, 0, y - tboxes[b, 3])
            hh = max(ddx, ddy) + 0.4142 * min(ddx, ddy)
            if hh < hbest:
                hbest = hh
        if f > gcur + hbest + 1e-6:
            continue
        for k in range(8):
            x2 = x + DX[k]
            y2 = y + DY[k]
            if x2 < 0 or y2 < 0 or x2 >= nx or y2 >= ny:
                continue
            if not legal(occ, L, x2, y2, net, rad):
                continue
            step = 1.0 if k < 4 else 1.41421356
            g2 = gcur + step * lcost[L]
            if soft_cost > 0.0:
                tk = trk[L, y2, x2]
                if tk != 0 and tk != net:
                    g2 += soft_cost
            n = L * plane + y2 * nx + x2
            if stamp[n] != stamp_id or g2 < gs[n] - 1e-9:
                stamp[n] = stamp_id
                gs[n] = g2
                par[n] = cur
                hb = 1e18
                for b in range(nb):
                    ddx = max(tboxes[b, 0] - x2, 0, x2 - tboxes[b, 1])
                    ddy = max(tboxes[b, 2] - y2, 0, y2 - tboxes[b, 3])
                    hh = max(ddx, ddy) + 0.4142 * min(ddx, ddy)
                    if hh < hb:
                        hb = hh
                heapq.heappush(heap, (g2 + hb, n))
        # layer change
        L2 = 1 - L
        cost = -1.0
        if thru[y, x] == net:
            cost = 0.0
        elif via_ok(occ, novia, x, y, net, vrad) and legal(occ, L2, x, y, net, rad):
            cost = via_cost
        if cost >= 0.0:
            n = L2 * plane + y * nx + x
            g2 = gcur + cost
            if soft_cost > 0.0 and cost > 0.0:
                for LL in range(2):
                    tk = trk[LL, y, x]
                    if tk != 0 and tk != net:
                        g2 += soft_cost * 8
            if stamp[n] != stamp_id or g2 < gs[n] - 1e-9:
                stamp[n] = stamp_id
                gs[n] = g2
                par[n] = cur
                heapq.heappush(heap, (g2 + hbest, n))
    return -1


@njit(cache=True)
def line_ok(occ, L, x0, y0, x1, y1, net, rad):
    """Straight or 45-degree run between two cells."""
    dx = x1 - x0
    dy = y1 - y0
    n = max(abs(dx), abs(dy))
    sx = 0 if dx == 0 else (1 if dx > 0 else -1)
    sy = 0 if dy == 0 else (1 if dy > 0 else -1)
    for i in range(n + 1):
        if not legal(occ, L, x0 + sx * i, y0 + sy * i, net, rad):
            return False
    return True


@njit(cache=True)
def elbow(occ, L, x0, y0, x1, y1, net, rad, diag_first):
    """Octile connection p0 -> p1 with one bend. Returns (ok, bx, by)."""
    dx = x1 - x0
    dy = y1 - y0
    d = min(abs(dx), abs(dy))
    sx = 0 if dx == 0 else (1 if dx > 0 else -1)
    sy = 0 if dy == 0 else (1 if dy > 0 else -1)
    if diag_first:
        bx = x0 + sx * d
        by = y0 + sy * d
    else:
        bx = x1 - sx * d
        by = y1 - sy * d
    ok = line_ok(occ, L, x0, y0, bx, by, net, rad) and line_ok(occ, L, bx, by, x1, y1, net, rad)
    return ok, bx, by


def simplify(occ, L, pts, net, rad):
    """Greedy string-pulling of a same-layer cell path into few 45-degree segments."""
    out = [pts[0]]
    i = 0
    n = len(pts)
    while i < n - 1:
        j = n - 1
        best = None
        while j > i + 1:
            x0, y0 = pts[i]
            x1, y1 = pts[j]
            for df in (True, False):
                ok, bx, by = elbow(occ, L, x0, y0, x1, y1, net, rad, df)
                if ok:
                    best = (j, bx, by)
                    break
            if best:
                break
            j = i + 1 + (j - i - 1) * 2 // 3 if j - i > 3 else j - 1
        if best is None:
            out.append(pts[i + 1])
            i += 1
        else:
            j, bx, by = best
            if (bx, by) != pts[i] and (bx, by) != pts[j]:
                out.append((bx, by))
            out.append(pts[j])
            i = j
    # merge collinear
    res = [out[0]]
    for k in range(1, len(out)):
        if len(res) >= 2:
            ax, ay = res[-2]
            bx, by = res[-1]
            cx, cy = out[k]
            if (bx - ax) * (cy - by) == (by - ay) * (cx - bx) and (bx - ax) * (cx - bx) + (by - ay) * (cy - by) > 0:
                res[-1] = out[k]
                continue
        if out[k] != res[-1]:
            res.append(out[k])
    return res


@njit(cache=True)
def stamp_trk(trk, L, ax, ay, bx, by, infl, net, g):
    """Record which routed net occupies each cell (first writer wins)."""
    ny, nx = trk.shape[1], trk.shape[2]
    ix0 = max(0, int(math.floor((min(ax, bx) - infl) / g)))
    ix1 = min(nx - 1, int(math.ceil((max(ax, bx) + infl) / g)))
    iy0 = max(0, int(math.floor((min(ay, by) - infl) / g)))
    iy1 = min(ny - 1, int(math.ceil((max(ay, by) + infl) / g)))
    vx, vy = bx - ax, by - ay
    l2 = vx * vx + vy * vy
    for iy in range(iy0, iy1 + 1):
        py = iy * g
        for ix in range(ix0, ix1 + 1):
            px = ix * g
            t = 0.0
            if l2 > 0:
                t = min(1.0, max(0.0, ((px - ax) * vx + (py - ay) * vy) / l2))
            dx = px - (ax + t * vx)
            dy = py - (ay + t * vy)
            if dx * dx + dy * dy <= infl * infl + 1e-9 and trk[L, iy, ix] == 0:
                trk[L, iy, ix] = net


class Router:
    def __init__(self, data):
        self.d = data
        self.W, self.H = data["W"], data["H"]
        self.nx = int(round(self.W / G)) + 1
        self.ny = int(round(self.H / G)) + 1
        names = sorted({p["net"] for p in data["pads"] if p["net"]})
        self.netid = {n: i + 1 for i, n in enumerate(names)}
        self.power = set(data["power"])
        size = 2 * self.ny * self.nx
        self.plane = self.ny * self.nx
        self.gs = np.zeros(size, np.float64)
        self.par = np.zeros(size, np.int32)
        self.stamp = np.zeros(size, np.int32)
        self.stamp_id = 0
        self.target = np.zeros((2, self.ny, self.nx), np.uint8)
        self.routes = {}
        self.scratch = np.zeros((2, self.ny, self.nx), np.int16)
        self.base()
        self.bynet = {}
        for i, p in enumerate(data["pads"]):
            if p["net"] and i in self.padcells:
                self.bynet.setdefault(p["net"], []).append(i)
        # fixed copper (e.g. USB-C D+/D- jumpers): stamp it, and treat its pads as one already-joined group
        self.group = {}
        self.fixcells = {}
        idx = {(p["ref"], p["num"]): i for i, p in enumerate(data["pads"])}
        for g in data.get("fixed", []):
            members = [idx[tuple(rn)] for rn in g["pads"]]
            net = self.netid[g["net"]]
            cells = []
            for sg in g["segs"]:
                stamp_seg(self.occ0, sg["layer"], sg["x1"], sg["y1"], sg["x2"], sg["y2"],
                          sg["w"] / 2 + CLEAR + HW_SIG, net, G)
                n = int(round(max(abs(sg["x2"] - sg["x1"]), abs(sg["y2"] - sg["y1"])) / G))
                for k in range(n + 1):
                    t = k / max(n, 1)
                    cells.append((sg["layer"], int(round((sg["x1"] + t * (sg["x2"] - sg["x1"])) / G)),
                                  int(round((sg["y1"] + t * (sg["y2"] - sg["y1"])) / G))))
            for m in members:
                self.group[m] = members
                self.fixcells[m] = cells
        self.rebuild()

    def base(self):
        d = self.d
        occ = np.zeros((2, self.ny, self.nx), np.int16)
        novia = np.zeros((self.ny, self.nx), np.uint8)
        thru = np.zeros((self.ny, self.nx), np.int16)
        infl = CLEAR + HW_SIG
        e = int(EDGE / G)
        for L in (0, 1):
            occ[L, :e, :] = BLOCK
            occ[L, -e:, :] = BLOCK
            occ[L, :, :e] = BLOCK
            occ[L, :, -e:] = BLOCK
            a = d["antenna"]
            stamp_rect(occ, L, a[0], a[1], a[2], a[3], HW_SIG, -1, G)
            for cx, cy in ((0, 0), (self.W, 0), (0, self.H), (self.W, self.H)):
                stamp_rect(occ, L, cx - 0.3, cy - 0.3, cx + 0.3, cy + 0.3, 0.6, -1, G)
        for k in d.get("keepouts", []):
            for L, on in ((0, k["top"]), (1, k["bot"])):
                if on:
                    stamp_rect(occ, L, k["x0"], k["y0"], k["x1"], k["y1"], HW_SIG + 0.1, -1, G)
        self.padcells = {}
        for i, p in enumerate(d["pads"]):
            net = self.netid.get(p["net"], -1)
            layers = [L for L, on in ((0, p["top"]), (1, p["bot"])) if on]
            if p["npth"]:
                for L in (0, 1):
                    stamp_rect(occ, L, p["x"], p["y"], p["x"], p["y"], p["drill"] / 2 + 0.3 + HW_SIG, -1, G)
                continue
            for L in layers:
                if p["circle"]:
                    stamp_rect(occ, L, p["x"], p["y"], p["x"], p["y"], p["r"] + infl, net, G)
                else:
                    stamp_rect(occ, L, p["x0"], p["y0"], p["x1"], p["y1"], infl, net, G)
            x0, x1, y0, y1 = p["x0"], p["x1"], p["y0"], p["y1"]
            sh = min(0.1, (x1 - x0) / 2 - 0.026, (y1 - y0) / 2 - 0.026)
            ix0, ix1 = int(math.ceil((x0 + sh) / G - 1e-6)), int(math.floor((x1 - sh) / G + 1e-6))
            iy0, iy1 = int(math.ceil((y0 + sh) / G - 1e-6)), int(math.floor((y1 - sh) / G + 1e-6))
            cells = []
            for iy in range(iy0, iy1 + 1):
                for ix in range(ix0, ix1 + 1):
                    if p["circle"] and (ix * G - p["x"]) ** 2 + (iy * G - p["y"]) ** 2 > (p["r"] - 0.1) ** 2:
                        continue
                    if not p["circle"] and not p["smd"]:
                        rr = min(x1 - x0, y1 - y0) / 2
                        hx, hy = (x1 - x0) / 2 - rr, (y1 - y0) / 2 - rr
                        ddx = max(abs(ix * G - p["x"]) - hx, 0.0)
                        ddy = max(abs(iy * G - p["y"]) - hy, 0.0)
                        if ddx * ddx + ddy * ddy > (rr - 0.15) ** 2:
                            continue
                    cells.append((ix, iy))
            if not cells:
                cells = [(int(round(p["x"] / G)), int(round(p["y"] / G)))]
            self.padcells[i] = (layers, cells)
            jx0, jx1 = int(math.floor((x0 - 0.15) / G)), int(math.ceil((x1 + 0.15) / G))
            jy0, jy1 = int(math.floor((y0 - 0.15) / G)), int(math.ceil((y1 + 0.15) / G))
            if len(layers) == 2 and net > 0:
                for ix, iy in cells:
                    thru[iy, ix] = net
            novia[max(0, jy0):jy1 + 1, max(0, jx0):jx1 + 1] = 1
        self.occ0, self.novia, self.thru = occ, novia, thru

    # -- occupancy bookkeeping ------------------------------------------------
    def stamp_route(self, occ, trk, name, segs, vias):
        net = self.netid[name]
        for s in segs:
            infl = s["w"] / 2 + CLEAR + HW_SIG
            if occ is not None:
                stamp_seg(occ, s["layer"], s["x1"], s["y1"], s["x2"], s["y2"], infl, net, G)
            stamp_trk(trk, s["layer"], s["x1"], s["y1"], s["x2"], s["y2"], infl, net, G)
        for v in vias:
            for L in (0, 1):
                if occ is not None:
                    stamp_rect(occ, L, v["x"], v["y"], v["x"], v["y"], VIA_R + CLEAR + HW_SIG, net, G)
                stamp_trk(trk, L, v["x"], v["y"], v["x"], v["y"], VIA_R + CLEAR + HW_SIG, net, G)

    def rebuild(self):
        self.occ = self.occ0.copy()
        self.trk = np.zeros((2, self.ny, self.nx), np.int16)
        for name, (segs, vias) in self.routes.items():
            self.stamp_route(self.occ, self.trk, name, segs, vias)

    # -- routing one net ------------------------------------------------------
    def tree(self, name, occ, soft):
        """Route every pad of a net as a tree. Returns (segs, vias, failures, cells_used)."""
        d = self.d
        pads = self.bynet[name]
        net = self.netid[name]
        pwr = name in self.power
        rad = 1 if pwr else 0
        width = W_PWR if pwr else W_SIG
        vrad = int(round((VIA_R - HW_SIG) / G))
        # optional wide first connection (e.g. regulator -> module on +3V3); the rest of the net is normal width
        trunk = d.get("trunks", {}).get(name) if not soft else None
        tpads = None
        if trunk:
            idx = {(d["pads"][i]["ref"], d["pads"][i]["num"]): i for i in pads}
            tpads = (idx[tuple(trunk[0])], idx[tuple(trunk[1])])
            base_rad, base_width = rad, width
            width = trunk[2]
            rad = int(round((width / 2 - HW_SIG) / G))
        lcost = np.array([1.0, 1.0], np.float64)
        plane, nx = self.plane, self.nx
        target = self.target
        cx = np.array([d["pads"][i]["x"] for i in pads])
        cy = np.array([d["pads"][i]["y"] for i in pads])
        start = int(np.argmin((cx - cx.mean()) ** 2 + (cy - cy.mean()) ** 2))
        if tpads:
            start = pads.index(tpads[0])
        connected = set()
        src = set()

        def join(i):
            for m in self.group.get(i, [i]):
                connected.add(m)
                for L in self.padcells[m][0]:
                    for ix, iy in self.padcells[m][1]:
                        src.add(L * plane + iy * nx + ix)
            for L, ix, iy in self.fixcells.get(i, []):
                src.add(L * plane + iy * nx + ix)
        join(pads[start])
        remaining = [i for i in pads if i not in connected]
        segs, vias, fails, used = [], [], [], []
        while remaining:
            target[:] = 0
            boxes, owner = [], {}
            if tpads and len(connected) > 1:
                rad, width = base_rad, base_width
            for i in ([tpads[1]] if tpads and len(connected) == 1 else remaining):
                layers, cells = self.padcells[i]
                xs = [c[0] for c in cells]
                ys = [c[1] for c in cells]
                boxes.append((min(xs), max(xs), min(ys), max(ys)))
                for L in layers:
                    for ix, iy in cells:
                        target[L, iy, ix] = 1
                        owner[(L, ix, iy)] = i
            if len(boxes) > 6:
                boxes = [(0, self.nx, 0, self.ny)]
            self.stamp_id += 1
            end = astar(occ, self.novia, self.thru, target, np.array(boxes, np.int64),
                        np.array(sorted(src), np.int64), net, rad, vrad, VIA_COST, lcost, self.gs, self.par,
                        self.stamp_id, self.stamp, self.trk, 20.0 if soft else 0.0)
            if end < 0:
                for i in remaining:
                    j = min(connected, key=lambda c: (d["pads"][c]["x"] - d["pads"][i]["x"]) ** 2 +
                            (d["pads"][c]["y"] - d["pads"][i]["y"]) ** 2)
                    fails.append(dict(net=name, x1=d["pads"][i]["x"], y1=d["pads"][i]["y"],
                                      x2=d["pads"][j]["x"], y2=d["pads"][j]["y"],
                                      pad="%s.%s" % (d["pads"][i]["ref"], d["pads"][i]["num"])))
                break
            path = []
            c = int(end)
            while c >= 0:
                L = c // plane
                rem = c - L * plane
                path.append((L, rem % nx, rem // nx))
                c = int(self.par[c])
            hit = owner[path[0]]
            join(hit)
            remaining = [i for i in remaining if i not in connected]
            path.reverse()
            used.extend(path)
            runs, cur = [], [path[0]]
            for q in path[1:]:
                if q[0] != cur[-1][0]:
                    runs.append(cur)
                    if self.thru[q[2], q[1]] != net:
                        vias.append(dict(net=name, x=q[1] * G, y=q[2] * G))
                        for L in (0, 1):
                            stamp_rect(occ, L, q[1] * G, q[2] * G, q[1] * G, q[2] * G, VIA_R + CLEAR + HW_SIG, net, G)
                    cur = [q]
                else:
                    cur.append(q)
            runs.append(cur)
            for run in runs:
                L = run[0][0]
                pts = [(q[1], q[2]) for q in run]
                if not soft:
                    pts = simplify(occ, L, pts, net, rad)
                for a, b in zip(pts[:-1], pts[1:]):
                    seg = dict(net=name, layer=L, w=width, x1=a[0] * G, y1=a[1] * G, x2=b[0] * G, y2=b[1] * G)
                    segs.append(seg)
                    stamp_seg(occ, L, seg["x1"], seg["y1"], seg["x2"], seg["y2"], width / 2 + CLEAR + HW_SIG, net, G)
                    n = max(abs(b[0] - a[0]), abs(b[1] - a[1]))
                    sx = (b[0] > a[0]) - (b[0] < a[0])
                    sy = (b[1] > a[1]) - (b[1] < a[1])
                    for k in range(n + 1):
                        src.add(L * plane + (a[1] + sy * k) * nx + a[0] + sx * k)
        return segs, vias, fails, used

    def route_net(self, name, partial=False):
        segs, vias, fails, _ = self.tree(name, self.occ, False)
        if fails and not partial:
            self.rebuild()          # drop the partial copper of this net
            return fails
        self.routes[name] = (segs, vias)
        self.stamp_route(None, self.trk, name, segs, vias)
        return fails

    def blockers(self, name):
        """Route the net over pads only, paying a penalty to cross routed nets; return the nets crossed."""
        occ = self.occ0.copy()
        for n in PROTECTED:
            if n in self.routes and n != name:
                self.stamp_route(occ, self.scratch, n, *self.routes[n])
        _, _, fails, used = self.tree(name, occ, True)
        if fails:
            occ = self.occ0.copy()
            _, _, fails, used = self.tree(name, occ, True)
        ids = {v: k for k, v in self.netid.items()}
        net = self.netid[name]
        out = set()
        for L, x, y in used:
            for dy in (-3, 0, 3):
                for dx in (-3, 0, 3):
                    yy, xx = y + dy, x + dx
                    if 0 <= yy < self.ny and 0 <= xx < self.nx:
                        t = int(self.trk[L, yy, xx])
                        if t and t != net:
                            out.add(ids[t])
        return out, fails


def net_span(d, name):
    xs = [p["x"] for p in d["pads"] if p["net"] == name]
    ys = [p["y"] for p in d["pads"] if p["net"] == name]
    return (max(xs) - min(xs)) + (max(ys) - min(ys))


def main():
    d = json.load(open(os.path.join(HERE, "route_in.json")))
    r = Router(d)
    nets = [n for n, pads in r.bynet.items() if len(pads) >= 2 and n != "GND"]
    first = [n for n in ("/USB_DP", "/USB_DM", "+3V3", "/VBUS", "/VBAT", "/VSYS", "/BAT_N") if n in nets]
    rest = sorted([n for n in nets if n not in first], key=lambda n: net_span(d, n))
    queue = first + rest + ["GND"]
    rips = {}
    failed = {}
    t0 = time.time()
    steps = 0
    while queue and steps < 600:
        steps += 1
        name = queue.pop(0)
        if name == "GND":
            gfail = r.route_net(name, partial=True)
            if gfail:
                failed[name] = gfail
            continue
        fails = r.route_net(name)
        if not fails:
            failed.pop(name, None)
            continue
        if rips.get(name, 0) >= 5:
            failed[name] = fails
            print("  giving up on", name, flush=True)
            continue
        rips[name] = rips.get(name, 0) + 1
        blk, hard = r.blockers(name)
        if hard:
            failed[name] = fails
            print("  %s has no path even on an empty board (%s)" % (name, hard[0]["pad"]), flush=True)
            continue
        if not blk:
            failed[name] = fails
            continue
        for b in blk:
            r.routes.pop(b, None)
        r.rebuild()
        print("  [%3.0fs] %s blocked -> ripped %s" % (time.time() - t0, name, sorted(blk)), flush=True)
        again = r.route_net(name)
        if again:
            failed[name] = again
        else:
            failed.pop(name, None)
        back = sorted(blk - {"GND"}, key=lambda n: net_span(d, n))
        queue = [n for n in queue if n not in blk]
        queue = back + ([name] if again else []) + queue
        if "GND" in blk or "GND" in queue:
            queue = [n for n in queue if n != "GND"] + ["GND"]
    segs = [s for sg, _ in r.routes.values() for s in sg]
    vias = [v for _, vs in r.routes.values() for v in vs]
    fl = [f for n in failed if n not in r.routes or n == "GND" for f in failed[n]]
    missing = [n for n in nets if n not in r.routes]
    json.dump(dict(segments=segs, vias=vias, failed=fl), open(os.path.join(HERE, "route_out.json"), "w"))
    print("done in %.0fs: %d segments, %d vias, unrouted nets: %s" % (time.time() - t0, len(segs), len(vias), missing))
    for f in fl:
        print("UNROUTED", f["net"], f["pad"])


if __name__ == "__main__":
    main()
