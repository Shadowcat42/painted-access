"""Finds when each enemy attack sequence lands its hits, from assetdump JSONs.

    python hit_times.py <folder with enemy dumps> <output.json> [extra Blueprint dumps...]

Follows every event key of every SEQ_*.json: key -> director function -> the enemy function it
calls -> PerformStandardHit (through branches, Delays and other functions of the enemy). Branches
are all followed, so a hit listed is one that can happen, not one that must.
"""
import collections
import functools
import glob
import json
import os
import re
import sys
from concurrent.futures import ProcessPoolExecutor

import kismet

kismet.plain_names = True

_e = kismet.e
PARMS = "#params"  # in a class's functions: function name -> its parameters' names


def e(x):
    if isinstance(x, dict) and x.get("Inst") == "EX_SkipOffsetConst":
        return f"skip{x.get('Value')}"
    return _e(x)


kismet.e = e


def without_self_damage(code):
    """The same statements, with damage an enemy does to itself renamed so that nothing takes it for a hit
    (the Greatsword Cultist cuts themself to cover their sword in blood). A damage builder's first argument is its target."""
    builders = {}
    for _, t in code:
        if m := re.match(r"([\w. ?]+) = .*?\bMakeDamageBuilder\((.*)", t):
            builders.setdefault(m[1], set()).add(split_args(m[2])[0])
    out = []
    for o, t in code:
        if (m := re.match(r"([\w. ?]+)\.DealDamages\(", t)) and builders.get(m[1]) == {"self.AC_jRPG_CharacterStats"}:
            t = t.replace(".DealDamages(", ".DamagesItself(", 1)
        elif t.startswith("self.AC_jRPG_CharacterStats.ReceiveDamage("):
            t = t.replace(".ReceiveDamage(", ".DamagesItself(", 1)
        out.append((o, t))
    return out


def functions(d):
    out = {}
    for ex in d:
        code = ex.get("ScriptBytecode")
        if code:
            out[kismet.fn(ex["Name"])] = without_self_damage([(s.get("StatementIndex", 0), t) for s in code if (t := e(s))])
            out.setdefault(PARMS, {})[kismet.fn(ex["Name"])] = [c.get("Name") for c in ex.get("ChildProperties", [])
                                                    if "Parm" in c.get("PropertyFlags", "")]
    return out


def split_args(text):
    """The top-level arguments of "a, f(b, c), d) ..."."""
    out, depth, cur = [], 0, ""
    for ch in text:
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            if depth == 0:
                break
            depth -= 1
        if ch == "," and depth == 0:
            out.append(cur.strip())
            cur = ""
        else:
            cur += ch
    return out + [cur.strip()] if cur.strip() else out


@functools.lru_cache(None)
def called(text):
    return tuple(CALL.findall(text.split(" = ", 1)[-1]))


def index_of(fns, name):
    """Statement offset -> position in a function, worked out once per class."""
    return fns["#index"].setdefault(name, {o: i for i, (o, _) in enumerate(fns[name])}) if name not in fns["#index"] else fns["#index"][name]


def leading_to(fns, pattern):
    """The functions from which a statement matching pattern can be reached, by name."""
    calls = {f: set().union(*(called(t) for _, t in code)) for f, code in fns.items() if f[0] != "#"}
    for f in calls:  # a bound event isn't called there, but led to
        calls[f] |= {m[1] for _, t in fns[f] if (m := re.match(r"BindDelegate\([\w. ]+, ([\w ?]+)self\)", t))}
    found = {f for f, code in fns.items() if f[0] != "#" and any(pattern.search(t) for _, t in code)}
    while more := {f for f, c in calls.items() if f not in found and c & found}:
        found |= more
    return found


def truth(env, text):
    """True, False or None (not known) for an expression, from what the caller passed."""
    return {"true": True, "false": False}.get(text, env.get(text.removeprefix("self.")))


def slomo_points(curve, res):
    """The slow-motion track as [time, game speed] points, close enough for straight lines between."""
    times, vals = curve.get("Times") or [], curve.get("Values") or []
    if not times:
        d = curve.get("DefaultValue", 1.0)
        return [[0.0, d]] if curve.get("bHasDefaultValue") and d != 1.0 else []
    pts = []
    for i, (t, v) in enumerate(zip(times, vals)):
        t0, v0 = t["Value"], v["Value"]
        pts.append([t0 / res, v0])
        if i + 1 == len(times):
            break
        t1, v1 = times[i + 1]["Value"], vals[i + 1]["Value"]
        if v.get("InterpMode") == 1:  # constant: holds, then steps
            pts.append([t1 / res - 1e-4, v0])
        elif v.get("InterpMode") == 2 and v1 != v0:  # cubic (tangents are per tick)
            m0 = v["Tangent"]["LeaveTangent"] * (t1 - t0)
            m1 = vals[i + 1]["Tangent"]["ArriveTangent"] * (t1 - t0)
            for k in range(1, 8):
                x = k / 8
                y = ((2 * x**3 - 3 * x**2 + 1) * v0 + (x**3 - 2 * x**2 + x) * m0
                     + (3 * x**2 - 2 * x**3) * v1 + (x**3 - x**2) * m1)
                pts.append([(t0 + (t1 - t0) * x) / res, y])
    return pts


def load_bp(path):
    d = json.load(open(path, encoding="utf-8"))
    if not isinstance(d, list):  # these tools' own output, kept in the same folder
        return None
    cls = next((x for x in d if x["Type"].endswith("GeneratedClass")), None)
    if not cls:
        return None
    sup = (cls.get("Super") or cls.get("SuperStruct") or {})
    return cls["Name"], kismet.short(sup.get("ObjectName", "")) if sup else "", functions(d)


def load_seq(path):
    d = json.load(open(path, encoding="utf-8"))
    keys, slomo, res = [], [], 24000
    for ex in d:
        if ex["Type"] == "MovieScene":
            res = (ex.get("Properties") or {}).get("TickResolution", {}).get("Numerator", 24000)
    for ex in d:
        p = ex.get("Properties") or {}
        if ex["Type"] == "MovieSceneSlomoSection" and isinstance(p.get("FloatCurve"), dict):
            slomo = slomo_points(p["FloatCurve"], res)
        if ex["Type"] == "MovieSceneEventTriggerSection":
            c = p.get("EventChannel", {})
            for t, v in zip(c.get("KeyTimes", []), c.get("KeyValues", [])):
                f = (v.get("Ptrs") or {}).get("Function")
                if f:
                    keys.append((t["Value"], kismet.fn(kismet.short(f["ObjectName"]))))
    # The second way to time a hit: byte tracks named BattleKeyframes*, whose value 2 is an "action
    # effect" (BP_EpicBattleSequenceActor TryRegisterKeyframes, BP_BattleSequenceTimeline).
    names = {ex["Name"]: p["PropertyBinding"]["PropertyName"] for ex in d
             if ex["Type"] == "MovieSceneByteTrack" and (p := ex.get("Properties") or {}).get("PropertyBinding") and isinstance(p["PropertyBinding"], dict)}
    effects = []
    for ex in d:
        if ex["Type"] == "MovieSceneByteSection" and names.get(ex.get("Outer"), "").startswith("BattleKeyframes"):
            c = ex["Properties"].get("ByteCurve")
            if not isinstance(c, dict):
                continue
            effects += [t["Value"] / res for t, v in zip(c.get("Times", []), c.get("Values", [])) if v == 2]
    classes = {}
    for ex in d:
        if ex["Type"] == "Function":
            for c in ex.get("ChildProperties", []):
                pc = c.get("PropertyClass")
                if pc:
                    classes.setdefault(kismet.fn(ex["Name"]), kismet.short(pc["ObjectName"]))
    return path, res, slomo, keys, functions(d), classes, sorted(effects)


CALL = re.compile(r"([\w ?]+)\(")


def hit_kind(env, text):
    """"gradient", "jump", "normal", or "unknown" when the script decides it while it runs."""
    if m := re.search(r"PerformStandardHit(OnCharacter)?\((.*)", text):
        a = split_args(m[2])[1 if m[1] else 0:]
        jump, grad = (truth(env, a[1]), truth(env, a[2])) if len(a) > 2 else (None, None)
    else:
        jump, grad = env.get("IsCurrentAttackJumpable", False), False
    return "gradient" if grad else "jump" if jump else "unknown" if jump is None or grad is None else "normal"


def walk(fns, name, entry, delay, seen, found, depth=0, env=None):
    """Collects (kind, delay or None, text, hit kind) reached from a function's offset."""
    env = dict(env or {})
    if (name, entry) in seen or depth > 12:
        return
    seen.add((name, entry))
    code = fns.get(name)
    if not code:
        return
    index = index_of(fns, name)
    if entry not in index:
        return
    i = index[entry]
    while i < len(code):
        t = code[i][1]
        i += 1
        if t == "pop flow" or t.startswith("return"):
            return
        if m := re.match(r"goto (\d+)$", t):
            return walk(fns, name, int(m[1]), delay, seen, found, depth, env)
        if t.startswith("if not (true) goto"):  # a branch left wired to a fixed answer
            continue
        if m := re.match(r"if not \(false\) goto (\d+)$", t):
            return walk(fns, name, int(m[1]), delay, seen, found, depth, env)
        if m := re.match(r"if not .* goto (\d+)$", t):
            walk(fns, name, int(m[1]), delay, seen, found, depth, env)
            continue
        if m := re.match(r"push flow (\d+)$", t):
            walk(fns, name, int(m[1]), delay, seen, found, depth, env)
            continue
        if m := re.search(r"(?:^|\.)(?:Retriggerable)?Delay\(\w+, (.+?), \{skip(\d+)", t):
            try:
                later = None if delay is None else delay + float(m[1])
            except ValueError:
                later = None
            walk(fns, name, int(m[2]), later, seen, found, depth, env)
            continue
        if m := re.match(r"([\w. ?]+) = (.+)$", t):
            env[m[1].rsplit(".", 1)[-1]] = truth(env, m[2])
        if m := re.search(r"(?:PerformStandardHit(?:OnCharacter)?|\bReceiveDamage|\bDealDamages)\((.*)", t):
            found.append(("hit", delay, m[1][:120], hit_kind(env, t)))
        elif re.search(r"Projectile|BeginDeferredActorSpawnFromClass|FinishSpawningActor", t) and "(" in t and "Cast" not in t:
            found.append(("spawn", delay, t[:120]))
        elif re.search(r"PlayFromStart|Timeline", t):
            found.append(("timeline", delay, t[:100]))
        if m := re.search(r"ExecuteUbergraph_\w+\((\d+)", t):
            u = re.search(r"ExecuteUbergraph_\w+", t)[0]
            walk(fns, u, int(m[1]), delay, seen, found, depth + 1, env)
            continue
        for c in called(t):
            if c in fns and c != name and not c.startswith("PerformStandardHit"):
                args = split_args(t.split(c + "(", 1)[1])
                inner = {k: v for k, v in env.items() if k == "IsCurrentAttackJumpable"}
                inner |= {k: truth(env, v) for k, v in zip(fns.get(PARMS, {}).get(c, []), args)}
                walk(fns, c, 0, delay, seen, found, depth + 1, inner)


def main():
    root, out = sys.argv[1], sys.argv[2]
    open(out, "a").close()
    seqs = glob.glob(os.path.join(root, "**", "SEQ_*.json"), recursive=True)
    bps = [p for p in glob.glob(os.path.join(root, "**", "*.json"), recursive=True)
           if not os.path.basename(p).startswith(("SEQ_", "hit_times", "script_hits", "effect_hits"))] + sys.argv[3:]
    with ProcessPoolExecutor(6) as ex:
        own = {n: (s, f) for n, s, f in filter(None, ex.map(load_bp, bps, chunksize=8))}
        loaded = list(ex.map(load_seq, seqs, chunksize=8))

    def merged(cls):
        chain = []
        while cls in own and cls not in chain:
            chain.append(cls)
            cls = own[cls][0]
        fns = {}
        for c in reversed(chain):
            params = fns.get(PARMS, {}) | own[c][1].get(PARMS, {})
            fns.update(own[c][1])
            fns[PARMS] = params
        fns["#index"] = {}
        return fns

    cache, result = {}, {}
    for path, res, slomo, keys, dfns, classes, effects in loaded:
        rows = []
        for ticks, fn in keys:
            # key -> entry point -> event -> director ubergraph -> "x.Function(args)"
            calls, todo, seen = [], [(fn, 0)], set()
            while todo:
                name, off = todo.pop()
                if (name, off) in seen:
                    continue
                seen.add((name, off))
                for o, t in dfns.get(name, []):
                    if o < off:
                        continue
                    if t == "pop flow" or t.startswith("return"):
                        break
                    if m := re.match(r"goto (\d+)$", t):
                        todo.append((name, int(m[1])))
                        break
                    if m := re.search(r"(ExecuteUbergraph_\w+)\((\d+)", t):
                        todo.append((m[1], int(m[2])))
                    elif m := re.match(r"([\w ?]+)\(", t):
                        if m[1] in dfns:
                            todo.append((m[1], 0))
                        else:
                            calls.append(("", m[1], ""))
                    elif m := re.search(r"\.([\w ?]+)\((.*)", t):
                        calls.append((classes.get(fn, ""), m[1], m[2]))
            for cls, f, args in calls:
                if cls not in cache:
                    cache[cls] = merged(cls)
                found = []
                env = {k: truth({}, v) for k, v in zip(cache[cls].get(PARMS, {}).get(f, []), split_args(args))}
                walk(cache[cls], f, 0, 0.0, set(), found, 0, env)
                rows.append({"t": ticks / res, "class": cls, "known": f in cache[cls], "call": f, "key": fn, "found": found})
        result[os.path.relpath(path, root).replace("\\", "/")] = {"slomo": slomo, "effects": effects, "keys": rows}
    json.dump(result, open(out, "w", encoding="utf-8"), indent=0)
    print(len(seqs), "sequences,", len(own), "Blueprint classes")


if __name__ == "__main__":
    main()
