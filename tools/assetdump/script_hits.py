"""Finds hits an enemy's script times itself: an animation montage starts, then Delays, then the hit.

    python script_hits.py <folder of dumped enemy assets> <out.json> [extra Blueprint .json ...]

Attacks in level sequences are hit_times.py's job. Here the script plays a generic sequence (or none)
and counts down with Delay nodes, as Volester does. Every event of every battle Blueprint is followed;
a hit is listed under the last montage or level sequence started before it on that path, with its Delays from then on and
any SetGlobalTimeDilation on the way (slow motion the script makes itself).
Output: {class: {montage or sequence: {"hits": [[seconds, kind]], "speeds": [[seconds, game speed]]}}}
"""
import functools
import glob
import json
import os
import re
import sys
from concurrent.futures import ProcessPoolExecutor

import hit_times as h

DELAY = re.compile(r"(?:^|\.)(?:Retriggerable)?Delay\(\w+, (.+?), \{skip(\d+)")
BASE = "BP_jRPG_Character_Battle_Base_C"  # what every battle enemy derives from
HIT = re.compile(r"(?:PerformStandardHit(?:OnCharacter)?|\bReceiveDamage|\bDealDamages)\(")
MONTAGE = re.compile(r"(?:PlayAnimMontage|Montage_Play|CreateProxyObjectForPlayMontage)\((.*)")


USEFUL = re.compile("|".join((HIT.pattern, MONTAGE.pattern, r"\.StartSequence\(")))


@functools.lru_cache(None)
def plain(s):
    """Statements that can't matter to a walk: debug texts and results nothing here reads."""
    return bool(re.match(r".*MakeStruct_FormatArgument|\[|Assert\(|Print\w+\(|CallFunc_\w+ = (Format|Conv_\w+|IsValid)\(", s))


def walk(fns, name, entry, t, seen, hits, speeds, env, mont, depth=0):
    """Follows one path. mont: (montage, time it started) or None. Returns mont at the path's end."""
    since = round(t - mont[1], 3) if mont else 0
    key = (name, entry, mont and mont[0], since)
    if key in seen or depth > 12 or name not in fns:
        return mont
    seen.add(key)
    code = fns[name]
    index = h.index_of(fns, name)
    if entry not in index:
        return mont
    env, i = dict(env), index[entry]

    def go(off, t2=None, d=depth, fn=name):
        return walk(fns, fn, off, t if t2 is None else t2, seen, hits, speeds, env, mont, d)

    pending = []
    while i < len(code):
        s = code[i][1]
        i += 1
        if plain(s):
            continue
        if s == "pop flow" or s.startswith("return"):
            break
        if m := re.match(r"goto (\d+)$", s):
            mont = go(int(m[1]))
            break
        if s.startswith("if not (true) goto"):  # a branch left wired to a fixed answer
            continue
        if m := re.match(r"if not \(false\) goto (\d+)$", s):
            mont = go(int(m[1]))
            break
        if m := re.match(r"if not .* goto (\d+)$", s):
            go(int(m[1]))
            continue
        if m := re.match(r"push flow (\d+)$", s):
            pending.append(int(m[1]))
            continue
        if m := DELAY.search(s):
            env["#waits"] = env.get("#waits", 0) + 1
            if env["#waits"] > 40:  # a loop that waits: no attack is this long
                continue
            try:
                go(int(m[2]), t + float(m[1]))
            except ValueError:
                # A length the script works out as it runs: nothing before it can be counted from.
                walk(fns, name, int(m[2]), t, seen, hits, speeds, env, None, depth)
            continue
        if m := MONTAGE.search(s):
            names = [a for a in h.split_args(m[1]) if re.search(r"Montage|^AM_|^ENM_", a)]
            mont = (names[0], t) if names else None
            continue
        if m := re.search(r"'LevelSequence', (\w+)\)", s):
            env["#seq"] = m[1]
        if re.search(r"\.StartSequence\(", s) and env.get("#seq"):
            mont = (env["#seq"], t)
            continue
        if m := re.match(r"([\w. ?]+) = (.+)$", s):
            env[m[1].rsplit(".", 1)[-1]] = h.truth(env, m[2])
        if HIT.search(s):
            if mont:
                hits.add((mont[0], round(t - mont[1], 4), h.hit_kind(env, s)))
            continue
        if m := re.search(r"SetGlobalTimeDilation\(\w+, ([\d.]+)\)", s):
            if mont:
                speeds.add((mont[0], round(t - mont[1], 4), float(m[1])))
            continue
        if m := re.search(r"(ExecuteUbergraph_\w+)\((\d+)", s):
            mont = go(int(m[2]), None, depth + 1, m[1])
            continue
        for c in h.called(s):
            if c in fns and c != name:
                mont = go(0, None, depth + 1, c)
    for off in pending:  # each runs when the path above first waits or ends, in no game time
        go(off)
    return mont


def one_class(job):
    cls, chain = job
    fns = {}
    for own in chain:
        params = fns.get(h.PARMS, {}) | own.get(h.PARMS, {})
        fns.update(own)
        fns[h.PARMS] = params
    hits, speeds = set(), set()
    useful = h.leading_to(fns, USEFUL)
    code = {k: v for k, v in fns.items() if k in useful}
    code["#index"] = {}
    for f in useful:
        if not f.startswith("ExecuteUbergraph"):
            walk(code, f, 0, 0.0, set(), hits, speeds, {}, None)
    return cls, hits, speeds


def main():
    root, out = sys.argv[1], sys.argv[2]
    skip = ("SEQ_", "hit_times", "script_hits", "effect_hits")
    bps = [p for p in glob.glob(os.path.join(root, "**", "*.json"), recursive=True)
           if not os.path.basename(p).startswith(skip)] + sys.argv[3:]
    with ProcessPoolExecutor(6) as ex:
        own = {n: (s, f) for n, s, f in filter(None, ex.map(h.load_bp, bps, chunksize=8))}
        jobs = []
        for cls in own:
            chain, c = [], cls
            while c in own and c not in chain:
                chain.append(c)
                c = own[c][0]
            if BASE in chain[1:]:
                jobs.append((cls, [own[c][1] for c in reversed(chain)]))
        # A variant without scripts of its own does what its parent does.
        with_code = {}
        for cls, chain in jobs:
            with_code.setdefault(tuple(id(f) for f in chain if len(f) > 1), []).append(cls)
        by_class = dict(jobs)
        found = [(cls, hits, speeds) for group, (_, hits, speeds) in
                 zip(with_code.values(), ex.map(one_class, [(g[0], by_class[g[0]]) for g in with_code.values()]))
                 for cls in group]
    result = {}
    for cls, hits, speeds in found:
        for m, t, kind in sorted(hits):
            row = result.setdefault(cls, {}).setdefault(m, {"hits": [], "speeds": []})
            row["hits"].append([t, kind])
        for m, t, v in sorted(speeds):
            if m in result.get(cls, {}):
                result[cls][m]["speeds"].append([t, v])
    json.dump(result, open(out, "w", encoding="utf-8"), indent=0)
    print(sum(map(len, result.values())), "montages and sequences in", len(result), "of", len(jobs), "enemy classes")


if __name__ == "__main__":
    main()
