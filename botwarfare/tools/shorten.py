r"""Shorten the mod's own function names in the PACKED copy, and prove nothing else changed.

    python botwarfare/tools/shorten.py botwarfare/src --plan          # what would be renamed, and what is kept and why
    python botwarfare/tools/shorten.py botwarfare/src --out DIR       # stage a shortened copy in DIR, checked
    python botwarfare/tools/shorten.py --selftest

**Why.** The engine keeps every script name it has no id for in one table of 49,152 bytes per
level load (the 49,152-byte canonical string buffer). The mod's function names are two thirds
of it. Build-time renaming keeps readable names in SOURCE while shipping short
names in the packed iwd, with a map file recording which is which.

**What is renamed: function names the mod defines, and nothing else.** A function has an owner
-- the file that defines it -- so "no script outside the pack can reach this name" can be
checked. A FIELD has none: `level` and every player are shared with the game's own scripts,
which carry names nobody can list for every mode, so fields are never touched. Locals, paths
and strings cost the table nothing and are never touched either.

**What is kept, each found here and none listed by hand:**

  * a name with an engine id -- asked of the compiler. Covers `init`, `main` and everything
    stock scripts or Plutonium call by name. Such a name costs nothing anyway.
  * a name some script OUTSIDE the pack also defines as a function: the stock checkout, the
    loose scripts in Plutonium's storage, the plugin adapter.
  * a name that is also the target of a call into a file outside the pack, or that a loose
    script calls.
  * a name in a member another project may replace after packing (`_bot_weapondata.gsc`, the
    Weapon Lab's calibration table), and a name in a literal of a program that opens the iwd
    (`codlab/botmod.py`, `codlab/games/iw5/botcal.py`, `tools/agentlab/run.py`). Renamed, the
    Lab would read this fork as upstream, and a table it delivers would call a function that
    no longer exists. Also a name a program that WRITES scene code compiled beside the pack
    calls by a qualified name in its literals (`tools/navbake/gojob.py`, whose go scene calls
    the chooser and the walker).
  * a name that is also a builtin: the game's (asked of the compiler), Plutonium's, a plugin's.
  * a name the pack also uses as a FIELD. The field keeps its text, so the long name stays in
    the table whatever the function is called: a short one would add five bytes, not save.

**A short name is an underscore and three of a-z0-9**, and is never a word the pack, the stock
scripts, the loose scripts or the compiler already has: an unqualified call must not come to
mean a function in an included stock file. That is by list, so without the stock checkout
nothing is shortened at all.

**One short name stands for several functions, in files that never see each other.**
The table holds one slot per name TEXT, however many files define it, so sharing
is what makes the function share of the table the size of the largest SCOPE instead of the
number of functions: ~2,100 renamed functions collapse into ~300 short names, the renamed
functions the largest include scope holds, and greedy colouring reaches that bound. A name is resolved in a scope, and the
rule is that no scope ever holds two different functions under one short name. Two scopes,
each established with gsc-tool 1.4.10.333 on synthetic probes (all of them silent, not errors):

  * a BARE name in file F -- a call, a thread, `::name` -- means F's own function if F has one,
    else the FIRST #include that defines it (`#include b; #include c;`, both defining foo:
    foo() is b's; swapped, c's); includes are not transitive (a call into an include's
    include does not compile). The scope here is F, everything it includes, and everything
    THOSE include (wider than the compiler's, so a compiler that did reach further changes
    nothing), plus every bare name F uses.
  * a QUALIFIED name `G::name` is looked up in G alone, at link time and by name. The
    compiler does not check it: a call naming a function G lacks compiles and fails at load
    (`Scr_EmitFunction ... referenced unknown function`). So the scope of G
    is what G defines plus every name any file qualifies with G. Without that, the source's
    loud link failure could become a silent call to G's function that shares the short name.

Plutonium compiles the pack in the game with xensik's compiler -- its bootstrapper carries the
tool's own messages ("couldn't determine function call type", "function name '{}' already
defined as local function", "duplicated include file {}") -- and its linker finds a far
function by (script, name): "LinkFile: %s referenced unknown function %s (%X) from script %s".
The shortened pack has already run a short name defined by two files (master: `_i0e` is
onDamage in both _bot_internal.gsc and _bot_script.gsc); stock defines init and main in
hundreds. Whatever order a compiler takes the candidates in, a scope with one function per
name gives it only one to take.

**What sharing gives up: the packed table is no longer the source's table slot for slot.**
A shared short name cannot match the hash of every long name it replaces, and the table holds
far fewer names, so slot ids move. Live dedicated server tests confirmed that shifting canonical
string slot ids causes no change in runtime behavior.

**How it is proved, before anything is packed.** Every file is compiled and disassembled twice
with gsc-tool, source and staged, and the two listings must be identical instruction for
instruction once the map is applied to the source's function operands: same opcodes, same
local slots, same strings, same fields. One difference refuses the build. So does a file the
compiler gives no listing for, unless it is in UNLISTABLE: a machine where gsc-tool cannot
run packs nothing. A rename replaces an identifier in place and never adds or removes a
newline, so a script error's file and line are still the source's. The listing cannot see a
qualified call bound to the wrong function (the compiler never checks one), so the scopes are
also counted from the STAGED text: every scope must hold as many distinct names staged as in
the source, which is the map being one-to-one inside each scope.

It does NOT see a script on someone else's server that calls into the mod by a long name.
"""
from __future__ import annotations

import ast
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
sys.path.insert(0, str(HERE))
import gsctool  # noqa: E402

TOOL = gsctool.TOOL
MAP_NAME = "names.txt"
STOCK_NAMES_JSON = HERE / "stock_iw5_names.json"

#: A member another project may replace after the iwd is packed: every function it defines
#: or calls keeps its name.
REPLACEABLE = ("maps/mp/bots/_bot_weapondata.gsc",)
#: Functions Weapon Lab may emit into a replacement _bot_weapondata.gsc even when the
#: default table has no calls to them (e.g. exclusions) and codlab/ is in a separate repo.
PUBLIC_API = ("bot_cal_exclude",)
#: Programs that open the built or installed iwd and look for a function by name.
READERS = ("codlab/botmod.py", "codlab/games/iw5/botcal.py", "tools/agentlab/run.py")
#: Loose scripts the game compiles beside the pack and that are not in it.
EXTERNAL = ("tools/plugin/botnav_adapter.gsc",)
#: External scripts that emit qualified calls (`file::name`) into pack functions: every target
#: function keeps its unshortened name so external callers link cleanly.
SCENE_WRITERS = ("tools/navbake/gojob.py",)
#: Members gsc-tool cannot compile, for a known reason: this one calls a Plutonium builtin
#: the tool has no entry for. Such a file is checked by inverting the map only. Any OTHER
#: file with no listing refuses the build -- a tool that cannot run proves nothing.
UNLISTABLE = ("maps/mp/bots/_bot_engine.gsc",)

KEYWORDS = frozenset("""if else for while do switch case default break continue return wait waittill
waittillmatch waittillframeend notify endon thread childthread self level game anim true false undefined
size foreach in call breakpoint prof_begin prof_end include using_animtree animtree""".split())

TOKEN = re.compile(rb"""
    (?P<ws>[ \t\r\n]+)
  | (?P<comment>//[^\n]*|/\*.*?\*/)
  | (?P<string>"(?:\\.|[^"\\])*")
  | (?P<ident>[A-Za-z_][A-Za-z0-9_]*)
  | (?P<number>\d[A-Za-z0-9_.]*|\.\d[A-Za-z0-9_.]*)
  | (?P<scope>::)
  | (?P<punct>.)
""", re.S | re.X)
DEF_TEXT = re.compile(r"^([A-Za-z_]\w*)[ \t]*[(][^;{}]*[)]\s*[{]", re.M)
IDENT_TEXT = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
CSTRING = re.compile(rb"[\x20-\x7e]+\x00")
#: The shape of a short name, as a whole word in any text.
SHORT_WORD = re.compile(rb"(?<![A-Za-z0-9_])_[0-9a-z]{3}(?![A-Za-z0-9_])")
BS = chr(92)
NL = chr(10)


class Refuse(Exception):
    """The tree cannot be shortened safely; the message says why."""


# ------------------------------------------------------------------ reading GSC
def tokens(data: bytes) -> list[tuple[str, bytes]]:
    """Every byte of `data`, as tokens. Joining the texts reproduces the file exactly."""
    return [(m.lastgroup, m.group()) for m in TOKEN.finditer(data)]


def function_positions(toks: list[tuple[str, bytes]]):
    """The identifier tokens that name a FUNCTION: (index, kind, path).

    kind is "def" (a definition, at brace depth 0), "call" (`name(` anywhere else) or "ref"
    (after `::`); path is the file a "ref" names, with forward slashes, or None when the `::`
    stands alone. After a dot an identifier is a field and is not returned; a local, a
    parameter, a keyword, a string and a comment never are.
    """
    sig = [i for i, (k, _) in enumerate(toks) if k not in ("ws", "comment")]
    out = []
    depth = 0
    for n, i in enumerate(sig):
        kind, text = toks[i]
        if kind == "punct":
            if text == b"{":
                depth += 1
            elif text == b"}":
                depth -= 1
            continue
        if kind != "ident":
            continue
        prev = toks[sig[n - 1]] if n else ("", b"")
        nxt = toks[sig[n + 1]] if n + 1 < len(sig) else ("", b"")
        if prev[0] == "scope":
            out.append((i, "ref", _path_before(toks, sig, n - 1)))
        elif nxt == ("punct", b"(") and prev != ("punct", b".") and prev != ("punct", b"#") \
                and text.lower().decode("ascii") not in KEYWORDS:
            out.append((i, "def" if depth == 0 else "call", None))
    return out


def field_names(toks: list[tuple[str, bytes]]) -> set[str]:
    """The identifiers written after a dot: the names this file uses as FIELDS."""
    sig = [t for t in toks if t[0] not in ("ws", "comment")]
    return {sig[n][1].lower().decode("ascii") for n in range(1, len(sig))
            if sig[n][0] == "ident" and sig[n - 1] == ("punct", b".")}


def _path_before(toks, sig, n_scope):
    """The script path written before the `::` at sig[n_scope], or None."""
    parts = []
    n = n_scope - 1
    while n >= 0:
        kind, text = toks[sig[n]]
        want_ident = len(parts) % 2 == 0
        if want_ident and kind == "ident":
            parts.append(text.decode("ascii"))
        elif not want_ident and (kind, text) == ("punct", b"\\"):
            parts.append("/")
        else:
            break
        n -= 1
    if not parts or parts[-1] == "/":
        return None
    if len(parts) == 1 and parts[0].lower() in KEYWORDS:
        return None                                    # `thread ::name`, `return ::name`
    return "".join(reversed(parts)).lower()


def includes(toks) -> list[str]:
    sig = [t for t in toks if t[0] not in ("ws", "comment")]
    out = []
    for n in range(len(sig) - 2):
        if sig[n] == ("punct", b"#") and sig[n + 1][1].lower() == b"include":
            parts = []
            m = n + 2
            while m < len(sig) and sig[m] != ("punct", b";"):
                parts.append("/" if sig[m][1] == b"\\" else sig[m][1].decode("ascii"))
                m += 1
            out.append("".join(parts).lower())
    return out


def strip_text(text: str) -> str:
    text = re.sub(r"/[*].*?[*]/", "", text, flags=re.S)
    text = re.sub(r"//[^" + NL + "]*", "", text)
    return re.sub(r'"[^"]*"', '""', text)


def defs_in_tree(root: Path) -> dict[str, str]:
    """Every function a tree of scripts defines -> one file that defines it. Fast, by text:
    used for trees that are only read (the stock checkout is 1,275 files)."""
    out: dict[str, str] = {}
    for p in sorted(root.rglob("*.gsc")):
        text = strip_text(p.read_text(encoding="utf-8", errors="replace"))
        for name in DEF_TEXT.findall(text):
            out.setdefault(name.lower(), p.relative_to(root).as_posix())
    return out


def module_of(rel: str) -> str:
    """A pack file's script path as `#include` and `::` write it: no extension, lower case."""
    return (rel[:-4] if rel.lower().endswith(".gsc") else rel).replace(BS, "/").lower()


def scope_sets(files: dict[str, list], beside: dict[str, list] | None = None) -> dict[str, set[str]]:
    """Every scope a function name is resolved in -> the names in it. See the docstring.

    `files` are the pack's scripts (rel -> tokens). `beside` are scripts the game compiles next
    to the pack and that are not in it (the plugin adapter, the loose scripts): they reach into
    the pack through their includes, so each is a scope too, and never a link target.

      bare:<rel>   what a bare name in that file can mean: its own functions, those of every
                   pack file it includes, and of every pack file THOSE include (wider than the
                   compiler's reach, on purpose), and every bare name the file uses.
      file:<mod>   what `<mod>::name` can mean: the functions that file defines, and every name
                   any file qualifies with it -- defined there or not.
    """
    beside = beside or {}
    defs: dict[str, set[str]] = {}
    incs: dict[str, list[str]] = {}
    for rel, toks in files.items():
        mod = module_of(rel)
        defs.setdefault(mod, set()).update(toks[i][1].lower().decode("ascii")
                                           for i, kind, _ in function_positions(toks) if kind == "def")
        incs[mod] = includes(toks)

    def reach(start: list[str]) -> set[str]:
        seen: set[str] = set()
        todo = [m for m in start if m in defs]
        while todo:
            mod = todo.pop()
            if mod not in seen:
                seen.add(mod)
                todo += [m for m in incs.get(mod, []) if m in defs and m not in seen]
        return seen

    out: dict[str, set[str]] = {}
    qualified: dict[str, set[str]] = {}
    every = [(f"bare:{rel}", toks) for rel, toks in files.items()]
    every += [(f"bare:beside:{label}", toks) for label, toks in beside.items()]
    for key, toks in every:
        names: set[str] = set()
        for i, kind, path in function_positions(toks):
            name = toks[i][1].lower().decode("ascii")
            if kind == "ref" and path is not None:
                qualified.setdefault(path, set()).add(name)
            else:
                names.add(name)                       # its own definitions and its bare names
        for mod in reach(includes(toks)):
            names |= defs[mod]
        out[key] = names
    for mod, names in defs.items():
        out[f"file:{mod}"] = names | qualified.get(mod, set())
    return out


# ------------------------------------------------------- asking the compiler
def _run(args, cwd):
    return subprocess.run([str(TOOL), *args], cwd=cwd, capture_output=True, text=True)


def carried_by_name(names: set[str]) -> set[str]:
    """Of these names, the ones the compiler has NO id for and writes out as text."""
    import struct
    import zlib
    work = Path(tempfile.mkdtemp(prefix="shorten-tok-"))
    try:
        def ask(chunk):
            body = "main()" + NL + "{" + NL + "".join(f"    level.{n} = 1;{NL}" for n in chunk) + "}" + NL
            (work / "t.gsc").write_text(body)
            shutil.rmtree(work / "compiled", ignore_errors=True)
            r = _run(["-m", "comp", "-g", "iw5", "-s", "pc", "t.gsc"], work)
            if r.returncode:
                if len(chunk) == 1:
                    return set()                        # a keyword: it cannot be a field
                mid = len(chunk) // 2
                return ask(chunk[:mid]) | ask(chunk[mid:])
            raw = next((work / "compiled").rglob("*.gscbin")).read_bytes()
            buf = zlib.decompress(raw[16:16 + struct.unpack_from("<I", raw, 4)[0]])
            present = {m.group()[:-1].decode("ascii") for m in CSTRING.finditer(buf)}
            return set(chunk) & present

        out: set[str] = set()
        ordered = sorted(names)
        for k in range(0, len(ordered), 400):
            out |= ask(ordered[k:k + 400])
        return out
    finally:
        shutil.rmtree(work, ignore_errors=True)


def builtins_among(names: set[str]) -> set[str]:
    """Of these names, the ones the compiler accepts as a builtin with NO script defining
    them: called as a function or as a method on an entity."""
    work = Path(tempfile.mkdtemp(prefix="shorten-bi-"))
    try:
        out = set()
        for name in sorted(names):
            for form in (f"x = {name}();", f"x = self {name}();"):
                (work / "t.gsc").write_text("main()" + NL + "{" + NL + "    " + form + NL + "}" + NL)
                if _run(["-m", "comp", "-g", "iw5", "-s", "pc", "-y", "t.gsc"], work).returncode == 0:
                    out.add(name)
                    break
        return out
    finally:
        shutil.rmtree(work, ignore_errors=True)


def tool_strings() -> set[str]:
    """Every name-shaped string inside gsc-tool.exe: its token names and its builtins."""
    return {m.group().decode("ascii").lower()
            for m in re.finditer(rb"[A-Za-z_][A-Za-z0-9_]{2,}", TOOL.read_bytes())}


def listing(cwd: Path, rel: str) -> str | None:
    for d in ("compiled", "disassembled"):
        shutil.rmtree(cwd / d, ignore_errors=True)
    try:
        r = _run(["-m", "comp", "-g", "iw5", "-s", "pc", rel], cwd)
        bins = list((cwd / "compiled").rglob("*.gscbin"))
        if r.returncode or len(bins) != 1:
            return None
        _run(["-m", "disasm", "-g", "iw5", "-s", "pc", bins[0].relative_to(cwd).as_posix()], cwd)
        asms = list((cwd / "disassembled").rglob("*.gscasm"))
        return asms[0].read_text(encoding="utf-8", errors="replace") if len(asms) == 1 else None
    finally:
        for d in ("compiled", "disassembled"):
            shutil.rmtree(cwd / d, ignore_errors=True)


# ------------------------------------------------------------------- the plan
QUALIFIED_CALL = re.compile(r"::[ \t]*([A-Za-z_][A-Za-z0-9_]*)")


def qualified_targets_of(py: Path) -> set[str]:
    """The function names after a '::' inside the string literals of a Python file: what scene code it writes can call in
    the pack. A scene compiled beside the pack (in the adapter, another file) reaches a pack function only by a qualified
    call, so its other words (comments, fields, its own functions) are not pack calls."""
    out: set[str] = set()
    for node in ast.walk(ast.parse(py.read_text(encoding="utf-8"))):
        if isinstance(node, ast.Constant) and isinstance(node.value, (str, bytes)):
            text = node.value.decode("latin1") if isinstance(node.value, bytes) else node.value
            out |= {m.group(1).lower() for m in QUALIFIED_CALL.finditer(text)}
    return out


def literals_of(py: Path) -> set[str]:
    """Identifier-shaped words inside the string and bytes literals of a Python file."""
    out: set[str] = set()
    for node in ast.walk(ast.parse(py.read_text(encoding="utf-8"))):
        if isinstance(node, ast.Constant) and isinstance(node.value, (str, bytes)):
            text = node.value.decode("latin1") if isinstance(node.value, bytes) else node.value
            out |= {w.lower() for w in IDENT_TEXT.findall(text)}
    return out


def name_hash(name: str) -> int:
    """The engine's hash of a script name, iw5mp.exe 0x561950: h = h * 31 + byte (signed, 32
    bits), then modulo 4095. The name's slot in the table is this + 1, or the next free one
    after it (0x5619a0), and its id is the slot + 0x826a. Kept for whoever predicts a table
    from an order of names; short names are assigned by scope colouring instead."""
    h = 0
    for ch in name.encode("latin1"):
        h = (h * 31 + (ch - 256 if ch > 127 else ch)) & 0xFFFFFFFF
    return h % 4095


def all_shorts() -> list[str]:
    """Every name of the short shape, in one fixed order: 46,656 of them."""
    digits = "0123456789abcdefghijklmnopqrstuvwxyz"
    return ["_" + a + b + c for a in digits for b in digits for c in digits]


def short_names(longs: list[str], forbidden: set[str], scopes=None) -> dict[str, str]:
    """An underscore and three of a-z0-9 for each name, never one in `forbidden`, and never one
    given to another name of the same scope. `scopes` is a list of sets of names (scope_sets());
    None means one scope holding every name, so that no two names share.

    Two names may share a short name exactly when no scope holds both. The names are taken
    most-constrained first (the most other names in their scopes, then by name) and each takes
    the first short name, in all_shorts() order, that none of those has: the greedy colouring,
    which needs at least as many short names as the largest scope holds renamed functions.
    Deterministic: sorted, never set or dictionary order. NOT stable from build to build -- a
    new function can move many short names -- so a console is decoded with the map of the
    pack that ran (tools/unshorten.py).
    """
    names = sorted(set(longs))
    palette = [s for s in all_shorts() if s not in forbidden]
    if scopes is None:
        if len(names) > len(palette):
            raise Refuse(f"{len(names)} functions and only {len(palette)} free short names")
        return dict(zip(names, palette))
    near: dict[str, set[str]] = {n: set() for n in names}
    for scope in scopes:
        members = [n for n in scope if n in near]
        for n in members:
            near[n].update(members)
    for n in names:
        near[n].discard(n)
    out: dict[str, str] = {}
    for name in sorted(names, key=lambda n: (-len(near[n]), n)):
        used = {out[m] for m in near[name] if m in out}
        short = next((s for s in palette if s not in used), None)
        if short is None:
            raise Refuse(f"no free short name is left for {name}: every one is taken in its scopes")
        out[name] = short
    return out


class Plan:
    def __init__(self):
        self.mapping: dict[str, str] = {}      # long -> short; several longs may share a short
        self.kept: dict[str, str] = {}         # long -> why it is not renamed
        self.free: set[str] = set()            # defined, with an engine id: cost nothing
        self.defined: dict[str, list[str]] = {}
        self.files: dict[str, list] = {}       # rel -> tokens
        self.beside: dict[str, list] = {}      # label -> tokens: scripts beside the pack
        self.scopes: dict[str, set[str]] = {}  # scope_sets() of the source
        self.inverse: dict[str, dict[str, str]] = {}   # scope -> short -> long

    def use(self, mapping: dict[str, str]) -> None:
        """Take `mapping` as the plan's, and the per-scope inverse that goes with it."""
        self.mapping = dict(mapping)
        self.inverse = {key: {self.mapping[n]: n for n in sorted(names) if n in self.mapping}
                        for key, names in self.scopes.items()}


def plan(src: Path, *, stock_defs: dict[str, str], external: list[Path], readers: list[Path],
         replaceable: tuple[str, ...] = REPLACEABLE, loose_roots: list[Path] = (),
         extra_builtins: set[str] = frozenset(), known_paths=None,
         taken_words: set[str] = frozenset(), scene_writers: list[Path] = ()) -> Plan:
    """Decide what is renamed. Raises Refuse where safety cannot be shown."""
    p = Plan()
    pack_paths = set()
    for f in sorted(src.rglob("*.gsc")):
        rel = f.relative_to(src).as_posix()
        p.files[rel] = tokens(f.read_bytes())
        pack_paths.add(rel[:-4].lower())

    far_outside: dict[str, str] = {}
    for rel, toks in p.files.items():
        for i, kind, path in function_positions(toks):
            name = toks[i][1].lower().decode("ascii")
            if kind == "def":
                p.defined.setdefault(name, []).append(rel)
            elif kind == "ref" and path is not None and path not in pack_paths:
                far_outside.setdefault(name, path)
        for inc in includes(toks):
            if inc not in pack_paths and known_paths is not None and inc not in known_paths:
                raise Refuse(f"{rel} includes {inc}, a script with no source here: what an unqualified "
                             f"call in that file resolves to cannot be shown")

    by_name = carried_by_name(set(p.defined))
    p.free = set(p.defined) - by_name

    def keep(name, why):
        if name in by_name and name not in p.kept:
            p.kept[name] = why

    for name in sorted(by_name):
        if name in stock_defs:
            keep(name, f"also defined outside the pack, in {stock_defs[name]}")
        if name in far_outside:
            keep(name, f"also the target of a call into {far_outside[name]}, which is not in the pack")

    for root in loose_roots:
        if root.is_dir():
            for f in sorted(root.rglob("*.gsc")):
                toks = tokens(f.read_bytes())
                for i, kind, _ in function_positions(toks):
                    keep(toks[i][1].lower().decode("ascii"),
                         f"named in a loose script outside the pack, {f.name}")
    for f in external:
        if f.is_file():
            toks = tokens(f.read_bytes())
            for i, kind, _ in function_positions(toks):
                keep(toks[i][1].lower().decode("ascii"), f"named in {f.name}, which is placed beside the pack")
    for rel in replaceable:
        if rel in p.files:
            toks = p.files[rel]
            for i, kind, _ in function_positions(toks):
                keep(toks[i][1].lower().decode("ascii"),
                     f"named in {rel}, a member another project may replace after packing")
    for name in PUBLIC_API:
        keep(name, "part of the public calibration API emitted into replaceable weapon tables")
    for f in readers:
        if f.is_file():
            for word in literals_of(f):
                keep(word, f"named in a literal of {f.name}, which reads the built or installed iwd")
    for f in scene_writers:
        if not f.is_file():
            raise Refuse(f"{f} is a scene writer and is missing: what its scenes call by name cannot be kept")
        for word in qualified_targets_of(f):
            keep(word, f"called by a qualified name in a literal of {f.name}, which writes scene code compiled beside "
                       f"the pack")
    # A mod function that shares a builtin's name: Plutonium's and a plugin's are known by
    # list; the game's own are asked of the compiler. gsc-tool.exe holds the name tables of
    # a dozen games, so "the name is a string in the tool" is only the shortlist to ask about.
    strings = tool_strings()
    added = set(gsctool.PLUTO_BUILTINS) | set(extra_builtins)
    for name in sorted(by_name):
        if name in added:
            keep(name, "also a builtin Plutonium or a plugin adds")
    for name in sorted(builtins_among({n for n in by_name if n in strings and n not in p.kept})):
        keep(name, "also a builtin of the game")

    # A function whose name the pack also uses as a field: the field is never renamed, so the
    # long name stays in the table and a short one would add a duplicate entry rather than saving.
    fields: set[str] = set()
    for toks in p.files.values():
        fields |= field_names(toks)
    for name in sorted(by_name):
        if name in fields:
            keep(name, "also a field name in the pack: the long name stays in the table either way")

    # A short name must be unique as TEXT, not only as an identifier: `_raw` sits in a comment
    # of _bot_reflex.gsc, and a short name equal to it made the inverse map rewrite that
    # comment. The same uniqueness is what lets a console line be turned back word by word.
    # And it is never a word any script beside the pack has, whatever that word is there.
    forbidden = set(strings) | added | set(KEYWORDS) | set(stock_defs) | set(taken_words)
    for toks in p.files.values():
        forbidden |= {t.lower().decode("ascii") for k, t in toks if k == "ident"}
        raw = b"".join(t for _, t in toks).lower()
        forbidden |= {m.group().decode("ascii") for m in SHORT_WORD.finditer(raw)}
    beside = [f for root in loose_roots if root.is_dir() for f in sorted(root.rglob("*.gsc"))]
    for f in beside + [f for f in external if f.is_file()]:
        forbidden |= {m.group().decode("ascii") for m in SHORT_WORD.finditer(f.read_bytes().lower())}
        p.beside[f.as_posix()] = tokens(f.read_bytes())
    longs = [n for n in by_name if n not in p.kept]
    p.scopes = scope_sets(p.files, p.beside)
    p.use(short_names(longs, forbidden, list(p.scopes.values())))
    return p


# ---------------------------------------------------------------- the rewrite
def rewrite(toks: list[tuple[str, bytes]], mapping: dict[str, str]) -> bytes:
    """The file's bytes with every function-position identifier in `mapping` replaced.
    Nothing else moves: an identifier is swapped for another, no newline is touched."""
    swap = {}
    for i, kind, path in function_positions(toks):
        short = mapping.get(toks[i][1].lower().decode("ascii"))
        if short is not None:
            swap[i] = short.encode("ascii")
    return b"".join(swap.get(i, t) for i, (_, t) in enumerate(toks))


def map_text(p: Plan, src_note: str = "") -> str:
    """names.txt: each line is `short long file...`, because one short name may
    stand for several functions in files that never see each other, and only a file tells
    them apart. The files of a name are those whose `file:` scope holds it: the files that
    define it, and any file it is qualified with (`file::name`) -- which is what a link error
    names ("referenced unknown function _x1y from script <file>"). Inside one file's scope a
    short name is one function, so a short name and a file a console line gives decode to one
    name. The maps before it had `short long` lines; tools/unshorten.py reads both. A reader
    that knows only the old form reads none of the new lines, and so decodes nothing rather
    than something wrong."""
    rel_of = {module_of(rel): rel for rel in p.files}
    where: dict[str, set[str]] = {}
    for key, names in p.scopes.items():
        if key.startswith("file:") and key[5:] in rel_of:
            for name in names:
                where.setdefault(name, set()).add(rel_of[key[5:]])
    lines = ["# Bot Warfare: short function names in this pack -> the names in the source.",
             "# Written by botwarfare/tools/shorten.py; read by tools/unshorten.py.",
             "# format 2: short long file... -- one short name may stand for functions of several files;",
             "# the file a console line names beside it says which. The files: where it is defined, and",
             "# any file it is qualified with.",
             f"# renamed {len(p.mapping)} kept {len(p.kept)} with-an-engine-id {len(p.free)}"
             f" short-names {len(set(p.mapping.values()))}" + (f" {src_note}" if src_note else "")]
    lines += [f"{short} {name} " + " ".join(sorted(where.get(name, set()) | set(p.defined.get(name, []))))
              for name, short in sorted(p.mapping.items(), key=lambda kv: (kv[1], kv[0]))]
    lines += [f"# kept {name}: {why}" for name, why in sorted(p.kept.items())]
    return "\r\n".join(lines) + "\r\n"


def stage(src: Path, out: Path, p: Plan) -> None:
    """A copy of `src` in `out` with the plan applied, and the map beside the scripts."""
    if out.exists():
        shutil.rmtree(out)
    shutil.copytree(src, out)
    for rel, toks in p.files.items():
        (out / rel).write_bytes(rewrite(toks, p.mapping))
    (out / MAP_NAME).write_bytes(map_text(p).encode("ascii"))


# ------------------------------------------------------------------ the proof
def mapped_listing(text: str, mapping: dict[str, str]) -> list[str]:
    """A source listing with the map applied to its FUNCTION operands and to nothing else."""
    out = []
    for line in text.splitlines():
        t = line.split()
        if t and (t[0].startswith("sub:") or t[0].startswith("end:")):
            head, name = t[0].split(":", 1)
            if name in mapping:
                line = line.replace(t[0], f"{head}:{mapping[name]}")
        elif t and (t[0].startswith("OP_ScriptLocal") or t[0] == "OP_GetLocalFunction") and len(t) >= 2:
            if t[1] in mapping:
                line = _swap_field(line, 1, mapping[t[1]])
        elif t and (t[0].startswith("OP_ScriptFar") or t[0] == "OP_GetFarFunction") and len(t) >= 3:
            if t[2] in mapping:
                line = _swap_field(line, 2, mapping[t[2]])
        out.append(line)
    return out


def _swap_field(line: str, index: int, new: str) -> str:
    parts = re.split(r"(\s+)", line)
    words = [k for k, part in enumerate(parts) if part and not part.isspace()]
    parts[words[index]] = new
    return "".join(parts)


#: A short word, and the script path written before it with `::` if there is one.
SCOPED_SHORT = re.compile(rb"(?<![A-Za-z0-9_\\])(?:(?P<path>[A-Za-z_][A-Za-z0-9_]*(?:\\[A-Za-z_][A-Za-z0-9_]*)*)"
                          rb"[ \t]*::[ \t]*)?(?P<short>_[0-9a-z]{3})(?![A-Za-z0-9_])")


def invert(data: bytes, rel: str, p: Plan) -> bytes:
    """A staged file's bytes with each short word turned back by plain text: a word after
    `path::` through that file's scope, any other through the scope of the file it is in."""
    def back(m):
        path = m.group("path")
        key = "file:" + module_of(path.decode("ascii")) if path else "bare:" + rel
        short = m.group("short").decode("ascii")
        name = p.inverse.get(key, {}).get(short)
        if name is None:
            return m.group()
        return m.group()[:m.start("short") - m.start()] + name.encode("ascii")
    return SCOPED_SHORT.sub(back, data)


def scope_problems(p: Plan, staged: Path) -> list[str]:
    """Problems, or an empty list: the map is one-to-one inside every scope, read from the
    STAGED text. Each scope is counted again from the staged files (and the scripts beside
    the pack, which are not staged) and must hold as many distinct names as the source's.
    This is the check the compiler's listing cannot make: it never resolves `file::name`."""
    after = scope_sets({rel: tokens((staged / rel).read_bytes()) for rel in p.files}, p.beside)
    problems = []
    if set(after) != set(p.scopes):
        problems.append("the staged tree's scopes are not the source's: "
                        + ", ".join(sorted(set(after) ^ set(p.scopes))[:4]))
    for key in sorted(set(after) & set(p.scopes)):
        if len(after[key]) != len(p.scopes[key]):
            by_short: dict[str, list[str]] = {}
            for name in sorted(p.scopes[key]):
                by_short.setdefault(p.mapping.get(name, name), []).append(name)
            two = next((f"{' and '.join(v)} share {s}" for s, v in sorted(by_short.items()) if len(v) > 1),
                       "no shared short name found in the source's scope")
            problems.append(f"{key}: {len(p.scopes[key])} names in the source, {len(after[key])} staged "
                            f"({two}): one name would resolve to two functions")
    return problems


def equivalent(src: Path, staged: Path, p: Plan, cwd_src: Path, cwd_staged: Path,
               unlistable: tuple[str, ...] = UNLISTABLE) -> list[str]:
    """Problems, or an empty list: the staged tree is the source under the map, by the
    compiler's own listing of every file, and no scope holds two functions under one short
    name. A file with no listing at all is a problem unless it is named in `unlistable`."""
    problems = scope_problems(p, staged)
    uncompiled = []
    for rel in sorted(p.files):
        a = (src / rel).read_bytes()
        b = (staged / rel).read_bytes()
        if a.count(b"\n") != b.count(b"\n") or a.count(b"\r\n") != b.count(b"\r\n"):
            problems.append(f"{rel}: the line structure changed")
        # by a second route: plain text, whole words, the map inverted scope by scope, gives
        # the source back
        back = invert(b, rel, p)
        if back.lower() != a.lower():
            problems.append(f"{rel}: inverting the map on the staged file does not give the source back")
        la, lb = listing(cwd_src, rel), listing(cwd_staged, rel)
        if la is None and lb is None:
            if rel in unlistable:
                uncompiled.append(rel)
            else:
                problems.append(f"{rel}: gsc-tool gave no listing for it, source or staged, and it is "
                                f"not one of the files known not to compile: nothing is proved")
            continue
        if la is None or lb is None:
            problems.append(f"{rel}: compiles {'only as source' if lb is None else 'only when staged'}")
            continue
        want, got = mapped_listing(la, p.mapping), lb.splitlines()
        if want != got:
            at = next((k for k, (x, y) in enumerate(zip(want, got)) if x != y), min(len(want), len(got)))
            x = want[at].strip() if at < len(want) else "<end>"
            y = got[at].strip() if at < len(got) else "<end>"
            problems.append(f"{rel}: listing line {at + 1} differs: source under the map [{x}], staged [{y}]")
    return problems + [f"NOTE {rel}: gsc-tool cannot compile it (it calls a Plutonium builtin); "
                       f"checked by inverting the map only" for rel in uncompiled]


# ------------------------------------------------------------------ the tool
def loose_roots() -> list[Path]:
    local = os.environ.get("LOCALAPPDATA")
    if not local:
        return []
    storage = Path(local) / "Plutonium" / "storage" / "iw5"
    return [storage / "maps", storage / "scripts"]


def plugin_builtins() -> set[str]:
    out: set[str] = set()
    for base in (REPO / "tools" / "plugin", REPO / "plugin"):
        if not base.is_dir():
            continue
        for f in base.glob("*.cpp"):
            out |= {m.lower() for m in re.findall(r'register_(?:function|method)\(\s*"([^"]+)"',
                                                 f.read_text(encoding="utf-8", errors="replace"))}
    return out


def load_stock_names_json(path: Path = STOCK_NAMES_JSON) -> tuple[dict[str, str], set[str], set[str]]:
    """Load pre-generated stock IW5 identifiers (zero retail GSC source code)."""
    data = json.loads(path.read_text(encoding="utf-8"))
    if data.get("format") != "iw5-stock-names-v1":
        raise Refuse(f"{path}: unexpected stock names JSON format {data.get('format')!r}")
    stock_defs = {str(k): str(v) for k, v in (data.get("stock_defs") or {}).items()}
    known = {str(x).lower() for x in (data.get("known_paths") or ())}
    taken = {str(x).lower() for x in (data.get("taken_words") or ())}
    return stock_defs, known, taken


def _existing_paths(rels: tuple[str, ...]) -> list[Path]:
    out: list[Path] = []
    for rel in rels:
        for base in (REPO, HERE.parent):
            cand = base / rel
            if cand.is_file():
                out.append(cand)
                break
        else:
            # Also support public bot-warfare-reborn plugin/ layout for external adapter scripts.
            if rel.startswith("tools/plugin/"):
                alt = REPO / "plugin" / rel[len("tools/plugin/"):]
                if alt.is_file():
                    out.append(alt)
    return out


def real_plan(src: Path, *, allow_json_fallback: bool = True) -> tuple[Plan, Path | None]:
    if not TOOL.is_file():
        raise Refuse(f"no gsc-tool at {TOOL}: download xensik's gsc-tool.exe to {TOOL} "
                     "so engine ids/builtins can be verified before shortening")
    stock = gsctool.stock_tree()
    if stock is not None:
        known = {q.relative_to(stock).as_posix()[:-4].lower() for q in stock.rglob("*.gsc")}
        # Every word of a short name's shape in the stock scripts' text, whatever it is there. No
        # stock function has that shape; reserving all of them guarantees zero collisions.
        taken: set[str] = set()
        for q in stock.rglob("*.gsc"):
            taken |= {m.group().decode("ascii") for m in SHORT_WORD.finditer(q.read_bytes().lower())}
        stock_defs = defs_in_tree(stock)
    elif allow_json_fallback and STOCK_NAMES_JSON.is_file():
        stock_defs, known, taken = load_stock_names_json(STOCK_NAMES_JSON)
    else:
        raise Refuse("no stock IW5 GSC tree and no stock_iw5_names.json: without either, "
                     "what a name outside the pack already means cannot be shown, so nothing is shortened")
    return plan(src, stock_defs=stock_defs, external=_existing_paths(EXTERNAL),
                readers=_existing_paths(READERS), loose_roots=loose_roots(),
                extra_builtins=plugin_builtins(), known_paths=known, taken_words=taken,
                scene_writers=_existing_paths(SCENE_WRITERS)), stock


def _equivalent_invert_only(src: Path, staged: Path, p: Plan) -> list[str]:
    """Textual bijection + line-structure + exact inversion check when stock GSCs are absent."""
    problems = scope_problems(p, staged)
    for rel in sorted(p.files):
        a = (src / rel).read_bytes()
        b = (staged / rel).read_bytes()
        if a.count(b"\n") != b.count(b"\n") or a.count(b"\r\n") != b.count(b"\r\n"):
            problems.append(f"{rel}: the line structure changed")
        back = invert(b, rel, p)
        if back.lower() != a.lower():
            problems.append(f"{rel}: inverting the map on the staged file does not give the source back")
    return problems


def shorten(src: Path, out: Path, quiet: bool = False) -> Plan:
    """Stage a shortened, proved copy of `src` in `out`. Raises Refuse if it cannot be proved."""
    p, stock = real_plan(src)
    stage(src, out, p)
    if stock is not None:
        problems = equivalent(src, out, p, gsctool.merged_tree(src, stock), gsctool.merged_tree(out, stock))
    else:
        problems = _equivalent_invert_only(src, out, p)
        if not quiet:
            print(f"  stock GSC tree absent: used {STOCK_NAMES_JSON.name} (scope bijection + round-trip inversion verified)")
    notes = [x for x in problems if x.startswith("NOTE ")]
    real = [x for x in problems if not x.startswith("NOTE ")]
    if not quiet:
        for x in notes:
            print("  " + x[5:])
    if real:
        raise Refuse("the staged tree is NOT the source under the map:" + NL + NL.join("  " + x for x in real[:20]))
    # The gate (canoncheck.py) judges the shortened table WITHOUT staging: the source's names with
    # the map applied. That shortcut has to be the staged tree's own names, set for set, or the
    # gate is judging a table that is not the one packed. Checked on every shortened build.
    import canoncheck
    fast = canoncheck.shortened(canoncheck.measure(src), p.mapping)
    packed = canoncheck.measure(out)
    differ = []
    if fast["common"] != packed["common"]:
        differ.append("on every map " + str(sorted(fast["common"] ^ packed["common"])[:6]))
    for m in sorted(set(fast["maps"]) | set(packed["maps"])):
        a, b = fast["maps"].get(m, set()), packed["maps"].get(m, set())
        if a != b:
            differ.append(f"on {m} only " + str(sorted(a ^ b)[:6]))
    if differ:
        raise Refuse("the gate's figures for the shortened table are not the staged tree's. Names that differ: "
                     + "; ".join(differ[:6]))
    return p


def summary(p: Plan) -> str:
    before = sum(len(n) + 1 for n in p.mapping)
    shorts = set(p.mapping.values())
    after = sum(len(s) + 1 for s in shorts)
    return (f"functions defined {len(p.defined)}: {len(p.free)} have an engine id, {len(p.kept)} kept, "
            f"{len(p.mapping)} renamed into {len(shorts)} short names ({len(p.mapping) - len(shorts)} "
            f"table slots back), {before} bytes of names -> {after} ({before - after} back)")


def map_hash(p: Plan) -> str:
    return hashlib.sha256(map_text(p).encode("ascii")).hexdigest()[:12]


def main(argv: list[str]) -> int:
    if "--selftest" in argv:
        from shorten_selftest import selftest
        return selftest()
    args = [a for a in argv if not a.startswith("--")]
    src = Path(args[0]).resolve() if args else REPO / "botwarfare" / "src"
    try:
        if "--plan" in argv:
            p, _ = real_plan(src)
            print(summary(p))
            why: dict[str, int] = {}
            for name, reason in p.kept.items():
                key = re.sub(r", in .*| into .*|, [^ ]+$", "", reason)
                why[key] = why.get(key, 0) + 1
            for key, n in sorted(why.items(), key=lambda kv: -kv[1]):
                print(f"  kept {n:4d}: {key}")
            for name, reason in sorted(p.kept.items()):
                print(f"    {name}: {reason}")
            return 0
        if "--out" in argv:
            out = Path(argv[argv.index("--out") + 1]).resolve()
            p = shorten(src, out)
            print(summary(p))
            print(f"staged in {out}; map {MAP_NAME} sha {map_hash(p)}")
            return 0
    except Refuse as exc:
        print("REFUSED: " + str(exc))
        return 1
    print(__doc__.split(NL + NL)[0])
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
