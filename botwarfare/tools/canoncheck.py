r"""Does the mod still fit the engine's canonical string buffer? gsc-tool passes a mod that does
not; the game refuses to load it.

    python botwarfare/tools/canoncheck.py botwarfare/src                     # both tables; the shortened one, which ships, can fail
    python botwarfare/tools/canoncheck.py botwarfare/src --ships ordinary    # both tables; the ordinary one can fail
    python botwarfare/tools/canoncheck.py botwarfare/src --top 20            # where the bytes are
    python botwarfare/tools/canoncheck.py --selftest

**Two limits, two tables.** The engine's table has 49,152 BYTES and 4,095 SLOTS, one slot a
name; over either the server dies at boot (`CANONICAL_STRING_BUFFER_SIZE exceeded`, `MAX_CANONICAL_STRING
exceeded`). And the mod can be packed two ways: as its source stands, or with its function names shortened
(tools/shorten.py, which the shipping pack uses). Unshortened the bytes run out first.
Shortened, a function costs 5 bytes and the SLOTS run out first: a new field is one name either way.
Functions of files that never see each other share short names, so the functions take about as many
slots as the largest scope has functions (tools/shorten.py), and a new function costs a slot only when no
short name already in the pack is free in its scopes. So, given the SOURCE, this prints both tables against both limits and exits non-zero only for
the table that ships (`--ships`; shortened by default). The shortened figures need no staging: they are the source's names with
each renamed function replaced by its short name, and every shortened build checks that against the staged
tree. If they cannot be computed here (no stock checkout, no gsc-tool) the line says so -- and when the
shortened table is the one that ships, that is a refusal, not a pass. Given a tree that is ALREADY
shortened (it has names.txt at its root) it judges that tree as it stands.

**What it guards** (the engine's 49,152-byte canonical string buffer). Every name a compiled script
hands the engine by name, because the engine has no built-in id for it, is stored once per
level load in one buffer of 0xC000 = 49,152 bytes (its length + 1 each) and a table of 4,095
slots (iw5mp.exe 0x5619a0). One byte over and the server dies at boot with
`Sys_Error: CANONICAL_STRING_BUFFER_SIZE exceeded`.

**Which names, and how this file knows.** A function a script DEFINES and a FIELD name (after
a dot). Not a local variable or a parameter (the compiler numbers them), not a script path,
not a string, a number or a row of data, not a name that is only called (a builtin is called
by number, Plutonium's and a plugin's alike: read from the table with the plugin loaded). And of those, only
the ones with no built-in id -- which this file does not guess: it puts every candidate into
a probe script as a field, compiles it with gsc-tool.exe, and reads the compiled buffer,
where a name with an id is two bytes and a name without is a zero and its text.

**That method is exact, and was verified against the engine.** A read-only plugin dumped
the table itself on mp_dome: 3,231 names,
49,020 bytes. The mod's names in it are 3,043 and 45,005 bytes. This file's figure for that
source is 3,043 names and 45,005 bytes, the same set, name for name. Two earlier versions
counted identifiers from the text and were calibrated between boots; the first counted
locals, the second counted paths, and both were wrong about a plugin's builtins.

**What it cannot know: the bytes that are not the mod's.** On that boot 188 names in the
table, 4,015 bytes, were not the mod's: stock-named scripts that sit loose in storage/iw5/maps
and compile first, names the game's own scripts carry, the map's name. That share belongs to
the machine, the map and the gametype, measured across 18 boots (fill minus the mod's share):

    Dome, team deathmatch                                  4,015   the reference
    Dome: S&D, Domination, Headquarters, Sabotage, Drop Zone   +0
    Dome, Capture the Flag                                    +15
    Dome, Kill Confirmed                                      +25
    Dome, Team Defender                                       +62
    Dome, Demolition                                         +136   (dd.gsc is one of the loose scripts)
    Dome, Infected                                           +370   (infect.gsc is another: the worst mode read)
    Fallen +2, Derail +2, Seatown +3, Resistance +6                 (the map's display name)
    Rust, a usermap                                           +29   (its own map scripts name two things)

**A map's part and a mode's part add:** Rust in Demolition read 48,746 at 50902aa7, which is
Rust's 48,610 plus Demolition's 136 exactly; and at 69eb8301 it read 48,158 where this file's
share plus the two parts said about 48,160. OTHERS below is the worst of each added together
-- 4,015 + 370 + 29 = 4,414 -- because the mod has to load in every mode on every map. The
arithmetic was also confirmed on Fallen: 50902aa7's share there is 44,568, plus 4,015 and
Fallen's 2 is 48,585, and the game read 48,583.
**Not measured:** free-for-all (the harness refuses the mode), the other nine usermaps, and
Rust IN Infected. And **a server with other scripts in its storage folder has a bigger share
still**, so a release needs real margin, not a pass.

What the boots say, by this file's exact share (all in team deathmatch):

    50902aa7, Fallen                        44,568   loaded
    e787076d, Overgrown                     45,011   loaded
    52ee56b4 + the plugin adapter, Fallen   45,034   loaded
    644c625f, Fallen                        45,099   loaded
    939b3386, Dome                          45,187   did not     (45,187 + 4,015 = 49,202)
    644c625f + the plugin adapter, Fallen   45,301   did not

Three of the sources that loaded in team deathmatch -- e787076d, 644c625f and 062c55b4 -- were
over in Demolition by this arithmetic (by 42, 133 and 41 bytes) and by 234 more in Infected,
unbooted in either; the check refuses a source like that. (The commit that introduced this
paragraph said five; three distinct mod sources were booted.)
share + OTHERS over 49,152 on the worst map is refused; within WARN bytes under it, a warning.
The same for names: count + OTHERS_NAMES over 4,095 is refused; within WARN_NAMES under it, a warning.
"""
from __future__ import annotations

import argparse
import re
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
TOOL = REPO / "tools" / "gsc" / "gsc-tool.exe"
ADAPTER = REPO / "tools" / "plugin" / "botnav_adapter.gsc"

LIMIT = 0xC000              # the engine's constant, iw5mp.exe 0x561a58
LIMIT_NAMES = 4095          # the engine's table, 0x561a2e
OTHERS = 4015 + 370 + 29    # not the mod's: Dome in war (49,020 - 45,005), + Infected, + a usermap's own scripts (Rust)
OTHERS_NAMES = 188 + 20 + 2
WARN = 300                  # warn this close to the byte limit: about fifteen unshortened function names
WARN_NAMES = 100            # warn this close to the slot limit: about an evening of new functions and fields
STAGED_MARK = "names.txt"   # at the root of a tree tools/shorten.py staged: already shortened

KEYWORDS = frozenset("""if else for while do switch case default break continue return wait waittill waittillmatch
waittillframeend notify endon thread childthread self level game anim true false undefined size foreach in call breakpoint
prof_begin prof_end include using_animtree animtree""".split())
PATH = re.compile(r"[A-Za-z_][A-Za-z0-9_]*(?:\\[A-Za-z_][A-Za-z0-9_]*)+")
DEF = re.compile(r"^([A-Za-z_][A-Za-z0-9_]*)\s*\(", re.M)     # a function defined, at column 0
FIELD = re.compile(r"\.\s*([A-Za-z_][A-Za-z0-9_]*)")          # .name


def strip(text: str) -> str:
    """Comments and string literals out."""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            j = text.find("\n", i)
            i = n if j < 0 else j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            i = n if j < 0 else j + 2
            out.append(" ")
        elif c == '"':
            j = i + 1
            while j < n and text[j] != '"':
                j += 2 if text[j] == "\\" else 1
            i = j + 1
            out.append(' "" ')
        else:
            out.append(c)
            i += 1
    return "".join(out)


def candidates(text: str) -> set[str]:
    """The names of one script the compiler could store by name: the functions it defines and
    its field names, lower-cased. Script paths are taken out first so a path's parts are not
    read as fields; locals, parameters and names that are only called are never candidates."""
    code = PATH.sub(" ", strip(text).replace("\r", ""))
    funcs = {m.group(1).lower() for m in DEF.finditer(code)}
    fields = {m.group(1).lower() for m in FIELD.finditer(code)}
    return (funcs | fields) - KEYWORDS


def by_name(names: set[str], tool: Path = TOOL) -> set[str]:
    """The subset of `names` the compiler stores BY NAME -- no built-in id. Asked of the
    compiler: each name written as a field in a probe script, the script compiled, and the
    compiled buffer searched for a zero id followed by the name."""
    out: set[str] = set()
    order = sorted(names)
    with tempfile.TemporaryDirectory() as d:
        root = Path(d)
        for start in range(0, len(order), 400):
            chunk = order[start:start + 400]
            body = "".join(f"\tself.{n} = 1;\r\n" for n in chunk)
            (root / "p.gsc").write_bytes(("p()\r\n{\r\n" + body + "}\r\n").encode("ascii"))
            r = subprocess.run([str(tool), "-m", "comp", "-g", "iw5", "-s", "pc", "p.gsc"], cwd=root, capture_output=True, text=True)
            binp = root / "compiled" / "iw5" / "p.gscbin"
            if r.returncode != 0 or not binp.is_file():
                raise SystemExit("canoncheck: gsc-tool refused the probe script: " + (r.stdout + r.stderr)[-300:])
            raw = binp.read_bytes()
            if raw[:4] != b"GSC\0":
                raise SystemExit("canoncheck: the compiled probe is not a GSC file")
            clen = struct.unpack_from("<I", raw, 4)[0]
            buf = zlib.decompress(raw[16:16 + clen])
            out |= {n for n in chunk if (b"\0\0" + n.encode("ascii") + b"\0") in buf}
            binp.unlink()
    return out


def map_of(rel: Path) -> str | None:
    """scripts/mp/<map>/x.gsc loads only on that map; everything else loads on every map."""
    parts = rel.parts
    if len(parts) >= 4 and parts[0] == "scripts" and parts[1] == "mp" and parts[2].startswith("mp_"):
        return parts[2]
    return None


def measure(src: Path, extra: tuple[Path, ...] = (), known: dict[str, bool] | None = None) -> dict:
    """-> {'common': by-name names every map loads, 'maps': {map: its own}, 'worst': (map, names)}"""
    common: set[str] = set()
    permap: dict[str, set[str]] = {}
    for f in sorted(src.rglob("*.gsc")):
        c = candidates(f.read_text(encoding="utf-8", errors="replace"))
        m = map_of(f.relative_to(src))
        if m is None:
            common |= c
        else:
            permap.setdefault(m, set()).update(c)
    for f in extra:
        common |= candidates(f.read_text(encoding="utf-8", errors="replace"))
    known = known if known is not None else {}
    every = common.union(*permap.values()) if permap else set(common)
    fresh = every - set(known)
    if fresh:
        kept = by_name(fresh)
        for n in fresh:
            known[n] = n in kept
    common = {n for n in common if known[n]}
    permap = {m: {n for n in names if known[n]} for m, names in permap.items()}
    worst = (None, common)
    for m, names in sorted(permap.items()):
        both = common | names
        if size(both) > size(worst[1]):
            worst = (m, both)
    return {"common": common, "maps": permap, "worst": worst}


def size(names) -> int:
    return sum(len(x) + 1 for x in names)


def room(share: int, count: int = 0) -> tuple[int, int]:
    """BOTH limits' arithmetic, in one place: (bytes left, slots left) for a mod share of `share`
    bytes in `count` names, after what other scripts take at worst."""
    return LIMIT - OTHERS - share, LIMIT_NAMES - OTHERS_NAMES - count


def verdict(share: int, count: int = 0) -> str:
    bytes_left, names_left = room(share, count)
    if bytes_left < 0 or names_left < 0:
        return "over"
    if bytes_left < WARN or names_left < WARN_NAMES:
        return "near"
    return "ok"


def worst(r: dict) -> dict:
    """The worst map of a measured tree for each limit: they need not be the same map."""
    rows = [(m, r["common"] | own) for m, own in sorted(r["maps"].items())] or [(None, set(r["common"]))]
    by_bytes = max(rows, key=lambda row: size(row[1]))
    by_names = max(rows, key=lambda row: (len(row[1]), size(row[1])))      # a tie on names: the heavier map
    return {"bytes": size(by_bytes[1]), "bytes_map": by_bytes[0],
            "names": len(by_names[1]), "names_map": by_names[0]}


def shortened(r: dict, mapping: dict[str, str]) -> dict:
    """A measured SOURCE as it would be packed shortened: each renamed function's name replaced by
    its short one. `mapping` is tools/shorten.py's plan, long -> short; several long names may
    share one short name, and the set counts that name once, as the table
    does. Field names are never in it, so they keep their length."""
    sub = lambda names: {mapping.get(n, n) for n in names}
    return {"common": sub(r["common"]), "maps": {m: sub(own) for m, own in r["maps"].items()}}


def real_mapping(src: Path) -> dict[str, str]:
    """tools/shorten.py's plan for `src`. Raises shorten.Refuse where it cannot be made."""
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import shorten
    return shorten.real_plan(src)[0].mapping


def describe(label: str, w: dict) -> str:
    bytes_left, names_left = room(w["bytes"], w["names"])
    where = f"worst map {w['bytes_map']}" + ("" if w["names_map"] == w["bytes_map"] else f", for names {w['names_map']}")
    return (f"canoncheck: {label:<9} {w['names']} names, {w['bytes']} bytes ({where}); with the others' worst "
            f"({OTHERS} bytes, {OTHERS_NAMES} names: Infected, a usermap) {w['bytes'] + OTHERS} of {LIMIT} bytes and "
            f"{w['names'] + OTHERS_NAMES} of {LIMIT_NAMES} names -- {bytes_left} bytes, {names_left} names left")


def report(src: Path, top: int = 0, ships: str = "shortened", planner=real_mapping) -> int:
    staged = (src / STAGED_MARK).is_file()
    if not TOOL.is_file():
        if ships == "shortened" or staged:
            print(f"canoncheck: FAIL -- NOT an overflow: gsc-tool is missing at {TOOL}, so the name tables")
            print("  cannot be computed at all. The shortened table is the one that ships, and a gate that cannot compute")
            print("  its own number does not pass the build. To skip the check with a notice instead, as it did before")
            print("  2026-10-06, say --ships ordinary (to build.py as well).")
            return 1
        print(f"canoncheck: gsc-tool not found at {TOOL} -- skipped. The name limit is NOT checked.")
        return 0
    known: dict[str, bool] = {}
    r = measure(src, known=known)
    tables = {}
    if staged:
        # A tree tools/shorten.py made: what is here is what is packed.
        ships = "as packed"
        tables[ships] = worst(r)
        print(describe("as packed", tables[ships]) + "  [this tree is already shortened]")
    else:
        tables["ordinary"] = worst(r)
        print(describe("ordinary", tables["ordinary"]))
        try:
            mapping = planner(src)
            tables["shortened"] = worst(shortened(r, mapping))
            print(describe("shortened", tables["shortened"])
                  + f"  [{len(mapping)} functions renamed into {len(set(mapping.values()))} short names]")
        except Exception as exc:               # shorten.Refuse, or shorten itself missing
            why = str(exc).splitlines()[0] if str(exc) else type(exc).__name__
            print(f"canoncheck: shortened cannot be computed here: {why}")
            if ships == "shortened":
                print("canoncheck: FAIL -- NOT an overflow: the shortened table is the one that ships and its figures")
                print("  cannot be computed here, for the reason on the line above (usually the stock IW5 GSC checkout or")
                print("  gsc-tool is missing). A gate that cannot compute its own number does not pass the build. To judge")
                print("  the ordinary table instead, say --ships ordinary (to build.py as well).")
                return 1
    w = tables[ships]
    what = "this tree, as packed," if staged else f"the {ships} table ships:"
    bytes_left, names_left = room(w["bytes"], w["names"])

    if ADAPTER.is_file() and not staged:
        ra = measure(src, (ADAPTER,), known)
        if ships == "shortened":
            ra = shortened(ra, mapping)
        wa = worst(ra)
        ab, an = room(wa["bytes"], wa["names"])
        fits = ab >= 0 and an >= 0
        # Counted from the file directly so the number stays accurate as the adapter changes.
        wrappers = len(re.findall(r"^\s*level\.bot_builtins\s*\[", ADAPTER.read_text(encoding="utf-8",
                                                                                      errors="replace"), re.M))
        print(f"  with the plugin adapter beside it (tools/plugin/botnav_adapter.gsc), {ships}: "
              + (f"fits, {ab} bytes and {an} names left" if fits
                 else f"OVER by {max(-ab, 0)} bytes, {max(-an, 0)} names: a plugin job on this source will not boot")
              + f" (its {wrappers} wrappers; the plugin's builtin names are not interned -- read from the table, "
              "2026-10-02)")
    if top:
        m = w["bytes_map"]
        fresh: list[tuple[int, int, str]] = []
        seen: set[str] = set()
        for f in sorted(src.rglob("*.gsc")):
            if map_of(f.relative_to(src)) not in (None, m):
                continue
            new = {n for n in candidates(f.read_text(encoding="utf-8", errors="replace")) if known.get(n)} - seen
            seen |= new
            fresh.append((size(new), len(new), str(f.relative_to(src))))
        for nbytes, k, f in sorted(fresh, reverse=True)[:top]:
            print(f"    {nbytes:>6} bytes, {k:>4} names first seen in {f} (as the source spells them)")
        both = r["common"].union(*r["maps"].values()) if r["maps"] else r["common"]
        print("    longest: " + ", ".join(sorted(both, key=len, reverse=True)[:top]))

    # The other table is information: it does not ship, so it cannot fail the build.
    for label, other in tables.items():
        if label != ships and verdict(other["bytes"], other["names"]) == "over":
            ob, on = room(other["bytes"], other["names"])
            print(f"  note: the {label} table would NOT load ({max(-ob, 0)} bytes, {max(-on, 0)} names over); it is not the one that ships.")

    if bytes_left < 0 or names_left < 0:
        print(f"canoncheck: FAIL -- {what} and it is over in the worst configuration")
        print(f"  measured (Infected, a usermap): {max(-bytes_left, 0)} bytes, {max(-names_left, 0)} names over.")
        if bytes_left < 0:
            print(f"  Bytes: it may still load in team deathmatch, where the others take {OTHERS - 4015} less. The game stops at")
            print("  'CANONICAL_STRING_BUFFER_SIZE exceeded'.")
        if names_left < 0:
            print("  Names: the table has 4,095 slots, one a name; the game stops at 'MAX_CANONICAL_STRING exceeded'.")
        print("  What costs: a function you define and a field name -- one slot each, and its length + 1 in bytes (a")
        print("  function shortened by the build: 5 bytes). A local, a parameter, a string, a path cost nothing. Fold a")
        print("  one-caller helper into its caller, reuse a field name the mod has, and never make a function per map in")
        print("  a generated table.")
        return 1
    if bytes_left < WARN or names_left < WARN_NAMES:
        print(f"canoncheck: WARNING -- {what} {bytes_left} bytes and {names_left} names left. A server with")
        print("  other scripts in its storage folder has less.")
    else:
        print(f"canoncheck: ok -- {what} {bytes_left} bytes and {names_left} names left")
    return 0


def selftest() -> int:
    fails = []

    def check(name, cond):
        print(f"  {'ok  ' if cond else 'FAIL'} {name}")
        if not cond:
            fails.append(name)

    check("a comment and a string hide their words",
          candidates('fn_a()\n{\n\tself.f_a = 1; // self.hidden_one\n\t/* self.hidden_two */ x = "self.hidden_three";\n}\n') == {"fn_a", "f_a"})
    check("an escaped quote does not end the string", candidates('fn_b()\n{\n\tx = "say \\".hidden\\" now"; self.f_b = 2;\n}\n') == {"fn_b", "f_b"})
    check("a local and a parameter are not candidates",
          candidates("fn_c( some_parameter )\n{\n\tsome_local = some_parameter + 1;\n\treturn some_local;\n}\n") == {"fn_c"})
    check("a name that is only called or pointed at is not a candidate",
          candidates("fn_d()\n{\n\tother_function( 1 );\n\tself plugin_builtin();\n\tx = ::pointed_at;\n}\n") == {"fn_d"})
    check("a far call's path is not a candidate, and its parts are not read as fields",
          candidates("fn_e()\n{\n\tself maps\\mp\\bots\\_bot_x::do_it( 1 );\n}\n") == {"fn_e"})
    check("names are lower-cased, keywords and .size dropped",
          candidates("Fn_F()\n{\n\tif ( Self.Bot_Field.size ) { return Undefined; }\n}\n") == {"fn_f", "bot_field"})
    check("a name costs its length plus one, once", size({"abc", "de"}) == 7)
    check("the limit: exactly full passes with a warning, one byte more is refused",
          verdict(LIMIT - OTHERS) == "near" and verdict(LIMIT - OTHERS + 1) == "over")
    check("the build that did not boot on Dome is refused (45,187)", verdict(45187) == "over")
    check("a build that booted in team deathmatch and is over in Demolition is refused (45,099: 644c625f)", verdict(45099) == "over")
    check("the owner's installed build is not refused: it has about 170 bytes left in Infected, and the check warns",
          verdict(44568) == "near" and verdict(44574) == "near")
    check("the source after the lane table was folded passes (43,986)", verdict(43986) == "ok")
    # ---- the second limit: slots. It fails as bytes do, and warns within WARN_NAMES.
    full = LIMIT_NAMES - OTHERS_NAMES
    check("names: exactly full passes with a warning, one name more is refused",
          verdict(1000, full) == "near" and verdict(1000, full + 1) == "over")
    check("names: comfortably under both limits is ok, and close to the slot limit warns",
          verdict(23076, 3001) == "ok" and verdict(23076, full - WARN_NAMES + 1) == "near")
    check("room(23076, 3001) == (21662, 884): both limits' arithmetic", room(23076, 3001) == (21662, 884))
    check("either limit alone refuses", verdict(LIMIT, 10) == "over" and verdict(10, LIMIT_NAMES) == "over")
    made = {"common": {"long_function_name", "a_field", "kept_fn"}, "maps": {"mp_a": {"wp_a_function"}, "mp_b": {"b"}}}
    short = shortened(made, {"long_function_name": "_ab1", "wp_a_function": "_zz9"})
    check("shortened: renamed functions take their short names, fields and kept names stay",
          short == {"common": {"_ab1", "a_field", "kept_fn"}, "maps": {"mp_a": {"_zz9"}, "mp_b": {"b"}}})
    wm, ws = worst(made), worst(short)
    check("the worst map is found per limit and can change when shortened",
          (wm["bytes_map"], wm["bytes"], wm["names"]) == ("mp_a", size(made["common"]) + 14, 4)
          and (ws["bytes_map"], ws["bytes"]) == ("mp_a", size(short["common"]) + 5))
    if not TOOL.is_file():
        print("  (gsc-tool absent: the compiler probe is not tested)")
    else:
        got = by_name({"origin", "health", "bot_inittime", "zz_made_up_name_one", "angles", "wp", "team"})
        check("the compiler probe: names the engine has ids for are dropped, the mod's own and a made-up one are kept",
              got == {"bot_inittime", "zz_made_up_name_one", "wp"})
        with tempfile.TemporaryDirectory() as d:
            src = Path(d)
            (src / "maps" / "mp" / "bots").mkdir(parents=True)
            (src / "scripts" / "mp" / "mp_one").mkdir(parents=True)
            (src / "scripts" / "mp" / "mp_two").mkdir(parents=True)
            (src / "maps" / "mp" / "bots" / "a.gsc").write_text("zz_alpha_fn( zz_param )\n{\n\tzz_local = 1;\n\tself.zz_field = getdvarint( \"x\" );\n\tself.origin = zz_local;\n}\n")
            (src / "scripts" / "mp" / "mp_one" / "w.gsc").write_text("zz_wp_one_fn()\n{\n}\n")
            (src / "scripts" / "mp" / "mp_two" / "w.gsc").write_text("zz_wp_two_longer_fn()\n{\n}\n")
            r = measure(src)
            check("measured on a tree: the function and its field, not its local, its parameter or a stock field",
                  r["common"] == {"zz_alpha_fn", "zz_field"})
            check("a map's folder counts only on that map, and the worst map is the figure",
                  r["worst"][0] == "mp_two" and r["worst"][1] == {"zz_alpha_fn", "zz_field", "zz_wp_two_longer_fn"})
            extra = Path(d + "_adapter.gsc")
            extra.write_text("zz_do_plugin_thing()\n{\n\treturn zz_plugin_builtin();\n}\n")
            r2 = measure(src, (extra,))
            check("a loose adapter adds the wrapper it defines and not the builtin it calls",
                  "zz_do_plugin_thing" in r2["worst"][1] and "zz_plugin_builtin" not in r2["worst"][1])
            extra.unlink()

        import contextlib
        import io

        def judged(tree, ships, planner):
            said = io.StringIO()
            with contextlib.redirect_stdout(said):
                code = report(tree, ships=ships, planner=planner)
            return code, said.getvalue()

        def refuses(_):
            raise RuntimeError("no stock IW5 GSC tree")

        with tempfile.TemporaryDirectory() as d:
            # A tree of fields only: its slots run out while its bytes do not. Nothing can shorten a field.
            over = Path(d) / "over"
            (over / "maps" / "mp" / "bots").mkdir(parents=True)
            n_over = full + 3
            body = "".join(f"\tself.zf{k:05d} = 1;\n" for k in range(n_over - 1))
            (over / "maps" / "mp" / "bots" / "a.gsc").write_text("zz_holder()\n{\n" + body + "}\n")
            code, said = judged(over, "ordinary", lambda _: {})
            check("a tree three names over the slot limit is refused, on names and not on bytes",
                  code == 1 and " 0 bytes, 3 names over" in said and "MAX_CANONICAL_STRING" in said)
            code, said = judged(over, "shortened", lambda _: {"zz_holder": "_h01"})
            check("and shortening does not save it: a field is one slot either way", code == 1 and "3 names over" in said)
            under = Path(d) / "under"
            (under / "maps" / "mp" / "bots").mkdir(parents=True)
            body = "".join(f"\tself.zf{k:05d} = 1;\n" for k in range(full - 6))
            (under / "maps" / "mp" / "bots" / "a.gsc").write_text("zz_holder()\n{\n" + body + "}\n")
            code, said = judged(under, "ordinary", lambda _: {})
            check("five names under the slot limit passes, with a warning", code == 0 and "WARNING" in said and "5 names left" in said)

            # Long function names: over on bytes as the source stands, fine when shortened.
            longs = [f"zz_a_very_long_function_name_for_the_gate_selftest_number_{k:04d}" for k in range(760)]
            fat = Path(d) / "fat"
            (fat / "maps" / "mp" / "bots").mkdir(parents=True)
            (fat / "maps" / "mp" / "bots" / "a.gsc").write_text("".join(f"{n}()\n{{\n}}\n\n" for n in longs))
            plan = {n: f"_{k:03x}" for k, n in enumerate(longs)}
            code, said = judged(fat, "ordinary", lambda _: plan)
            check("long function names: the ordinary table ships and is over -> refused", code == 1 and "bytes" in said)
            code, said = judged(fat, "shortened", lambda _: plan)
            check("the same source with the shortened table shipping passes, and says the ordinary one would not load",
                  code == 0 and "the ordinary table would NOT load" in said and "ok -- the shortened table ships" in said)
            code, said = judged(fat, "shortened", refuses)
            check("the shortened table ships and cannot be computed: a refusal, not a pass",
                  code == 1 and "cannot be computed here: no stock IW5 GSC tree" in said)
            code, said = judged(under, "ordinary", refuses)
            check("the ordinary table ships and the shortened one cannot be computed: said, and not a failure",
                  code == 0 and "cannot be computed here" in said)
            (fat / STAGED_MARK).write_text("# a staged tree\n")
            code, said = judged(fat, "shortened", refuses)
            check("a tree that is already shortened is judged as it stands, with no plan asked for",
                  code == 1 and "as packed" in said and "cannot be computed" not in said)

        # No gsc-tool: a skip while the ordinary table ships (as it always was), a refusal when the
        # shortened one does or the tree is already shortened.
        have = globals()["TOOL"]
        globals()["TOOL"] = REPO / "tools" / "gsc" / "no-such-gsc-tool.exe"
        try:
            with tempfile.TemporaryDirectory() as d:
                bare = Path(d)
                code, said = judged(bare, "ordinary", real_mapping)
                check("no gsc-tool, the ordinary table ships: skipped, and said", code == 0 and "NOT checked" in said)
                code, said = judged(bare, "shortened", real_mapping)
                check("no gsc-tool, the shortened table ships: refused", code == 1 and "cannot be computed" in said)
                (bare / STAGED_MARK).write_text("# a staged tree")
                code, said = judged(bare, "ordinary", real_mapping)
                check("no gsc-tool, a tree already shortened: refused", code == 1 and "cannot be computed" in said)
        finally:
            globals()["TOOL"] = have

        # The over-fire canary: the repository's own source, as it stands now, with the table that
        # ships today. If this fails the TREE is over, not the tool -- and the build would say the same.
        real = REPO / "botwarfare" / "src"
        code, said = judged(real, "shortened", real_mapping)
        check("today's source passes with the shortened table shipping (" + said.strip().splitlines()[-1][:70] + ")", code == 0)
    print("canoncheck selftest: " + ("FAIL " + ", ".join(fails) if fails else "OK"))
    return 1 if fails else 0


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("src", nargs="?", type=Path)
    ap.add_argument("--top", type=int, default=0, help="list the files and names that cost most")
    ap.add_argument("--ships", choices=("ordinary", "shortened"), default="shortened",
                    help="which table is being packed: the only one that can fail (default: shortened, "
                         "the pack the mod ships as)")
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args(argv)
    if a.selftest:
        return selftest()
    if not a.src:
        ap.error("the source tree is required")
    return report(a.src, a.top, a.ships)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
