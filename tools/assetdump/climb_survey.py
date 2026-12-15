# Climbing walls in the game's levels, from `assetdump findin Holds <packages>` output (JSON lines):
# each wall (a connected set of BP_Holds) with its holds, bottoms, tops, branch points and dead ends.
#   python tools/assetdump/climb_survey.py holds.jsonl
import json
import re
import sys
from collections import defaultdict

holds = {}          # (level, name) -> {top, bottom, links, pos}
roots = {}          # (level, hold name) -> location of its root component
for line in open(sys.argv[1], encoding="utf-8"):
    try:
        d = json.loads(line)
    except Exception:
        continue
    e = d["export"]
    m = re.search(r"Levels/[^/]+/([^/]+)/", d["package"])
    level = m.group(1) if m else d["package"]
    p = e.get("Properties") or {}
    if "BP_Holds" in (e.get("Type") or ""):
        links = []
        for k, v in p.items():
            if k.startswith("LinkedHolds") and isinstance(v, list):
                for ref in v:
                    if ref and "ObjectName" in ref:
                        links.append(ref["ObjectName"].split(".")[-1].rstrip("'"))
        top = any(k.startswith("IsTopHold") and v for k, v in p.items())
        bottom = any(k.startswith("IsBottomHold") and v for k, v in p.items())
        holds[(level, e["Name"])] = {"top": top, "bottom": bottom, "links": links}
    elif e.get("Name") == "Scene" and "RelativeLocation" in p:
        loc = p["RelativeLocation"]
        roots[(level, e.get("Outer"))] = (loc.get("X", 0), loc.get("Y", 0), loc.get("Z", 0))

adj = defaultdict(set)
for (level, name), h in holds.items():
    h["pos"] = roots.get((level, name))
    for other in h["links"]:
        if (level, other) in holds:
            adj[(level, name)].add((level, other))
            adj[(level, other)].add((level, name))

seen = set()
walls = []
for k in holds:
    if k in seen:
        continue
    stack, comp = [k], []
    seen.add(k)
    while stack:
        c = stack.pop()
        comp.append(c)
        for n in adj[c]:
            if n not in seen:
                seen.add(n)
                stack.append(n)
    walls.append(comp)

kinds = defaultdict(int)
for comp in sorted(walls, key=lambda c: (c[0][0], -len(c))):
    level = comp[0][0]
    tops = [c for c in comp if holds[c]["top"]]
    bottoms = [c for c in comp if holds[c]["bottom"]]
    branches = [c for c in comp if len(adj[c]) >= 3]
    dead = [c for c in comp if len(adj[c]) <= 1 and not holds[c]["top"] and not holds[c]["bottom"]]
    zs = [holds[c]["pos"][2] for c in comp if holds[c]["pos"]]
    span = f"{min(zs):.0f}..{max(zs):.0f} ({(max(zs) - min(zs)) / 100:.1f} m)" if zs else "?"
    first = holds[comp[0]]["pos"]
    where = f"{first[0]:.0f} {first[1]:.0f}" if first else "?"
    kind = "simple"
    if len(tops) > 1 or len(bottoms) > 1:
        kind = "several ends"
    if branches:
        kind += " + branches"
    if dead:
        kind += " + dead ends"
    if not tops or not bottoms:
        kind += " + missing end"
    kinds[kind] += 1
    print(f"{level:40s} {len(comp):3d} holds, {len(bottoms)} bottom, {len(tops)} top, {len(branches)} branch, {len(dead)} dead end; "
          f"height {span}; at {where}: {kind}")
print()
for k, n in sorted(kinds.items(), key=lambda x: -x[1]):
    print(f"{n:4d} walls: {k}")
