"""Quick placement/routing preview: python scripts/preview.py out.png [x0 y0 x1 y1]"""
import json, os, sys
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.patches import Rectangle, Circle
H = os.path.dirname(os.path.abspath(__file__))
d = json.load(open(os.path.join(H, "route_in.json")))
r = json.load(open(os.path.join(H, "route_out.json"))) if os.path.exists(os.path.join(H, "route_out.json")) and "--noroutes" not in sys.argv else None
args = [a for a in sys.argv[1:] if not a.startswith("--")]
box = [float(v) for v in args[1:5]] if len(args) >= 5 else [-1, -1, d["W"] + 1, d["H"] + 1]
fig, ax = plt.subplots(figsize=(20, 20 * (box[3] - box[1]) / (box[2] - box[0])))
ax.add_patch(Rectangle((0, 0), d["W"], d["H"], fill=False, ec="k", lw=1.5))
for ref, x0, y0, x1, y1 in d["courtyards"]:
    ax.add_patch(Rectangle((x0, y0), x1 - x0, y1 - y0, fill=False, ec="m", lw=0.6))
    if box[0] <= (x0 + x1) / 2 <= box[2] and box[1] <= (y0 + y1) / 2 <= box[3]:
        ax.text((x0 + x1) / 2, y0 + 0.1, ref, fontsize=7, ha="center", va="top", color="m")
small = (box[2] - box[0]) < 40
for p in d["pads"]:
    c = "#c33" if p["top"] and not p["bot"] else ("#36c" if p["bot"] and not p["top"] else "#b90")
    if p["npth"]:
        ax.add_patch(Circle((p["x"], p["y"]), p["drill"] / 2, fc="k"))
    elif p["circle"]:
        ax.add_patch(Circle((p["x"], p["y"]), p["r"], fc=c, alpha=0.6))
    else:
        ax.add_patch(Rectangle((p["x0"], p["y0"]), p["x1"] - p["x0"], p["y1"] - p["y0"], fc=c, alpha=0.6))
    if small and p["net"] and not p["net"].startswith("unconn") and box[0] <= p["x"] <= box[2] and box[1] <= p["y"] <= box[3]:
        ax.text(p["x"], p["y"], p["net"].lstrip("/"), fontsize=4.5, ha="center", va="center")
if r:
    for s in r["segments"]:
        ax.plot([s["x1"], s["x2"]], [s["y1"], s["y2"]], color="#d22" if s["layer"] == 0 else "#22d", lw=s["w"] * (1500 / (box[2] - box[0])) * 0.6, alpha=0.6, solid_capstyle="round")
    for v in r["vias"]:
        ax.add_patch(Circle((v["x"], v["y"]), 0.3, fc="#2a2", ec="k", lw=0.3))
    for f in r.get("failed", []):
        ax.plot([f["x1"], f["x2"]], [f["y1"], f["y2"]], "g--", lw=1.5)
ax.set_xlim(box[0], box[2]); ax.set_ylim(box[3], box[1]); ax.set_aspect("equal"); ax.grid(True, lw=0.2)
import numpy as np
ax.set_xticks(np.arange(int(box[0]), box[2], 2 if not small else 1)); ax.set_yticks(np.arange(int(box[1]), box[3], 2 if not small else 1))
plt.tight_layout(); plt.savefig(args[0], dpi=95)
