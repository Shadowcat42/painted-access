"""Finds hits an enemy times with a Blueprint timeline: event keys on the timeline's own tracks.

    python timeline_hits.py <folder of dumped enemy assets> <out.json> [extra Blueprint .json ...]

The Potier's pots shoot this way: no level sequence and no montage, only a timeline component whose
event tracks call the hit. Each event of each timeline is followed as script_hits.py follows a script,
from the key's time on.
A key's time is on the timeline's clock; Delays after it run on the game's, so they are scaled by the
play rate the script sets.
Output: {class: {timeline: {"rate": play rate, "hits": [[seconds, kind, property that must be set or ""]]}}}
"""
import glob
import json
import os
import re
import sys
from concurrent.futures import ProcessPoolExecutor

import hit_times as h
import script_hits as s

GATE = re.compile(r"pop flow if not \(self\.(\w+)\)$")


def load(path):
    """(class, {timeline: [(event function, seconds)]}) of one Blueprint, its own timelines only."""
    with open(path, encoding="utf-8") as f:
        text = f.read()
    if "TimelineTemplate" not in text:
        return None
    exports = json.loads(text)
    curves = {o["Name"]: o for o in exports if "Curve" in o["Type"]}
    cls = next((o["Name"] for o in exports if o["Type"].endswith("GeneratedClass")), None)
    out = {}
    for o in exports:
        if o["Type"] != "TimelineTemplate":
            continue
        p = o["Properties"]
        events = []
        for track in p.get("EventTracks") or []:
            curve = curves.get(str((track.get("CurveKeys") or {}).get("ObjectName")).split(":")[-1].split(".")[-1].strip("'"))
            keys = (((curve or {}).get("Properties") or {}).get("FloatCurve") or {}).get("Keys") or []
            events += [(track["FunctionName"], round(k["Time"], 4)) for k in keys]
        if events:
            out[str(p.get("VariableName") or o["Name"].removesuffix("_Template"))] = events
    return (cls, out) if cls and out else None


def gate(fns, func):
    """The enemy's property an event checks before anything else, doing nothing without it, or ""."""
    code = fns.get(func, [])
    if code and (m := re.search(r"(ExecuteUbergraph_\w+)\((\d+)", code[0][1])):
        name, at = m[1], int(m[2])
        index = h.index_of(fns, name)
        i = index.get(at)
        while i is not None and i < len(fns[name]):
            line = fns[name][i][1]
            if m := re.match(r"goto (\d+)$", line):
                i = index.get(int(m[1]))
                continue
            m = GATE.match(line)
            return m[1] if m else ""
    return ""


def one_class(job):
    cls, chain, timelines = job
    fns = {}
    for own in chain:
        params = fns.get(h.PARMS, {}) | own.get(h.PARMS, {})
        fns.update(own)
        fns[h.PARMS] = params
    code = dict(fns)
    code["#index"] = {}
    result = {}
    for timeline, events in timelines.items():
        hits = {}
        rates = {float(m[1]) for name, body in fns.items() if name != h.PARMS for _, line in body
                 if (m := re.search(rf"\b{re.escape(timeline)}\.SetPlayRate\(([\d.]+)\)", line))}
        if len(rates) > 1:
            raise SystemExit(f"{cls} {timeline}: several play rates {rates}")
        rate = rates.pop() if rates else 1.0
        for func, at in events:
            found = set()
            s.walk(code, func, 0, at, set(), found, set(), {}, (timeline, 0.0))
            for name, t, kind in found:
                if name == timeline and t <= at + 3:  # later, it's what the enemy does next
                    hits[(round(at + (t - at) * rate, 4), kind)] = gate(code, func)
        if hits:
            result[timeline] = {"rate": rate, "hits": [[t, kind, need] for (t, kind), need in sorted(hits.items())]}
    return cls, result


def main():
    root, out = sys.argv[1], sys.argv[2]
    skip = ("SEQ_", "hit_times", "script_hits", "effect_hits", "timeline_hits")
    bps = [p for p in glob.glob(os.path.join(root, "**", "*.json"), recursive=True)
           if not os.path.basename(p).startswith(skip)] + sys.argv[3:]
    with ProcessPoolExecutor(6) as ex:
        own = {n: (sup, f) for n, sup, f in filter(None, ex.map(h.load_bp, bps, chunksize=8))}
        tls = dict(filter(None, ex.map(load, bps, chunksize=8)))
        jobs = []
        for cls in own:
            chain, c = [], cls
            while c in own and c not in chain:
                chain.append(c)
                c = own[c][0]
            mine = {}
            for c in reversed(chain):
                mine |= tls.get(c, {})
            if s.BASE in chain[1:] and mine:
                jobs.append((cls, [own[c][1] for c in reversed(chain)], mine))
        found = {cls: r for cls, r in ex.map(one_class, jobs) if r}
    with open(out, "w", encoding="utf-8") as f:
        json.dump(dict(sorted(found.items())), f, indent=1)
    for cls, r in sorted(found.items()):
        for timeline, row in r.items():
            print(cls, timeline, row)
    print(len(jobs), "enemies with timelines,", len(found), "with hits")


if __name__ == "__main__":
    main()
