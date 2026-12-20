"""Finds the hits an enemy makes from its sequence's battle keyframes.

    python effect_hits.py <folder of dumped enemy assets> <hit_times.json> <out.json> [extra Blueprint .json ...]

The game counts a sequence's "action effect" keyframes as it reaches them and calls the handler the
enemy bound with BindActionEffectEvent, passing the count (BP_BattleSequenceTimeline
OnSkillEffectReached, BP_jRPG_Character_Battle_Base and AC_jRPG_ActionsManager ActivateActionEffect).
So for each place a script starts a sequence, this runs the bound handler once per keyframe with that
number and follows it to PerformStandardHit. Conditions that follow from the number are decided;
the others are followed both ways and listed with the hit.
Output: {sequence: [{"class", "handler", "hits": [[seconds, kind, [conditions it depends on]]],
"silent": [keyframe numbers without a hit]}]}, one entry per enemy class and handler.
"""
import glob
import itertools
import json
import os
import re
import sys
from concurrent.futures import ProcessPoolExecutor

import hit_times as h
from script_hits import BASE, DELAY, HIT, plain

OPS = {
    "NotEqual_IntInt": lambda a, b: a != b, "EqualEqual_IntInt": lambda a, b: a == b,
    "NotEqual_ByteByte": lambda a, b: a != b, "EqualEqual_ByteByte": lambda a, b: a == b,
    "Less_IntInt": lambda a, b: a < b, "LessEqual_IntInt": lambda a, b: a <= b,
    "Greater_IntInt": lambda a, b: a > b, "GreaterEqual_IntInt": lambda a, b: a >= b,
    "Add_IntInt": lambda a, b: a + b, "Subtract_IntInt": lambda a, b: a - b,
    "Percent_IntInt": lambda a, b: a % b if b else 0,
}
STARTS = re.compile(r"\.StartSequence\(|\.PlayBattleSequence\(")
GATE = r"IsClosed_Variable|Has_Been_Initd"  # Blueprint gates: what opened them earlier isn't followed
UNSET_FLAG, UNSET_NUMBER = "#false", "#zero"
# Conditions that only guard against a missing object or a target that died or avoided the hit.
HARMLESS = re.compile(r"IsValid|HasHit|IsDead|IsAlive|AreAllAlive|Array_Length|Array_Index|Loop_Counter|DynamicCast_bSuccess|IsPackaged|" + GATE)


def options_of(text):
    """{choice: expression} of "0: a; 1: switch(b) {false: c; true: d}; default: e"."""
    out, depth, cur = {}, 0, ""
    for ch in text + ";":
        depth += (ch in "({[") - (ch in ")}]")
        if ch == ";" and depth == 0:
            k, colon, v = cur.strip().partition(": ")
            if colon:
                out[k] = v
            cur = ""
        else:
            cur += ch
    return out


def value(env, x):
    """A script expression's value, or None when it isn't known."""
    x = x.strip()
    if re.search(GATE, x):
        return None
    if x in ("true", "false"):
        return x == "true"
    if re.fullmatch(r"-?\d+", x):
        return int(x)
    if re.fullmatch(r"-?\d*\.\d+", x):
        return float(x)
    if m := re.fullmatch(r"(?:Default__\w+\.)?(\w+)\((.*)\)", x):
        a = [value(env, p) for p in h.split_args(m[2])]
        if m[1] in OPS and len(a) == 2:
            return None if None in a else OPS[m[1]](*a)
        if m[1] == "SelectInt" and len(a) == 3:
            return a[0] if a[2] is True else a[1] if a[2] is False else None
        if m[1] == "IsLastActionEffectOfSkill":
            return env.get("#last")
        if m[1] == "Not_PreBool":
            return None if a[0] is None else not a[0]
        if m[1] == "BooleanAND":
            return False if False in a else None if None in a else True
        if m[1] == "BooleanOR":
            return True if True in a else None if None in a else False
        return None
    if re.fullmatch(r"SEQ_\w+", x):
        return x
    if x[:1] == "[" and x[-1:] == "]":
        items = [value(env, p) for p in h.split_args(x[1:-1])]
        return tuple(items) if items and None not in items else None
    if m := re.fullmatch(r"cast<\w+>\((.*)\)", x):
        return value(env, m[1])
    if m := re.search(r"SoftObjectConst\(\".*\.(SEQ_\w+)\"\)", x):
        return m[1]
    if m := re.fullmatch(r"switch\((\w+)\) \{(.*)\}", x):
        choice, options = env.get(m[1]), options_of(m[2])
        options.pop("default", None)
        if choice is not None:
            key = str(choice).lower()
            return value(env, options[key]) if key in options else None
        # Any of them: kept only where that is a set of sequences.
        seqs = [q for o in options.values() for q in as_seqs(value(env, o))]
        return tuple(dict.fromkeys(seqs)) or None
    return env.get(x.removeprefix("self.")) if re.fullmatch(r"[\w. ?]+", x) else None


def as_seqs(v):
    return v if isinstance(v, tuple) else (v,) if isinstance(v, str) else ()


def load(path):
    """load_bp's result plus the class's defaults that scripts read: sequences, numbers and flags."""
    bp = h.load_bp(path)
    if not bp:
        return None
    d = json.load(open(path, encoding="utf-8"))
    cdo = next((x for x in d if x["Name"] == "Default__" + bp[0]), {})
    defaults = {}

    def const(v):
        if isinstance(v, dict):
            m = re.match(r"LevelSequence'(SEQ_\w+)'", str(v.get("ObjectName"))) or re.search(r"\.(SEQ_\w+)$", str(v.get("AssetPathName")))
            return m and m[1]
        if isinstance(v, list):
            return tuple(filter(None, map(const, v))) or None
        return v if isinstance(v, (bool, int, float)) else None

    cls = next(x for x in d if x["Name"] == bp[0])
    for prop in cls.get("ChildProperties") or []:  # an object dump leaves out what is false or 0
        if prop.get("Type") in ("BoolProperty", "IntProperty"):
            defaults[prop["Name"]] = UNSET_FLAG if prop["Type"] == "BoolProperty" else UNSET_NUMBER
    for k, v in (cdo.get("Properties") or {}).items():
        if (c := const(v)) is not None:
            defaults[re.sub(r"\[\d+\]$", "", k)] = c
    # A flag or number the scripts change isn't known; a sequence variable they set is followed instead.
    written = {m[1] for f, code in bp[2].items() if f != h.PARMS for _, t in code if (m := re.match(r"self\.([\w ?]+) = ", t))}
    return *bp, defaults | preloaded(bp[2]), written


def preloaded(fns):
    """Sequences a script loads ahead and plays later: the slot they wait in -> the sequence."""
    code = [t for f, c in fns.items() if f != h.PARMS for _, t in c]
    event = {m[1]: m[2] for t in code if (m := re.match(r"BindDelegate\(([\w. ]+), ([\w ?]+)self\)", t))}
    asset = {event.get(m[2]): m[1] for t in code
             if (m := re.match(r'LoadAsset\(\w+, SoftObjectConst\(".*\.(SEQ_\w+)"\), ([\w. ]+), ', t))}
    slots = {}
    for f, seq in asset.items():
        for _, t in fns.get(f, []):
            if m := re.match(r"(K2Node_CustomEvent_\w+) = \w+$", t):
                slots[m[1]] = seq
    for t in code:
        if (m := re.match(r"(Temp_object_Variable\w*) = (K2Node_CustomEvent_\w+)$", t)) and m[2] in slots:
            slots[m[1]] = (*as_seqs(slots.get(m[1])), slots[m[2]])
    for t in code:
        if (m := re.match(r"(\w+) = cast<LevelSequence>\((Temp_object_Variable\w*)\)$", t)) and m[2] in slots:
            slots[m[1]] = slots[m[2]]
    return slots


def walk(fns, name, entry, t, seen, env, visit, doubts=(), depth=0):
    """Follows every path from an offset, calling visit(statement, time, env, doubts) on the way."""
    if (name, entry) in seen or depth > 12 or name not in fns:
        return
    seen.add((name, entry))
    code = fns[name]
    index = h.index_of(fns, name)
    if entry not in index:
        return
    env, i = dict(env), index[entry]
    while i < len(code):
        s = code[i][1]
        i += 1
        if plain(s):
            continue
        if s == "pop flow" or s.startswith("return"):
            return
        if m := re.match(r"goto (\d+)$", s):
            return walk(fns, name, int(m[1]), t, seen, env, visit, doubts, depth)
        if m := re.match(r"(?:if not \((.*)\) goto (\d+)|pop flow if not \((.*)\))$", s):
            cond = m[1] or m[3]
            known, why = value(env, cond), env.get("#" + cond, cond)
            no = yes = doubts
            if known is None and not HARMLESS.search(why):
                # One entry per condition; a loop asks the same one again.
                no, yes = (tuple(dict.fromkeys((*doubts, (why, side)))) for side in (False, True))
            flag = re.fullmatch(r"(Not_PreBool\()?self\.([\w ?]+)\)?", why) if known is None else None
            if known is not True and m[2]:
                walk(fns, name, int(m[2]), t, seen, env | ({flag[2]: bool(flag[1])} if flag else {}), visit, no, depth)
            doubts = yes
            if flag:  # on this path the flag's value is known from here on
                env[flag[2]] = not flag[1]
            if known is False:
                return
            continue
        if m := re.match(r"push flow (\d+)$", s):
            walk(fns, name, int(m[1]), t, seen, env, visit, doubts, depth)
            continue
        if m := DELAY.search(s):
            d = value(env, m[1])
            walk(fns, name, int(m[2]), None if d is None or t is None else t + d, seen, env, visit, doubts, depth)
            continue
        if visit(s, t, env, doubts):
            continue
        if m := re.match(r"BindDelegate\(([\w. ]+), ([\w ?]+)self\)", s):
            env["#d:" + m[1]] = m[2]
        if m := re.search(r"LoadAsset\(\w+, (.+), ([\w. ]+), \{", s):  # goes on in the delegate, with the asset
            if (f := env.get("#d:" + m[2])) in fns:
                inner = {k: v for k, v in env.items() if not re.match(r"CallFunc_|K2Node_|Temp_", k)}
                walk(fns, f, 0, t, seen, inner | dict(zip(fns[h.PARMS].get(f, []), [value(env, m[1])])), visit, doubts, depth + 1)
            continue
        if m := re.search(r"Array_Random\(([\w. ]+), ([\w ]+)", s):
            env[m[2]] = value(env, m[1])
        if m := re.search(r"Array_Get\(([\w. ]+), ([\w. ]+), ([\w ]+)\)", s):
            a, n = value(env, m[1]), value(env, m[2])
            env[m[3]] = a[n] if isinstance(a, tuple) and isinstance(n, int) and 0 <= n < len(a) else a
        if m := re.match(r"([\w. ?]+) = (.+)$", s):
            env[m[1].removeprefix("self.")] = value(env, m[2])
            env["#" + m[1]] = re.sub(r"CallFunc_\w+", lambda n: env.get("#" + n[0], n[0]), m[2])[:200]
        if m := re.search(r"(ExecuteUbergraph_\w+)\((\d+)", s):
            walk(fns, m[1], int(m[2]), t, seen, env, visit, doubts, depth + 1)
            continue
        for c in h.called(s):
            if c in fns and c != name:
                args = h.split_args(s.split(c + "(", 1)[1])
                # Own variables stay known in the called function; the caller's locals don't.
                inner = {k: v for k, v in env.items() if not re.match(r"CallFunc_|K2Node_|Temp_", k)}
                inner |= {k: value(env, v) for k, v in zip(fns[h.PARMS].get(c, []), args)}
                walk(fns, c, 0, t, seen, inner, visit, doubts, depth + 1)


def starts(fns, defaults):
    """(sequence, handler, flags known by then) for every sequence the class's scripts start."""
    found = set()
    useful = h.leading_to(fns, STARTS)
    only = {k: v for k, v in fns.items() if k in useful or k[0] == "#"}

    def visit(s, t, env, doubts):
        if m := re.search(r"'LevelSequence', (.*)\)$", s):
            env["#seqs"] = {q: {} for q in as_seqs(value(env, m[1]))}
            if c := re.fullmatch(r"switch\((\w+)\) \{(.*)\}", m[1]):
                flag = re.fullmatch(r"self\.([\w ?]+)", env.get("#" + c[1], ""))
                for side, x in options_of(c[2]).items() if flag and len(env["#seqs"]) > 1 else ():
                    if side in ("true", "false"):
                        for q in as_seqs(value(env, x)):
                            env["#seqs"][q] = {flag[1]: side == "true"}
            env["#handler"] = None
        elif m := re.search(r"\.BindActionEffectEvent\(([\w. ]+)\)", s):
            env["#handler"] = env.get("#d:" + m[1])
        elif ".StartSequence(" in s or ".PlayBattleSequence(" in s:
            own = {k: v for k, v in env.items() if isinstance(v, bool) and not re.match(r"#|CallFunc_|K2Node_|Temp_", k)}
            for q, chosen in (env.get("#seqs") or {"?": {}}).items():
                found.add((q, env.get("#handler") or "?", tuple(sorted((own | chosen).items()))))
        return False

    for f in [f for f in only if f[0] != "#" and not f.startswith("ExecuteUbergraph")]:
        walk(only, f, 0, 0.0, set(), dict(defaults), visit)
    return found


def handler_hits(fns, defaults, handler, number, count):
    hits = {}  # (delay, kind) -> the sets of conditions it was reached under

    def visit(s, t, env, doubts):
        if not HIT.search(s):
            return False
        kind = h.hit_kind({k: v for k, v in env.items() if v is None or isinstance(v, bool)}, s)
        hits.setdefault((t, kind), set()).add(doubts)
        return True

    params = fns[h.PARMS].get(handler, [])
    walk(fns, handler, 0, 0.0, set(), defaults | {"#last": number == count - 1} | ({params[0]: number} if params else {}), visit)
    return hits


def always(ways):
    """[] when the conditions cover every case, else the shortest set of them."""
    asked = sorted({c for w in ways for c, _ in w})
    if len(asked) <= 10 and all(any(all(case[c] == side for c, side in w) for w in ways)
                                for sides in itertools.product((True, False), repeat=len(asked))
                                for case in [dict(zip(asked, sides))]):
        return []
    return [("" if side else "not ") + c for c, side in min(ways, key=lambda w: (len(w), w))]


def one_class(job, effects):
    cls, chain = job
    fns, defaults, written = {}, {}, set()
    for _, own, own_defaults, own_written in chain:
        params = fns.get(h.PARMS, {}) | own.get(h.PARMS, {})
        fns.update(own)
        fns[h.PARMS] = params
        defaults |= own_defaults
        written |= own_written
    unset = {k: v == UNSET_NUMBER and 0 for k, v in defaults.items() if v in (UNSET_FLAG, UNSET_NUMBER) and k not in written}
    defaults = {k: v for k, v in defaults.items() if v not in (UNSET_FLAG, UNSET_NUMBER) and (k not in written or isinstance(v, (str, tuple)))}
    fns["#index"] = {}
    found = starts(fns, defaults | unset)
    usual = {q for q, *_ in found}
    # A level can set a flag on its enemy, so also what would start if the unset ones were set.
    found |= {s for s in starts(fns, defaults) if s[0] not in usual}
    useful = h.leading_to(fns, HIT)
    fns = {k: v for k, v in fns.items() if k in useful or k[0] == "#"}
    rows, done = [], set()
    for seq, handler, flags in sorted(found):
        if seq not in effects or handler == "?":
            continue
        row = {"class": cls, "handler": handler, "hits": [], "silent": []}
        known = defaults | (unset if seq in usual else {}) | dict(flags)
        for n, at in enumerate(effects[seq]):
            hits = handler_hits(fns, known, handler, n, len(effects[seq]))
            row["hits"] += [[round(at + t, 4), kind, always(ways)] for (t, kind), ways in sorted(hits.items(), key=str) if t is not None]
            if not hits:
                row["silent"].append(n)
        if (key := json.dumps((seq, row))) not in done:
            done.add(key)
            rows.append((seq, row))
    return cls, rows, {q for q, *_ in found}, sum(q == "?" for q, *_ in found)


def main():
    root, times, out = sys.argv[1:4]
    effects = {p.rsplit("/", 1)[-1][:-5]: sorted(set(s["effects"]))
               for p, s in json.load(open(times, encoding="utf-8")).items() if s["effects"]}
    skip = ("SEQ_", "hit_times", "script_hits", "effect_hits")
    bps = [p for p in glob.glob(os.path.join(root, "**", "*.json"), recursive=True)
           if not os.path.basename(p).startswith(skip)] + sys.argv[4:]
    with ProcessPoolExecutor(6) as ex:
        own = {bp[0]: bp[1:] for bp in filter(None, ex.map(load, bps, chunksize=8))}
        classes = []
        for cls in sorted(own):
            chain, c = [], cls
            while c in own and c not in chain:
                chain.append(c)
                c = own[c][0]
            if BASE in chain[1:]:
                classes.append((cls, [own[c] for c in reversed(chain)]))
        result, started, lost = {}, set(), {}
        for cls, rows, found, unknown in ex.map(one_class, classes, [effects] * len(classes), chunksize=8):
            started |= found
            if unknown:
                lost[cls] = unknown
            for seq, row in rows:
                result.setdefault(seq, []).append(row)
    json.dump(result, open(out, "w", encoding="utf-8"), indent=0)
    print(len(effects), "sequences with keyframes;", len(result), "started with a handler;",
          sum(any(r["hits"] for r in rows) for rows in result.values()), "of those hit;",
          len(set(effects) - set(result) - started), "never seen started;",
          len((set(effects) & started) - set(result)), "started without a handler;", len(lost), "classes start an unknown sequence")


if __name__ == "__main__":
    main()
