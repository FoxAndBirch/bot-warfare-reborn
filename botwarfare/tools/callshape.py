"""Call shapes of the plugin's builtins: does every GSC call fit the adapter wrapper it goes through, and does every op
get the arguments its DLL glue reads?

The mod never names a builtin: it calls level.bot_builtins[ "key" ], which a loose adapter (tools/plugin/*adapter*.gsc)
fills with a GSC wrapper of a FIXED parameter count (botnav_op_v1 is do_botnav_op_v1( op, a, b, c )). A call with more
arguments than the wrapper declares prints OP_checkclearparams, and the engine drops the extras and continues:
the DLL then answers a call that lost its arguments.

    python botwarfare/tools/callshape.py [TREE] [--notes] every builtin call in TREE (default botwarfare/src), against
                                                         the adapters in tools/plugin; --notes also lists the calls it
                                                         could not judge (failures and warnings always print)
    python botwarfare/tools/callshape.py --selftest      both ways: a call wider than its wrapper fails, a fitting one
                                                         passes; an op given the wrong count fails, the right one passes

Checks, per call (direct "[[ level.bot_builtins[ "k" ] ]]( ... )", through a table alias "b = level.bot_builtins;"
then "[[ b[ "k" ] ]]( ... )", or through a key alias "f = level.bot_builtins[ "k" ];" then "[[ f ]]( ... )", within
one function, level fields included):
  1. WIDTH: its top-level arguments fit the wrapper the SHIPPED adapter (tools/plugin/botnav_adapter.gsc, the one
     Bot-Play pairs with the DLL) registers for the key, or it FAILS. A key only lab adapters register is judged
     against each of them as a WARNING (a lab job placing that adapter would drop arguments). A key no adapter on
     this tree registers is a note: its adapter is elsewhere (another branch) and cannot be judged here.
  2. ARITY: when the first argument is a string literal op that OPS below declares, the values after it match the
     declared count (an int literal action selects the row where an op has actions). A staging call (recoil_v1 action
     16, "count, values") adds its values to the next consuming call in the same function, whose first value after the
     action is the staged count; the check pairs them, and a staging call whose count is not what it carries fails. An op literal OPS does not declare is listed, not failed: add its row when
     its glue is read.
Calls whose key or op is not a literal are listed as unresolved.
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
SRC = HERE.parent / "src"
ADAPTERS = REPO / "tools" / "plugin"
SHIPPED = ADAPTERS / "botnav_adapter.gsc"
OPCODES_HDR = ADAPTERS / "botnav_opcodes.hpp"

# The values each op's glue reads after the op string (or integer opcode from botnav_opcodes.hpp). An int is the count;
# a set lists the counts allowed; a dict is keyed by the action (the first value, an int literal) and counts the values
# after the action. "stage" marks the recoil staging action; a consumer's count includes what was staged.
OPS: dict[str, object] = {
    "botchat_open_v1": 1,
    "botchat_status_v1": 0,
    "weapondata_open_v1": 1, "weapondata_rows_v1": 1, "weapondata_atts_v1": 1, "weapondata_excl_v1": 1,
    "weapondata_kick_v1": 1, "weapondata_times_v1": 1,
    "rng_v1": {0: 0, 1: 1},
    "fm_off_v1": 1, "fm_path_v1": 3, "fm_link_v1": 3, "fm_aim_v1": 3, "fm_seed_v1": 3, "fm_stats_v1": 1,
    "fm_poly_line_v1": 1, "fm_prog_arm_v1": 3, "fm_prog_poll_v1": 1, "fm_prog_abort_v1": 2,
    "recoil_v1": {0: 1, 1: 12, 2: 11, 3: 17, 4: 22, 5: 2, 6: 1, 7: 2, 8: 1, 11: 60, 12: 6, 13: {2, 61}, 14: {2, 7},
                  16: "stage"},
    "ev_damage_v2": {5, 7},
    "body_skill_profile_v1": 2,
    "brain_mode_ctx_v1": 6,
    "brain_human_ctx_v1": 7,
    "loadout_live_v1": 0,
    "loadout_plan_direct_v1": {3, 7, 8},
    "loadout_seed_reset_v1": 0,
    "loadout_seed_gun_v1": 3,
    "loadout_seed_compatible_v1": 2,
    "loadout_seed_streak_v1": {4, 5},
    "loadout_seed_commit_v1": 0,
}
CONSUMERS = {("recoil_v1", 4), ("recoil_v1", 11), ("recoil_v1", 13)}   # take a staged count as their first value


# Fallback names while new integer opcodes are landing in tools/plugin/botnav_opcodes.hpp.
PENDING_OPCODES: dict[int, str] = {
    418: "brain_mode_ctx_v1",
    419: "brain_human_ctx_v1",
}


def load_opcodes(header: Path = OPCODES_HDR) -> dict[int, str]:
    """Parse tools/plugin/botnav_opcodes.hpp -> {int_id: op_name} (single source of truth for int opcodes)."""
    if not header.is_file():
        raise FileNotFoundError(f"required opcode header missing: {header}")
    t = strip_comments(header.read_text(encoding="utf-8", errors="replace"))
    enum_m = re.search(r"enum\s+class\s+BotOp\s*:\s*int\s*\{(.*?)\}\s*;", t, re.S)
    if not enum_m:
        raise ValueError(f"{header}: missing enum class BotOp")
    ids: dict[str, int] = {}
    for m in re.finditer(r"\b(k[A-Za-z0-9_]+)\s*=\s*(\d+)\b", enum_m.group(1)):
        ids[m.group(1)] = int(m.group(2))
    out: dict[int, str] = {}
    for m in re.finditer(r'\{\s*BotOp::(k[A-Za-z0-9_]+)\s*,\s*Subsystem::k[A-Za-z0-9_]+\s*,\s*"([^"]+)"\s*\}', t):
        enum_name, op_name = m.groups()
        if enum_name not in ids:
            raise ValueError(f"{header}: kOpTable references unknown BotOp::{enum_name}")
        code = ids[enum_name]
        if code in out:
            raise ValueError(f"{header}: duplicate opcode id {code}")
        out[code] = op_name
    for code, op_name in PENDING_OPCODES.items():
        out.setdefault(code, op_name)
    return out


def strip_comments(t: str) -> str:
    out, i, n = [], 0, len(t)
    while i < n:
        if t.startswith("//", i):
            j = t.find("\n", i)
            i = n if j < 0 else j
        elif t.startswith("/*", i):
            j = t.find("*/", i + 2)
            out.append("\n" * t.count("\n", i, n if j < 0 else j))
            i = n if j < 0 else j + 2
        elif t[i] == '"':
            j = i + 1
            while j < n and t[j] != '"':
                j += 2 if t[j] == "\\" else 1
            out.append(t[i:j + 1])
            i = j + 1
        else:
            out.append(t[i])
            i += 1
    return "".join(out)


def match(t: str, i: int, open_: str, close: str) -> int:
    """Index just past the bracket closing the one at i (strings skipped)."""
    depth, n = 0, len(t)
    while i < n:
        c = t[i]
        if c == '"':
            i += 1
            while i < n and t[i] != '"':
                i += 2 if t[i] == "\\" else 1
        elif c == open_:
            depth += 1
        elif c == close:
            depth -= 1
            if depth == 0:
                return i + 1
        i += 1
    raise ValueError("unbalanced")


def split_args(s: str) -> list[str]:
    s = s.strip()
    if not s:
        return []
    out, depth, cur, i = [], 0, [], 0
    while i < len(s):
        c = s[i]
        if c == '"':
            j = i + 1
            while j < len(s) and s[j] != '"':
                j += 2 if s[j] == "\\" else 1
            cur.append(s[i:j + 1])
            i = j + 1
            continue
        if c in "([":
            depth += 1
        elif c in ")]":
            depth -= 1
        if c == "," and depth == 0:
            out.append("".join(cur).strip())
            cur = []
        else:
            cur.append(c)
        i += 1
    out.append("".join(cur).strip())
    return out


FUNC = re.compile(r"(?m)^([A-Za-z_]\w*)\s*\(([^)\n]*)\)\s*\n\s*\{")


def functions(t: str):
    for m in FUNC.finditer(t):
        start = t.index("{", m.end() - 1)
        try:
            end = match(t, start, "{", "}")
        except ValueError:
            continue
        yield m.group(1), [a.strip() for a in m.group(2).split(",") if a.strip()], t[start:end], t.count("\n", 0, start) + 1


REGISTER = re.compile(r'level\.bot_builtins\[\s*"([^"]+)"\s*\]\s*=\s*::(\w+)\s*;')


def adapter_widths(path: Path) -> dict[str, tuple[int, str]]:
    """key -> (its wrapper's parameter count, "file wrapper") in one adapter."""
    out: dict[str, tuple[int, str]] = {}
    t = strip_comments(path.read_text(encoding="utf-8", errors="replace"))
    params = {name: len(args) for name, args, _, _ in functions(t)}
    for m in REGISTER.finditer(t):
        key, fn = m.groups()
        if fn in params:
            out[key] = (params[fn], f"{path.name} {fn}")
    return out


def calls(t: str):
    """(function, line, key or None, args, why-unresolved) for each builtin call."""
    # File-level aliases stored on level.<field> (e.g. level.bot_banter_wire = level.bot_builtins[ "botnav_op_v2" ];)
    level_keys: dict[str, str] = {}
    for m in re.finditer(r'(level\.\w+)\s*=\s*level\.bot_builtins\[\s*"([^"]+)"\s*\]\s*;', t):
        level_keys[m.group(1)] = m.group(2)
    for name, _, body, line0 in functions(t):
        tables, keys = {"level.bot_builtins"}, dict(level_keys)
        for m in re.finditer(r"([\w.]+)\s*=\s*level\.bot_builtins\s*;", body):
            tables.add(m.group(1))
        for m in re.finditer(r'([\w.]+)\s*=\s*([\w.]+)\[\s*"([^"]+)"\s*\]\s*;', body):
            if m.group(2) in tables:
                keys[m.group(1)] = m.group(3)
        for m in re.finditer(r'([\w.]+)\s*=\s*(level\.\w+)\s*;', body):
            if m.group(2) in keys:
                keys[m.group(1)] = keys[m.group(2)]
        i = 0
        while True:
            i = body.find("[[", i)
            if i < 0:
                break
            j = match(body, i, "[", "]")
            inner = body[i + 2:j - 2].strip()
            k = j
            while k < len(body) and body[k] in " \t\r\n":
                k += 1
            if k >= len(body) or body[k] != "(":
                i = j
                continue
            e = match(body, k, "(", ")")
            args = split_args(body[k + 1:e - 1])
            line = line0 + body.count("\n", 0, i)
            key, why = None, None
            m = re.fullmatch(r'([\w.]+)\[\s*"([^"]+)"\s*\]', inner)
            if m and m.group(1) in tables:
                key = m.group(2)
            elif inner in keys:
                key = keys[inner]
            elif "bot_builtins" in inner or any(inner.startswith(tb + "[") for tb in tables):
                why = f"key not a literal: [[ {inner} ]]"
            else:
                i = e
                continue                                 # an ordinary function pointer, not a builtin
            yield name, line, key, args, why
            i = e


def lit_int(s: str):
    return int(s) if re.fullmatch(r"-?\d+", s) else None


def check_tree(src: Path, shipped: Path, labs, opcodes: dict[int, str] | None = None) -> tuple[list[str], list[str], int]:
    """(failures, notes and warnings, calls checked). shipped: the adapter that ships; labs: the others."""
    ship = adapter_widths(shipped)
    lab = [adapter_widths(p) for p in labs if Path(p) != Path(shipped)]
    int_ops = load_opcodes() if opcodes is None else opcodes
    bad, notes, n = [], [], 0
    for p in sorted(src.rglob("*.gsc")):
        rel = p.relative_to(src).as_posix()
        t = strip_comments(p.read_text(encoding="utf-8", errors="replace"))
        staged: dict[str, int] = {}
        for fn, line, key, args, why in calls(t):
            n += 1
            where = f"{rel}:{line} {fn}"
            if why:
                notes.append(f"{where}: unresolved, {why}")
                continue
            if key in ship:
                width, wrapper = ship[key]
                if len(args) > width:
                    bad.append(f"{where}: {len(args)} arguments through \"{key}\", whose wrapper {wrapper} declares "
                               f"{width}: OP_checkclearparams, and the engine drops the last {len(args) - width}")
            else:
                seen = [w[key] for w in lab if key in w]
                if not seen:
                    notes.append(f"{where}: no adapter on this tree registers \"{key}\": not judged")
                for width, wrapper in seen:
                    if len(args) > width:
                        notes.append(f"{where}: WARNING {len(args)} arguments through \"{key}\"; the lab adapter's "
                                     f"{wrapper} declares {width}, so a job placing it drops the last {len(args) - width}")
            if not args:
                continue
            if re.fullmatch(r'"[^"]*"', args[0]):
                op, vals = args[0][1:-1], args[1:]
            elif key in ("botnav_op_v1", "botnav_op_v2") and lit_int(args[0]) is not None:
                code = lit_int(args[0])
                if not int_ops:
                    bad.append(f"{where}: integer opcode {code} used but botnav_opcodes.hpp was not loaded")
                    continue
                if code not in int_ops:
                    bad.append(f"{where}: unknown integer opcode {code} (not in tools/plugin/botnav_opcodes.hpp)")
                    continue
                op, vals = int_ops[code], args[1:]
            else:
                notes.append(f"{where}: op not a literal ({args[0][:40]}): width checked only")
                continue
            want = OPS.get(op)
            if want is None:
                notes.append(f"{where}: op \"{op}\" is not declared in OPS: width checked only")
                continue
            if isinstance(want, dict):
                action = lit_int(vals[0]) if vals else None
                if action not in want:
                    bad.append(f"{where}: \"{op}\" with action {vals[0] if vals else 'none'}, which OPS does not declare")
                    continue
                rule, vals = want[action], vals[1:]
                if rule == "stage":
                    count = lit_int(vals[0]) if vals else None
                    if count is None or count != len(vals) - 1:
                        bad.append(f"{where}: \"{op}\" staging says {vals[0] if vals else 'nothing'} values and "
                                   f"carries {max(0, len(vals) - 1)}")
                    else:
                        staged[fn] = staged.get(fn, 0) + count
                    continue
                if (op, action) in CONSUMERS:
                    count = lit_int(vals[0]) if vals else None
                    if count is None:
                        bad.append(f"{where}: \"{op}\" action {action} takes a staged count first, a literal")
                        continue
                    have = staged.pop(fn, 0)
                    if count != have:
                        bad.append(f"{where}: \"{op}\" action {action} says {count} staged; the calls before it in "
                                   f"{fn} staged {have}")
                    vals = ["?"] * count + vals[1:]
                got, label = len(vals), f"\"{op}\" action {action}"
            else:
                rule, got, label = want, len(vals), f"\"{op}\""
            allowed = rule if isinstance(rule, set) else {rule}
            if got not in allowed:
                bad.append(f"{where}: {label} gets {got} values; its glue reads {sorted(allowed)}")
        for fn, k in staged.items():
            if k:
                bad.append(f"{rel} {fn}: {k} values staged with no consuming call after them")
    return bad, notes, n


def selftest() -> int:
    import tempfile
    d = Path(tempfile.mkdtemp(prefix="callshape-"))
    (d / "src").mkdir()
    adapter = d / "a_adapter.gsc"
    adapter.write_text('init()\n{\n\tlevel.bot_builtins[ "botnav_op_v1" ] = ::do_v1;\n'
                       '\tlevel.bot_builtins[ "botnav_op_v2" ] = ::do_v2;\n}\n\n'
                       'do_v1( op, a, b, c )\n{\n\treturn x( op, a, b, c );\n}\n\n'
                       'do_v2( op, a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q, r )\n{\n\treturn 1;\n}\n',
                       encoding="utf-8")
    lab = d / "lab_adapter.gsc"
    lab.write_text('init()\n{\n\tlevel.bot_builtins[ "botnav_lab" ] = ::do_lab;\n}\n\ndo_lab( a, b )\n{\n\treturn 1;\n}\n',
                   encoding="utf-8")
    eleven = ", ".join(str(k) for k in range(11))
    good = ('f( x )\n{\n\t// [[ level.bot_builtins[ "nope" ] ]]( a, b, c, d, e ) in a comment is not a call\n'
            '\tr = [[ level.bot_builtins[ "botnav_op_v2" ] ]]( "recoil_v1", 2, ' + eleven + ' );\n'
            '\tb = level.bot_builtins;\n\ts = [[ b[ "botnav_op_v1" ] ]]( "botchat_status_v1" );\n'
            '\tg = level.bot_builtins[ "botnav_op_v2" ];\n'
            '\t[[ g ]]( "recoil_v1", 16, 8, 1, 2, 3, 4, 5, 6, 7, 8 );\n'
            '\th = [[ g ]]( "recoil_v1", 4, 8, ' + ", ".join("9" for _ in range(14)) + ' );\n'
            '\tp = [[ level.fn ]]( 1, 2, 3, 4, 5, 6 );\n'
            '\tq = [[ level.bot_builtins[ "botnav_lab" ] ]]( 1, 2, 3 );\n'
            '\tz = [[ level.bot_builtins[ "botnav_elsewhere" ] ]]( 1 );\n'
            '\treturn r;\n}\n')
    t = d / "src" / "t.gsc"
    t.write_text(good, encoding="utf-8")
    bad, notes, n = check_tree(d / "src", adapter, [adapter, lab])
    assert not bad and n == 6, (bad, n)
    assert any("WARNING 3 arguments" in x for x in notes) and any("botnav_elsewhere" in x for x in notes), notes
    # today's failure: the same release through the four-parameter wrapper
    t.write_text(good.replace('"botnav_op_v2" ] ]]( "recoil_v1", 2', '"botnav_op_v1" ] ]]( "recoil_v1", 2'),
                 encoding="utf-8")
    bad, _, _ = check_tree(d / "src", adapter, [adapter, lab])
    assert len(bad) == 1 and "13 arguments" in bad[0] and "declares 4" in bad[0], bad
    # an op given one value too few, and a staged count that does not match
    for old, new, word in (('"recoil_v1", 2, ' + eleven, '"recoil_v1", 2, ' + ", ".join(str(k) for k in range(10)),
                            "gets 10 values"),
                           ('"recoil_v1", 4, 8,', '"recoil_v1", 4, 7,', "says 7 staged"),
                           ('"recoil_v1", 16, 8, 1,', '"recoil_v1", 16, 9, 1,', "staging says 9 values and carries 8")):
        t.write_text(good.replace(old, new), encoding="utf-8")
        bad, _, _ = check_tree(d / "src", adapter, [adapter, lab])
        assert any(word in b for b in bad), (word, bad)
    # Integer opcode guardrail against tools/plugin/botnav_opcodes.hpp
    real_ops = load_opcodes()
    assert len(real_ops) >= 100 and real_ops.get(100) == "frame_sync_v1" and real_ops.get(656) == "loadout_plan_direct_v1", real_ops
    int_good = ('f()\n{\n'
                '\ta = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 500, 1 );\n'
                '\tb = [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 658, "iw5_m4", 30, "none" );\n'
                '\tc = [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 656, 1, 0, 1 );\n'
                '\treturn c;\n}\n')
    t.write_text(int_good, encoding="utf-8")
    bad, _, _ = check_tree(d / "src", adapter, [adapter, lab], opcodes=real_ops)
    assert not bad, bad
    t.write_text(int_good.replace("( 500, 1 )", "( 999, 1 )"), encoding="utf-8")
    bad, _, _ = check_tree(d / "src", adapter, [adapter, lab], opcodes=real_ops)
    assert len(bad) == 1 and "unknown integer opcode 999" in bad[0], bad
    t.write_text(int_good.replace('( 658, "iw5_m4", 30, "none" )', '( 658, "iw5_m4", 30 )'), encoding="utf-8")
    bad, _, _ = check_tree(d / "src", adapter, [adapter, lab], opcodes=real_ops)
    assert len(bad) == 1 and "gets 2 values" in bad[0], bad
    print("callshape selftest: 10 checks PASS (fitting calls pass, int opcodes validated against botnav_opcodes.hpp, "
          "unknown int opcodes & wrong arities fail, lab adapter warnings & wrapper overflows work)")
    return 0


def main(argv) -> int:
    if argv[:1] == ["--selftest"]:
        return selftest()
    show_notes = "--notes" in argv                     # the unjudged and unresolved calls; warnings print always
    argv = [a for a in argv if a != "--notes"]
    tree = Path(argv[0]) if argv else SRC              # build.py --check hands in the tree it checks
    adapters = sorted(ADAPTERS.glob("*adapter*.gsc"))
    bad, notes, n = check_tree(tree, SHIPPED, adapters)
    for x in notes:
        if show_notes or "WARNING" in x:
            print("  note", x)
    for x in bad:
        print("  FAIL", x)
    warn = sum("WARNING" in x for x in notes)
    quiet = len(notes) - warn
    print(f"callshape: {n} builtin calls in {tree.name} against {SHIPPED.name} and {len(adapters) - 1} lab adapter(s): "
          + ("PASS" if not bad else f"{len(bad)} FAIL") + (f", {warn} lab warning(s)" if warn else "")
          + (f", {quiet} note(s) not judged (--notes lists them)" if quiet and not show_notes else ""))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
