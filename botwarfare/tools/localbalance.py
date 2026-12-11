#!/usr/bin/env python
"""Find xsk's local-stack trap: a jump that leaves the locals unbalanced.

Engine quirk: "`break` out of a block that created a local shifts every local
after the loop". Plutonium compiles loose GSC with xsk, the compiler inside
tools/gsc/gsc-tool.exe. A local first assigned inside a nested block is created
where it is assigned and removed only where that block ENDS NORMALLY. `break`
compiles to a plain jump with no removal, and locals are read by position from
the top of the local stack, so after such a jump every local read yields its
neighbour. Nothing errors at the misread. It cost H-054 two days.

This compiles and disassembles each file and, for every function, walks every
control-flow edge counting locals created and removed. A label reached with two
different counts is a path on which the compiler's numbering and the VM's stack
disagree.

    python tools/localbalance.py src          # the mod, over gsctool's merged tree
    python tools/localbalance.py --asm F ...  # existing .gscasm listings
    python tools/localbalance.py --selftest   # the two canaries, both directions

Scanning the mod runs the canaries first and fails if the trap canary is not
caught or the fixed one is flagged, so a scanner that has gone blind cannot pass
the build.

A canary of a switch case inside a loop -- where the case creates `goal`, then
breaks both from an `if` inside the case and from the case itself -- IS flagged
("reached with depth 2 ... and 3"). Some other switch shape may still escape it;
none is known.
"""

from __future__ import annotations

import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gsctool  # noqa: E402  -- TOOL, stock_tree, merged_tree

CREATE = {"OP_SafeCreateVariableFieldCached", "OP_SetNewLocalVariableFieldCached0",
          "OP_CreateLocalVariable", "OP_EvalNewLocalArrayRefCached0",
          "OP_EvalNewLocalVariableRefCached0"}
COND = {"OP_JumpOnFalse", "OP_JumpOnTrue", "OP_JumpOnFalseExpr", "OP_JumpOnTrueExpr"}
READS = re.compile(r"^OP_(EvalLocalVariable|EvalLocalArray|SetLocalVariableField|"
                   r"EvalLocalVariableRef|EvalLocalArrayRef|EvalLocalVariableObject|"
                   r"ClearLocalVariableField)Cached(\d)?$")

# The trap and its fix, the smallest shape of bc5df34's walk loop: `goal` is
# created inside an if-body and the break leaves that body. The fix declares it
# before the loop.
CANARY_BAD = (
    "walk()\n{\n\tfor ( i = 0; i < 3; i++ )\n\t{\n\t\tif ( i > 0 )\n\t\t{\n"
    "\t\t\tgoal = i + 1;\n\n\t\t\tif ( goal > 1 )\n\t\t\t{\n\t\t\t\tbreak;\n"
    "\t\t\t}\n\t\t}\n\t}\n\n\tout = 7;\n\treturn out;\n}\n")
CANARY_GOOD = CANARY_BAD.replace("walk()\n{\n", "walk()\n{\n\tgoal = 0;\n\n", 1)


def subs(text):
    cur, body = None, []
    for ln in text.splitlines():
        if ln.startswith("sub:"):
            cur, body = ln[4:], []
        elif ln.startswith("end:"):
            yield cur, body
            cur = None
        elif cur is not None and ln.strip():
            body.append(ln)


def analyse(name, body):
    # items: ("label", name) | ("op", op, args) | ("case", target)
    items = []
    for ln in body:
        s = ln.strip()
        if ln.startswith("\t\t\t"):
            items.append(("case", s.split()[-1], s.split()[0]))
        elif ln.startswith("\t\t"):
            parts = s.split(" ", 1)
            items.append(("op", parts[0], parts[1] if len(parts) > 1 else ""))
        else:
            items.append(("label", s))
    labels = {it[1]: i for i, it in enumerate(items) if it[0] == "label"}
    depth_at = {}
    op_depth = {}
    problems = []
    work = [(0, 0, "entry")]
    while work:
        i, d, via = work.pop()
        while i < len(items):
            it = items[i]
            if it[0] == "label":
                prev = depth_at.get(i)
                if prev is not None:
                    if prev[0] != d:
                        problems.append(f"{name}: {it[1]} reached with depth {prev[0]} "
                                        f"(from {prev[1]}) and {d} (from {via})")
                    break
                depth_at[i] = (d, via)
                i += 1
                continue
            if it[0] == "case":
                i += 1
                continue
            op, args = it[1], it[2]
            m = READS.match(op)
            if m:
                idx = int(m.group(2)) if m.group(2) else int(args.split()[0])
                if idx >= d:
                    problems.append(f"{name}: {op} {idx} with only {d} locals (after {via})")
            op_depth[i] = d
            if op in CREATE:
                d += 1
            elif op == "OP_RemoveLocalVariables":
                d -= int(args)
            where = f"{op} near item {i}"
            if op in ("OP_End", "OP_Return"):
                break
            if op in ("OP_jump", "OP_jumpback", "OP_switch"):
                work.append((labels[args], d, where))
                break
            if op in COND:
                work.append((labels[args], d, where))
            if op == "OP_endswitch":
                j, has_default = i + 1, False
                while j < len(items) and items[j][0] == "case":
                    work.append((labels[items[j][1]], d, where))
                    has_default |= items[j][2] == "default"
                    j += 1
                if has_default:
                    break
                i = j
                continue
            via = where if op in CREATE or op == "OP_RemoveLocalVariables" else via
            i += 1
    # A label reached only by jumps (the exit of a loop with no test, left by
    # break alone) has no second path to disagree with. A loop's closing
    # jumpback sits at the loop head's depth, which is the depth its exit must
    # have, so compare against that. NOT a plain jump: an if/else whose
    # branches both create one local legitimately leaves the then-branch's
    # jump a slot above the else label (updateaimoffset, walk_loop).
    for t, it in enumerate(items):
        if it[0] != "label" or t == 0 or t not in depth_at:
            continue
        p = items[t - 1]
        if p[0] == "op" and p[1] == "OP_jumpback" and (t - 1) in op_depth:
            if op_depth[t - 1] != depth_at[t][0]:
                problems.append(f"{name}: {it[1]} entered at depth {depth_at[t][0]} "
                                f"but the {p[1]} above it sits at {op_depth[t - 1]}")
    return problems


def listing(rel: str, cwd: Path) -> str | None:
    """Compile and disassemble one file inside `cwd`; the .gscasm text, or None.

    gsc-tool writes compiled/iw5/<basename>.gscbin and
    disassembled/iw5/<basename>.gscasm under the working directory, flattening
    the path, so files are done one at a time and the output is cleared around
    each -- two files sharing a basename would otherwise overwrite each other.
    """
    outs = [cwd / "compiled", cwd / "disassembled"]
    for d in outs:
        shutil.rmtree(d, ignore_errors=True)
    try:
        subprocess.run([str(gsctool.TOOL), "-m", "comp", "-g", "iw5", "-s", "pc", rel],
                       cwd=cwd, capture_output=True, text=True)
        bins = list((cwd / "compiled").rglob("*.gscbin"))
        if len(bins) != 1:
            return None
        subprocess.run([str(gsctool.TOOL), "-m", "disasm", "-g", "iw5", "-s", "pc",
                        bins[0].relative_to(cwd).as_posix()],
                       cwd=cwd, capture_output=True, text=True)
        asms = list((cwd / "disassembled").rglob("*.gscasm"))
        if len(asms) != 1:
            return None
        return asms[0].read_text(encoding="utf-8", errors="replace")
    finally:
        for d in outs:
            shutil.rmtree(d, ignore_errors=True)


def selftest() -> int:
    """Both directions: the trap is caught and its fix is not flagged.

    A scanner tested only on the bug is half tested; this repo has twice
    shipped a canary too eager to pass healthy input.
    """
    if not gsctool.TOOL.is_file():
        print(f"localbalance selftest: cannot run -- no gsc-tool at {gsctool.TOOL}")
        return 1
    bad = 0
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        for name, src, want in (("bad", CANARY_BAD, True), ("good", CANARY_GOOD, False)):
            (tmp / f"{name}.gsc").write_text(src, encoding="utf-8")
            text = listing(f"{name}.gsc", tmp)
            found = [] if text is None else list(subs(text))
            if len(found) != 1:
                print(f"  BROKEN: canary {name} gave {len(found)} function(s), wanted 1 "
                      "-- the scanner read nothing, which is not a pass")
                bad += 1
                continue
            probs = analyse(*found[0])
            if bool(probs) != want:
                print(f"  BROKEN: canary {name} -> {len(probs)} problem(s), "
                      f"wanted {'some' if want else 'none'}")
                bad += 1
    print("localbalance selftest:", "OK, trap caught and fix passed" if not bad
          else f"BROKEN, {bad} case(s)")
    return 1 if bad else 0


def scan_mod(root: str) -> int:
    src = Path(root).resolve()
    if not gsctool.TOOL.is_file():
        print("localbalance: skipped -- no gsc-tool")
        return 0
    stock = gsctool.stock_tree()
    if stock is None:
        print("localbalance: skipped -- no stock IW5 GSC tree (see gsctool.py)")
        return 0
    if selftest():
        print("localbalance: the canaries failed, so a clean scan would mean nothing")
        return 1

    cwd = gsctool.merged_tree(src, stock)
    files = sorted(src.rglob("*.gsc"))
    problems, skipped, nsubs = [], [], 0
    for p in files:
        rel = p.relative_to(src).as_posix()
        text = listing(rel, cwd)
        if text is None:
            skipped.append(rel)
            continue
        for name, body in subs(text):
            nsubs += 1
            problems += [f"{rel}: {x}" for x in analyse(name, body)]
    for x in problems:
        print(x)
    print(f"localbalance: {len(files) - len(skipped)} file(s), {nsubs} function(s), "
          f"{len(problems)} unbalanced jump(s)")
    if skipped:
        # gsctool.py lets these compile errors through as Plutonium builtins it
        # does not know; they produce no listing, so they were NOT scanned.
        print(f"  not scanned (no listing): {', '.join(skipped)}")
    return 1 if problems else 0


if __name__ == "__main__":
    a = sys.argv[1:]
    if a == ["--selftest"]:
        sys.exit(selftest())
    if a[:1] == ["--asm"]:
        total = 0
        for f in a[1:]:
            for name, body in subs(Path(f).read_text(encoding="utf-8", errors="replace")):
                for x in analyse(name, body):
                    print(f"{Path(f).name}: {x}")
                    total += 1
        sys.exit(1 if total else 0)
    sys.exit(scan_mod(a[0] if a else "src"))
