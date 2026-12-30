"""Finds hits an attack lands through something it spawns: projectiles, flying slashes, drones.

    python projectile_hits.py <enemy dumps> <projectile dumps> <hit_times.json> <effect_hits.json> <out.json> [extra Blueprint .json ...]

The other tools follow a script from its start to a hit. Here the hit is made by another object: the enemy
spawns it, binds its hit event and launches it, often at three different moments, and the object counts
its flight with a Blueprint timeline or a Delay. So this runs the scripts against a clock: every key and
battle keyframe of the sequence, everything they spawn, and all timelines, Delays and event dispatchers.
What a script asks the battle (is the target dead, which phase) isn't known. Such a condition gets a usual
answer, then the run is repeated with it the other way round; a hit that comes or goes is listed with it.
A wait whose length isn't known ends that path and is listed under "lost".
Output: {sequence: [{"class", "hits": [[seconds, kind, [conditions], [classes it went through]]], "lost": [...],
"assumed": [numbers taken to be at their default], "slowed": [slow motion the scripts make]}]}. Hits made without
a spawned object are listed too: they check this against the other tools, which work in another way.
"""
import glob
import heapq
import json
import os
import re
import sys
from concurrent.futures import ProcessPoolExecutor

import hit_times as h
import kismet
from effect_hits import OPS

STEPS = 400000
END = 30.0  # seconds after the last key; no attack goes on longer
BASES = {"BP_jRPG_Character_Battle_Base_C", "BP_jRPG_Enemy_Battle_Base_C"}
HITS = re.compile(r"(PerformStandardHit(OnCharacter)?|ReceiveDamage|DealDamages)$")
NO = re.compile(r"HasHit|IsDead|Dead\b|ParrySuccess|IsPaused|IsBattleOver|AreAllHeroes|Dodge|Parr|Counter(?:ed|Success)")
YES = re.compile(r"IsValid|IsAlive|bSuccess|_Success|CastSuccess")


class Unknown:
    """A value the scripts get from the battle; `why` is how they got it."""
    __slots__ = ("why",)

    def __init__(self, why):
        self.why = why[:120]


class Obj:
    def __init__(self, world, cls, via=()):
        self.cls, self.via, self.world = cls, via, world
        self.vars, self.frame, self.bound, self.rates, self.plays = {}, {}, {}, {}, {}
        self.kind = world.lib.get(cls)


class Lib:
    """Blueprint classes by name, read when first needed, each with what it inherits."""

    def __init__(self, paths):
        self.paths, self.cache = paths, {}

    def get(self, cls):
        if cls not in self.cache:
            self.cache[cls] = self.load(cls)
        return self.cache[cls]

    def load(self, cls):
        path = self.paths.get(cls.removesuffix("_C"))
        if not path:
            return None
        d = json.load(open(path, encoding="utf-8"))
        own = next((x for x in d if x["Type"].endswith("GeneratedClass") and x["Name"] == cls), None)
        if not own:
            return None
        sup = own.get("Super") or own.get("SuperStruct") or {}
        parent = self.get(kismet.short(sup["ObjectName"])) if "BlueprintGeneratedClass" in sup.get("ObjectName", "") else None
        k = {"names": [cls] + (parent["names"] if parent else []), "fns": dict(parent["fns"]) if parent else {},
             "vars": dict(parent["vars"]) if parent else {}, "written": set(parent["written"]) if parent else set(),
             "lines": dict(parent["lines"]) if parent else {}}
        for p in own.get("ChildProperties") or []:
            t = p.get("Type")
            k["vars"][p["Name"]] = {"BoolProperty": False, "IntProperty": 0, "ByteProperty": 0, "EnumProperty": 0,
                                    "DoubleProperty": 0.0, "FloatProperty": 0.0, "ArrayProperty": []}.get(t)
        cdo = next((x for x in d if x["Name"] == "Default__" + cls), {})
        for name, v in (cdo.get("Properties") or {}).items():
            k["vars"][re.sub(r"\[\d+\]$", "", name)] = constant(v)
        curves = {x["Name"]: x for x in d if "Curve" in x["Type"]}
        for x in d:
            if x.get("ScriptBytecode"):
                code = x["ScriptBytecode"]
                params = [(c["Name"], "OutParm" in c.get("PropertyFlags", "") and "ReferenceParm" not in c.get("PropertyFlags", ""))
                          for c in x.get("ChildProperties") or [] if "Parm" in c.get("PropertyFlags", "") and "ReturnParm" not in c.get("PropertyFlags", "")]
                k["fns"][f"{cls}:{x['Name']}"] = k["fns"][x["Name"]] = {"code": code, "at": {s.get("StatementIndex", 0): i for i, s in enumerate(code)}, "params": params, "own": cls}
                for s in code:
                    if m := re.match(r"self\.([\w ?]+) = ", h.e(s) or ""):
                        k["written"].add(m[1])
            if x["Type"] == "TimelineTemplate":
                p = x.get("Properties") or {}
                name = p.get("VariableName") or x["Name"].removesuffix("_Template")
                events = []
                for track in p.get("EventTracks") or []:
                    c = curves.get(str((track.get("CurveKeys") or {}).get("ObjectName")).split(":")[-1].split(".")[-1].strip("'"))
                    events += [(key["Time"], track["FunctionName"]) for key in (((c or {}).get("Properties") or {}).get("FloatCurve") or {}).get("Keys") or []]
                k["lines"][str(name)] = {"length": p.get("TimelineLength", 5.0), "events": events, "loop": p.get("bLoop", False),
                                         "auto": p.get("bAutoPlay", False), "last": "LastKey" in str(p.get("LengthMode"))}
        return k


def constant(v):
    if isinstance(v, dict):
        name = str(v.get("ObjectName") or v.get("AssetPathName") or "")
        if m := re.search(r"BlueprintGeneratedClass'(\w+)'", name) or re.search(r"\.(BP_\w+_C)$", name):
            return ("class", m[1])
        return Unknown("default " + name[:60])
    if isinstance(v, list):
        return [constant(x) for x in v]
    if isinstance(v, str) and (m := re.search(r"NewEnumerator(\d+)$", v)):
        return int(m[1])
    return v


class World:
    def __init__(self, lib, answers):
        self.lib, self.answers, self.now, self.queue, self.n = lib, answers, 0.0, [], 0
        self.asked, self.hits, self.lost, self.steps, self.missing = {}, [], set(), 0, set()
        self.last_effect = False
        self.slowed, self.stack = [], []
        self.assumed = set()  # numbers a script changes, taken to be at their default when the attack starts

    def later(self, dt, what):
        self.n += 1
        heapq.heappush(self.queue, (self.now + dt, self.n, what))

    def run(self, end):
        while self.queue and self.queue[0][0] <= end:
            self.now, _, what = heapq.heappop(self.queue)
            what()

    def decide(self, v):
        if isinstance(v, Unknown):
            why = v.why
            if NO.search(why):
                return why.startswith("not ")
            if YES.search(why):
                return not why.startswith("not ")
            base = why.removeprefix("not ")
            answer = self.answers.get(base, False)
            self.asked[base] = answer
            return answer != why.startswith("not ")
        return bool(v)

    # --- objects
    def spawn(self, cls, by):
        if not isinstance(cls, tuple):
            self.lost.add("spawns an unknown class")
            return Unknown("spawned")
        o = Obj(self, cls[1], by.via + (cls[1],))
        if not o.kind:
            self.missing.add(cls[1])
        return o

    def call(self, o, name, args=(), offset=None):
        """Runs an object's function; returns its frame, or None when it has none by that name."""
        f = o.kind and o.kind["fns"].get(name)
        if not f or self.steps > STEPS:
            return None
        uber = name.startswith("ExecuteUbergraph_")
        frame = o.frame.setdefault(name, {}) if uber else {}
        for (p, _), a in zip(f["params"], args):
            frame[p] = a
        Run(self, o, name, f, frame).go(0 if offset is None else offset)
        return frame

    def play(self, o, name, reverse=False):
        line = o.kind["lines"][name]
        o.plays[name] = turn = o.plays.get(name, 0) + 1
        rate = o.rates.get(name, 1.0)
        if isinstance(rate, Unknown) or not rate:
            self.lost.add(f"{o.cls} {name}: play rate {getattr(rate, 'why', rate)}")
            return
        length = max([t for t, _ in line["events"]], default=0.0) if line["last"] else line["length"]

        def fire(fn):
            if o.plays.get(name) == turn and not o.vars.get("#gone"):
                self.call(o, fn)
        for t, fn in sorted(line["events"]):
            if t <= length:
                self.later((length - t if reverse else t) / rate, lambda fn=fn: fire(fn))
        if not line["loop"]:
            self.later(length / rate, lambda: fire(name + "__FinishedFunc"))


class Run:
    """One run of one function."""

    def __init__(self, world, o, name, f, frame):
        self.w, self.o, self.name, self.f, self.frame = world, o, name, f, frame

    def go(self, offset):
        w = self.w
        if len(w.stack) > 40:
            w.lost.add("calls itself without end: " + " ".join(w.stack[-4:]))
            return
        w.stack.append(f"{self.o.cls}.{self.name}@{offset}")
        self.follow(offset)
        w.stack.pop()

    def follow(self, offset):
        code, at, flow, w = self.f["code"], self.f["at"], [], self.w
        if offset not in at:  # -1: an event the game's build left without code
            return
        i = at[offset]
        while i < len(code):
            w.steps += 1
            if w.steps > STEPS:
                w.lost.add("ran too long")
                return
            s, k = code[i], code[i]["Inst"]
            i += 1
            if k == "EX_Jump":
                i = at[s["CodeOffset"]]
            elif k == "EX_ComputedJump":
                to = self.ev(s["OffsetExpression"])
                if to not in at:
                    raise SystemExit(f"{self.o.cls} {self.name}: jump to {getattr(to, 'why', to)}, from {offset}")
                i = at[to]
            elif k == "EX_JumpIfNot":
                if not w.decide(self.ev(s["BooleanExpression"])):
                    i = at[s["CodeOffset"]]
            elif k == "EX_PushExecutionFlow":
                flow.append(s["PushingAddress"])
            elif k == "EX_PopExecutionFlow" or k == "EX_PopExecutionFlowIfNot" and not w.decide(self.ev(s["BooleanExpression"])):
                if not flow:
                    return
                i = at[flow.pop()]
            elif k == "EX_Return":
                return
            elif k != "EX_PopExecutionFlowIfNot":
                self.ev(s)

    # --- expressions
    def get(self, o, name):
        if not isinstance(o, Obj):
            return Unknown(f"{getattr(o, 'why', '?')}.{name}")
        if name in o.vars:
            return o.vars[name]
        if o.kind and name in o.kind["lines"]:
            return ("timeline", o, name)
        if o.kind and name in o.kind["vars"]:
            v = o.kind["vars"][name]
            if isinstance(v, list):
                v = o.vars[name] = list(v)
            # What a script changes on an enemy may have been changed before this attack; a spawned thing is new.
            if v is None or (not o.via and name in o.kind["written"] and isinstance(v, bool)):
                return Unknown("self." + name)
            if not o.via and name in o.kind["written"] and not isinstance(v, list):
                self.w.assumed.add(f"{name} = {getattr(v, 'why', v)}")
            return v
        return Unknown(name)

    def store(self, x, v, o=None):
        k = x.get("Inst")
        if isinstance(v, list):
            v = list(v)  # arrays are copied, not shared
        if k == "EX_Context" or k == "EX_Context_FailSilent" or k == "EX_ClassContext":
            t = self.ev(x["ObjectExpression"])
            if isinstance(t, Obj):
                self.store(x["ContextExpression"], v, t)
            elif kismet.prop(x["ContextExpression"].get("Variable")) == "IsCurrentAttackJumpable":  # on the enemy's stats
                self.o.vars["IsCurrentAttackJumpable"] = v
            return None
        name = kismet.prop(x.get("Variable"))
        if k in ("EX_LocalVariable", "EX_LocalOutVariable"):
            self.frame[name] = v
        elif k in ("EX_InstanceVariable", "EX_DefaultVariable"):
            (o or self.o).vars[name] = v

    def ev(self, x, on=None):
        if not isinstance(x, dict):
            return x
        k = x.get("Inst", "")
        if k in ("EX_LocalVariable", "EX_LocalOutVariable"):
            name = kismet.prop(x["Variable"])
            return self.frame[name] if name in self.frame else self.unset(name)
        if k in ("EX_InstanceVariable", "EX_DefaultVariable"):
            return self.get(self.o if on is None else on, kismet.prop(x["Variable"]))
        if k.startswith("EX_Let"):
            v = self.ev(x.get("Expression") or x.get("Assignment") or x.get("AssignmentExpression"))
            if "Variable" in x and isinstance(x["Variable"], dict) and "Inst" in x["Variable"]:
                self.store(x["Variable"], v)
            elif "DestinationProperty" in x:
                uber = kismet.short(x["DestinationProperty"]["Owner"]["ObjectName"])
                self.o.frame.setdefault(uber, {})[kismet.prop(x["DestinationProperty"])] = v
            return v
        if k in ("EX_Context", "EX_Context_FailSilent", "EX_ClassContext"):
            return self.ev(x["ContextExpression"], self.ev(x["ObjectExpression"]))
        if k in ("EX_FinalFunction", "EX_LocalFinalFunction", "EX_VirtualFunction", "EX_LocalVirtualFunction", "EX_CallMath"):
            f = x.get("Function") or x.get("VirtualFunctionName")
            name = kismet.short(f.get("ObjectName", "?")) if isinstance(f, dict) else str(f)
            target = self.o if on is None else on
            owner = re.search(r"'(\w+):", f["ObjectName"]) if isinstance(f, dict) and "FinalFunction" in k and not name.startswith("ExecuteUbergraph_") else None
            if owner and isinstance(target, Obj) and target.kind and name in target.kind["fns"]:
                name = f"{owner[1]}:{name}"  # exactly that class's version: often the parent's, from the one that replaces it
            return self.function(target, name, x.get("Parameters") or [])
        if k in ("EX_True", "EX_False"):
            return k == "EX_True"
        if k in ("EX_NoObject", "EX_NoInterface"):
            return None
        if k == "EX_Self":
            return self.o
        if k == "EX_ObjectConst":
            name = (x.get("Value") or {}).get("ObjectName", "")
            return ("class", kismet.short(name)) if "GeneratedClass'" in name else Unknown("asset " + kismet.short(name))
        if k in ("EX_DynamicCast", "EX_MetaCast", "EX_ObjToInterfaceCast", "EX_CrossInterfaceCast", "EX_InterfaceToObjCast", "EX_PrimitiveCast", "EX_Cast"):
            return self.ev(x.get("Target") or x.get("Expression"))
        if k == "EX_InterfaceContext":
            return self.ev(x["InterfaceValue"])
        if k == "EX_SwitchValue":
            i = self.ev(x["IndexTerm"])
            cases = [(self.ev(c["CaseIndexValueTerm"]), c["CaseTerm"]) for c in x.get("Cases", [])]
            if isinstance(i, Unknown):
                if {c for c, _ in cases} <= {True, False}:
                    i = self.w.decide(i)
                else:
                    return Unknown(i.why)
            return self.ev(next((t for c, t in cases if c == i and type(c) is type(i) or c == i), x["DefaultTerm"]))
        if k == "EX_SetArray" or k == "EX_ArrayConst":
            v = [self.ev(i) for i in x.get("Elements") or x.get("Values") or []]
            if x.get("AssigningProperty"):
                self.store(x["AssigningProperty"], v)
            return v
        if k == "EX_BindDelegate":
            self.store(x["Delegate"], ("delegate", self.ev(x["ObjectTerm"]), str(x["FunctionName"])))
            return None
        if k == "EX_InstanceDelegate":
            return ("delegate", self.o, str(x["FunctionName"]))
        if k in ("EX_AddMulticastDelegate", "EX_RemoveMulticastDelegate", "EX_ClearMulticastDelegate"):
            o, name = self.dispatcher(x["MulticastDelegate"] if "MulticastDelegate" in x else x.get("DelegateToClear"))
            if isinstance(o, Obj):
                d = self.ev(x.get("Delegate"))
                have = o.bound.setdefault(name, [])
                if k[3] == "C":
                    have.clear()
                elif k[3] == "R":
                    o.bound[name] = [b for b in have if b != d]
                elif d not in have:
                    have.append(d)
            elif k[3] == "A" and not isinstance(self.ev(x.get("Delegate")), Unknown):
                self.w.lost.add(f"binds {name} on an unknown object")
            return None
        if k == "EX_CallMulticastDelegate":
            o, name = self.dispatcher(x["Delegate"])
            args = [self.ev(p) for p in x.get("Parameters") or []]
            for _, target, fn in list(o.bound.get(name, [])) if isinstance(o, Obj) else ():
                if isinstance(target, Obj):
                    self.w.via = o.via
                    self.w.call(target, fn, args)
                    self.w.via = ()
            return None
        if k == "EX_StructConst":
            return ("struct", [self.ev(p) for p in x.get("Properties") or x.get("Value") or []] if isinstance(x.get("Properties") or x.get("Value") or [], list) else [])
        if k == "EX_SkipOffsetConst" or k.endswith("Const") and "Value" in x and not isinstance(x["Value"], dict):
            return x["Value"]
        if k in ("EX_StructMemberContext",):
            return Unknown(h.e(x))
        return Unknown(k) if k not in ("EX_Nothing", "EX_EndOfScript", "EX_Tracepoint", "EX_WireTracepoint") else None

    def unset(self, name):
        """A local nothing has set yet: zero, as the game clears them."""
        if re.match(r"Temp_(int|byte)", name):
            return 0
        return False if re.match(r"Temp_bool|K2Node_\w*bSuccess", name) else [] if "Array" in name else Unknown(name)

    def dispatcher(self, x):
        if x.get("Inst", "").startswith("EX_Context") or x.get("Inst") == "EX_ClassContext":
            return self.ev(x["ObjectExpression"]), kismet.prop(x["ContextExpression"].get("Variable"))
        return self.o, kismet.prop(x.get("Variable"))

    def wait(self, seconds, latent):
        """A Delay or anything like it: the function goes on at the offset in its latent info."""
        w, o = self.w, self.o
        offset, uber = latent[1][0], latent[1][2]
        if isinstance(seconds, Unknown):
            w.lost.add(f"{o.cls} waits {seconds.why}")
            return
        via = w.via

        def on():
            if not o.vars.get("#gone"):
                w.via = via
                w.call(o, uber, (), None) if offset is None else Run(w, o, uber, o.kind["fns"][uber], o.frame.setdefault(uber, {})).go(offset)
                w.via = ()
        w.later(max(seconds, 0.0), on)

    def function(self, on, name, params):
        w = self.w
        if name.startswith("ExecuteUbergraph_") and isinstance(on, Obj) and on.kind:
            f = on.kind["fns"].get(name)
            if f:
                Run(w, on, name, f, on.frame.setdefault(name, {})).go(self.ev(params[0]))
            return None
        if HITS.match(name):
            return self.hit(on, name, params)
        if name in ("Delay", "RetriggerableDelay"):
            return self.wait(self.ev(params[1]), self.ev(params[2]))
        if name == "BeginDeferredActorSpawnFromClass":
            return w.spawn(self.ev(params[1]), self.o)
        if name == "FinishSpawningActor":
            o = self.ev(params[0])
            if isinstance(o, Obj) and o.kind and not o.vars.get("#begun"):
                o.vars["#begun"] = True
                w.call(o, "ReceiveBeginPlay")
                for line, spec in o.kind["lines"].items():
                    if spec["auto"]:
                        w.play(o, line)
            return o
        if m := re.match(r"Set\w+PropertyByName$", name):
            o, v = self.ev(params[0]), self.ev(params[2])
            if isinstance(o, Obj):
                o.vars[str(self.ev(params[1]))] = v
            return None
        if name == "K2_DestroyActor" and isinstance(on, Obj):
            on.vars["#gone"] = True
            return None
        if isinstance(on, tuple) and on[0] == "timeline":
            return self.timeline(on[1], on[2], name, [self.ev(p) for p in params])
        if name == "SetGlobalTimeDilation":
            w.slowed.append((round(w.now, 4), self.ev(params[1])))
            return None
        if name == "IsLastActionEffectOfSkill":
            return w.last_effect
        if name == "LoadAsset" or name == "LoadAssetClass":
            args = [self.ev(p) for p in params]
            for a in args:
                if isinstance(a, tuple) and a[0] == "delegate" and isinstance(a[1], Obj):
                    w.call(a[1], a[2], [Unknown("asset")])
            return None
        if name.startswith("Array_") or name == "MakeArray":
            return self.array(name, params)
        if name in OPS or name in PURE:
            args = [self.ev(p) for p in params]
            bad = next((a for a in args if isinstance(a, Unknown) or a is None or isinstance(a, (tuple, Obj, list))), 0)
            if name in ("BooleanAND", "BooleanOR"):
                stop = name == "BooleanOR"
                if stop in [a for a in args if isinstance(a, bool)]:
                    return stop
                rest = [a for a in args if isinstance(a, Unknown)]
                if len(rest) == 2:
                    a, b = (w.decide(r) for r in rest)
                    return (a or b) if stop else (a and b)
                return rest[0] if rest else not stop
            if name == "Not_PreBool" and isinstance(args[0], Unknown):
                why = args[0].why
                return Unknown(why[4:] if why.startswith("not ") else "not " + why)
            if name.startswith("Select") and isinstance(args[2], (Unknown, bool)):
                return args[0] if w.decide(args[2]) else args[1]
            if bad != 0 or bad is None:
                return Unknown(h.e({"Inst": "EX_CallMath", "VirtualFunctionName": name, "Parameters": params}))
            return (OPS.get(name) or PURE[name])(*args)
        if name == "IsValid":
            a = self.ev(params[0])
            return Unknown("IsValid") if isinstance(a, Unknown) else a is not None
        if isinstance(on, Obj) and on.kind and name in on.kind["fns"] and not (not on.via and on.kind["fns"][name]["own"] in BASES):
            f = on.kind["fns"][name]
            args = [self.ev(p) for p in params]
            frame = w.call(on, name, args) or {}
            for (p, out), x in zip(f["params"], params):
                if out and isinstance(x, dict) and x.get("Inst") in ("EX_LocalVariable", "EX_InstanceVariable", "EX_LocalOutVariable"):
                    self.store(x, frame.get(p, Unknown(p)))
            return frame.get("ReturnValue", Unknown(name))
        # Not followed: what it gives back isn't known.
        for x in params:
            if isinstance(x, dict) and x.get("Inst") == "EX_LocalVariable" and kismet.prop(x["Variable"]).startswith("CallFunc_" + re.sub(r"\W", "_", name)):
                local = kismet.prop(x["Variable"])
                self.store(x, [Unknown(f"hero {i}") for i in range(3)] if re.search(r"Heroes|AllHero|AlliedCharacters", local) else Unknown(local))
        return Unknown(name)

    def array(self, name, params):
        a = self.ev(params[0])
        if isinstance(a, Unknown):
            a = [Unknown(a.why + " item")]
        if not isinstance(a, list):
            a = []
        rest = [self.ev(p) for p in params[1:]]
        n = rest[0] if rest else None
        if name == "Array_Length":
            return len(a)
        if name == "Array_LastIndex":
            return len(a) - 1
        if name == "Array_Get":
            self.store(params[2], (a[n] if 0 <= n < len(a) else None) if isinstance(n, int) else a[0] if len(a) == 1 else Unknown("array item"))
        elif name == "Array_Random":
            for p in params[1:]:
                local = kismet.prop(p.get("Variable"))
                self.store(p, Unknown("a random one") if "Index" in local or len(a) != 1 else a[0])
        elif name in ("Array_Add", "Array_AddUnique"):
            if name == "Array_Add" or not any(n is v for v in a):
                a.append(n)
            return len(a) - 1
        elif name == "Array_Clear":
            a.clear()
        elif name == "Array_Append":
            a.extend(n if isinstance(n, list) else [])
        elif name == "Array_Contains":
            return any(n is v or not isinstance(n, (Unknown, Obj)) and n == v for v in a)
        elif name == "Array_Set" and isinstance(n, int):
            while len(a) <= n:
                a.append(None)
            a[n] = rest[1]
        elif name == "Array_Remove" and isinstance(n, int) and 0 <= n < len(a):
            a.pop(n)
        elif name == "Array_RemoveItem":
            a[:] = [v for v in a if v is not n]
        return Unknown(name)

    def timeline(self, o, line, name, args):
        w = self.w
        if name == "SetPlayRate":
            o.rates[line] = args[0]
        elif name in ("PlayFromStart", "Play"):
            w.play(o, line)
        elif name in ("ReverseFromEnd", "Reverse"):
            w.play(o, line, True)
        elif name == "Stop":
            o.plays[line] = o.plays.get(line, 0) + 1
        elif name == "SetTimelineLength":
            w.lost.add(f"{o.cls} {line}: length changed")
        return Unknown(name)

    def hit(self, on, name, params):
        w = self.w
        if name in ("ReceiveDamage", "DealDamages"):
            jump, grad = self.o.vars.get("IsCurrentAttackJumpable", False), False
        else:
            a = [self.ev(p) for p in params][1 if name.endswith("Character") else 0:]
            jump, grad = (a[1], a[2]) if len(a) > 2 else (Unknown("?"), Unknown("?"))
        kind = "gradient" if grad is True else "jump" if jump is True else "unknown" if isinstance(jump, Unknown) or isinstance(grad, Unknown) else "normal"
        w.hits.append((round(w.now, 4), kind, w.via or self.o.via))
        for x in params:
            if isinstance(x, dict) and x.get("Inst") == "EX_LocalVariable" and "CallFunc_" + name in kismet.prop(x["Variable"]):
                self.store(x, Unknown("HasHit"))
        return Unknown("HasHit")


PURE = {
    "Add_DoubleDouble": lambda a, b: a + b, "Subtract_DoubleDouble": lambda a, b: a - b,
    "Multiply_DoubleDouble": lambda a, b: a * b, "Divide_DoubleDouble": lambda a, b: a / b if b else 0.0,
    "Multiply_IntInt": lambda a, b: a * b, "Divide_IntInt": lambda a, b: int(a / b) if b else 0,
    "Multiply_IntFloat": lambda a, b: a * b, "Conv_IntToDouble": float, "Conv_IntToFloat": float, "Conv_DoubleToInt": int, "FTrunc": int,
    "Less_DoubleDouble": lambda a, b: a < b, "LessEqual_DoubleDouble": lambda a, b: a <= b, "Greater_DoubleDouble": lambda a, b: a > b,
    "GreaterEqual_DoubleDouble": lambda a, b: a >= b, "EqualEqual_DoubleDouble": lambda a, b: a == b, "NotEqual_DoubleDouble": lambda a, b: a != b,
    "EqualEqual_BoolBool": lambda a, b: a == b, "NotEqual_BoolBool": lambda a, b: a != b, "Conv_ByteToInt": int, "Conv_IntToByte": int,
    "Not_PreBool": lambda a: not a, "BooleanAND": None, "BooleanOR": None, "SelectInt": None, "SelectFloat": None, "SelectObject": None,
    "Max": max, "Min": min, "FMax": max, "FMin": min, "Clamp": lambda v, a, b: max(a, min(b, v)), "FClamp": lambda v, a, b: max(a, min(b, v)),
    "RandomBool": lambda: Unknown("RandomBool"),
}
LIB = None


def simulate(lib, seq, cls, handler, answers):
    w = World(lib, answers)
    w.via = ()
    enemy = Obj(w, cls)
    if "ReceiveBeginPlay" in enemy.kind["fns"]:  # only for the lists it fills, such as where things spawn
        w.call(enemy, "ReceiveBeginPlay")
        enemy.vars = {k: v for k, v in enemy.vars.items() if isinstance(v, list)}
        w = World(lib, answers)
        w.via, enemy.world, enemy.frame, enemy.plays = (), w, {}, {}
    director = Obj(w, seq["director"]) if seq["director"] else None
    effects = seq["effects"]
    for t, fn in seq["keys"]:
        f = director.kind["fns"].get(fn)
        if f:
            w.now = 0.0
            w.later(t, lambda fn=fn, f=f: w.call(director, fn, [enemy] * len(f["params"])))
    for n, t in enumerate(effects if handler else ()):
        def go(n=n):
            w.last_effect = n == len(effects) - 1
            w.call(enemy, handler, [n])
        w.later(t, go)
    w.run(max([t for t, _ in seq["keys"]] + list(effects), default=0.0) + END)
    return w


def read_sequence(path):
    d = json.load(open(path, encoding="utf-8"))
    res = next(((x.get("Properties") or {}).get("TickResolution", {}).get("Numerator", 24000) for x in d if x["Type"] == "MovieScene"), 24000)
    keys = []
    for x in d:
        if x["Type"] == "MovieSceneEventTriggerSection":
            c = (x.get("Properties") or {}).get("EventChannel", {})
            keys += [(t["Value"] / res, kismet.short(f["ObjectName"])) for t, v in zip(c.get("KeyTimes", []), c.get("KeyValues", []))
                     if (f := (v.get("Ptrs") or {}).get("Function"))]
    director = next((x["Name"] for x in d if x["Type"].endswith("GeneratedClass")), None)
    return sorted(keys), director


def one(job):
    path, name, effects, users, paths = job
    global LIB
    if LIB is None:
        LIB = Lib(paths)
    keys, director = read_sequence(path)
    if director:
        LIB.paths[director.removesuffix("_C")] = path
    seq = {"keys": keys if director else [], "director": director, "effects": effects}
    rows = []
    for cls, handler in users:
        first = simulate(LIB, seq, cls, handler, {})
        runs = [({}, first)]
        asked, tried = dict(first.asked), set()
        while todo := [c for c in asked if c not in tried][:1]:
            if len(tried) >= 14:
                break
            c = todo[0]
            tried.add(c)
            w = simulate(LIB, seq, cls, handler, {c: True})
            runs.append(({c: True}, w))
            asked |= {k: v for k, v in w.asked.items() if k not in asked}
        times = {}
        for answers, w in runs:
            for hit in set(w.hits):
                times.setdefault(hit, []).append(answers)
        hits = []
        for (t, kind, via), when in sorted(times.items()):
            doubts = [] if len(when) == len(runs) else sorted(c for a in when for c in a) if {} not in when else \
                ["not " + c for a, _ in runs for c in a if a not in when]
            hits.append([t, kind, doubts, list(via)])
        lost = sorted(set().union(*(w.lost for _, w in runs)) | {"no script for " + m for _, w in runs for m in w.missing})
        if hits or lost:
            rows.append({"class": cls, "hits": hits, "lost": lost, "assumed": sorted(set().union(*(w.assumed for _, w in runs))), "slowed": sorted({s for _, w in runs for s in w.slowed if not isinstance(s[1], Unknown)})})
    return name, rows


def main():
    args = sys.argv[1:]
    root, extra, times, effects, out = args[:5]
    paths = {}
    for folder in (extra, root):
        for p in glob.glob(os.path.join(folder, "**", "*.json"), recursive=True):
            if not os.path.basename(p).startswith("SEQ_"):
                paths[os.path.basename(p)[:-5]] = p
    paths |= {os.path.basename(p)[:-5]: p for p in args[5:]}
    data, handlers = (json.load(open(p, encoding="utf-8")) for p in (times, effects))
    jobs = []
    for path, s in data.items():
        name = path.rsplit("/", 1)[-1][:-5]
        users = {(r["class"], r["handler"]) for r in handlers.get(name) or [] if r["class"]}
        users = users or {(k["class"], None) for k in s["keys"] if k["known"]}
        if users:
            jobs.append((os.path.join(root, path), name, s["effects"], sorted(users, key=str), paths))
    jobs.sort(key=lambda j: str(j[3]))
    with ProcessPoolExecutor(6) as ex:
        result = {n: rows for n, rows in ex.map(one, jobs, chunksize=8) if rows}
    json.dump(dict(sorted(result.items())), open(out, "w", encoding="utf-8"), indent=1)
    print(len(jobs), "sequences run;", sum(any(r["hits"] for r in rows) for rows in result.values()), "with hits listed")


if __name__ == "__main__":
    main()
