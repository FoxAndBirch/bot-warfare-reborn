"""The native cut: a moved subsystem's GSC bodies leave the shipped pack.

Every function a subsystem moves into botnav.dll keeps today's body in the SOURCE under ONE native first line:

    bot_rc_offset( dist, cfg )
    {
    	if ( bot_rc_native_on() ) return self bot_rc_native_offset( dist, cfg );
    	... today's body, unchanged ...
    }

In native mode that line returns, so the body beneath it is dead by construction. The shipped build cuts it, which is
where the subsystem's bytes go, and the parity build (lab only) keeps it, so the parity probe can run today's body
against the DLL from one random state. A cut pack whose DLL cannot answer runs the subsystem OFF and says so once a
level (the subsystem's own stub); only an uncut build "falls back to GSC".

The manifest (nativecut.json beside this file) names, per subsystem, each file, function and the exact first line.
The cut REFUSES, naming the entry, on anything it does not find exactly: the header not exactly once at column 0, the
body's first statement not the manifest's line character for character, or the body's braces not closing. Braces
inside strings and comments are skipped. The file's own line ending is kept.

    python botwarfare/tools/nativecut.py --selftest
    python botwarfare/tools/nativecut.py cut SRC DEST [SUBSYSTEM ...]    a copy of SRC with those subsystems cut
"""
from __future__ import annotations

import json
import re
import shutil
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
MANIFEST = HERE / "nativecut.json"
SCHEMA = "nativecut-v1"


class Refused(ValueError):
    pass


def need(ok, why):
    if not ok:
        raise Refused(why)


def load_manifest(path: Path = MANIFEST) -> dict:
    m = json.loads(Path(path).read_text(encoding="utf-8"))
    need(m.get("schema") == SCHEMA, f"{path.name}: schema is not {SCHEMA}")
    for name, sub in m["subsystems"].items():
        need(isinstance(sub.get("entries"), list) and sub["entries"], f"{name}: no entries")
        seen = set()
        for e in sub["entries"]:
            need({"file", "function", "first"} <= set(e), f"{name}: an entry lacks file, function or first")
            key = (e["file"], e["function"])
            need(key not in seen, f"{name}: {e['function']} in {e['file']} twice")
            seen.add(key)
    return m


def _close(text: str, open_at: int) -> int:
    """The index of the brace that closes the one at open_at, skipping strings and comments."""
    depth, i, n = 0, open_at, len(text)
    while i < n:
        c = text[i]
        if c == "/" and text.startswith("//", i):
            j = text.find("\n", i)
            i = n if j < 0 else j
            continue
        if c == "/" and text.startswith("/*", i):
            j = text.find("*/", i + 2)
            need(j >= 0, "an unterminated comment")
            i = j + 2
            continue
        if c == '"':
            i += 1
            while i < n and text[i] != '"':
                i += 2 if text[i] == "\\" else 1
            need(i < n, "an unterminated string")
            i += 1
            continue
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return i
        i += 1
    raise Refused("the body's braces do not close")


def cut_function(text: str, function: str, first: str, where: str, drop: bool = False,
                 keep_block: bool = False, drop_else: str | None = None, tail: str | None = None) -> str:
    """text with function's body cut to its native first line (or, with keep_block=True, its first braced block plus
    optional tail return; or, with drop_else=<first statement of else>, dropping the uniquely matching `first { ... }
    else { ... }` fallback block inside the function); refuses on any mismatch. drop ("drop": true) takes the whole
    function out instead, header to closing brace, after the same checks."""
    need(int(bool(drop)) + int(bool(keep_block)) + int(bool(drop_else)) <= 1,
         f"{where}: {function}: multiple cut modes set")
    heads = [m for m in re.finditer(r"(?m)^" + re.escape(function) + r"\s*\([^)\n]*\)[ \t]*\r?$", text)]
    need(len(heads) == 1, f"{where}: {function}( ... ) is a header at column 0 {len(heads)} times, not once")
    eol = "\r\n" if text[heads[0].end():heads[0].end() + 2] == "\r\n" or text[heads[0].end() - 1:heads[0].end()] == "\r" else "\n"
    after = text[heads[0].end():]
    m = re.match(r"\r?\n\{[ \t]*\r?\n", after)
    need(m is not None, f"{where}: {function}'s header is not followed by a line holding only {{")
    brace = heads[0].end() + after.index("{")
    end = _close(text, brace)
    need(text[end - 1:end] in ("\n",) or text[:end].rstrip(" \t").endswith("\n"),
         f"{where}: {function}'s closing brace is not at the start of a line")
    if drop_else:
        matches = []
        pat = re.compile(r"(?m)^[ \t]*" + re.escape(first) + r"[ \t]*\r?$")
        for im in pat.finditer(text, brace + 1, end):
            m_open = re.match(r"\r?\n[ \t]*\{[ \t]*\r?\n", text[im.end():end])
            if m_open is None:
                continue
            if_open = im.end() + m_open.group(0).index("{")
            if_end = _close(text, if_open)
            if if_end >= end:
                continue
            m_else = re.match(r"[ \t]*\r?\n([ \t]*else[ \t]*\r?\n[ \t]*\{[ \t]*\r?\n)", text[if_end + 1:end])
            if m_else is None:
                continue
            else_start = if_end + 1 + m_else.start(1)
            else_open = if_end + 1 + m_else.start(1) + m_else.group(1).index("{")
            else_end = _close(text, else_open)
            if else_end >= end:
                continue
            ebody = text[else_open + 1:else_end]
            estmts = [ln for ln in (s.strip() for s in ebody.replace("\r\n", "\n").split("\n"))
                      if ln and not ln.startswith("//")]
            if not estmts or estmts[0] != drop_else:
                continue
            else_stop = else_end + 1
            else_stop += 2 if text.startswith("\r\n", else_stop) else 1 if text.startswith("\n", else_stop) else 0
            matches.append((else_start, else_stop))
        need(len(matches) == 1, f"{where}: {function}: drop_else matched {len(matches)} blocks, want 1")
        es, ee = matches[0]
        return text[:es] + text[ee:]
    body = text[brace + 1:end]
    lines = [ln.strip() for ln in body.replace("\r\n", "\n").split("\n")]
    statements = [ln for ln in lines if ln and not ln.startswith("//")]
    need(statements and statements[0] == first,
         f"{where}: {function}'s first statement is {statements[0] if statements else None!r}, not the manifest's {first!r}")
    if drop:
        stop = end + 1
        stop += 2 if text.startswith("\r\n", stop) else 1 if text.startswith("\n", stop) else 0
        return text[:heads[0].start()] + text[stop:]
    if keep_block:
        fm = re.search(r"(?m)^[ \t]*" + re.escape(first) + r"[ \t]*\r?$", text[brace + 1:end])
        need(fm is not None, f"{where}: {function}: keep_block first line not found")
        after_first = brace + 1 + fm.end()
        m_open = re.match(r"\r?\n[ \t]*\{[ \t]*\r?\n", text[after_first:end])
        need(m_open is not None, f"{where}: {function}: keep_block first statement not followed by braced block")
        blk_open = after_first + m_open.group(0).index("{")
        blk_end = _close(text, blk_open)
        need(blk_end < end, f"{where}: {function}: keep_block brace out of function bounds")
        kbody = text[blk_open + 1:blk_end]
        kstmts = [ln for ln in (s.strip() for s in kbody.replace("\r\n", "\n").split("\n"))
                  if ln and not ln.startswith("//")]
        need(kstmts and re.match(r"^return(?:\b|;)", kstmts[-1]) is not None,
             f"{where}: {function}: keep_block must end with unconditional return (no fall-through cache miss)")
        tail_txt = ("\t" + tail + eol) if tail else ""
        return text[:blk_end + 1] + eol + tail_txt + text[end:]
    return text[:brace + 1] + eol + "\t" + first + eol + text[end:]


def cut_source(text: str, entries: list[dict], where: str) -> str:
    for e in entries:
        text = cut_function(text, e["function"], e["first"], f"{where} {e['file']}",
                            bool(e.get("drop")), bool(e.get("keep_block")),
                            e.get("drop_else"), e.get("tail"))
    return text


def cut_tree(src: Path, dest: Path, subsystems: list[str], manifest: dict | None = None) -> dict:
    """build.py's staging: a copy of src with each named subsystem's entries cut. The stats say what was cut."""
    src, dest = Path(src), Path(dest)
    manifest = manifest or load_manifest()
    need(not dest.exists(), "destination exists")
    unknown = [s for s in subsystems if s not in manifest["subsystems"]]
    need(not unknown, f"no subsystem {unknown} in the manifest")
    shutil.copytree(src, dest)
    stats = {}
    for name in subsystems:
        by_file: dict[str, list] = {}
        for e in manifest["subsystems"][name]["entries"]:
            by_file.setdefault(e["file"], []).append(e)
        cut_bytes = 0
        for rel, entries in by_file.items():
            p = dest / rel
            need(p.is_file(), f"{name}: {rel} is not in the tree")
            raw = p.read_bytes()
            text = raw.decode("utf-8")
            new = cut_source(text, entries, name)
            data = new.encode("utf-8")
            crlf_lf = (raw.count(b"\r\n"), raw.count(b"\n"))
            mixed = crlf_lf[0] not in (0, crlf_lf[1])
            need(mixed or data.count(b"\r\n") in (0, data.count(b"\n")), f"{name}: {rel}'s line endings would mix")
            p.write_bytes(data)
            cut_bytes += len(raw) - len(data)
        stats[name] = {"functions": len(manifest["subsystems"][name]["entries"]), "source_bytes_cut": cut_bytes}
    return stats


def selftest() -> int:
    ok = 0
    src = ("// a header comment with a { brace\r\n"
           "keep_me( a )\r\n{\r\n\treturn a;\r\n}\r\n\r\n"
           "model_one( a, b )\r\n{\r\n\tif ( native_on() ) return self native_one( a, b );\r\n"
           "\t// today's body, with a brace in a string and a comment\r\n\ts = \"}{\";\r\n\t/* } */\r\n"
           "\tif ( a )\r\n\t{\r\n\t\treturn a + b;\r\n\t}\r\n\treturn b;\r\n}\r\n\r\n"
           "model_two()\r\n{\r\n\tif ( native_on() ) return self native_two();\r\n\tx = 1;\r\n}\r\n")
    entries = [{"file": "t.gsc", "function": "model_one", "first": "if ( native_on() ) return self native_one( a, b );"},
               {"file": "t.gsc", "function": "model_two", "first": "if ( native_on() ) return self native_two();"}]
    want = ("// a header comment with a { brace\r\n"
            "keep_me( a )\r\n{\r\n\treturn a;\r\n}\r\n\r\n"
            "model_one( a, b )\r\n{\r\n\tif ( native_on() ) return self native_one( a, b );\r\n}\r\n\r\n"
            "model_two()\r\n{\r\n\tif ( native_on() ) return self native_two();\r\n}\r\n")
    got = cut_source(src, entries, "selftest")
    assert got == want, repr(got)
    assert got.count("\r\n") == got.count("\n"), "CRLF kept"
    ok += 2
    lf = src.replace("\r\n", "\n")
    assert cut_source(lf, entries, "selftest") == want.replace("\r\n", "\n") and "\r" not in cut_source(lf, entries, "t")
    ok += 1

    def refuses(text, ents, word):
        try:
            cut_source(text, ents, "selftest")
        except Refused as exc:
            assert word in str(exc), (word, str(exc))
            return True
        raise AssertionError(f"a cut that should refuse ({word}) passed")
    # both ways: each damage refuses by its own word
    refuses(src.replace("return self native_one( a, b );", "return self native_one( b, a );"),
            entries, "first statement")
    refuses(src.replace("model_two()\r\n", "model_three()\r\n"), entries, "0 times")
    refuses(src + "\r\nmodel_two()\r\n{\r\n\tif ( native_on() ) return self native_two();\r\n}\r\n", entries, "2 times")
    refuses(src.replace("\treturn b;\r\n}\r\n", "\treturn b;\r\n"), entries, "do not close")
    refuses(src.replace("model_one( a, b )\r\n{", "model_one( a, b ) {"), entries, "")
    ok += 5
    # a drop entry takes the whole function out, after the same checks, and refuses on the same damage
    dropping = [entries[0], dict(entries[1], drop=True)]
    dropped = cut_source(src, dropping, "selftest")
    assert dropped == want[:want.index("model_two()")] and dropped.count("\r\n") == dropped.count("\n"), repr(dropped)
    refuses(src.replace("return self native_two();", "return self native_three();"), dropping, "first statement")
    ok += 1
    # a manifest that names one function twice refuses
    import tempfile
    d = Path(tempfile.mkdtemp(prefix="nativecut-"))
    bad = {"schema": SCHEMA, "subsystems": {"x": {"entries": entries + entries[:1]}}}
    (d / "m.json").write_text(json.dumps(bad), encoding="utf-8")
    try:
        load_manifest(d / "m.json")
        raise AssertionError("a manifest with a repeated entry loaded")
    except Refused:
        ok += 1
    # the tree cut: the stats count what left
    (d / "src").mkdir()
    (d / "src" / "t.gsc").write_bytes(src.encode())
    good = {"schema": SCHEMA, "subsystems": {"x": {"entries": entries}}}
    stats = cut_tree(d / "src", d / "dest", ["x"], good)
    assert (d / "dest" / "t.gsc").read_bytes() == want.encode() and stats["x"]["source_bytes_cut"] == len(src) - len(want)
    ok += 1
    # keep_block (+ optional tail) and drop_else: known-good (CRLF + LF) and known-bad refusals
    kb_src = ("kb_fn( x )\r\n{\r\n\tif ( s4_ready() )\r\n\t{\r\n\t\treturn 42;\r\n\t}\r\n\treturn x + 1;\r\n}\r\n"
              "de_fn( x )\r\n{\r\n\tpre = 1;\r\n\tif ( s4_ready() )\r\n\t{\r\n\t\ta = 1;\r\n\t}\r\n\telse\r\n\t{\r\n"
              "\t\tfb = 2;\r\n\t}\r\n\tpost = 3;\r\n}\r\n")
    kb_ents = [
        {"file": "t.gsc", "function": "kb_fn", "first": "if ( s4_ready() )", "keep_block": True, "tail": "return 0;"},
        {"file": "t.gsc", "function": "de_fn", "first": "if ( s4_ready() )", "drop_else": "fb = 2;"},
    ]
    kb_want = ("kb_fn( x )\r\n{\r\n\tif ( s4_ready() )\r\n\t{\r\n\t\treturn 42;\r\n\t}\r\n\treturn 0;\r\n}\r\n"
               "de_fn( x )\r\n{\r\n\tpre = 1;\r\n\tif ( s4_ready() )\r\n\t{\r\n\t\ta = 1;\r\n\t}\r\n\tpost = 3;\r\n}\r\n")
    assert cut_source(kb_src, kb_ents, "selftest") == kb_want
    assert cut_source(kb_src.replace("\r\n", "\n"), kb_ents, "selftest") == kb_want.replace("\r\n", "\n")
    refuses(kb_src.replace("fb = 2;", "fb = 9;"), kb_ents, "drop_else matched 0")
    refuses(kb_src.replace("\t{\r\n\t\treturn 42;\r\n\t}", "\treturn 42;"), kb_ents[:1], "not followed by braced block")
    refuses(kb_src.replace("return 42;", "if ( x > 0 ) return 42;"), kb_ents[:1], "unconditional return")
    ok += 5
    # the real manifest loads, and every entry's function exists once with its first line in the source tree
    if MANIFEST.is_file():
        m = load_manifest()
        tree = HERE.parent / "src"
        for name, sub in m["subsystems"].items():
            for e in sub["entries"]:
                cut_function((tree / e["file"]).read_text(encoding="utf-8"), e["function"], e["first"], name,
                             bool(e.get("drop")), bool(e.get("keep_block")), e.get("drop_else"), e.get("tail"))
        ok += 1
    # the install guard, both ways, on a made pair: a DLL with the op and an adapter with the v2 row pass; without either
    import hashlib
    ad_good = b'level.bot_builtins[ "botnav_op_v1" ] = ::do_botnav_op_v1;\nlevel.bot_builtins[ "botnav_op_v2" ] = ::do_botnav_op_v2;\n'
    ad_old = b'level.bot_builtins[ "botnav_op_v1" ] = ::do_botnav_op_v1;\n'
    dll_good, dll_old = b"MZ...recoil_v1...weapondata_open_v1", b"MZ...weapondata_open_v1"

    def made(ad, dl):
        return ('PAIR = {\n    "dll": {"source": "tools/plugin/pinned/botnav-x.dll",\n            "sha256": "'
                + hashlib.sha256(dl).hexdigest() + '"},\n    "adapter": {"source": "tools/plugin/botnav_adapter.gsc",\n'
                '                "sha256": "' + hashlib.sha256(ad).hexdigest() + '"},\n}\n')
    assert pair_problems(["recoil"], made(ad_good, dll_good), ad_good, dll_good) == [], \
        pair_problems(["recoil"], made(ad_good, dll_good), ad_good, dll_good)
    assert any("recoil_v1" in p for p in pair_problems(["recoil"], made(ad_good, dll_old), ad_good, dll_old))
    assert any("botnav_op_v2" in p for p in pair_problems(["recoil"], made(ad_old, dll_good), ad_old, dll_good))
    assert any("adapter is" in p for p in pair_problems(["recoil"], made(ad_old, dll_good), ad_good, dll_good))
    ok += 1
    loadout_dll = dll_good + b"...loadout_live_v1"
    assert pair_problems(["loadout-planner"], made(ad_good, loadout_dll), ad_good, loadout_dll) == []
    assert any("loadout_live_v1" in p
               for p in pair_problems(["loadout-planner"], made(ad_good, dll_good), ad_good, dll_good))
    s4_dll = dll_good + b"...s4_ping_v1"
    assert pair_problems(["s4-native"], made(ad_good, s4_dll), ad_good, s4_dll) == []
    assert any("s4_ping_v1" in p
               for p in pair_problems(["s4-native"], made(ad_good, dll_good), ad_good, dll_good))
    ok += 2
    print(f"nativecut selftest: {ok} checks PASS (a good cut, LF and CRLF kept, 5 damages refused by their own word, a "
          f"drop and its refusal, a repeated entry refused, the tree cut's count, keep_block+drop_else KG/KB" + (", the manifest against the source" if MANIFEST.is_file() else "")
          + ", the install guard both ways)")
    return 0


#: What a cut subsystem asks of the DLL and the adapter that serve the pack: the op name the DLL must answer, and the
#: adapter row its calls go through (the recoil calls take botnav_op_v2, op plus 18; botnav_adapter.gsc).
PAIR_OPS = {"recoil": "recoil_v1", "banter-decisions": "botchat_session_v1",
            "loadout-planner": "loadout_live_v1", "s4-native": "s4_ping_v1"}
ADAPTER_V2 = re.compile(r'level\.bot_builtins\[ "botnav_op_v2" \] = ::(\w+);')


def pair_problems(subsystems, botplay: str | None = None, adapter: bytes | None = None,
                  dll: bytes | None = None) -> list[str]:
    """Why the pinned plugin pair (tools/botplay.py PAIR) cannot serve a pack with these subsystems cut; empty when it
    can. A cut pack has no GSC body to fall back on: a pair whose DLL cannot answer runs the subsystem OFF in
    game. So build.py --install of a cut pack refuses on any of these: the pair's identity (weaponblock's own checks:
    its adapter is this tree's, its DLL on disk and the pinned bytes), the adapter's botnav_op_v2 row, and each cut
    subsystem's op in the DLL's bytes."""
    sys.path.insert(0, str(HERE))
    import weaponblock
    bp = botplay if botplay is not None else (weaponblock.ROOT / weaponblock.PROVE_READS["botplay"]).read_text(
        encoding="utf-8", errors="replace")
    ad = adapter if adapter is not None else (weaponblock.ROOT / weaponblock.PROVE_READS["adapter"]).read_bytes()
    out = [p for p in weaponblock.pair_problems(bp, ad, dll) if " does not answer " not in p]   # the table's ops are its own guard's
    if not ADAPTER_V2.search(ad.decode("utf-8", "replace")):
        out.append("this tree's adapter carries no botnav_op_v2 row")
    body = dll
    if body is None:
        at = bp.find("PAIR = {")
        pair = dict((k, s) for k, s, _h in weaponblock.PAIR_ROW.findall(bp[at:at + 600])) if at >= 0 else {}
        where = weaponblock.pinned(pair["dll"]) if "dll" in pair else None
        body = where.read_bytes() if where is not None else None
    if body is not None:
        for name in subsystems:
            op = PAIR_OPS.get(name)
            if op and op.encode() not in body:
                out.append(f"the pair's DLL does not answer {op} (subsystem {name})")
    return out


def main(argv):
    if argv[:1] == ["--selftest"]:
        return selftest()
    if argv[:1] == ["cut"] and len(argv) >= 3:
        m = load_manifest()
        print(json.dumps(cut_tree(Path(argv[1]), Path(argv[2]), argv[3:] or list(m["subsystems"]), m)))
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except Refused as exc:
        print(f"nativecut REFUSED: {exc}")
        sys.exit(1)
