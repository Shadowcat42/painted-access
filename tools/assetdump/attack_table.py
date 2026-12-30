"""Writes src/core/attack_table.inc, the hit times behind the dodge and parry cue.

    python attack_table.py <hit_times.json> <script_hits.json> <effect_hits.json> <timeline_hits.json> <projectile_hits.json> <attack_table.inc>

Only hits traced all the way to damage are included (docs/assists.md). Hits closer than 40 ms are
one: the same marker often reaches damage through several branches. A gradient attack's hits are the
ones after its StartGradientAttack marker. Hits an enemy's script times itself (script_hits.py) go
under the animation montage or sequence they are counted from. Hits from battle keyframes
(effect_hits.py) join the sequence's other hits. One that depends on the state of the battle is left
out when another comes within 0.6 s: a needless dodge there could cost the real one. Where enemies
sharing a sequence hit differently, the common version goes under its name and each other enemy's
under "<sequence> <enemy class>". Hits that come through something the enemy spawns (projectile_hits.py)
join the sequence's others; where the other tools found none at all, so does everything it found. Hits from an enemy's own Blueprint timelines (timeline_hits.py) go
under the timeline's name, and those names are listed on their own too.
"""
import json
import sys

KIND = {"normal": 0, "unknown": 0, "jump": 1, "gradient": 2}


def gradient_start(s):
    return min((k["t"] for k in s["keys"] if k["call"] == "StartGradientAttack"), default=None)


def hits_of(s, more=()):
    start = gradient_start(s)
    hits = [(t, 2 if start is not None and t >= start else KIND[k]) for t, k in more]
    for k in s["keys"]:
        for f in k["found"]:
            if f[0] == "hit" and f[1] is not None:
                t = k["t"] + f[1]
                hits.append((t, 2 if start is not None and t >= start else KIND[f[3]]))
    return merge(hits)


def keyframe_hits(row):
    """An enemy's hits from battle keyframes, without the doubtful ones close to another."""
    sure = [t for t, _, doubts in row["hits"] if not doubts]
    return [(t, k) for t, k, doubts in row["hits"] if not doubts or all(abs(t - s) < 0.04 or abs(t - s) >= 0.6 for s in sure)]


def spawned_hits(rows, cls, others, every):
    """An enemy's hits through projectiles, given the sequence's other hits, without doubtful ones close to a sure one."""
    found = [h for r in rows if cls in (None, r["class"]) for h in r["hits"] if every or h[3]]
    sure = [t for t, *_ in others] + [t for t, _, doubts, _ in found if not doubts]
    return [(t, KIND[k]) for t, k, doubts, _ in found if not doubts or all(abs(t - s) >= 0.6 for s in sure)]


def merge(hits):
    out = []
    for t, kind in sorted(hits):
        if out and t - out[-1][0] < 0.04:
            out[-1] = (out[-1][0], max(out[-1][1], kind))
        else:
            out.append((t, kind))
    return out


def steps(changes):
    """Game-speed changes [time, speed] as points with straight lines between them."""
    pts, v = [], 1.0
    for t, to in changes:
        pts += [(t - 1e-4, v), (t, to)]
        v = to
    return pts


def main():
    data = json.load(open(sys.argv[1], encoding="utf-8"))
    attacks = {}
    effects = json.load(open(sys.argv[3], encoding="utf-8"))
    spawned = json.load(open(sys.argv[5], encoding="utf-8"))
    seen = set()
    for path, s in data.items():
        name = path.rsplit("/", 1)[-1][:-5]
        if name in seen:
            raise SystemExit(f"two sequences named {name}")
        seen.add(name)
        versions = {}
        for row in effects.get(name) or [{"class": None, "hits": []}]:
            # A class can start one sequence from several handlers: any of their hits can come.
            versions.setdefault(row["class"], []).extend(keyframe_hits(row))
        own = {cls: hits_of(s, more) for cls, more in versions.items()}
        by_hits, every = {}, not any(own.values())
        for cls, hits in own.items():
            through = spawned_hits(spawned.get(name, []), cls, hits, every)
            by_hits.setdefault(tuple(merge(hits + through)), []).append(cls)
        # Slow motion the spawned things make themselves (Chroma Verso's slashes), where the sequence has none.
        slow = next((r["slowed"] for r in spawned.get(name, []) if r["slowed"] and any(h[3] for h in r["hits"])), [])
        speeds = s["slomo"] or steps(slow)
        common = max(by_hits, key=lambda h: (len(by_hits[h]), len(h)))
        for h, classes in by_hits.items():
            if h == common and h:
                attacks[name] = (list(h), speeds)
            elif h != common:
                if not h:
                    print(f"{name}: no hits by {classes}")
                for cls in classes if h else ():
                    print(f"{name}: own timing for {cls}")
                    attacks[f"{name} {cls}"] = (list(h), speeds)
    slomo = {p.rsplit("/", 1)[-1][:-5]: s["slomo"] for p, s in data.items()}
    scripted = {}
    for cls, marks in json.load(open(sys.argv[2], encoding="utf-8")).items():
        for name, s in marks.items():
            row = (merge((t, KIND[k]) for t, k in s["hits"]), steps(s["speeds"]))
            if name in attacks or scripted.setdefault(name, row) != row or (row[1] and slomo.get(name)):
                raise SystemExit(f"{name}: two timings ({cls})")
    print(len(scripted), "timed by scripts")
    attacks |= scripted
    timelines = {}
    for cls, own in json.load(open(sys.argv[4], encoding="utf-8")).items():
        for name, r in own.items():
            row = ([(t, KIND[k], need) for t, k, need in r["hits"]], [(0.0, r["rate"])] if r["rate"] != 1 else [])
            if name in attacks or timelines.setdefault(name, row) != row:
                raise SystemExit(f"{name}: two timings ({cls})")
    print(len(timelines), "timed by Blueprint timelines")
    attacks |= timelines
    hits, speeds, rows = [], [], []
    for name in sorted(attacks):
        h, sp = attacks[name]
        rows.append(f'    {{"{name}", {len(hits)}, {len(h)}, {len(speeds)}, {len(sp)}}},')
        hits += h
        speeds += sp
    lines = ["// Generated by tools/assetdump/attack_table.py: do not edit.", "constexpr TimedHit kHits[] = {"]
    lines += [f"    {{{t:.4f}f, static_cast<HitKind>({k})" + (f', "{need[0]}"' if need and need[0] else "") + "}," for t, k, *need in hits]
    lines += ["};", "constexpr SpeedPoint kSpeeds[] = {"]
    lines += [f"    {{{t:.4f}f, {v:.4f}f}}," for t, v in speeds]
    lines += ["};", "constexpr Row kRows[] = {  // sorted by name"] + rows
    lines += ["};", "constexpr std::string_view kTimelines[] = {"] + [f'    "{n}",' for n in sorted(timelines)] + ["};", ""]
    open(sys.argv[6], "w", encoding="utf-8", newline="\n").write("\n".join(lines))
    kinds = [sum(h[1] == i for h in hits) for i in range(3)]
    print(f"{len(rows)} attacks, {len(hits)} hits (normal, jump, gradient: {kinds}), {len(speeds)} speed points")


if __name__ == "__main__":
    main()
