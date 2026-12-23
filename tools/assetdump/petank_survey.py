# Where the game places its Petanks: each level's flee points (position, links, which one is the end) and
# how far the end is from the Petank base. Input: `assetdump findin <FleePoint|PetankBase|EnemyWorld_Petank>
# <package list>` output, joined (JSON lines).
#   python tools/assetdump/petank_survey.py assets/petanks/placed.jsonl [level: print its points for a test]
import json
import math
import sys

root, points, others = {}, {}, []
for line in open(sys.argv[1], encoding="utf-8"):
    d = json.loads(line)
    e = d["export"]
    level = d["package"].split("/Levels/")[1].split("/_Gen")[0].split("/")[-1].replace(".umap", "")
    p = e.get("Properties") or {}
    v = p.get("RelativeLocation")
    if v and max(abs(v["X"]), abs(v["Y"])) > root.get((level, e.get("Outer")), (0, (0, 0, 0)))[0]:
        # The root is the one component placed in the world; the rest sit within a few metres of it.
        root[(level, e.get("Outer"))] = (max(abs(v["X"]), abs(v["Y"])), (v["X"], v["Y"], v["Z"]))
    if e["Type"] == "BP_FleePoint_C":
        links = [x["ObjectName"].split(".")[-1].rstrip("'") for k, l in p.items() if k.startswith("Linked") for x in l if x]
        points[(level, e["Name"])] = (links, any(k.startswith("IsEnd") and x for k, x in p.items()))
    elif e["Type"].startswith(("BP_PetankBase", "BP_EnemyWorld_Petank")):
        others.append((level, e["Type"], e["Name"]))
at = lambda k: root[k][1] if k in root else None
for level in sorted({k[0] for k in points}):
    own = {k[1]: at(k) for k in points if k[0] == level}
    if len(sys.argv) > 2:
        if level == sys.argv[2]:
            order = {n: i for i, n in enumerate(own)}
            for n, c in own.items():
                links, end = points[(level, n)]
                print("{{%.0f, %.0f, %.0f}, {%s}, %s}," % (*c, ", ".join(str(order[x]) for x in links), str(end).lower()))
        continue
    bases = [at((l, n)) for l, t, n in others if l == level and "Base" in t]
    pets = [(t, at((l, n))) for l, t, n in others if l == level and "Enemy" in t]
    legs = [math.dist(own[a], own[b]) for a in own for b in points[(level, a)][0]]
    print(level, "legs %.0f-%.0f cm" % (min(legs), max(legs)))
    for n, c in own.items():
        if points[(level, n)][1]:
            print("  end point", round(min(math.dist(c, b) for b in bases)), "cm from its base")
    for t, c in pets:
        print("  %s starts %.0f cm from its nearest point" % (t, min(math.dist(c, x) for x in own.values())))
