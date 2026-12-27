"""What a level load of the pack costs in the game's bytecode pool, and whether it fits.

    python botwarfare/tools/packweigh.py tree [<src>] [--maps mp_a,mp_b] [--against <commit>] [--need N]
    python botwarfare/tools/packweigh.py file <path under src> [--src <src>] [--budget N] [--need N]
    python botwarfare/tools/packweigh.py --selftest [--need N]

**The failure this exists for.** Every loose script's BYTECODE is allocated
from one fixed pool of the game at every level load (~786,432 bytes left for
scripts once the game's own fastfiles are in), and an allocation that does not
fit ends the process silently on heavier maps (such as Seatown, Bakaara, and
Arkaden). Source bytes, comments and the stack buffer of names do not count.
This tool weighs every map's compiled bytecode so growth never overflows the pool.

**The unit.** gsc-tool's compiled file is 'GSC' and a nought, three little-endian u32 (the
stored stack buffer's length, its unpacked length, the BYTECODE's length), the stored buffer,
then the bytecode. This tool compiles each script from source in the build's own merged tree
(gsctool.merged_tree) and reads that third number. The pool agreed with these sums to four
bytes across 55 KB on two packs, so this is the pool's unit for what a change adds or
retires. The shortener does not change it: its own proof is that source and shortened
listings agree instruction for instruction.

**Two sums are printed and they are not the same number.** 'bytecode' is the plain sum of
the lengths. 'charged' is what the
pool takes for the same files: each length plus one byte, placed at a multiple of four. The
reference Resistance load read 701,558 and 701,684; the second is the live pool
figure, reproduced here from the files (the selftest holds the rule to
that pair). THE BUDGET IS HELD ON 'charged'.

**The ceiling, and what it does not know.** CEILING_CHARGED is 701,684 + 4,064: the pack's
files and Resistance's waypoint script on the reference pack, plus what the pool had free on
that server. It is a ceiling for THE PACK'S PART with everything else in the pool:
the loose stock-named scripts, the map's own fx script, the adapter, the perks
script. A companion script or a plugin's script placed beside the pack is taken from the same
pool and is not in this sum. Nearer than about
2,000 bytes the ceiling is not known (one server died about 6,600 short; one lived with
4,064 free). REFUSE_WITHIN enforces a 30,000-byte safety margin: a build within 30,000
bytes of the ceiling on its heaviest map is refused.

**Shipping data versus raw source.** Since the waypoint-data packing change,
`tree --pack-data` weighs the waypoint AND area data representation used by --shorten.
The default still weighs the raw source literals, useful for source comparisons;
--against retains that raw-source meaning. The shipping build separately weighs
its final staged tree and refuses a missing/over-budget all-map exposure.
Function-name shortening alone still changes no bytecode.

**A load** is every script of the tree outside scripts/mp/<map>/ plus the scripts in that one
map's folder (its waypoint script and the map's table files; the game compiles a map's
folder on that map only). 'tree' weighs every map folder the tree has and names the
heaviest, so the heaviest is found and not asked for.

**What cannot be weighed.** gsc-tool refuses a script that calls a Plutonium builtin it does
not know (the adapter). Such a file is listed, left out of both sums, and is part of what
the ceiling already allows for. ANY OTHER refusal makes the weighing INCOMPLETE: no verdict
is given and the exit code is 2, because a sum with a hole in it reads low.

**--against <commit>** weighs that commit's botwarfare/src as well (exported by git into a
scratch folder) and prints, file by file, what the tree ADDS and what it RETIRES: the two
figures a piece offered to a window has to state.

**THE GATE.** Builds and compiles run at any time beside any number of servers, at below-normal
priority; the one exception is a QUIET job's hold. Every command
line here checks `tools/agentlab/queue.py box --build --need N` first (when present)
and compiles nothing unless it exits 0. The FUNCTIONS (weigh_tree, file_bytecode, verdict) do not
ask, so interactive callers such as CoD Weapon Lab can weigh the weapon table directly.

Exit codes: 0 fits (or the selftest passed); 1 refused, over a budget, or the selftest
failed; 2 the weighing is incomplete; 3 no gsc-tool or no stock tree; 4 the gate is shut.
"""

from __future__ import annotations

import argparse
import datetime
import io
import os
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
SRC = HERE.parent / "src"
sys.path.insert(0, str(HERE))
import gsctool  # noqa: E402

#: IW5 script pool working ceiling: 701,684 charged on Resistance
#: and 4,064 bytes free in the pool on that server.
CEILING_CHARGED = 701_684 + 4_064
#: Required safety headroom below the bytecode pool ceiling on the heaviest map.
REFUSE_WITHIN = 30_000
#: Reference pair the charging rule is held to: plain sum vs pool-charged
#: figure, and the 49 bytecode lengths they sum (48 pack scripts plus
#: Resistance's waypoint script, measured from gsc-tool output).
LANDED_RESISTANCE = (701_558, 701_684, 49)
LANDED_RESISTANCE_LENGTHS = (
    17962, 13876, 17426, 4914, 52257, 13365, 794, 2480, 19753, 6265, 17816, 1843, 15653, 1683, 4016, 18394, 72868,
    3387, 10227, 1467, 19992, 14234, 49418, 5870, 11029, 22582, 11532, 15123, 4055, 11748, 55094, 13084, 1029, 10474,
    33833, 16193, 37518, 906, 4086, 2197, 13776, 21397, 5849, 249, 10, 10, 10, 10, 23804)

MAP_FILE = re.compile(r"scripts/mp/([^/]+)/[^/]+\.gsc$")
now = lambda: datetime.datetime.now().strftime("%H:%M:%S")


class WeighError(Exception):
    pass


def read_head(b: bytes) -> tuple[int, int, int]:
    """(stored stack length, unpacked stack length, bytecode length) of a compiled file.

    Refuses anything whose lengths do not add up to the file: a truncated file or another
    format read as a weight would be a number with nothing behind it.
    """
    if len(b) < 16 or b[:4] != b"GSC\0":
        raise WeighError("not a compiled script: %d bytes, head %r" % (len(b), b[:4]))
    stored, unpacked, code = struct.unpack_from("<III", b, 4)
    if 16 + stored + code != len(b):
        raise WeighError("the head's lengths do not add up to the file: 16 + %d + %d against %d bytes" % (stored, code, len(b)))
    return stored, unpacked, code


def charged(code: int) -> int:
    """What the pool takes for one script: its bytecode and one byte, placed at a multiple of four."""
    return (code + 1 + 3) // 4 * 4


def _listing(comp: Path) -> dict[Path, int]:
    return {p: p.stat().st_mtime_ns for p in comp.rglob("*") if p.is_file()} if comp.is_dir() else {}


def _changed(before: dict[Path, int], after: dict[Path, int]) -> list[Path]:
    """The files a compile wrote: new, or with another time than before it."""
    return [p for p, t in after.items() if before.get(p) != t]


def compile_one(cwd: Path, rel: str, pick=_changed) -> tuple[bytes | None, str]:
    """Compile one script of the tree at `cwd`; its compiled bytes, or None and the reason.

    gsc-tool writes under <cwd>/compiled/ by a flat name of its own, so the file is not
    looked for by name: the folder is listed before and after and exactly one file must be
    new or changed. `pick` is that choice; the selftest hands in a wrong one to show its own
    check goes red.
    """
    comp = cwd / "compiled"
    before = _listing(comp)
    r = subprocess.run([str(gsctool.TOOL), "-m", "comp", "-g", "iw5", "-s", "pc", rel], cwd=cwd, capture_output=True, text=True)
    lines = [l.strip() for l in (r.stdout + r.stderr).splitlines() if l.strip()]
    if r.returncode:
        return None, next((l for l in lines if "ERROR" in l), lines[-1] if lines else "no word from gsc-tool")
    made = pick(before, _listing(comp))
    if len(made) != 1:
        return None, "gsc-tool exit 0 and %d new or changed files under compiled/" % len(made)
    return made[0].read_bytes(), ""


def split_tree(src: Path) -> tuple[list[str], dict[str, list[str]]]:
    """(the scripts every load compiles, {map folder: its scripts}), as paths under src."""
    every, maps = [], {}
    for p in sorted(src.rglob("*.gsc")):
        rel = p.relative_to(src).as_posix()
        m = MAP_FILE.match(rel)
        if m:
            maps.setdefault(m.group(1), []).append(rel)
        else:
            every.append(rel)
    return every, maps


def need_tools() -> Path:
    stock = gsctool.stock_tree()
    if stock is None or not gsctool.TOOL.is_file():
        raise WeighError("no gsc-tool at %s or no stock script tree (IW5_GSC_STOCK): nothing can be weighed" % gsctool.TOOL)
    return stock


def weigh_tree(src: Path, maps: list[str] | None = None) -> dict:
    """Compile and weigh a source tree.

    {'code': {rel: bytecode}, 'every': [...], 'maps': {map: [...]}, 'known': {rel: reason},
     'holes': {rel: reason}}. `maps` None weighs every map folder; a list weighs those only.
    'known' are refusals for a Plutonium builtin gsc-tool does not know; 'holes' are every
    other refusal, and a weighing with a hole gives no verdict.
    """
    stock = need_tools()
    every, bymap = split_tree(src)
    asked = sorted(bymap) if maps is None else maps
    missing = [m for m in asked if m not in bymap]
    if missing:
        raise WeighError("no folder scripts/mp/<map>/ in the tree for: %s" % ", ".join(missing))
    cwd = gsctool.merged_tree(src, stock)
    out = {"code": {}, "every": every, "maps": {m: bymap[m] for m in asked}, "known": {}, "holes": {}}
    for rel in every + [x for m in asked for x in bymap[m]]:
        b, why = compile_one(cwd, rel)
        if b is None:
            (out["known"] if gsctool.is_false_positive(src, why) else out["holes"])[rel] = why
            continue
        try:
            out["code"][rel] = read_head(b)[2]
        except WeighError as e:
            out["holes"][rel] = str(e)
    return out


def sums(w: dict, rels: list[str]) -> tuple[int, int, int]:
    """(scripts weighed, bytecode, charged) over those of `rels` that were weighed."""
    got = [w["code"][x] for x in rels if x in w["code"]]
    return len(got), sum(got), sum(charged(c) for c in got)


def loads(w: dict) -> list[tuple[str, int, int]]:
    """[(map, bytecode, charged)] of a load of each weighed map, heaviest first.
    When the tree carries no per-map scripts under scripts/mp/<map>/, every map
    loads only the shared scripts ('all-maps')."""
    n_every, eb, ec = sums(w, w["every"])
    if not w["maps"]:
        return [("all-maps", eb, ec)] if n_every else []
    rows = []
    for m, rels in w["maps"].items():
        _, b, c = sums(w, rels)
        rows.append((m, eb + b, ec + c))
    return sorted(rows, key=lambda r: -r[2])


def verdict(load_charged: int, ceiling: int = CEILING_CHARGED, within: int = REFUSE_WITHIN) -> tuple[str, int]:
    """('FITS' | 'REFUSED' | 'DOES NOT FIT', the room under the ceiling)."""
    room = ceiling - load_charged
    if room < 0:
        return "DOES NOT FIT", room
    if room < within:
        return "REFUSED", room
    return "FITS", room


def file_bytecode(rel: str, src: Path = SRC) -> tuple[int, int]:
    """(bytecode, charged) of one script of the tree, compiled with the tree around it.

    For a caller that bounds a generated file before it ships (the weapon table). Raises
    WeighError when the file cannot be compiled or the tools are absent.
    """
    stock = need_tools()
    if not (src / rel).is_file():
        raise WeighError("no such script under %s: %s" % (src, rel))
    b, why = compile_one(gsctool.merged_tree(src, stock), rel)
    if b is None:
        raise WeighError("%s: %s" % (rel, why))
    code = read_head(b)[2]
    return code, charged(code)


def export_commit(commit: str, into: Path) -> Path:
    """botwarfare/src as `commit` has it, written under `into`; the path of that src."""
    r = subprocess.run(["git", "-C", str(REPO), "archive", "--format=tar", commit, "botwarfare/src"], capture_output=True)
    if r.returncode:
        raise WeighError("git archive %s: %s" % (commit, r.stderr.decode("utf-8", "replace").strip()[:200]))
    with tarfile.open(fileobj=io.BytesIO(r.stdout)) as t:
        t.extractall(into, filter="data")
    return into / "botwarfare" / "src"


LANDING_SWEEP = "LANDING_SWEEP"
FREEZE_UNDER = re.compile(r"^BOX FREEZE: .*?under it the box reads ([A-Z][A-Z ]*): (.*)$")
# Parse queue.py's frozen_reading and seamed_reading lines: the freeze flag names its
# holder ("... by <holder> (3 min)"), and a seam slot names its holder.
FREEZE_HOLDER = re.compile(r"\bby ([\w-]+) \(\d+ min\): a landing window is frozen")
SEAM_UNDER = re.compile(r"^([\w-]+)'s slot of the seam until [\d:]+: wait \(ask as its owner with --slot NAME\); "
                        r"under the seam it reads ([A-Z][A-Z ]*): (.*)$")


def gate_decision(code: int, text: str, sweep_ok: bool, env: dict) -> tuple[bool, str]:
    """(go, how) from the box's exit code and its whole line. Exit 0 is a go. Under a freeze window:
    with sweep_ok (the selftest's gate only) and LANDING_SWEEP=1 in env, a BOX FREEZE is a go when the reading BENEATH it
    is one, QUIET or ONE SERVER with room that fits: the freeze holder's own sweep runs under its own flag. A bare
    FREEZE, one over a busy box, or any other refusal stays shut."""
    if code == 0:
        return True, "open"
    if not (sweep_ok and env.get(LANDING_SWEEP) == "1"):
        return False, "shut"
    m = FREEZE_UNDER.match(text)
    if not m:
        return False, "shut (LANDING_SWEEP=1, but the box says no FREEZE to read beneath)"
    word, sentence = m.group(1).strip(), m.group(2)
    if word == "SEAM":
        # Under a seamed freeze window, read through the freeze holder's own slot of
        # the seam, and beneath that the box itself. Only the HOLDER's slot is read through; anyone else's slot, or
        # the time before or between slots, stays shut.
        holder = FREEZE_HOLDER.search(text)
        s = SEAM_UNDER.match(sentence)
        if not holder or not s:
            return False, "shut under landing's freeze: beneath it a SEAM that is not a slot's, no go"
        owner = s.group(1)
        if owner != holder.group(1) and not owner.startswith(holder.group(1) + "-"):
            return False, "shut under landing's freeze: beneath it %s's slot of the seam, not the freeze holder's" % owner
        word, sentence = s.group(2).strip(), s.group(3)
    if word == "QUIET" or (word == "ONE SERVER" and re.search(r"\bfit\b", sentence) and "do not fit" not in sentence
                           and "QUIET BOX" not in sentence):
        return True, "under landing's freeze (LANDING_SWEEP=1): beneath it the box reads %s" % word
    return False, "shut under landing's freeze: beneath it the box reads %s, no go" % word


def gate_command(need: int) -> list[str]:
    """Build-gate command (`queue.py box --build`)."""
    q = REPO / "tools" / "agentlab" / "queue.py"
    return [sys.executable, str(q), "box", "--build", "--need", str(need)]


def gate(need: int, sweep_ok: bool = False) -> tuple[bool, str]:
    """Ask the main checkout's box. (go, what it said). sweep_ok: the selftest's gate, which LANDING_SWEEP=1 may open
    under landing's freeze (gate_decision)."""
    r = subprocess.run(gate_command(need), cwd=str(REPO), capture_output=True, text=True)
    whole = " ".join((r.stdout + r.stderr).split())
    go, how = gate_decision(r.returncode, whole, sweep_ok, os.environ)
    return go, "box exit %d (%s): %s" % (r.returncode, how, whole[:200])


def _report_holes(w: dict) -> None:
    for rel, why in sorted(w["known"].items()):
        print("   not weighable, in what the ceiling allows for: %s (%s)" % (rel, why[:110]))
    for rel, why in sorted(w["holes"].items()):
        print("   A HOLE IN THE SUM: %s: %s" % (rel, why[:160]))


def cmd_tree(a) -> int:
    src = Path(a.src).resolve() if a.src else SRC
    maps = [m for m in a.maps.split(",") if m] if a.maps else None
    if getattr(a, "pack_data", False):
        if a.against:
            raise WeighError("--pack-data is an explicit shipping-data view; compare raw --against separately")
        import waypointpack
        import areapack
        with tempfile.TemporaryDirectory(prefix="packweigh-data-") as tmp:
            staged = Path(tmp) / "src"
            manifest = waypointpack.compact_tree(src, staged)
            area_stage = Path(tmp) / "area"
            areapack.compact_tree(staged, area_stage)
            print("PROFILE compact navigation data, original sources unchanged: %d waypoint tables plus area providers" % len(manifest["waypoints"]))
            w = weigh_tree(area_stage, maps)
    else:
        w = weigh_tree(src, maps)
    n, eb, ec = sums(w, w["every"])
    print("TREE %s | weighed %s | scripts every load compiles %d of %d | bytecode %d | charged %d"
          % (src.as_posix()[-70:], now(), n, len(w["every"]), eb, ec))
    _report_holes(w)
    rows = loads(w)
    for m, b, c in rows[:5] if maps is None else rows:
        own = sums(w, w["maps"].get(m, []))
        print("   A LOAD OF %s: its folder %d scripts, bytecode %d | the load: bytecode %d | charged %d | room under the ceiling %d"
              % (m, own[0], own[1], b, c, CEILING_CHARGED - c))
    if maps is None:
        print("   (the five heaviest of %d map folders; the lightest is %s at charged %d)" % (len(rows), rows[-1][0], rows[-1][2]))
    code = 0
    if a.against:
        with tempfile.TemporaryDirectory(prefix="packweigh-against-") as tmp:
            ref = weigh_tree(export_commit(a.against, Path(tmp)), maps)
        rn, rb, rc = sums(ref, ref["every"])
        print("AGAINST %s | scripts every load compiles %d of %d | bytecode %d | charged %d" % (a.against[:12], rn, len(ref["every"]), rb, rc))
        _report_holes(ref)
        names = sorted(set(w["code"]) | set(ref["code"]))
        moved = [(x, w["code"].get(x), ref["code"].get(x)) for x in names if w["code"].get(x) != ref["code"].get(x)]
        adds = sum(max(0, (t or 0) - (r or 0)) for _, t, r in moved)
        retires = sum(max(0, (r or 0) - (t or 0)) for _, t, r in moved)
        ev = set(w["every"]) | set(ref["every"])
        e_adds = sum(max(0, (t or 0) - (r or 0)) for x, t, r in moved if x in ev)
        e_ret = sum(max(0, (r or 0) - (t or 0)) for x, t, r in moved if x in ev)
        print("   EVERY LOAD: this tree ADDS %d and RETIRES %d bytes of bytecode against it (net %+d)" % (e_adds, e_ret, e_adds - e_ret))
        print("   ALL FILES WEIGHED, the maps' folders too: adds %d, retires %d" % (adds, retires))
        for x, t, r in moved:
            print("      %s: %s | against: %s" % (x, "gone" if t is None else t, "not there" if r is None else r))
        if ref["holes"]:
            code = 2
    if w["holes"]:
        print("INCOMPLETE: %d script(s) could not be weighed and are not a known refusal; no verdict on a sum with a hole in it." % len(w["holes"]))
        return 2
    m, b, c = rows[0]
    word, room = verdict(c)
    print("THE HEAVIEST LOAD WEIGHED, %s: charged %d against a ceiling of %d: room %d: %s%s"
          % (m, c, CEILING_CHARGED, room, word,
             "" if word == "FITS" else " (a head within %d of the ceiling on its heaviest map is refused)" % REFUSE_WITHIN if word == "REFUSED" else " (the game ends at the load's last compile row)"))
    if maps is not None:
        print("   ONLY THE MAPS ASKED WERE WEIGHED: the heaviest of the tree may be another; leave --maps out for the verdict a window needs.")
    return code or (0 if word == "FITS" else 1)


def cmd_file(a) -> int:
    src = Path(a.src).resolve() if a.src else SRC
    p = Path(a.path)
    rel = (p.resolve().relative_to(src) if p.is_absolute() or p.exists() else p).as_posix()
    code, ch = file_bytecode(rel, src)
    print("FILE %s | weighed %s | bytecode %d | charged %d%s" % (rel, now(), code, ch, "" if a.budget is None else " | budget %d (on bytecode): %s" % (a.budget, "within" if code <= a.budget else "OVER by %d" % (code - a.budget))))
    return 0 if a.budget is None or code <= a.budget else 1


SELF_A = "selfa()\n{\n\tx = 1;\n\treturn x;\n}\n"
SELF_B = "selfb()\n{\n\tx = 1;\n\ty = x + 2;\n\tz = y * 3;\n\tprintln( \"packweigh selftest \" + z );\n\treturn z;\n}\n"


def selftest(need: int = 5) -> int:
    bad = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        print("  %s  %s%s" % ("ok  " if ok else "FAIL", name, (": " + detail) if detail else ""))
        if not ok:
            bad.append(name)

    def refuses(b: bytes) -> bool:
        try:
            read_head(b)
        except WeighError:
            return True
        return False

    # The arithmetic, no compile.
    check("the charge of one script: its length and a byte, at a multiple of four", [charged(n) for n in (0, 3, 4, 7, 8)] == [4, 4, 8, 8, 12], str([charged(n) for n in (0, 3, 4, 7, 8)]))
    real = (sum(LANDED_RESISTANCE_LENGTHS), sum(charged(n) for n in LANDED_RESISTANCE_LENGTHS), len(LANDED_RESISTANCE_LENGTHS))
    check("the landed pack's Resistance load: 49 real lengths sum to 701,558 and charge to the pool's own 701,684", real == LANDED_RESISTANCE, str(real))
    check("charging without the extra byte does NOT give the pool's figure (the rule can be told from its neighbour)",
          sum((n + 3) // 4 * 4 for n in LANDED_RESISTANCE_LENGTHS) != LANDED_RESISTANCE[1])
    made = b"GSC\0" + struct.pack("<III", 3, 9, 5) + b"abc" + b"12345"
    check("a head whose lengths add up is read", not refuses(made) and read_head(made) == (3, 9, 5))
    check("a truncated file is refused, not weighed", refuses(made[:-1]))
    check("a file with bytes after its bytecode is refused", refuses(made + b"\0"))
    check("another format is refused", refuses(b"IWff" + made[4:]))
    check("a load with room to spare FITS", verdict(CEILING_CHARGED - REFUSE_WITHIN) == ("FITS", REFUSE_WITHIN))
    check("a load one byte inside the margin is REFUSED", verdict(CEILING_CHARGED - REFUSE_WITHIN + 1) == ("REFUSED", REFUSE_WITHIN - 1))
    check("the landed pack's Resistance load (701,684 charged, 4,064 free) is REFUSED, not called a fit", verdict(LANDED_RESISTANCE[1]) == ("REFUSED", 4_064))
    check("a load over the ceiling DOES NOT FIT", verdict(CEILING_CHARGED + 1)[0] == "DOES NOT FIT")
    w = {"code": {"a.gsc": 10, "scripts/mp/mp_x/w.gsc": 7, "scripts/mp/mp_y/w.gsc": 100}, "every": ["a.gsc", "b.gsc"],
         "maps": {"mp_x": ["scripts/mp/mp_x/w.gsc"], "mp_y": ["scripts/mp/mp_y/w.gsc"]}, "known": {"b.gsc": "x"}, "holes": {}}
    check("a load is every-load plus the one map's folder, heaviest first, an unweighed file left out",
          loads(w) == [("mp_y", 110, 12 + 104), ("mp_x", 17, 12 + 8)], str(loads(w)))
    w_nomap = {"code": {"a.gsc": 10}, "every": ["a.gsc"], "maps": {}, "known": {}, "holes": {}}
    check("a tree with no per-map scripts weighs every-load as all-maps (and empty tree stays empty)",
          loads(w_nomap) == [("all-maps", 10, 12)] and loads({"code": {}, "every": [], "maps": {}, "known": {}, "holes": {}}) == [])
    # Build gate: asks box --build; GO opens, WAIT stays shut
    check("the gate asks the builder's answer (queue.py box --build)", "--build" in gate_command(5), str(gate_command(5)))
    check("a BUILD GO beside servers opens", gate_decision(0, "BOX BUILD GO: builds run at any time ...", False, {})[0])
    check("a BUILD WAIT beside a quiet job stays shut, variable or not",
          not gate_decision(1, "BOX BUILD WAIT: slot A: a server of job j is up and the job is QUIET", True,
                            {LANDING_SWEEP: "1"})[0] and
          not gate_decision(1, "BOX BUILD WAIT: slot A: a server of job j is up and the job is QUIET", False, {})[0])
    # Under a freeze window: synthetic box lines in queue.py's own format (frozen_reading), both ways
    fz = ("BOX FREEZE: W11 M=d32f6f3261eb since 11:20:33 by landing (3 min): a landing window is frozen, nothing heavy "
          "starts until its CLOSED; under it the box reads ")
    quiet = fz + "QUIET: no runner list is live, no lab slot is leased and no game or server process is up"
    fits = fz + "ONE SERVER: slot A: one server of job j in its hold until 11:30:00, 400 s left; 5 s and a margin of 10 fit"
    full = fz + "ONE SERVER: slot A: one server of job j in its hold until 11:30:00, 9 s left; 5 s and a margin of 10 do not fit"
    sweep = {LANDING_SWEEP: "1"}
    check("a quiet box is open, with or without the sweep's variable", gate_decision(0, "BOX QUIET: ...", True, {})[0]
          and gate_decision(0, "BOX QUIET: ...", False, sweep)[0])
    check("the sweep's variable opens a FREEZE over a QUIET box, and says it runs under landing's freeze",
          gate_decision(1, quiet, True, sweep) == (True, "under landing's freeze (LANDING_SWEEP=1): beneath it the box reads QUIET"))
    check("... and over ONE SERVER with room that fits", gate_decision(1, fits, True, sweep)[0])
    check("a bare FREEZE (no variable) stays shut", not gate_decision(1, quiet, True, {})[0])
    check("a FREEZE over a box that does not fit stays shut, variable or not", not gate_decision(1, full, True, sweep)[0])
    check("the variable is the selftest's alone: a command's gate stays shut under the freeze",
          not gate_decision(1, quiet, False, sweep)[0])
    check("the variable must be 1, and another refusal than FREEZE stays shut",
          not gate_decision(1, quiet, True, {LANDING_SWEEP: "yes"})[0] and
          not gate_decision(1, "BOX BUSY: several lanes", True, sweep)[0])
    # Seamed freeze window: the freeze holder's own slot of the seam is read through, both ways
    def seamed(owner, under):
        return (fz + f"SEAM: {owner}'s slot of the seam until 19:07:57: wait (ask as its owner with --slot NAME); "
                     f"under the seam it reads {under}")
    q_text = "QUIET: no runner list is live, no lab slot is leased and no game or server process is up"
    check("a FREEZE over the holder's own slot of the seam over a QUIET box opens",
          gate_decision(1, seamed("landing-w12", q_text), True, sweep)[0] and
          gate_decision(1, seamed("landing", q_text), True, sweep)[0])
    check("... over its slot with ONE SERVER that does not fit stays shut",
          not gate_decision(1, seamed("landing-w12", full[len(fz):]), True, sweep)[0])
    check("someone else's slot of the seam stays shut, and so does landing2 (not a holder's name)",
          not gate_decision(1, seamed("other", q_text), True, sweep)[0] and
          not gate_decision(1, seamed("landing2", q_text), True, sweep)[0])
    check("before or between the seam's slots stays shut",
          not gate_decision(1, fz + "SEAM: before or between the seam's slots: the next is landing-w12's from 18:00:00; "
                                    "wait; under the seam it reads " + q_text, True, sweep)[0])
    check("the holder's seam still needs the sweep's variable",
          not gate_decision(1, seamed("landing-w12", q_text), True, {})[0])

    # The compile: two made scripts in a folder of their own; no tree of the pack is touched.
    # It asks the gate itself, AFTER the arithmetic, so that a shut gate still shows the
    # arithmetic's verdict; and a half that did not run is not a pass.
    if bad:
        print("selftest: FAILED before the compiled half: " + "; ".join(bad))
        return 1
    try:
        need_tools()
    except WeighError as e:
        print("  --    the compiled half is NOT RUN: %s" % e)
        print("selftest: the arithmetic is OK; the compiled half did not run, so this is not a pass")
        return 3
    go, said = gate(need, sweep_ok=True)
    print("%s | the gate: %s" % (now(), said), flush=True)
    if not go:
        print("selftest: the arithmetic is OK; the compiled half did NOT RUN, the gate is shut, so this is not a pass")
        return 4
    with tempfile.TemporaryDirectory(prefix="packweigh-selftest-") as tmp:
        cwd = Path(tmp)
        (cwd / "selfa.gsc").write_text(SELF_A, encoding="ascii", newline="\n")
        (cwd / "selfb.gsc").write_text(SELF_B, encoding="ascii", newline="\n")
        got = {}
        for rel in ("selfa.gsc", "selfb.gsc", "selfa.gsc"):
            b, why = compile_one(cwd, rel)
            got.setdefault(rel, []).append(read_head(b)[2] if b is not None else why)
        a1, a2, b1 = got["selfa.gsc"][0], got["selfa.gsc"][1], got["selfb.gsc"][0]
        check("two made scripts compile and their heads add up", all(isinstance(x, int) for x in (a1, a2, b1)), "%s %s %s" % (a1, a2, b1))
        if all(isinstance(x, int) for x in (a1, a2, b1)):
            check("the same script weighed twice weighs the same", a1 == a2, "%s and %s" % (a1, a2))
            check("the longer script weighs more", 0 < a1 < b1, "%s against %s" % (a1, b1))
            # THE CHECK ABOVE MUST BE ABLE TO GO RED: a picker that takes the first compiled file
            # it can see, whatever the compile just wrote, reads the second script by the first
            # one's file. Under it the two must weigh the SAME, which is the wrong answer the
            # check above exists to catch.
            stale = lambda before, after: sorted(after)[:1]
            sa, _ = compile_one(cwd, "selfa.gsc", pick=stale)
            sb, _ = compile_one(cwd, "selfb.gsc", pick=stale)
            ma, mb = read_head(sa)[2], read_head(sb)[2]
            check("with a picker that reads a stale file the two weigh the same, so 'the longer weighs more' goes red on it", ma == mb and not (0 < ma < mb), "%s and %s" % (ma, mb))
        b, why = compile_one(cwd, "nosuch.gsc")
        check("a script that is not there is refused with gsc-tool's word, not weighed as nothing", b is None and bool(why), why[:80])
    print("selftest: %s" % ("OK, %d bytes and %d bytes for the two made scripts" % (a1, b1) if not bad else "FAILED: " + "; ".join(bad)))
    return 1 if bad else 0


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description="Weigh the pack's bytecode against the game's pool.")
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--need", type=int, default=None, help="seconds asked of the box before anything compiles")
    sub = ap.add_subparsers(dest="cmd")
    t = sub.add_parser("tree")
    t.add_argument("src", nargs="?")
    t.add_argument("--maps")
    t.add_argument("--against")
    t.add_argument("--pack-data", action="store_true",
                   help="weigh lossless shipping waypoint/area data staging; source files stay unchanged")
    t.add_argument("--need", type=int, default=None)
    f = sub.add_parser("file")
    f.add_argument("path")
    f.add_argument("--src")
    f.add_argument("--budget", type=int)
    f.add_argument("--need", type=int, default=None)
    a = ap.parse_args(argv)
    if not a.selftest and not a.cmd:
        ap.print_help()
        return 1
    need = a.need if a.need is not None else (5 if a.selftest or a.cmd == "file" else 25 if a.against else 12)
    if a.selftest:
        return selftest(need)
    go, said = gate(need)
    print("%s | the gate: %s" % (now(), said), flush=True)
    if not go:
        print("NOT STARTED: the gate is shut. Nothing compiled.")
        return 4
    try:
        return cmd_tree(a) if a.cmd == "tree" else cmd_file(a)
    except WeighError as e:
        print("packweigh: %s" % e)
        return 3


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
