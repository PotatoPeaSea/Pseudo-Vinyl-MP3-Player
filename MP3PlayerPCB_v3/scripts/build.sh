#!/usr/bin/env bash
# Regenerate schematic, board and routing from scripts/design.py.
# Needs KiCad 10 and a Python with numpy + numba (set ROUTER_PY).
set -e
cd "$(dirname "$0")/.."
KPY="${KICAD_PY:-/c/Program Files/KiCad/10.0/bin/python.exe}"
RPY="${ROUTER_PY:-python}"
python scripts/gen_sch.py
"$KPY" scripts/gen_pcb.py            # placement + scripts/route_in.json
"$RPY" scripts/route.py              # scripts/route_out.json
"$KPY" scripts/gen_pcb.py --routes   # board with tracks and pours
