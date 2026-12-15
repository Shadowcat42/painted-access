"""Survey of free-aim parts in the exported enemy battle Blueprints.

For each enemy: its BP_FreeAimTargetPart components (variable name, the bone or socket it is
attached to, its shapes) and any separate free-aim targets it registers or spawns. Part types and
damage multipliers are not trusted from the export (the mappings misread BP_FreeAimTargetPart's
properties); the mod logs those at run time.

    python tools/assetdump/freeaim_survey.py assets/enemies > survey.md
"""
import json
import pathlib
import re
import sys


def objects(path):
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return []


def short(ref):
    m = re.search(r"'([^']*)'", ref or "")
    return (m.group(1) if m else ref or "").split(":")[-1].split(".")[-1]


def survey(path):
    objs = objects(path)
    nodes = {o.get("Name"): o for o in objs if o.get("Type") == "SCS_Node"}
    parts = []
    for node in nodes.values():
        props = node.get("Properties", {})
        cls = short(props.get("ComponentClass", {}).get("ObjectName"))
        if cls != "BP_FreeAimTargetPart_C":
            continue
        shapes = []
        for child in props.get("ChildNodes", []):
            name = short(child.get("ObjectName")).split(".")[-1]
            c = nodes.get(name, {}).get("Properties", {})
            shapes.append(short(c.get("ComponentClass", {}).get("ObjectName")).replace("Component", "").lower())
        parts.append((props.get("InternalVariableName", "?"), props.get("AttachToName", ""), shapes))
    text = path.read_text(encoding="utf-8", errors="ignore")
    external = "RegisterExternalFreeAimTarget" in text
    targets = sorted({t for t in re.findall(r"(BP_[A-Za-z0-9_]*FreeAim[A-Za-z0-9_]*_C)", text) if not t.endswith("K2Node_C")} -
                     {"BP_FreeAimTargetPart_C", "BP_FreeAimShooterBattleComponent_C", "BP_FreeAimProjectile_Base_C",
                      "BP_FreeAimProjectile_Battle_C"})
    return parts, external, targets


def main(root):
    files = sorted(pathlib.Path(root).rglob("BP_EnemyBattle*.json"))
    print("| Enemy Blueprint | Parts (variable @ bone: shapes) | Separate targets |")
    print("|---|---|---|")
    with_parts = 0
    for f in files:
        parts, external, targets = survey(f)
        if not parts and not external and not targets:
            continue
        with_parts += 1
        ps = "; ".join(f"{v} @ {b or '-'}: {'+'.join(s) or 'no shape'}" for v, b, s in parts) or "none"
        ts = ", ".join(targets) + (" (registers)" if external else "")
        print(f"| {f.stem} | {ps} | {ts.strip(', ') or '-'} |")
    print(f"\n{with_parts} of {len(files)} enemy Blueprints have free-aim parts or targets.")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "assets/enemies")
