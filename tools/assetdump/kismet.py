"""Prints the Blueprint functions in an assetdump JSON as readable pseudo-code.

    python kismet.py <asset.json> [function-name-filter]

Each line is "offset: statement". Jumps name their target offset; the ubergraph's entry points
are the offsets other functions pass to ExecuteUbergraph_<name>.
"""
import json
import re
import sys


def short(obj_name):
    # "Function'WBP_X_C:ShowTooltip'" -> "ShowTooltip"; "Class'/Script/UMG.Widget'" -> "Widget"
    # The name itself can hold a quote: "Function'BP_X_C:Goblu's Call'".
    s = obj_name[obj_name.index("'") + 1:obj_name.rindex("'")] if obj_name.count("'") > 1 else obj_name
    return s.rsplit(":", 1)[-1].rsplit(".", 1)[-1]


plain_names = False  # the tracing tools set this: they find calls by pattern


def fn(name):
    """A function's name. Blueprint ones can hold anything ("Hit x1,2", "HitNormal+fx", "X (Director BP)")."""
    return re.sub(r"\W", "_", name) if plain_names and re.search(r"[^\w ?]", name) else name


def prop(p):
    if not p:
        return "?"
    if "Property" in p:
        p = p["Property"]
    return p.get("Name", "?")


def e(x):
    if x is None:
        return ""
    if isinstance(x, list):
        return ", ".join(e(i) for i in x)
    if not isinstance(x, dict):
        return str(x)
    i = x.get("Inst", "")
    if i in ("EX_LocalVariable", "EX_InstanceVariable", "EX_LocalOutVariable", "EX_DefaultVariable"):
        v = prop(x.get("Variable"))
        return ("self." if i == "EX_InstanceVariable" else "") + v
    if i in ("EX_IntConst", "EX_FloatConst", "EX_DoubleConst", "EX_ByteConst", "EX_Int64Const", "EX_UInt64Const", "EX_IntConstByte"):
        return str(x.get("Value"))
    if i == "EX_True":
        return "true"
    if i == "EX_False":
        return "false"
    if i in ("EX_NoObject", "EX_NoInterface"):
        return "null"
    if i == "EX_Self":
        return "self"
    if i in ("EX_StringConst", "EX_UnicodeStringConst"):
        return json.dumps(x.get("Value"))
    if i == "EX_NameConst":
        return f"'{x.get('Value')}'"
    if i == "EX_TextConst":
        v = x.get("Value", {})
        return "text" + json.dumps(v.get("SourceString") or v.get("LocalizedSource") or v.get("TableIdString") or str(v)[:80])
    if i == "EX_ObjectConst":
        return short((x.get("Value") or {}).get("ObjectName", "null"))
    if i in ("EX_Let", "EX_LetObj", "EX_LetBool", "EX_LetWeakObjPtr", "EX_LetDelegate", "EX_LetMulticastDelegate", "EX_LetValueOnPersistentFrame"):
        dst = e(x.get("Variable")) if "Variable" in x else prop(x.get("DestinationProperty"))
        return f"{dst} = {e(x.get('Expression') or x.get('Assignment') or x.get('AssignmentExpression'))}"
    if i in ("EX_FinalFunction", "EX_LocalFinalFunction", "EX_VirtualFunction", "EX_LocalVirtualFunction", "EX_CallMath"):
        f = x.get("Function") or x.get("VirtualFunctionName")
        name = fn(short(f.get("ObjectName", "?")) if isinstance(f, dict) else str(f))
        return f"{name}({e(x.get('Parameters', []))})"
    if i == "EX_Context" or i == "EX_ClassContext" or i == "EX_Context_FailSilent":
        return f"{e(x.get('ObjectExpression'))}.{e(x.get('ContextExpression'))}"
    if i == "EX_StructMemberContext":
        return f"{e(x.get('StructExpression'))}.{prop(x.get('Property'))}"
    if i == "EX_Jump":
        return f"goto {x.get('CodeOffset')}"
    if i == "EX_JumpIfNot":
        return f"if not ({e(x.get('BooleanExpression'))}) goto {x.get('CodeOffset')}"
    if i == "EX_ComputedJump":
        return f"goto computed {e(x.get('CodeOffsetExpression'))}"
    if i == "EX_PushExecutionFlow":
        return f"push flow {x.get('PushingAddress')}"
    if i == "EX_PopExecutionFlow":
        return "pop flow"
    if i == "EX_PopExecutionFlowIfNot":
        return f"pop flow if not ({e(x.get('BooleanExpression'))})"
    if i == "EX_Return":
        r = e(x.get("ReturnExpression") or x.get("Expression"))
        return "return" + (f" {r}" if r else "")
    if i in ("EX_Nothing", "EX_EndOfScript", "EX_Tracepoint", "EX_WireTracepoint", "EX_InstrumentationEvent"):
        return ""
    if i in ("EX_DynamicCast", "EX_MetaCast", "EX_ObjToInterfaceCast", "EX_CrossInterfaceCast", "EX_InterfaceToObjCast"):
        cls = x.get("ClassPtr") or x.get("InterfaceClass") or {}
        return f"cast<{short(cls.get('ObjectName', '?'))}>({e(x.get('Target') or x.get('Expression'))})"
    if i == "EX_PrimitiveCast":
        return e(x.get("Target") or x.get("Expression"))
    if i == "EX_SwitchValue":
        cases = "; ".join(f"{e(c.get('CaseIndexValueTerm'))}: {e(c.get('CaseTerm'))}" for c in x.get("Cases", []))
        return f"switch({e(x.get('IndexTerm'))}) {{{cases}; default: {e(x.get('DefaultTerm'))}}}"
    if i == "EX_StructConst":
        return "{" + e(x.get("Properties") or x.get("Value") or []) + "}"
    if i in ("EX_ArrayConst", "EX_SetArray"):
        to = f"{e(x['AssigningProperty'])} = " if x.get("AssigningProperty") else ""
        return to + "[" + e(x.get("Elements") or x.get("Values") or []) + "]"
    if i in ("EX_BindDelegate", "EX_AddMulticastDelegate", "EX_RemoveMulticastDelegate", "EX_ClearMulticastDelegate"):
        return f"{i[3:]}({e(x.get('Delegate'))}, {fn(str(x.get('FunctionName') or ''))}{e(x.get('ObjectTerm'))}{e(x.get('DelegateToAdd'))})"
    if i == "EX_InstanceDelegate":
        return f"delegate {fn(str(x.get('FunctionName')))}"
    # Fallback: instruction and its nested expressions.
    kids = [e(v) for k, v in x.items() if isinstance(v, (dict, list)) and k not in ("Owner",)]
    return f"{i[3:]}({', '.join(k for k in kids if k)})"


def main(path, filt=""):
    for ex in json.load(open(path, encoding="utf-8")):
        code = ex.get("ScriptBytecode")
        if not code or filt.lower() not in ex["Name"].lower():
            continue
        params = [c.get("Name") for c in ex.get("ChildProperties", []) if "Parm" in c.get("PropertyFlags", "")]
        print(f"\n== {ex['Name']}({', '.join(params)})")
        for st in code:
            s = e(st)
            if s:
                print(f"  {st.get('StatementIndex', '?'):>5}: {s}")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else "")
