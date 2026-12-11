#!/usr/bin/env python
"""Every `bots_*` dvar, derived from the tree instead of remembered.

This is deliberately a command and not a document.  A markdown dvar inventory
would be one more file that drifts away from the code and then lies about it,
which is the failure mode this project has already paid for six times over.
Run it when you want the answer; there is nothing to keep up to date.

    python tools/dvars.py            # the full table
    python tools/dvars.py --check    # exit 1 on the classes that are bugs

Boot defaults are canonical typed/phase/owner declarations in _bot_config.gsc,
streamed into its runtime binder and read by this scanner. Historical literal
row tables remain readable. Other modules retain
their literal and dynamic registration paths. The public scan row keys and
literal default spellings remain unchanged; a schema row site records its
missing-only registration/read, not a claim of runtime reachability.

WHAT THIS CAN AND CANNOT TELL YOU.  It reports whether a dvar is *wired* --
registered, read, reachable from the menu.  It cannot tell you whether a dvar
is *useful*.  Deciding that a knob is clutter and deleting it is a person's
call, and the tool deliberately does not rank or recommend.

The three `--check` classes are real defects, not style:

  READ, NEVER REGISTERED     getdvarint() on an unset dvar returns 0, so the
                             feature reads as OFF and nothing says so.  The
                             menu will happily show it too.
  PROBE ON BY DEFAULT        Probe/debug dvars must default OFF; flipping a
                             probe's default to on is a Behaviour change,
                             because it changes what every unrelated run does.
  REGISTERED INSIDE ANOTHER  setdvar( "bots_b", 25 ) inside the block of
  DVAR'S BLOCK               if ( getdvar( "bots_a" ) == "" ), and nowhere under
                             a check of its own.  Wherever bots_a was set from
                             outside, the block is skipped and bots_b has no
                             default: it reads 0 and nothing says so.  The
                             harness sets some dvars on EVERY server, so for
                             those the lab never sees the default at all.

What the third class was paid for.  bots_stance_probe_pct, default 25, was
registered inside bots_move_stuck_debug's block (_bot_movement.gsc), and the
harness's base config sets bots_move_stuck_debug on every lab server.  The
stance probe draws "randomint( 100 ) < that percentage" for each bot, so on a
lab server it sampled nobody unless a job set the percentage by hand; found
2026-10-06 when a probe armed on two servers printed nothing for 600 s.  The
run's own gate caught the silent probe.  Nothing caught the registration.

WHAT THE THIRD CLASS CANNOT SEE.  It matches braces; it does not follow
callers.  A registration with its own check intact, but reached only through a
function that some switch decides whether to call, is registered late or never
and passes here: bots_obj_sd_model was registered by _bot_sd.gsc's
model_enabled() the first time something asked (that model is out of the
pack since 2026-10-13 and kept on a pin).  Two more sit inside a
conditional that is not a dvar's, and are NOT refused on purpose:
bots_move_jump_debug and bots_move_stall_ledge register on the first call of
_bot_internal.gsc's bot_jump_debug(), because that file has no init.  Both
default to 0, which is what an unset dvar reads anyway.  A default other than 0
registered that way would be this same fault and this tool would not say so.

Everything else it prints is a lead, not a verdict -- in particular the
init-latch column, which is a text heuristic and not a call graph.  See the
note on it below.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "botwarfare" / "src"

# GSC comments, blanked rather than removed so every offset -- and therefore
# every line number this tool reports -- is unchanged.
#
# c2 found this on 2026-09-19 while landing the difficulty rework: the scan ran
# over raw source, so a comment mentioning getdvarint( "bots_foo" ) counted as a
# read. The false fault it cost was harmless. The direction that is NOT harmless
# is the reverse -- a dvar registered and never read looks READ if any comment
# anywhere mentions reading it, and --check stays green over a dead knob. That
# failure is silent and flatters us, which is the kind this project keeps paying
# for.
#
# Strings are not handled, deliberately: a "//" inside a GSC string literal
# would blank the rest of that line. No dvar name in this tree contains one, the
# scan is over a known corpus rather than arbitrary input, and a wrong answer
# here is a MISSED read rather than an invented one -- it can only produce a
# fault to investigate, never a false green.
RE_COMMENT = re.compile(r"//[^\n]*|/\*.*?\*/", re.S)


def strip_comments(text: str) -> str:
    """Replace comment bodies with spaces, keeping newlines and total length."""
    def blank(m: "re.Match[str]") -> str:
        return "".join(c if c == "\n" else " " for c in m.group(0))

    return RE_COMMENT.sub(blank, text)


# setdvar( "bots_x", <default> ) -- the default is captured so --check can see
# whether a probe ships on.
RE_SET = re.compile(r'setdvar\(\s*"(bots_[A-Za-z0-9_]+)"\s*,\s*([^)]*?)\s*\)')
RE_GET = re.compile(r'getdvar(?:int|float)?\(\s*"(bots_[A-Za-z0-9_]+)"')
# The latch pattern we got bitten by: the dvar is read once into a level field
# and every consumer reads the field instead.  _bot_senses.gsc:93 is the case
# that started this.  Matching the assignment is a LEAD -- it does not prove
# the read is init-only, and a read inside a think loop assigning to a level
# field would be a false positive.  Verify before believing it.
RE_LATCH = re.compile(r'level\.[A-Za-z0-9_]+\s*=\s*getdvar(?:int|float)?\(\s*"(bots_[A-Za-z0-9_]+)"')

# if ( getdvar( "x" ) == "" ) -- the unset-check a registration sits under.  Any dvar name,
# not only bots_*: the block that swallows a registration can be anybody's.
RE_GUARD = re.compile(r'if\s*\(\s*getdvar\(\s*"([A-Za-z0-9_]+)"\s*\)\s*==\s*""\s*\)')


def block_after(text: str, pos: int) -> tuple[int, int]:
    """(start, end) of what an `if (...)` ending at `pos` governs: a brace block, matched with
    string literals skipped so a "}" in a string closes nothing, or one statement up to its
    semicolon.  `text` has its comments blanked already."""
    i, n = pos, len(text)
    while i < n and text[i] in " \t\r\n":
        i += 1
    if i < n and text[i] == "{":
        depth, j = 0, i
        while j < n:
            c = text[j]
            if c == '"':
                j += 1
                while j < n and text[j] != '"':
                    j += 2 if text[j] == "\\" else 1
            elif c == "{":
                depth += 1
            elif c == "}":
                depth -= 1
                if depth == 0:
                    return i, j + 1
            j += 1
        return i, n
    j = text.find(";", i)
    return i, (n if j < 0 else j + 1)


def placements(text: str) -> list[tuple[str, int, str | None, int]]:
    """Every bots_* setdvar in a comment-blanked text as (name, offset, the OTHER dvar whose
    unset-check block it sits in or None, that check's offset).  Its own check does not count,
    and a conditional that is no dvar's does not count: only a block that is skipped whenever
    somebody else's dvar was set from outside."""
    guards = []
    for m in RE_GUARD.finditer(text):
        a, z = block_after(text, m.end())
        guards.append((m.group(1), m.start(), a, z))
    out = []
    for m in RE_SET.finditer(text):
        name, at = m.group(1), m.start()
        inside = [g for g in guards if g[2] <= at < g[3] and g[0] != name]
        # the outermost foreign block is the one to name: it is the one that is skipped
        other = min(inside, key=lambda g: g[2]) if inside else None
        out.append((name, at, other[0] if other else None, other[1] if other else -1))
    return out


# A dvar whose name says it is the on/off switch for a probe.
#
# The suffix must be EXACT.  An earlier version allowed a trailing token and
# flagged four dvars that are not switches at all: `bots_aim_bone_debug_ms`
# (200) and `bots_main_debug_cone` (0.65) are probe *parameters*, and
# `bots_aim_bone_trace` (true) is the H-004 behaviour fix -- "do not aim at a
# bone behind cover" -- which is deliberately on.  `trace` is a gameplay verb
# in this mod (bullettrace, the arc trace), not a debug word, so it is out.
PROBE = re.compile(r'_(debug|probe|verbose)$')

# FAMILIES of settings read by a BUILT name: a stem, and whatever the script joins to it at
# run time ("bots_nm_" + name). No literal of the pack names a member, so nothing above can
# see one; what RE_GET sees is the stem, and it takes the stem for a setting that is read and
# never registered. A family is declared here, with the one setting that says how many
# members there are and with who writes them. The count must be registered like any other
# setting: that is what makes a server on which nobody wrote the family read "none".
# A stem with no row here stays the fault it reads as -- the table is how a family is
# allowed, not a way round the check.
FAMILIES = {
    "bots_nm_": {
        "count": "bots_nm_n",
        "written_by": "Weapon Lab's launcher, into a Play locally session's server.cfg "
                      "(tools/botplay.py; the names are codlab/games/iw5/nextmatch.py "
                      "page_sets'): the maps, modes and rule choices of the host menu's Next "
                      "match page, one setting an entry. _bot_nextmatch.gsc keeps the page's "
                      "own state under the same stem, through nm_get and nm_set and nowhere "
                      "else.",
    },
}

# Settings deliberately left empty by the pack until somebody sets them, with a read-time
# default helper in GSC (class-changes-and-sky-guns.md 3.5, Step 8): START GAME sends every
# non-empty listed dvar, so writing the default at init would look like an owner-chosen value.
# Each entry names the owning GSC file and regex capturing the default literal; if the helper
# disappears or changes shape, scan() leaves it unregistered and --check catches it.
READ_DEFAULTS = {
    "bots_ks_aa_share": (
        "maps/mp/bots/_bot_streaks.gsc",
        re.compile(r"\bks_aa_share_default\s*\(\s*\)\s*\{\s*return\s+(\d+)\s*;", re.S),
    ),
}

# Read-time-default helper functions called from _menu.gsc (and other GSCs) in place of getdvar*().
READ_HELPERS = {
    "ks_aa_share": "bots_ks_aa_share",
}


# The config service streams literal metadata into a missing-only phase binder.
# Read both that stream and its historical row-table form, not runtime branches.
# Other modules'
# existing literal/dynamic registrations retain their original scan paths.
SCHEMA_ATOM = r'"(?:\\.|[^"\\])*"|true|false|[+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?'
SCHEMA_STRING = r'"(?:\\.|[^"\\])*"'
SCHEMA_FIELDS = (
    r'(' + SCHEMA_STRING + r')\s*,\s*(' + SCHEMA_ATOM + r')\s*,\s*'
    + r'(' + SCHEMA_STRING + r')\s*,\s*(' + SCHEMA_STRING + r')\s*,\s*'
    + r'(' + SCHEMA_STRING + r')\s*,\s*(' + SCHEMA_STRING + r')'
)
SCHEMA_ROW = re.compile(r'rows\s*\[\s*rows\.size\s*\]\s*=\s*config_entry\(\s*'
                        + SCHEMA_FIELDS + r'\s*\)\s*;')
SCHEMA_STREAM_ROW = re.compile(r'config_entry\(\s*' + SCHEMA_FIELDS
                               + r'\s*,\s*context\s*\)\s*;')


def canonical_schema(source: str) -> list[dict]:
    """Read typed declarations from a literal stream or historical row table.

    Incomplete, mixed or dynamic schemas refuse. Offsets refer to the original
    source; quoted // and /* sequences inside string defaults are preserved.
    """
    token = re.compile(r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*.*?\*/', re.S)
    text = token.sub(lambda m: m[0] if m[0].startswith('"') else
                     ''.join('\n' if c == '\n' else ' ' for c in m[0]), source)
    code = re.sub(SCHEMA_STRING, lambda m: ' ' * len(m[0]), text)
    functions = list(re.finditer(r'\bconfig_schema\s*\(([^()]*)\)\s*(?=\{)', code))
    if len(functions) != 1:
        raise ValueError('canonical config requires one config_schema( phase[, context] ) definition')
    signature = functions[0][1].strip()
    if not re.fullmatch(r'phase(?:\s*,\s*context)?', signature):
        raise ValueError('canonical config has an unsupported schema signature')
    stream = ',' in signature
    declaration = SCHEMA_STREAM_ROW if stream else SCHEMA_ROW
    start, end = block_after(text, functions[0].end())
    body = text[start:end]
    groups = list(re.finditer(r'\bif\s*\(\s*phase\s*==\s*(' + SCHEMA_STRING + r')\s*\)', body))
    rows, names, phases, consumed = [], set(), set(), []
    migrations = {'none', 'fill_mode', 'legacy_snapshot', 'legacy_values',
                  'legacy_shield', 'legacy_op', 'legacy_stock'}
    for group in groups:
        phase = json.loads(group[1])
        if phase not in {'gate', 'route', 'boot', 'crates', 'equipment', 'final'} or phase in phases:
            raise ValueError(f'invalid or duplicate config phase {phase!r}')
        phases.add(phase)
        a, z = block_after(body, group.end())
        part = body[a:z]
        matches = list(declaration.finditer(part))
        rest = declaration.sub('', part)
        if not matches or not re.fullmatch(r'\{\s*\}', rest):
            raise ValueError(f'config phase {phase!r} contains a malformed/dynamic row')
        for match in matches:
            name = json.loads(match[1]); default = match[2]
            kind, declared_phase, owner, migration = map(json.loads, match.group(3, 4, 5, 6))
            actual_type = ('string' if default.startswith('"') else 'bool' if default in {'true', 'false'}
                           else 'float' if any(c in default for c in '.eE') else 'int')
            if not re.fullmatch(r'bots_[A-Za-z0-9_]+', name) or name in names:
                raise ValueError(f'invalid or duplicate canonical dvar {name!r}')
            if kind != actual_type or declared_phase != phase:
                raise ValueError(f'canonical default type/phase mismatch for {name}')
            if not re.fullmatch(r'_[A-Za-z0-9_]+', owner) or migration not in migrations:
                raise ValueError(f'canonical owner/migration invalid for {name}')
            if actual_type == 'string':
                json.loads(default)  # Refuse invalid escapes rather than inventing a value.
            names.add(name)
            rows.append(dict(name=name, default=default, type=kind, phase=phase,
                             owner=owner, migration=migration, offset=start + a + match.start()))
        consumed.append((group.start(), z))
    for a, z in reversed(consumed):
        body = body[:a] + body[z:]
    outline = (r'\{\s*\}' if stream else
               r'\{\s*rows\s*=\s*\[\s*\]\s*;\s*return\s+rows\s*;\s*\}')
    if not {'gate', 'route', 'boot'} <= phases or not re.fullmatch(outline, body):
        raise ValueError('canonical schema has missing phases or unparsed statements')
    return rows


def scan() -> dict[str, dict]:
    if not SRC.is_dir():
        sys.exit(f"no mod source at {SRC}")

    info: dict[str, dict] = defaultdict(
        lambda: {"default": None, "reg": [], "read": [], "menu": [], "latch": [],
                 "own": [], "foreign": []}
    )
    # Boot schema defaults have the same precedence the old _bot::init
    # declarations had. A row is registered/read by config_bind's missing-only
    # check, with the declaration as its source site. Keep the public row keys.
    schema_file = SRC / "maps" / "mp" / "bots" / "_bot_config.gsc"
    if schema_file.is_file():
        raw_schema = schema_file.read_text(encoding="utf-8")
        rel_schema = schema_file.relative_to(ROOT).as_posix()
        for row in canonical_schema(raw_schema):
            owner_file = SRC / "maps" / "mp" / "bots" / (row["owner"] + ".gsc")
            if not owner_file.is_file():
                raise ValueError(f"canonical owner module missing: {row['owner']}")
            site = f"{rel_schema}:{line_of(raw_schema, row['offset'])}"
            record = info[row["name"]]
            record["default"] = row["default"]
            record["reg"].append(site)
            record["own"].append(site)
            record["read"].append(site)
    for f in sorted(SRC.rglob("*.gsc")):
        # Waypoint scripts are map data, not mod logic, and there are 42 of them.
        if f.parent.name.startswith("mp_"):
            continue
        rel = f.relative_to(ROOT).as_posix()
        raw = f.read_text(encoding="utf-8", errors="replace")
        # Comments are blanked, not removed: line_of() counts newlines in this
        # same string, so the offsets must not move.
        text = strip_comments(raw)
        is_menu = f.name == "_menu.gsc"

        for m in RE_SET.finditer(text):
            name, default = m.group(1), m.group(2).strip()
            d = info[name]
            d["reg"].append(f"{rel}:{line_of(text, m.start())}")
            # The registration in _bot*.gsc is the real default; a menu setdvar
            # is a write from a keypress and must not be read as one.
            if not is_menu and d["default"] is None:
                d["default"] = default

        # Where each registration sits.  A menu setdvar is a keypress, not a registration.
        if not is_menu:
            for name, at, other, other_at in placements(text):
                if other is None:
                    info[name]["own"].append(f"{rel}:{line_of(text, at)}")
                else:
                    info[name]["foreign"].append(
                        (f"{rel}:{line_of(text, at)}", other, line_of(text, other_at)))

        for m in RE_GET.finditer(text):
            where = f"{rel}:{line_of(text, m.start())}"
            (info[m.group(1)]["menu"] if is_menu else info[m.group(1)]["read"]).append(where)

        if is_menu:
            for helper, dvar_name in READ_HELPERS.items():
                for m in re.finditer(rf"\b{re.escape(helper)}\s*\(\s*\)", text):
                    info[dvar_name]["menu"].append(f"{rel}:{line_of(text, m.start())}")

        for m in RE_LATCH.finditer(text):
            info[m.group(1)]["latch"].append(f"{rel}:{line_of(text, m.start())}")

    for name, (rel_src, pattern) in READ_DEFAULTS.items():
        path = SRC / rel_src
        if not path.is_file():
            continue
        text = strip_comments(path.read_text(encoding="utf-8", errors="replace"))
        m = pattern.search(text)
        if not m:
            continue
        site = f"{path.relative_to(ROOT).as_posix()}:{line_of(text, m.start())}"
        d = info[name]
        if d["default"] is None:
            d["default"] = m.group(1).strip()
        d["reg"].append(site)
        d["own"].append(site)

    return dict(info)


def line_of(text: str, idx: int) -> int:
    return text.count("\n", 0, idx) + 1


def faults(info: dict[str, dict]) -> list[tuple[str, str]]:
    """The classes that are defects rather than observations."""
    out = []
    for name, d in sorted(info.items()):
        if name in FAMILIES:
            # A declared stem is no setting. What is asked of it instead: its count is one.
            count = FAMILIES[name]["count"]
            if not info.get(count, {}).get("reg"):
                out.append((name, f"FAMILY WITHOUT ITS COUNT -- the stem is declared in FAMILIES "
                                  f"with the count {count}, which nothing registers: a server "
                                  f"on which nobody wrote the family would not read 'none'"))
            continue
        if not d["reg"] and (d["read"] or d["menu"]):
            site = (d["read"] or d["menu"])[0]
            out.append((name, f"READ, NEVER REGISTERED -- reads as 0/off, first read {site}"))
        if PROBE.search(name) and d["default"] not in (None, "0", "false", "0.0"):
            out.append((name, f"PROBE ON BY DEFAULT -- registered {d['default']!r}, "
                              "probe/debug dvars must default OFF"))
        # Registered somewhere under no other dvar's block: it has a default everywhere, and
        # a second setdvar inside somebody's block is then a write, not the registration.
        if d.get("foreign") and not d.get("own"):
            site, other, other_line = d["foreign"][0]
            out.append((name, f"REGISTERED INSIDE ANOTHER DVAR'S BLOCK -- {site} sits in the "
                              f"unset-check of {other} (line {other_line}) and nowhere under a "
                              f"check of its own: wherever {other} is set, this has no default"))
    return out


def selftest() -> int:
    """A checker that has never fired is not a checker.

    Two of these are regression cases, not hypotheticals: the first version of
    PROBE flagged `bots_x_debug_ms` (a throttle) and `bots_aim_bone_trace` (the
    H-004 behaviour fix, deliberately true) as probes shipping on.
    """
    def row(default, reg=("a:1",), read=("b:2",)):
        return {"default": default, "reg": list(reg), "read": list(read),
                "menu": [], "latch": []}

    cases = [
        ("probe registered on",      {"bots_x_debug": row("1")},               True),
        ("probe registered off",     {"bots_x_debug": row("0")},               False),
        ("read, never registered",   {"bots_y": row(None, reg=())},            True),
        ("probe param is not a probe", {"bots_x_debug_ms": row("200")},        False),
        ("_trace is a gameplay verb", {"bots_aim_bone_trace": row("true")},    False),
        # A family read by a built name: its stem is no fault while its count is registered,
        # is one when the count is not, and a stem nobody declared stays "never registered".
        ("a declared family's stem",  {"bots_nm_": row(None, reg=()),
                                       "bots_nm_n": row("0")},                 False),
        ("a family without its count", {"bots_nm_": row(None, reg=())},        True),
        ("a stem nobody declared",    {"bots_zz_": row(None, reg=()),
                                       "bots_zz_n": row("0")},                 True),
    ]
    ok = True

    # The comment stripper, both directions. A gate that only proves it catches
    # a bad input is half a gate -- two harness bugs here were canaries that were
    # too EAGER and silently discarded healthy runs.
    strip_cases = [
        ("real read is still seen",
         'x = getdvarint( "bots_real" );', ["bots_real"]),
        ("line-commented read is not",
         '// x = getdvarint( "bots_ghost" );', []),
        ("trailing comment on a real line",
         'x = getdvarint( "bots_real" ); // and getdvarint( "bots_ghost" )', ["bots_real"]),
        ("block-commented read is not",
         '/* see getdvarint( "bots_ghost" ) */', []),
        ("multi-line block comment",
         '/*\n  getdvarint( "bots_ghost" )\n*/\nx = getdvarint( "bots_real" );', ["bots_real"]),
    ]
    for name, src, expect in strip_cases:
        got = RE_GET.findall(strip_comments(src))
        good = got == expect
        ok &= good
        print(f"  {'PASS' if good else 'FAIL'}  {name:30s} got={got} expected={expect}")

    # Offsets must survive, or every line number this tool prints is wrong.
    src = '// getdvarint( "bots_ghost" )\nx = getdvarint( "bots_real" );'
    stripped = strip_comments(src)
    same_len = len(stripped) == len(src)
    right_line = line_of(stripped, stripped.index("bots_real")) == 2
    ok &= same_len and right_line
    print(f"  {'PASS' if same_len and right_line else 'FAIL'}  "
          f"{'offsets preserved':30s} len={same_len} line={right_line}")

    # The third class, on source text.  The known-bad is _bot_movement.gsc lines 123 to 136 as
    # they stood on 2026-10-06, copied with their comments; the second known-good is
    # _bot_internal.gsc 12854 to 12867, two registrations inside a conditional that is NOT a
    # dvar's, which this rule must not refuse (the header says why and what that costs).
    stuck_block = (
        '\tif ( getdvar( "bots_move_stuck_debug" ) == "" )\n\t{\n'
        '\t\tsetdvar( "bots_move_stuck_debug", false ); // console-log every stuck event\n\n'
        "\t\t/* **Stance attribution** (BOT-PATHING.md, the owner's crouch-walking report).\n"
        '\t\t   Print-only: one line per stance CHANGE naming which of the ten writers caused\n'
        '\t\t   it. At 0 nothing prints and the stamps are field writes nobody reads. */\n'
        '\t\tsetdvar( "bots_stance_probe", false );\n\n'
        "\t\t/* Sampled per BOT rather than per line, so a traced bot's sequence stays whole\n"
        '\t\t   and `held` and `moved` remain computable. Estimated 2-4 changes per bot per\n'
        '\t\t   second, so 100 is 30-60k lines over a 20-minute hold per server. */\n'
        '\t\tsetdvar( "bots_stance_probe_pct", 25 );\n\t}\n')
    mended = (
        '\tif ( getdvar( "bots_move_stuck_debug" ) == "" )\n\t{\n'
        '\t\tsetdvar( "bots_move_stuck_debug", false );\n\t}\n\n'
        '\tif ( getdvar( "bots_stance_probe" ) == "" )\n\t{\n\t\tsetdvar( "bots_stance_probe", false );\n\t}\n\n'
        '\tif ( getdvar( "bots_stance_probe_pct" ) == "" )\n\t{\n\t\tsetdvar( "bots_stance_probe_pct", 25 );\n\t}\n')
    first_call = (
        '\tif ( !isdefined( level.bot_jump_debug_reg ) )\n\t{\n\t\tlevel.bot_jump_debug_reg = true;\n\n'
        '\t\tif ( getdvar( "bots_move_jump_debug" ) == "" )\n\t\t{\n'
        '\t\t\tsetdvar( "bots_move_jump_debug", 0 ); // one line per jump tap, with canmantle()\n\t\t}\n\n'
        '\t\tif ( getdvar( "bots_move_stall_ledge" ) == "" )\n\t\t{\n'
        '\t\t\tsetdvar( "bots_move_stall_ledge", 0 ); // 1: the stall handler jumps only where canmantle() says there is a ledge (doMantle)\n\t\t}\n\t}\n')
    place_cases = [
        ("the two lines as they stood", stuck_block,
         {"bots_stance_probe": "bots_move_stuck_debug", "bots_stance_probe_pct": "bots_move_stuck_debug"}),
        ("the same, each in its own block", mended, {}),
        ("a first-call block is no dvar's", first_call, {}),
        ("its own check nested in another's",
         'if ( getdvar( "bots_a" ) == "" )\n{\n\tsetdvar( "bots_a", 1 );\n'
         '\tif ( getdvar( "bots_b" ) == "" )\n\t{\n\t\tsetdvar( "bots_b", 25 );\n\t}\n}\n',
         {"bots_b": "bots_a"}),
        ("the one-line form ends at its semicolon",
         'if ( getdvar( "bots_a" ) == "" ) setdvar( "bots_a", 1 );\nsetdvar( "bots_b", 2 );\n', {}),
        ("a brace in a string closes nothing",
         'if ( getdvar( "bots_a" ) == "" )\n{\n\tsetdvar( "bots_a", "}" );\n\tsetdvar( "bots_b", 2 );\n}\n',
         {"bots_b": "bots_a"}),
        ("a block that is not bots_ still swallows",
         'if ( getdvar( "scr_x" ) == "" )\n{\n\tsetdvar( "scr_x", 1 );\n\tsetdvar( "bots_b", 2 );\n}\n',
         {"bots_b": "scr_x"}),
        ("the line number is the setdvar's",
         '\n\nif ( getdvar( "bots_a" ) == "" )\n{\n\tsetdvar( "bots_b", 2 );\n}\n', {"bots_b": "bots_a"}),
    ]
    for name, src, expect in place_cases:
        text = strip_comments(src)
        got = {n: other for n, _at, other, _oat in placements(text) if other is not None}
        good = got == expect
        ok &= good
        print(f"  {'PASS' if good else 'FAIL'}  {name:30s} got={got} expected={expect}")
    text = strip_comments(place_cases[-1][1])
    where = [(line_of(text, at), line_of(text, oat)) for _n, at, other, oat in placements(text) if other]
    ok &= where == [(5, 3)]
    print(f"  {'PASS' if where == [(5, 3)] else 'FAIL'}  {'lines of the pair':30s} got={where} expected=[(5, 3)]")

    def placed(own, foreign):
        r = row("0")
        r["own"], r["foreign"] = list(own), list(foreign)
        return r

    cases += [
        ("only inside another's block", {"bots_b": placed((), [("a:5", "bots_a", 3)])}, True),
        ("there and under its own too", {"bots_b": placed(("a:9",), [("a:5", "bots_a", 3)])}, False),
        ("under its own check only",    {"bots_b": placed(("a:9",), ())}, False),
    ]

    # Step 8 read-time default parser: extracts ks_aa_share_default() and refuses missing helper.
    rd_pat = READ_DEFAULTS["bots_ks_aa_share"][1]
    rd_good = rd_pat.search("ks_aa_share_default()\n{\n\treturn 25;\n}\n")
    rd_bad = rd_pat.search("ks_aa_share_default()\n{\n\treturn getdvarint(\"x\");\n}\n")
    rd_ok = (rd_good is not None and rd_good.group(1) == "25" and rd_bad is None)
    ok &= rd_ok
    print(f"  {'PASS' if rd_ok else 'FAIL'}  {'read-time default helper':30s} ok={rd_ok}")

    for name, info, should_fire in cases:
        fired = bool(faults(info))
        ok &= fired == should_fire
        print(f"  {'PASS' if fired == should_fire else 'FAIL'}  {name:30s} "
              f"fired={fired} expected={should_fire}")
    # The same literal metadata drives runtime registration and scan(); malformed
    # metadata must fail closed, rather than silently dropping a setting.
    fixture = '''config_schema( phase )
{
    rows = [];
    if ( phase == "gate" ) {
        rows[ rows.size ] = config_entry( "bots_main", true, "bool", "gate", "_bot", "none" );
    }
    if ( phase == "route" ) {
        rows[ rows.size ] = config_entry( "bots_units", 24, "int", "route", "_bot_route", "none" );
    }
    if ( phase == "boot" ) {
        rows[ rows.size ] = config_entry( "bots_ratio", 1.0, "float", "boot", "_bot", "none" );
        rows[ rows.size ] = config_entry( "bots_text", "", "string", "boot", "_menu", "none" );
    }
    return rows;
}'''
    stream_fixture = (fixture.replace('config_schema( phase )', 'config_schema( phase, context )')
                      .replace('    rows = [];\n', '').replace('    return rows;\n', '')
                      .replace('rows[ rows.size ] = config_entry(', 'config_entry(')
                      .replace('"none" );', '"none", context );'))
    positive = [
        ('typed canonical values', fixture),
        ('canonical comments ignored', fixture.replace('rows = [];', 'rows = []; /* config_entry( bogus ); */')),
        ('quoted comment/braces preserved', fixture.replace('"bots_text", ""', '"bots_text", "http://x/* } */"')),
        ('canonical escaped quote', fixture.replace('"bots_text", ""', r'"bots_text", "a\"b"')),
        ('runtime call is not a definition', fixture + '\nbind() { rows = config_schema( phase ); }'),
        ('typed scalar stream', stream_fixture),
        ('stream comments ignored', stream_fixture.replace('{\n', '{\n/* config_entry( bogus ); */\n', 1)),
        ('stream quoted comment/braces preserved', stream_fixture.replace('"bots_text", ""', '"bots_text", "http://x/* } */"')),
        ('stream escaped quote', stream_fixture.replace('"bots_text", ""', r'"bots_text", "a\"b"')),
        ('stream runtime call is not a definition', stream_fixture + '\nbind() { config_schema( phase, context ); }'),
        ('quoted schema definition is data', stream_fixture.replace('"bots_text", ""', '"bots_text", "config_schema( phase ) { }"')),
    ]
    for name, src in positive:
        try:
            parsed = canonical_schema(src)
            good = len(parsed) == 4 and [r['type'] for r in parsed] == ['bool', 'int', 'float', 'string']
            expected_lines = [i for i, line in enumerate(src.splitlines(), 1)
                              if line.strip().startswith(('rows[ rows.size ] = config_entry(', 'config_entry('))]
            good &= [line_of(src, r['offset']) for r in parsed] == expected_lines
            good &= all(src[r['offset']:].startswith(('rows[', 'config_entry(')) for r in parsed)
        except ValueError:
            good = False
        ok &= good
        print(f"  {'PASS' if good else 'FAIL'}  {name}")
    negative = [
        ('duplicate dvar', fixture.replace('"bots_text"', '"bots_ratio"')),
        ('declared type mismatch', fixture.replace('1.0, "float"', '1.0, "int"')),
        ('phase label mismatch', fixture.replace('24, "int", "route"', '24, "int", "boot"')),
        ('unknown phase', fixture.replace('phase == "route"', 'phase == "later"')),
        ('owner is not a module', fixture.replace('"_menu"', '"../outside"')),
        ('unknown migration', fixture.replace('"_menu", "none"', '"_menu", "clamp"')),
        ('dynamic default rejected', fixture.replace('24, "int"', 'getdvarint( "bots_x" ), "int"')),
        ('omitted row assignment rejected', fixture.replace('rows[ rows.size ] = config_entry( "bots_units"', 'config_entry( "bots_units"')),
        ('unparsed table statement', fixture.replace('return rows;', 'setdvar( "bots_x", 1 ); return rows;')),
        ('missing phase', fixture.replace('if ( phase == "route" )', 'if ( false )')),
        ('duplicate schema definition', fixture + '\n' + fixture),
        ('mixed table and stream definitions', fixture + '\n' + stream_fixture),
        ('duplicate schema with unknown signature', fixture + '\nconfig_schema( other ) { }'),
        ('stream unsupported signature', stream_fixture.replace('phase, context )\n', 'phase, other )\n', 1)),
        ('stream duplicate dvar', stream_fixture.replace('"bots_text"', '"bots_ratio"')),
        ('stream declared type mismatch', stream_fixture.replace('1.0, "float"', '1.0, "int"')),
        ('stream phase label mismatch', stream_fixture.replace('24, "int", "route"', '24, "int", "boot"')),
        ('stream unknown phase', stream_fixture.replace('phase == "route"', 'phase == "later"')),
        ('stream unknown migration', stream_fixture.replace('"_menu", "none"', '"_menu", "clamp"')),
        ('stream dynamic default', stream_fixture.replace('24, "int"', 'getdvarint( "bots_x" ), "int"')),
        ('stream missing context argument', stream_fixture.replace('"none", context );', '"none" );', 1)),
        ('stream wrong context argument', stream_fixture.replace('"none", context );', '"none", other );', 1)),
        ('stream table-form row', stream_fixture.replace('config_entry( "bots_units"', 'rows[ rows.size ] = config_entry( "bots_units"')),
        ('stream retained row array', stream_fixture.replace('{\n', '{\nrows = [];\n', 1)),
        ('stream unparsed statement', stream_fixture.replace('{\n', '{\nsetdvar( "bots_x", 1 );\n', 1)),
        ('stream missing phase', stream_fixture.replace('if ( phase == "route" )', 'if ( false )')),
    ]
    for name, src in negative:
        try:
            canonical_schema(src)
            good = False
        except ValueError:
            good = True
        ok &= good
        print(f"  {'PASS' if good else 'FAIL'}  rejects {name}")
    print("selftest:", "OK" if ok else "BROKEN")
    return 0 if ok else 1


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--check", action="store_true",
                    help="print only the defect classes and exit 1 if any exist")
    ap.add_argument("--selftest", action="store_true",
                    help="prove the fault rules still fire, and still do not over-fire")
    ap.add_argument("--sites", action="store_true", help="list every read site")
    args = ap.parse_args()

    if args.selftest:
        return selftest()

    info = scan()
    bad = faults(info)

    if args.check:
        for name, why in bad:
            print(f"  ** {name}: {why}")
        print(f"dvars: {len(info)} scanned, {len(bad)} fault(s)")
        return 1 if bad else 0

    unregistered = [n for n, d in info.items() if not d["reg"]]
    menu_only = [n for n, d in sorted(info.items()) if d["reg"] and not d["read"]]
    no_menu = [n for n, d in sorted(info.items()) if not d["menu"]]
    latched = sorted({n for n, d in info.items() if d["latch"]})

    print(f"distinct bots_* dvars ............ {len(info)}")
    print(f"  registered with a default ...... {len(info) - len(unregistered)}")
    print(f"  read outside the menu .......... {sum(1 for d in info.values() if d['read'])}")
    print(f"  reachable from the menu ........ {sum(1 for d in info.values() if d['menu'])}")

    if bad:
        print("\nFAULTS (these are bugs, not observations):")
        for name, why in bad:
            print(f"  ** {name}: {why}")

    if menu_only:
        print(f"\nREGISTERED BUT READ NOWHERE OUTSIDE THE MENU ({len(menu_only)}) --"
              "\n  dead, or menu-internal by design.  A person decides which:")
        for n in menu_only:
            print(f"    {n}")

    if no_menu:
        print(f"\nNO MENU ROW ({len(no_menu)}) -- console or playtest.py only,"
              "\n  which is correct for probes and a gap for anything else:")
        for n in no_menu:
            print(f"    {n}{'   (probe)' if PROBE.search(n) else ''}")

    if latched:
        print(f"\nPOSSIBLE INIT LATCH ({len(latched)}) -- HEURISTIC, NOT A VERDICT."
              "\n  The dvar is read straight into a level field, which is the shape of"
              "\n  a value captured once at init.  If the read really is init-only then"
              "\n  setting the dvar mid-match does nothing, playtest.py will still print"
              "\n  'confirmed', and an A/B on it measures the old value.  Verify each by"
              "\n  reading the enclosing function before believing it:")
        for n in latched:
            for site in info[n]["latch"]:
                print(f"    {n:38s} {site}")

    if args.sites:
        print("\nREAD SITES:")
        for n, d in sorted(info.items()):
            for s in d["read"]:
                print(f"    {n:38s} {s}")

    return 0


if __name__ == "__main__":
    sys.exit(main())
