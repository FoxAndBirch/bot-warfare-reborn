"""The data-table codec (GSC-to-DLL data blocks): pure
data tables leave the script pool for botnav.dll, by the weapon table's stub-and-block method (weaponblock.py).

    python botwarfare/tools/datablock.py --selftest [SRC]
    python botwarfare/tools/datablock.py compact SRC DEST        (a staged copy of a tree, as build.py makes it)
    python botwarfare/tools/datablock.py restore MEMBER.gsc OUT  (one staged member back to its source, exactly)
    python botwarfare/tools/datablock.py rows MEMBER.gsc         (the block's rows as the reference reader parses them)

THE TABLES (each a function whose body is only literal data, in a shape the codec recognises whole or refuses):
  config  maps/mp/bots/_bot_config.gsc       config_schema( phase, context ): per phase, constant config_entry calls
  diff    maps/mp/bots/_bot_difficulty.gsc   diff_add( id, title ): per level, row.<array>[ "key" ] = literal
  leans   maps/mp/bots/_bot_personality.gsc  build_name_leans(): two header statements, then constant lean/deny calls
  menu    maps/mp/bots/_menu.gsc             addOptions(): the menu's plain rows. NOT
          pure data: only its plain rows go to the block, in sections, and every other statement stays written in the
          stub between them in the source's order (parse_menu). It needs a botnav.dll whose kMembers names _menu.gsc.
  kit_jobs maps/mp/bots/_bot_kitjobs.gsc    kit_job( n ): one typed row per job, then the fallback.

THE PHYSICAL MEMBER is the source with that one function's text replaced, in place, by:
  // DATABLOCK-STUB BEGIN <table> ...
  the stub (the same function, now a loop over the rows botnav.dll answers through botnav_op_v1)
  /* DATABLOCK-SOURCE 1 ... */   the original function text, whole (backslash, "*/" and "/*" escaped)
  /* DATABLOCK 1 ... */          the typed rows, what botnav.dll reads (tools/plugin/botnav_offload_datablock.hpp)
  // DATABLOCK-STUB END <table>
Comments compile to nothing, and the shortener keeps them (it renames identifier tokens only). restore puts the
original text back byte for byte, and compact refuses unless that restore gives the source exactly.

THE ROWS: "row" TAB section TAB field ... ; a field is i:INT, f:FLOAT (the literal's own text, read with strtof) or
s:TEXT. true and false are i:1 and i:0, as the compiler makes them. A float whose single rounding (strtof) and double
rounding (strtod, then float) differ is refused: either reading must give the bits the compiler gave the literal.
The stamp is the first 16 hex of the rows' sha256; the stub hands its own copy to the DLL, which refuses a block
whose stamp or rows differ (a loose copy of the member earlier in the search order than the one compiled).

THE GATE: config_schema's stub opens the four existing members at the first config_bind.
The staged boot then opens the generated kit job member against its own stamp. The tracked
Weapon Lab output stays logical source, and the four existing stubs keep their original stamps.
"""
from __future__ import annotations

import ctypes
import hashlib
import json
import re
import shutil
import struct
import sys
from pathlib import Path

CODEC = "datablock-v1"
CONTRACT = 1
DECLARATION = "table-blocks.json"
MAX_MEMBER = 1 << 20          # botnav_offload_datablock.hpp kMaxMemberBytes
OP = "botnav_op_v1"

TABLES = {
    "config": {"member": "maps/mp/bots/_bot_config.gsc", "sig": "config_schema( phase, context )"},
    "diff": {"member": "maps/mp/bots/_bot_difficulty.gsc", "sig": "diff_add( id, title )"},
    "leans": {"member": "maps/mp/bots/_bot_personality.gsc", "sig": "build_name_leans()"},
    "menu": {"member": "maps/mp/bots/_menu.gsc", "sig": "addOptions()"},
    "kit_jobs": {"member": "maps/mp/bots/_bot_kitjobs.gsc", "sig": "kit_job( n )"},
}
CONFIG_ORDER = ("diff", "leans", "menu", "config")  # config still opens the original four members
ORDER = (*CONFIG_ORDER, "kit_jobs")
BOOT_MEMBER = "maps/mp/bots/_bot.gsc"
KIT_FIELDS = ("jobs", "variations", "name", "types", "reach", "hip", "intents", "tactical", "lethal",
              "atts", "secondary", "mag", "mag_req", "reach_min", "sight", "perk1")

BEGIN_STUB = "// DATABLOCK-STUB BEGIN {t} (datablock-v1: the source is the first comment below, the data the second)"
END_STUB = "// DATABLOCK-STUB END {t}"
BEGIN_SOURCE = "/* DATABLOCK-SOURCE 1"
END_SOURCE = "DATABLOCK-SOURCE END */"
BEGIN_BLOCK = "/* DATABLOCK 1"
END_BLOCK = "DATABLOCK END */"


def need(ok, why):
    if not ok:
        raise ValueError("datablock: " + why)


def sha(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


# ------------------------------------------------------------------ text
def newline_of(raw: bytes) -> str:
    crlf, lf = raw.count(b"\r\n"), raw.count(b"\n")
    need(lf > 0 and (crlf == lf or crlf == 0), "a member whose line endings are mixed")
    return "\r\n" if crlf else "\n"


def function_span(text: str, sig: str) -> tuple[int, int]:
    """[start, end) of the function whose header line is exactly sig, through its closing brace; braces inside
    strings and comments are not counted."""
    starts = [m.start() for m in re.finditer(r"(?m)^" + re.escape(sig) + r"\r?$", text)]
    need(len(starts) == 1, f"{sig}: {len(starts)} definitions where one was expected")
    i = text.index("{", starts[0])
    need(text[starts[0] + len(sig):i].strip() == "", f"{sig}: no body brace on the next line")
    depth, i = 0, i
    n = len(text)
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            i = text.find("\n", i)
            need(i >= 0, f"{sig}: a line comment at the end of the file")
            continue
        if text.startswith("/*", i):
            j = text.find("*/", i + 2)
            need(j >= 0, f"{sig}: an unclosed comment")
            i = j + 2
            continue
        if c == '"':
            j = i + 1
            while j < n and text[j] != '"':
                j += 2 if text[j] == "\\" else 1
            need(j < n, f"{sig}: an unclosed string")
            i = j + 1
            continue
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return starts[0], i + 1
        i += 1
    need(False, f"{sig}: unbalanced braces")


def statements(body: str) -> list[str]:
    """The body's lines with comments and blank lines dropped and each line stripped; a // comment after code is
    dropped from the line. Block comments are dropped whole. Strings never hold // here (refused below)."""
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    out = []
    for ln in body.replace("\r\n", "\n").split("\n"):
        s = ln.strip()
        q, cut = False, None
        for k, ch in enumerate(s):
            if ch == '"':
                q = not q
            elif not q and s.startswith("//", k):
                cut = k
                break
        if cut is not None:
            s = s[:cut].strip()
        if s:
            out.append(s)
    return out


LIT_INT = re.compile(r"-?[0-9]+")
LIT_FLOAT = re.compile(r"-?(?:[0-9]+\.[0-9]*|\.[0-9]+)")
LIT_STR = re.compile(r'"([^"\\\t\r\n]*)"')


def _strtof(text: str) -> bytes:
    ucrt = ctypes.CDLL("ucrtbase")
    ucrt.strtof.restype = ctypes.c_float
    ucrt.strtof.argtypes = [ctypes.c_char_p, ctypes.c_void_p]
    return struct.pack("<f", ucrt.strtof(text.encode("ascii"), None))


def literal(tok: str) -> tuple[str, str]:
    """One literal as the block types it, or refuse."""
    tok = tok.strip()
    if tok == "true":
        return "i", "1"
    if tok == "false":
        return "i", "0"
    if LIT_INT.fullmatch(tok):
        need(-(1 << 31) <= int(tok) < (1 << 31), f"an integer out of range: {tok}")
        return "i", tok
    if LIT_FLOAT.fullmatch(tok):
        single, double = _strtof(tok), struct.pack("<f", float(tok))
        need(single == double, f"a float whose single and double roundings differ: {tok}")
        return "f", tok
    m = LIT_STR.fullmatch(tok)
    if m:
        v = m.group(1)
        need("*/" not in v and "/*" not in v, f"a string that cannot sit in a comment: {tok}")
        return "s", v
    need(False, f"not a literal: {tok}")


def split_args(s: str) -> list[str]:
    """A call's arguments, split on commas outside strings."""
    out, cur, q = [], "", False
    for c in s:
        if c == '"':
            q = not q
        if c == "," and not q:
            out.append(cur)
            cur = ""
        else:
            cur += c
    need(not q, "an unclosed string in a call")
    out.append(cur)
    return [a.strip() for a in out]


# ------------------------------------------------------------------ the three parsers: body -> (rows, extra)
def parse_config(body: str):
    st = statements(body)
    rows, phase, i = [], None, 0
    while i < len(st):
        m = re.fullmatch(r'if \( phase == "([a-z_]+)" \)', st[i])
        need(m is not None and i + 1 < len(st) and st[i + 1] == "{", f"config_schema: not a phase block: {st[i]}")
        phase, i = m.group(1), i + 2
        while i < len(st) and st[i] != "}":
            c = re.fullmatch(r"config_entry\( (.*), context \);", st[i])
            need(c is not None, f"config_schema: not a constant config_entry call: {st[i]}")
            args = split_args(c.group(1))
            need(len(args) == 6, f"config_schema: {len(args)} values where config_entry takes 6: {st[i]}")
            rows.append((phase, [literal(a) for a in args]))
            i += 1
        need(i < len(st), "config_schema: an unclosed phase block")
        i += 1
    need(rows, "config_schema: no rows")
    return rows, {}


DIFF_ARRAYS = ("skill", "behavior", "tune", "caps")
DIFF_HEAD = ["row = spawnstruct();", "row.id = id;", "row.title = title;", "row.skill = [];", "row.behavior = [];",
             "row.tune = [];", "row.caps = [];", "switch ( id )", "{"]
DIFF_REFUSAL = 'maps\\mp\\bots\\_bot_utility::BotBuiltinPrintConsole( "Bot Warfare diff: REFUSED level " + id + " -- no cell block in diff_add" );'
DIFF_TAIL = ["default:", "maps\\mp\\bots\\_bot_utility::BotBuiltinPrintConsole(",
             '"Bot Warfare diff: REFUSED level " + id + " -- no cell block in diff_add" );', "return;", "}",
             "level.bot_diff[ level.bot_diff.size ] = row;"]


def parse_diff(body: str):
    st = statements(body)
    need(st[:len(DIFF_HEAD)] == DIFF_HEAD, "diff_add: the head is not the known one")
    need(st[-len(DIFF_TAIL):] == DIFF_TAIL, "diff_add: the default and the tail are not the known ones")
    mid = st[len(DIFF_HEAD):-len(DIFF_TAIL)]
    rows, level, seen = [], None, []
    pat = re.compile(r'row\.(' + "|".join(DIFF_ARRAYS) + r')\[ "([^"\\\t]+)" \] = (.*);')
    for s in mid:
        c = re.fullmatch(r'case "([a-z_]+)":', s)
        if c:
            need(level is None, f"diff_add: case {c.group(1)} opens before {level} breaks")
            level = c.group(1)
            need(level not in seen, f"diff_add: case {level} twice")
            seen.append(level)
            continue
        if s == "break;":
            need(level is not None and any(r[0] == level for r in rows), f"diff_add: a break with no rows ({level})")
            level = None
            continue
        m = pat.fullmatch(s)
        need(m is not None and level is not None, f"diff_add: not a row store inside a case: {s}")
        rows.append((level, [("s", m.group(1)), ("s", m.group(2)), literal(m.group(3))]))
    need(level is None and seen, "diff_add: the last case does not break")
    return rows, {"levels": seen}


LEANS_HEAD = ["level.bot_name_leans = [];",
              'level.bot_name_alphabet = strtok( "a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p,q,r,s,t,u,v,w,x,y,z,0,1,2,3,4,5,6,7,8,9,_,-,., ", "," );']


def parse_leans(body: str):
    st = statements(body)
    need(st[:len(LEANS_HEAD)] == LEANS_HEAD, "build_name_leans: the head is not the known one")
    rows = []
    for s in st[len(LEANS_HEAD):]:
        m = re.fullmatch(r"(add_name_lean|add_name_deny)\( (.*) \);", s)
        need(m is not None, f"build_name_leans: not a constant lean or deny call: {s}")
        kind, args = ("lean", 3) if m.group(1) == "add_name_lean" else ("deny", 2)
        a = split_args(m.group(2))
        need(len(a) == args, f"build_name_leans: {len(a)} arguments where {m.group(1)} takes {args}: {s}")
        rows.append(("-", [("s", kind)] + [literal(x) for x in a]))
    need(rows, "build_name_leans: no rows")
    return rows, {}


# ------------------------------------------------------------------ the menu
# addOptions() is table-shaped but not pure data. Most of its statements are one helper call whose every argument is a
# literal, a callback, getdvarint( "x" ), getdvar( "x" ) or undefined: those PLAIN ROWS become the block. Every other
# statement (a temporary, a condition, a nested call) stays written in the stub. The rows are cut into sections at
# each run of those others, and the stub reads section 0, runs the first run as written, reads section 1, and so on,
# so every row is built in the source's own order. A row inside a brace block stays written: moving it out would make a
# conditional row unconditional.
MENU_GUARD = "if ( !menu_session_live( self.bot_menu_build ) ) return;"
MENU_OPS = {"menu_page": ("p", 3), "AddMenu": ("a", 6), "menu_toggle": ("t", 8), "menu_count": ("n", 7),
            "menu_choice": ("c", 7), "menu_flag": ("f", 8), "AddBack": ("b", 2)}
MENU_HELPERS = ("menu_block_rows", "menu_block_arg", "menu_block_cb", "menu_block_press")
MENU_CALL = re.compile(r"self (\w+)\( (.*) \);")
MENU_DVAR = re.compile(r'(getdvarint|getdvarfloat|getdvar)\( "([A-Za-z0-9_]+)" \)')
MENU_CB = re.compile(r"::([A-Za-z_][A-Za-z0-9_]*)")
MENU_HEADER = re.compile(r"(if|else|for|while|switch)\b")


def _bare(s: str) -> str:
    """s with every string literal's contents dropped (its quotes kept), to count brackets outside strings."""
    out, q, i = [], False, 0
    while i < len(s):
        c = s[i]
        if q:
            if c == "\\":
                i += 2
                continue
            if c == '"':
                q = False
                out.append(c)
        else:
            if c == '"':
                q = True
            out.append(c)
        i += 1
    return "".join(out)


def menu_statements(body: str) -> list[tuple[str, int]]:
    """(statement, brace depth) in order: lines joined until their parentheses close on a ';' or a control header; a
    lone brace is its own statement. A brace on a line with code refuses (this source never writes one)."""
    out, cur, paren, depth = [], "", 0, 0
    for s in statements(body):
        if s in ("{", "}"):
            need(not cur, f"addOptions: a brace inside a statement: {cur[:60]}")
            if s == "}":
                depth -= 1
                need(depth >= 0, "addOptions: unbalanced braces")
            out.append((s, depth))
            if s == "{":
                depth += 1
            continue
        bare = _bare(s)
        need("{" not in bare and "}" not in bare, f"addOptions: a brace on a line with code: {s[:60]}")
        cur = (cur + " " + s).strip()
        paren += bare.count("(") - bare.count(")")
        need(paren >= 0, f"addOptions: unbalanced parentheses: {cur[:60]}")
        if paren == 0 and (cur.endswith(";") or MENU_HEADER.match(cur)):
            out.append((cur, depth))
            cur = ""
    need(not cur and paren == 0 and depth == 0, "addOptions: the body does not end on a whole statement")
    return out


def menu_args(s: str) -> list[str]:
    """A call's arguments, split on commas outside strings and outside parentheses."""
    out, cur, q, depth, i = [], "", False, 0, 0
    while i < len(s):
        c = s[i]
        if q:
            cur += c
            if c == "\\" and i + 1 < len(s):
                cur += s[i + 1]
                i += 2
                continue
            if c == '"':
                q = False
        elif c == '"':
            q = True
            cur += c
        elif c == "," and depth == 0:
            out.append(cur.strip())
            cur = ""
        else:
            depth += (c == "(") - (c == ")")
            cur += c
        i += 1
    need(not q and depth == 0, f"addOptions: an unclosed call: {s[:60]}")
    out.append(cur.strip())
    return out


def menu_arg(tok: str):
    """(kind, field) for one argument of a plain row, or None when it is not one the stub can give back."""
    if tok == "undefined":
        return "u", ("i", "0")
    m = MENU_CB.fullmatch(tok)
    if m:
        return "c", ("s", m.group(1))
    m = MENU_DVAR.fullmatch(tok)
    if m:
        return {"getdvarint": "d", "getdvarfloat": "g", "getdvar": "v"}[m.group(1)], ("s", m.group(2))
    try:
        return "l", literal(tok)
    except ValueError:
        return None


def parse_menu(body: str):
    """(rows, extra). A row: section, then s:<helper letter>, s:<one kind letter an argument>, the arguments' fields.
    extra["_plan"]: the stub's body after the guard, in order: ("rows", section, 0) or ("text", statement, depth)."""
    st = menu_statements(body)
    need(st and st[0] == (MENU_GUARD, 0), "addOptions: the first statement is not the session guard")
    rows, plan, callbacks = [], [], set()
    section, open_rows, kept = 0, False, 0
    for text, depth in st[1:]:
        m = MENU_CALL.fullmatch(text) if depth == 0 else None
        enc = None
        if m and m.group(1) in MENU_OPS:
            op, arity = MENU_OPS[m.group(1)]
            args = menu_args(m.group(2))
            if len(args) <= arity:
                enc = [menu_arg(a) for a in args]
                if any(e is None for e in enc):
                    enc = None
        if enc is None:
            if open_rows:
                section += 1
                open_rows = False
            plan.append(("text", text, depth))
            kept += 1
            continue
        if not open_rows:
            plan.append(("rows", str(section), 0))
            open_rows = True
        callbacks.update(f[1] for k, f in enc if k == "c")
        rows.append((str(section), [("s", op), ("s", "".join(k for k, _ in enc))] + [f for _, f in enc]))
    need(rows, "addOptions: no plain rows")
    sections = sum(1 for p in plan if p[0] == "rows")
    return rows, {"sections": sections, "kept_statements": kept, "callbacks": sorted(callbacks), "_plan": plan}


STUB_MENU_HELPERS = r"""/*
	THE MENU'S ROWS (datablock-v1, menu-shrink). addOptions' plain rows are this member's block, one section between
	each run of the statements still written above. A row names its helper (p menu_page, a AddMenu, t menu_toggle,
	n menu_count, c menu_choice, f menu_flag, b AddBack) and one kind for each value: l as written, d getdvarint,
	v getdvar, g getdvarfloat, c a callback, u undefined. The gate (config_tables_open) opened this member with the others.
*/
menu_block_rows( section )
{
	rows = undefined;
	r = undefined;
	a = undefined;

	if ( !isdefined( level.bot_tables_status ) || level.bot_tables_status != "ok" )
	{
		return;
	}

	rows = [[ level.bot_builtins[ "@OP@" ] ]]( "datablock_rows_v1", "@MEMBER@", section );

	if ( !isdefined( rows ) )
	{
		return;
	}

	for ( i = 0; i < rows.size; i++ )
	{
		r = rows[ i ];
		a = [];

		for ( k = 2; k < r.size; k++ )
		{
			a[ k - 2 ] = menu_block_arg( getsubstr( r[ 1 ], k - 2, k - 1 ), r[ k ] );
		}

		switch ( r[ 0 ] )
		{
			case "p":
				self menu_page( a[ 0 ], a[ 1 ], a[ 2 ] );
				break;
			case "a":
				self AddMenu( a[ 0 ], a[ 1 ], a[ 2 ], a[ 3 ], a[ 4 ], a[ 5 ] );
				break;
			case "t":
				self menu_toggle( a[ 0 ], a[ 1 ], a[ 2 ], a[ 3 ], a[ 4 ], a[ 5 ], a[ 6 ], a[ 7 ] );
				break;
			case "n":
				self menu_count( a[ 0 ], a[ 1 ], a[ 2 ], a[ 3 ], a[ 4 ], a[ 5 ], a[ 6 ] );
				break;
			case "c":
				self menu_choice( a[ 0 ], a[ 1 ], a[ 2 ], a[ 3 ], a[ 4 ], a[ 5 ], a[ 6 ] );
				break;
			case "f":
				self menu_flag( a[ 0 ], a[ 1 ], a[ 2 ], a[ 3 ], a[ 4 ], a[ 5 ], a[ 6 ], a[ 7 ] );
				break;
			case "b":
				self AddBack( a[ 0 ], a[ 1 ] );
				break;
		}
	}
}

menu_block_arg( kind, v )
{
	switch ( kind )
	{
		case "d":
			return getdvarint( v );
		case "v":
			return getdvar( v );
		case "g":
			return getdvarfloat( v );
		case "c":
			return menu_block_cb( v );
		case "u":
			return undefined;
	}

	return v;
}

menu_block_cb( name )
{
	f = undefined;

	switch ( name )
	{
@CALLBACKS@
	}

	return f;
}"""


def menu_stub(extra: dict) -> str:
    """The stub of addOptions for its plan, and the three helpers, the callback switch from the rows' own names."""
    lines = ["addOptions()", "{", "\t" + MENU_GUARD]
    for kind, text, depth in extra["_plan"]:
        lines.append(f'\tself menu_block_rows( "{text}" );' if kind == "rows" else "\t" * (depth + 1) + text)
    lines.append("}")
    # f = ::name, never "return ::name": shorten.py's inverse reads "return ::_xyz" as a call into a file named return
    # and leaves the short name, so the staged member would not invert to its source.
    cases = "\n".join(f'\t\tcase "{c}":\n\t\t\tf = ::{c};\n\t\t\tbreak;' for c in extra["callbacks"])
    return "\n".join(lines) + "\n\n" + STUB_MENU_HELPERS.replace("@CALLBACKS@", cases)


# ------------------------------------------------------------------ the menu's presses
# bot_persona( a, b ) is the callback of most of the menu's pages: one switch over a, 107 actions. Most of its cases
# have one of three shapes, and those become rows of the menu's block, each in a section of its own, "persona:" + a:
#   f   setdvar( D, !b ); self iprintln( L + !b [+ S] ); break;
#   i   b++; if ( b > M ) b = W; setdvar( D, b ); self iprintln( L + b [+ S] ); break;
#   c   b += N; and the rest as i
# A row is s:kind, s:D, s:L, s:S (S "" when the source has none: the same text is printed), then for i and c the step
# (i:1 for i), M and W as written. i stays b++ in the stub: the VM refuses ++ on a float, where b += 1 would not.
# Every other case stays written, in the source's order, in the stub's switch, which a press reaches only when the
# block has no row for its action. The DLL reads ONE block per member (botnav_offload_datablock.hpp refuses "two data
# blocks"), so these rows join addOptions' block and its stamp: this function's region, a PART, holds only its stub
# and its source.
PRESS_GUARD = "if ( !self menu_callback_live() ) return;"
PRESS_PREFIX = "persona:"
PRESS_CASE = re.compile(r'case "([A-Za-z0-9_]+)":')
PRESS_SET = re.compile(r'setdvar\( "([A-Za-z0-9_]+)", (!b|b) \);')
PRESS_SAY = re.compile(r'self iprintln\( ("[^"\\]*") \+ (!b|b)(?: \+ ("[^"\\]*"))? \);')
PRESS_STEP = re.compile(r"b \+= (\S+);")
PRESS_TOP = re.compile(r"if \( b > (\S+) \)")
PRESS_WRAP = re.compile(r"b = (\S+);")


def press_row(lines: list[str]):
    """The row's fields for one case's statements (comments dropped, its break last), or None when the case is not
    one of the three shapes."""
    try:
        if len(lines) == 3:
            m, s = PRESS_SET.fullmatch(lines[0]), PRESS_SAY.fullmatch(lines[1])
            if m and s and m.group(2) == "!b" and s.group(2) == "!b" and lines[2] == "break;":
                return [("s", "f"), ("s", m.group(1)), literal(s.group(1)), literal(s.group(3) or '""')]
            return None
        ls = list(lines)
        if len(ls) == 8 and ls[2] == "{" and ls[4] == "}":
            ls = ls[:2] + [ls[3]] + ls[5:]
        if len(ls) != 6 or ls[5] != "break;":
            return None
        st, top, wrap = PRESS_STEP.fullmatch(ls[0]), PRESS_TOP.fullmatch(ls[1]), PRESS_WRAP.fullmatch(ls[2])
        m, s = PRESS_SET.fullmatch(ls[3]), PRESS_SAY.fullmatch(ls[4])
        if not (top and wrap and m and s and m.group(2) == "b" and s.group(2) == "b"):
            return None
        if ls[0] == "b++;":
            kind, step = "i", ("i", "1")
        elif st:
            kind, step = "c", literal(st.group(1))
        else:
            return None
        nums = [step, literal(top.group(1)), literal(wrap.group(1))]
        if any(f[0] not in ("i", "f") for f in nums):
            return None
        return [("s", kind), ("s", m.group(1)), literal(s.group(1)), literal(s.group(3) or '""')] + nums
    except ValueError:
        return None


def parse_press(body: str):
    """(rows, extra) of bot_persona's body: a row for each case of the three shapes, in the section PRESS_PREFIX +
    its action; extra["_kept"]: every other case, (action, [(statement, depth)]), in the source's order."""
    st = statements(body)
    need(st[:3] == [PRESS_GUARD, "switch ( a )", "{"] and st[-1] == "}",
         "bot_persona: not the callback guard and then one switch over a")
    cases = []
    for s in st[3:-1]:
        m = PRESS_CASE.fullmatch(s)
        if m:
            cases.append((m.group(1), []))
            continue
        need(cases, f"bot_persona: a statement before the first case: {s[:60]}")
        need(not re.match(r"(case|default)\b", s), f"bot_persona: a label it does not read: {s[:60]}")
        cases[-1][1].append(s)
    names = [c for c, _ in cases]
    need(names and len(set(names)) == len(names), "bot_persona: no case, or an action with two")
    rows, kept = [], []
    for name, lines in cases:
        # a case that does not end on its own break falls into the next, and a row would cut that path
        need(lines and lines[-1] == "break;", f"bot_persona: case {name} does not end on a break")
        fields = press_row(lines)
        if fields is not None:
            rows.append((PRESS_PREFIX + name, fields))
            continue
        out, depth = [], 0
        for s in lines:
            if s == "}":
                depth -= 1
                need(depth >= 0, f"bot_persona: case {name}: unbalanced braces")
            else:
                bare = _bare(s)
                need(s == "{" or ("{" not in bare and "}" not in bare), f"bot_persona: case {name}: a brace on a line with code")
            out.append((s, depth))
            if s == "{":
                depth += 1
        need(depth == 0, f"bot_persona: case {name}: unbalanced braces")
        kept.append((name, out))
    need(rows, "bot_persona: no case of the three shapes")
    return rows, {"kept": [n for n, _ in kept], "_kept": kept}


STUB_PRESS_HELPER = r"""/*
	THE MENU'S PRESSES (datablock-v1, W9c). Most of bot_persona's cases are rows of this member's block, each in the
	section "persona:" + its action: f sets D to !b and says L + !b + S; i is b++ and c is b += N, then past M b
	wraps to W, and D is set to b and L + b + S said. Every other case is written in bot_persona's switch, which a
	press reaches only when no row answers it. The gate (config_tables_open) opened this member with the others.
*/
menu_block_press( section, b )
{
	rows = undefined;
	r = undefined;

	if ( !isdefined( level.bot_tables_status ) || level.bot_tables_status != "ok" )
	{
		return false;
	}

	rows = [[ level.bot_builtins[ "@OP@" ] ]]( "datablock_rows_v1", "@MEMBER@", section );

	if ( !isdefined( rows ) || rows.size != 1 )
	{
		return false;
	}

	r = rows[ 0 ];

	if ( r[ 0 ] == "f" )
	{
		setdvar( r[ 1 ], !b );
		self iprintln( r[ 2 ] + !b + r[ 3 ] );
		return true;
	}

	if ( r[ 0 ] == "i" )
	{
		b++;
	}
	else
	{
		b += r[ 4 ];
	}

	if ( b > r[ 5 ] )
	{
		b = r[ 6 ];
	}

	setdvar( r[ 1 ], b );
	self iprintln( r[ 2 ] + b + r[ 3 ] );
	return true;
}"""


def press_stub(extra: dict) -> str:
    """bot_persona's stub: the guard, the block's answer, and the kept cases written in their order; then the helper."""
    lines = ["bot_persona( a, b )", "{", "\t" + PRESS_GUARD, "",
             f'\tif ( self menu_block_press( "{PRESS_PREFIX}" + a, b ) )', "\t{", "\t\treturn;", "\t}"]
    if extra["_kept"]:
        lines += ["", "\tswitch ( a )", "\t{"]
        for name, out in extra["_kept"]:
            lines.append(f'\t\tcase "{name}":')
            lines += ["\t" * (3 + depth) + s for s, depth in out]
        lines.append("\t}")
    lines.append("}")
    return "\n".join(lines) + "\n\n" + STUB_PRESS_HELPER


# ------------------------------------------------------------------ the roster
# build_personalities() is 13 archetypes, each p = add_personality( id, title, weight ) and then p.<field> = literal
# stores, between a written head (the level arrays, two rolls) and a written tail (the roster ids); add_personality( id,
# title, weight ) is p = spawnstruct(), three parameter stores, then the defaults every archetype starts with as literal
# stores, then the filing. Both become rows of the leans block: section "roster" (a: id, title, weight as written; f:
# field, value) and section "defaults" (field, value), in the source's order. GSC has no store to a field named at run
# time, so the stub's persona_block_set is a switch over every field name the rows carry (the two parts' keys
# together: that is why a part's stub is made from the table's parts all at once).
ROSTER_ADD = re.compile(r"p = add_personality\( (.+) \);")
FILL_STORE = re.compile(r"p\.([A-Za-z_][A-Za-z0-9_]*) = (.+);")
PART_HELPERS = {"roster": ("persona_block_roster", "persona_block_fill", "persona_block_set")}


def _store(s: str):
    """(field, typed literal) of a statement p.field = literal;, else None."""
    m = FILL_STORE.fullmatch(s)
    if not m:
        return None
    try:
        return m.group(1), literal(m.group(2))
    except ValueError:
        return None


def _with_depths(lines: list[str], where: str) -> list[tuple[str, int]]:
    """Statements with their brace depth (a lone brace is its own statement here), for a stub to write them again."""
    out, depth = [], 0
    for s in lines:
        if s == "}":
            depth -= 1
            need(depth >= 0, f"{where}: unbalanced braces")
        else:
            bare = _bare(s)
            need(s == "{" or ("{" not in bare and "}" not in bare), f"{where}: a brace on a line with code")
        out.append((s, depth))
        if s == "{":
            depth += 1
    need(depth == 0, f"{where}: unbalanced braces")
    return out


def parse_roster(body: str):
    st = statements(body)
    k = next((i for i, s in enumerate(st) if ROSTER_ADD.fullmatch(s)), None)
    need(k is not None, "build_personalities: no p = add_personality( ... ) call")
    rows, keys, adds, i = [], set(), 0, k
    while i < len(st):
        m = ROSTER_ADD.fullmatch(st[i])
        if m:
            args = split_args(m.group(1))
            need(len(args) == 3, f"build_personalities: add_personality with {len(args)} arguments")
            rows.append(("roster", [("s", "a")] + [literal(a) for a in args]))
            adds += 1
        else:
            f = _store(st[i])
            if f is None:
                break
            rows.append(("roster", [("s", "f"), ("s", f[0]), f[1]]))
            keys.add(f[0])
        i += 1
    head, tail = st[:k], st[i:]
    need(not any(ROSTER_ADD.fullmatch(s) or FILL_STORE.fullmatch(s) for s in tail),
         f"build_personalities: an archetype statement after the run ends at: {tail[0][:60] if tail else ''}")
    need(not any(re.search(r"\bp\b", _bare(s)) for s in head + tail), "build_personalities: p is used outside the archetype run")
    return rows, {"archetypes": adds, "stores": len(rows) - adds, "keys": sorted(keys),
                  "_head": _with_depths(head, "build_personalities"), "_tail": _with_depths(tail, "build_personalities")}


def parse_pdefaults(body: str):
    st = statements(body)
    need(st and st[0] == "p = spawnstruct();", "add_personality: does not open on p = spawnstruct();")
    k = next((i for i, s in enumerate(st) if _store(s) is not None), None)
    need(k is not None, "add_personality: no literal store")
    rows, keys, i = [], set(), k
    while i < len(st) and _store(st[i]) is not None:
        f = _store(st[i])
        rows.append(("defaults", [("s", f[0]), f[1]]))
        keys.add(f[0])
        i += 1
    head, tail = st[:k], st[i:]
    need(not any(_store(s) is not None for s in tail), f"add_personality: a literal store after the run ends at: {tail[0][:60] if tail else ''}")
    need(tail and tail[-1] == "return p;", "add_personality: does not end on return p;")
    return rows, {"stores": len(rows), "keys": sorted(keys),
                  "_head": _with_depths(head, "add_personality"), "_tail": _with_depths(tail, "add_personality")}


STUB_ROSTER_HELPERS = r"""/*
	THE ROSTER (datablock-v1, W9c). build_personalities' archetypes and add_personality's defaults are rows of this
	member's block: section "roster" (a: add_personality( id, title, weight ); f: a field of the archetype added last)
	and section "defaults" (a field every archetype starts with), in the source's order. GSC has no store to a field
	named at run time, so persona_block_set is a switch over every field name the rows carry. The gate
	(config_tables_open) opened this member with the others before the personalities are built.
*/
persona_block_roster()
{
	rows = undefined;
	r = undefined;
	p = undefined;

	if ( !isdefined( level.bot_tables_status ) || level.bot_tables_status != "ok" )
	{
		return;
	}

	rows = [[ level.bot_builtins[ "@OP@" ] ]]( "datablock_rows_v1", "@MEMBER@", "roster" );

	for ( i = 0; i < rows.size; i++ )
	{
		r = rows[ i ];

		if ( r[ 0 ] == "a" )
		{
			p = add_personality( r[ 1 ], r[ 2 ], r[ 3 ] );
		}
		else
		{
			persona_block_set( p, r[ 1 ], r[ 2 ] );
		}
	}
}

persona_block_fill( p )
{
	rows = undefined;

	if ( !isdefined( level.bot_tables_status ) || level.bot_tables_status != "ok" )
	{
		return;
	}

	rows = [[ level.bot_builtins[ "@OP@" ] ]]( "datablock_rows_v1", "@MEMBER@", "defaults" );

	for ( i = 0; i < rows.size; i++ )
	{
		persona_block_set( p, rows[ i ][ 0 ], rows[ i ][ 1 ] );
	}
}

persona_block_set( p, k, v )
{
	switch ( k )
	{
@CASES@
	}
}"""


def roster_stub(extra: dict, shared: dict) -> str:
    """build_personalities' stub (its head and tail written, the run read) and the three helpers, the setter's switch
    over every field name of the table's parts."""
    lines = (["build_personalities()", "{"] + ["\t" * (1 + d) + s for s, d in extra["_head"]] +
             ["\tpersona_block_roster();"] + ["\t" * (1 + d) + s for s, d in extra["_tail"]] + ["}"])
    cases = "\n".join(f'\t\tcase "{k}":\n\t\t\tp.{k} = v;\n\t\t\tbreak;' for k in shared["keys"])
    return "\n".join(lines) + "\n\n" + STUB_ROSTER_HELPERS.replace("@CASES@", cases)


def pdefaults_stub(extra: dict, shared: dict) -> str:
    """add_personality's stub: its head and tail written, the defaults read."""
    return "\n".join(["add_personality( id, title, weight )", "{"] + ["\t" * (1 + d) + s for s, d in extra["_head"]] +
                     ["\tpersona_block_fill( p );"] + ["\t" * (1 + d) + s for s, d in extra["_tail"]] + ["}"])


def parse_diff_levels(body: str):
    st = statements(body)
    need(st[:1] == ["level.bot_diff = [];"] and
         st[-1:] == ["level.bot_diff_count = level.bot_diff.size;"],
         "diff_init: the table reset or count store changed")
    rows = []
    for line in st[1:-1]:
        m = re.fullmatch(r'diff_add\( "([a-z_]+)", ("[^"\\]+") \);', line)
        need(m is not None, f"diff_init: not a literal id and title: {line}")
        rows.append(("diff.levels", [("s", m[1]), literal(m[2])]))
    need(rows, "diff_init: no levels")
    return rows, {}


def parse_fill_migration(body: str):
    st = statements(body)
    need(st[:1] == ["mode = getdvarint( name );"],
         "config_fill_migrate: the input read changed")
    rows, seen = [], set()
    for i, line in enumerate(st[1:]):
        prefix = "if" if i == 0 else "else if"
        m = re.fullmatch(prefix + r' \( mode == (-?\d+) \) setdvar\( name, (-?\d+) \);', line)
        need(m is not None, f"config_fill_migrate: not a literal migration: {line}")
        typ, mode = literal(m[1])
        need(typ == "i" and mode not in seen, f"config_fill_migrate: duplicate or invalid mode {mode}")
        seen.add(mode)
        rows.append((f"fill.{mode}", [literal(m[2])]))
    need(rows, "config_fill_migrate: no migrations")
    return rows, {}


def diff_levels_stub(extra: dict, shared: dict) -> str:
    return r"""diff_init()
{
    level.bot_diff = [];
    if ( isdefined( level.bot_tables_status ) && level.bot_tables_status == "ok" )
    {
        rows = [[ level.bot_builtins[ "@OP@" ] ]]( "datablock_rows_v1", "@MEMBER@", "diff.levels" );
        for ( i = 0; i < rows.size; i++ )
            diff_add( rows[ i ][ 0 ], rows[ i ][ 1 ] );
    }
    level.bot_diff_count = level.bot_diff.size;
}"""


def fill_migration_stub(extra: dict, shared: dict) -> str:
    return r"""config_fill_migrate( name )
{
    mode = getdvarint( name );
    rows = [[ level.bot_builtins[ "@OP@" ] ]]( "datablock_rows_v1", "@MEMBER@", "fill." + mode );
    if ( rows.size ) setdvar( name, rows[ 0 ][ 0 ] );
}"""


#: PARTS: a function of a table's member whose rows join that member's one block (W9c). Its region holds its stub and
#: its source; restore puts every part back before the table's own region.
PARTS = {"press": {"table": "menu", "sig": "bot_persona( a, b )"},
         "pdefaults": {"table": "leans", "sig": "add_personality( id, title, weight )"},
         "roster": {"table": "leans", "sig": "build_personalities()"},
         "diff_levels": {"table": "diff", "sig": "diff_init()"},
         "fill_migration": {"table": "config", "sig": "config_fill_migrate( name )"}}
PARSE_PART = {"press": parse_press, "pdefaults": parse_pdefaults, "roster": parse_roster,
              "diff_levels": parse_diff_levels, "fill_migration": parse_fill_migration}
PART_STUB = {"press": lambda extra, shared: press_stub(extra), "pdefaults": pdefaults_stub, "roster": roster_stub,
             "diff_levels": diff_levels_stub, "fill_migration": fill_migration_stub}
LEGACY_ABSENT_PARTS = frozenset(("diff_levels", "fill_migration"))


def shared_of(extras: list[dict]) -> dict:
    """What every part's stub of one table is made from besides its own parse: the field names of them all."""
    return {"keys": sorted(set().union(*[set(e.get("keys", ())) for e in extras]))}
BEGIN_PART = "// DATABLOCK-PART BEGIN {p} (datablock-v1: the source is the comment below; its rows are in the {t} block)"
END_PART = "// DATABLOCK-PART END {p}"


def parts_of(table: str) -> list[str]:
    return [p for p, spec in PARTS.items() if spec["table"] == table]


KIT_ASSIGN = re.compile(r'\s*j\.([a-z0-9_]+)\s*=\s*("[^"\\]*"|[^;]+);\s*')


def kit_assignments(lines: list[str]) -> dict:
    fields = {}
    for line in lines:
        pos = 0
        for match in KIT_ASSIGN.finditer(line):
            name, value = match.groups()
            need(match.start() == pos and name in KIT_FIELDS and name not in fields,
                 f"kit jobs: bad or repeated assignment: {line}")
            fields[name] = literal(value)
            pos = match.end()
        need(pos == len(line), f"kit jobs: unsupported assignment: {line}")
    return fields


def parse_kit_jobs(body: str):
    lines = statements(body)
    need(lines and lines[0] == "j = spawnstruct();" and "switch ( n )" in lines and
         lines[-2:] == ["}", "return j;"], "kit jobs: expected a fresh struct, a switch and return")
    first_case = lines.index("switch ( n )") + 2
    need(lines[first_case - 1] == "{", "kit jobs: missing switch body")
    defaults = kit_assignments(lines[1:first_case - 2])
    need(defaults.keys() == set(KIT_FIELDS) and defaults["jobs"][0] == "i",
         "kit jobs: incomplete defaults or a non-integer job count")
    count = int(defaults["jobs"][1])
    allowed = set(KIT_FIELDS) - {"jobs", "variations"}
    cases = re.split(r"(?m)^case ([0-9]+):\n", "\n".join(lines[first_case:-2]))
    keys = [int(n) for n in cases[1::2]]
    need(cases[0] == "" and len(keys) == count + 1 and all(i == n for i, n in enumerate(keys)),
         "kit jobs: switch must enumerate general and every job in order")
    rows = []
    for case in cases[2::2]:
        branches = case.splitlines()
        need(branches and branches[-1] == "break;", "kit jobs: a switch arm falls through")
        fields = kit_assignments(branches[:-1])
        need(fields.keys() <= allowed, "kit jobs: switch arm changed a shared count")
        row = {**defaults, **fields}
        rows.append(("jobs", [row[name] for name in KIT_FIELDS]))
    rows.append(("jobs", [defaults[name] for name in KIT_FIELDS]))
    return rows, {"jobs": count}


PARSE = {"config": parse_config, "diff": parse_diff, "leans": parse_leans, "menu": parse_menu,
         "kit_jobs": parse_kit_jobs}


# ------------------------------------------------------------------ the block
def row_lines(rows) -> list[str]:
    out = []
    for section, fields in rows:
        need("\t" not in section and section, "a bad section")
        out.append("\t".join(["row", section] + [f"{t}:{v}" for t, v in fields]))
    return out


def stamp_of(rows) -> str:
    return sha("\n".join(row_lines(rows)).encode("utf-8"))[:16]


def block_text(table: str, rows, nl: str) -> str:
    lines = [BEGIN_BLOCK, f"codec {CODEC}", f"contract {CONTRACT}", f"member {TABLES[table]['member']}",
             f"table {table}", f"stamp {stamp_of(rows)}", f"rows {len(rows)}"] + row_lines(rows) + [END_BLOCK]
    text = nl.join(lines)
    need(text.count("*/") == 1 and text.count("/*") == 1, "a block that would end its comment early")
    return text


def parse_block(text: str) -> dict:
    """The reference reader: the one DATABLOCK comment of a member, as botnav.dll parses it."""
    text = text.replace("\r\n", "\n")
    need(text.count(BEGIN_BLOCK + "\n") == 1, "not one data block")
    body = text[text.index(BEGIN_BLOCK + "\n") + len(BEGIN_BLOCK) + 1:]
    need(("\n" + END_BLOCK) in body, "an unclosed data block")
    lines = body[:body.index("\n" + END_BLOCK)].split("\n")
    head = {}
    for ln in lines[:6]:
        k, _, v = ln.partition(" ")
        head[k] = v
    need(head.get("codec") == CODEC and head.get("contract") == str(CONTRACT), "codec or contract")
    rows = []
    for ln in lines[6:]:
        cols = ln.split("\t")
        need(cols[0] == "row" and len(cols) >= 3, f"a bad row line: {ln[:60]}")
        fields = []
        for f in cols[2:]:
            t, _, v = f.partition(":")
            need(t in ("i", "f", "s"), f"a bad field type: {f[:30]}")
            fields.append((t, v))
        rows.append((cols[1], fields))
    need(len(rows) == int(head.get("rows", "-1")), "the row count differs")
    need(stamp_of(rows) == head.get("stamp"), "the rows are not the stamp's")
    return {"member": head["member"], "table": head["table"], "stamp": head["stamp"], "rows": rows}


# ------------------------------------------------------------------ the stubs
STUB_CONFIG = r"""config_schema( phase, context )
{
	rows = undefined;
	r = undefined;

	if ( !config_tables_open() )
	{
		return false;
	}

	rows = [[ level.bot_builtins[ "@OP@" ] ]]( "datablock_rows_v1", "@MEMBER@", phase );

	for ( i = 0; i < rows.size; i++ )
	{
		r = rows[ i ];
		config_entry( r[ 0 ], r[ 1 ], r[ 2 ], r[ 3 ], r[ 4 ], r[ 5 ], context );
	}

	return true;
}

/*
	THE GATE (datablock-v1). The three data tables are read by botnav.dll from their members' blocks. Opened once a
	level, at the first config_bind, after waiting for the adapter's registration as the weapon table does (to the
	frame's end, then one frame more). Any member botnav.dll cannot answer stops the bots: one line says why.
*/
config_tables_ready()
{
	return isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "@OP@" ] );
}

config_tables_open()
{
	members = [];
	stamps = [];
	status = undefined;
	s = "";

	if ( isdefined( level.bot_tables_status ) )
	{
		return level.bot_tables_status == "ok";
	}

	if ( !config_tables_ready() )
	{
		waittillframeend;

		if ( !config_tables_ready() )
		{
			wait 0.05;
		}
	}

@MEMBERS@
	level.bot_tables_status = "ok";

	for ( i = 0; i < members.size; i++ )
	{
		status = undefined;

		if ( config_tables_ready() )
		{
			status = [[ level.bot_builtins[ "@OP@" ] ]]( "datablock_open_v1", members[ i ], stamps[ i ] );
		}

		if ( !isdefined( status ) || !isstring( status ) )
		{
			status = "no answer";
		}

		if ( status != "ok" )
		{
			level.bot_tables_status = members[ i ] + ": " + status;
			break;
		}
	}

	if ( level.bot_tables_status != "ok" )
	{
		s = "botnav.dll missing or too old: bot config unavailable (" + level.bot_tables_status + ")";
		println( s );
		logprint( s + "\n" );
	}

	return level.bot_tables_status == "ok";
}"""

LEGACY_STUB_DIFF = r"""diff_add( id, title )
{
	row = spawnstruct();
	rows = undefined;
	r = undefined;

	row.id = id;
	row.title = title;
	row.skill = [];
	row.behavior = [];
	row.tune = [];
	row.caps = [];

	if ( isdefined( level.bot_tables_status ) && level.bot_tables_status == "ok" )
	{
		rows = [[ level.bot_builtins[ "@OP@" ] ]]( "datablock_rows_v1", "@MEMBER@", id );
	}

	if ( !isdefined( rows ) || !rows.size )
	{
		maps\mp\bots\_bot_utility::BotBuiltinPrintConsole( "Bot Warfare diff: REFUSED level " + id + " -- no cell block in diff_add" );
		return;
	}

	for ( i = 0; i < rows.size; i++ )
	{
		r = rows[ i ];

		switch ( r[ 0 ] )
		{
			case "skill":
				row.skill[ r[ 1 ] ] = r[ 2 ];
				break;
			case "behavior":
				row.behavior[ r[ 1 ] ] = r[ 2 ];
				break;
			case "tune":
				row.tune[ r[ 1 ] ] = r[ 2 ];
				break;
			case "caps":
				row.caps[ r[ 1 ] ] = r[ 2 ];
				break;
		}
	}

	level.bot_diff[ level.bot_diff.size ] = row;
}"""

STUB_DIFF = r"""diff_add( id, title )
{
	row = spawnstruct();
	rows = undefined;
	r = undefined;

	row.id = id;
	row.title = title;

	if ( isdefined( level.bot_tables_status ) && level.bot_tables_status == "ok" )
	{
		rows = [[ level.bot_builtins[ "@OP@" ] ]]( "datablock_rows_v1", "@MEMBER@", id );
	}

	if ( !isdefined( rows ) || !rows.size )
	{
		maps\mp\bots\_bot_utility::BotBuiltinPrintConsole( "Bot Warfare diff: REFUSED level " + id + " -- no cell block in diff_add" );
		return;
	}

	cells = [];
	cells[ "skill" ] = [];
	cells[ "behavior" ] = [];
	cells[ "tune" ] = [];
	cells[ "caps" ] = [];
	for ( i = 0; i < rows.size; i++ )
	{
		r = rows[ i ];
		cells[ r[ 0 ] ][ r[ 1 ] ] = r[ 2 ];
	}
	row.skill = cells[ "skill" ];
	row.behavior = cells[ "behavior" ];
	row.tune = cells[ "tune" ];
	row.caps = cells[ "caps" ];

	level.bot_diff[ level.bot_diff.size ] = row;
}"""

STUB_LEANS = r"""build_name_leans()
{
	rows = undefined;
	r = undefined;

	level.bot_name_leans = [];
	level.bot_name_alphabet = strtok( "a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p,q,r,s,t,u,v,w,x,y,z,0,1,2,3,4,5,6,7,8,9,_,-,., ", "," );

	if ( !isdefined( level.bot_tables_status ) || level.bot_tables_status != "ok" )
	{
		return;
	}

	rows = [[ level.bot_builtins[ "@OP@" ] ]]( "datablock_rows_v1", "@MEMBER@", "-" );

	for ( i = 0; i < rows.size; i++ )
	{
		r = rows[ i ];

		if ( r[ 0 ] == "lean" )
		{
			add_name_lean( r[ 1 ], r[ 2 ], r[ 3 ] );
		}
		else
		{
			add_name_deny( r[ 1 ], r[ 2 ] );
		}
	}
}"""

STUB_KIT_JOBS = r"""kit_job( n )
{
    r = [[ level.bot_builtins[ "@OP@" ] ]]( "datablock_kit_job_v1", "@MEMBER@", n );
    j = spawnstruct();
@FIELDS@
    return j;
}
""".replace("@FIELDS@", "\n".join(f"    j.{name} = r[ {i} ];" for i, name in enumerate(KIT_FIELDS)))

STUBS = {"config": STUB_CONFIG, "diff": STUB_DIFF, "leans": STUB_LEANS, "kit_jobs": STUB_KIT_JOBS}


#: PROOF-ONLY MUTANTS (one mutant per stub, for verification testing). DATABLOCK_MUTANT=<table> in
#: the environment of a proof build makes that table's stub wrong in one way the probe must see; nothing else selects
#: one, and build.py prints it on its own line. Never set for a pack that ships.
MUTANTS = {
    "kit_jobs": ("    j.hip = r[ 5 ];", "    j.hip = r[ 5 ];\n    if ( n == 4 ) j.hip = 1.5;"),
    "config": ("for ( i = 0; i < rows.size; i++ )", "for ( i = 0; i < rows.size - 1; i++ )"),      # each phase's last row lost
    "diff": ("cells[ r[ 0 ] ][ r[ 1 ] ] = r[ 2 ];",
             'if ( r[ 0 ] == "caps" ) r[ 0 ] = "tune"; cells[ r[ 0 ] ][ r[ 1 ] ] = r[ 2 ];'),
    "leans": ("add_name_deny( r[ 1 ], r[ 2 ] );", "add_name_lean( r[ 1 ], r[ 2 ], 0 );"),           # a deny made a lean
    "menu": ("for ( i = 0; i < rows.size; i++ )", "for ( i = 0; i < rows.size - 1; i++ )"),        # each section's last row lost
    "diff_levels": ("i < rows.size", "i < rows.size - 1"),
    "fill_migration": ("if ( rows.size ) setdvar( name, rows[ 0 ][ 0 ] );",
                       "if ( mode == 3 ) setdvar( name, 2 ); else if ( rows.size ) setdvar( name, rows[ 0 ][ 0 ] );"),
    "press": ("setdvar( r[ 1 ], !b );", "setdvar( r[ 1 ], b );"),    # a flag row sets its dvar to what it was: the walk's msd sees it
    "roster": ("p = add_personality( r[ 1 ], r[ 2 ], r[ 3 ] );", "p = add_personality( r[ 1 ], r[ 1 ], r[ 3 ] );"),  # titles are ids
    "pdefaults": ("\tpersona_block_fill( p );", "\tpersona_block_fill( spawnstruct() );"),     # no archetype gets its defaults
}


def mutant() -> str | None:
    import os
    m = os.environ.get("DATABLOCK_MUTANT") or None
    need(m is None or m in MUTANTS, f"DATABLOCK_MUTANT names no table: {m}")
    return m


def stub_text(table: str, stamps: dict, extra: dict | None = None) -> str:
    """extra: the table's parse extras; the menu's stub is made from its plan and callbacks."""
    s = (menu_stub(extra) if table == "menu" else STUBS[table]).replace("@OP@", OP).replace("@MEMBER@", TABLES[table]["member"])
    if mutant() == table:
        old, new = MUTANTS[table]
        need(s.count(old) == 1, f"{table}: the mutant's line is not in the stub once")
        s = s.replace(old, new)
    if table == "config":
        lines = []
        for i, t in enumerate(CONFIG_ORDER):
            lines.append(f'\tmembers[ {i} ] = "{TABLES[t]["member"]}";')
            lines.append(f'\tstamps[ {i} ] = "{stamps[t]}";')
        s = s.replace("@MEMBERS@", "\n".join(lines))
    need("@" not in s, f"{table}: an unfilled stub mark")
    return s


def part_stub(part: str, extra: dict, shared: dict) -> str:
    s = PART_STUB[part](extra, shared).replace("@OP@", OP).replace("@MEMBER@", TABLES[PARTS[part]["table"]]["member"])
    if mutant() == part:
        old, new = MUTANTS[part]
        need(s.count(old) == 1, f"{part}: the mutant's line is not in the stub once")
        s = s.replace(old, new)
    need("@" not in s, f"{part}: an unfilled stub mark")
    return s


# ------------------------------------------------------------------ the codec
def _escape(text: str) -> str:
    out = text.replace("\\", "\\\\").replace("*/", "*\\/").replace("/*", "/\\*")
    need("*/" not in out and "/*" not in out, "a source text that cannot sit in one comment")
    return out


def _unescape(text: str) -> str:
    out, i = [], 0
    while i < len(text):
        c = text[i]
        if c == "\\":
            need(i + 1 < len(text) and text[i + 1] in "\\/*", "a bad escape in the source comment")
            out.append(text[i + 1])
            i += 2
            continue
        out.append(c)
        i += 1
    return "".join(out)


def rows_of(table: str, raw: bytes):
    """The typed rows of a SOURCE member's table function."""
    text = raw.decode("utf-8")
    a, b = function_span(text, TABLES[table]["sig"])
    span = text[a:b]
    rows = list(PARSE[table](span[span.index("{") + 1:span.rindex("}")])[0])
    for p in parts_of(table):
        pa, pb = function_span(text, PARTS[p]["sig"])
        pspan = text[pa:pb]
        rows += PARSE_PART[p](pspan[pspan.index("{") + 1:pspan.rindex("}")])[0]
    return rows


def _source_of(region: str) -> tuple[str, str]:
    """(the function text, the newline) a region's source comment holds."""
    s0 = region.index(BEGIN_SOURCE) + len(BEGIN_SOURCE)
    s1 = region.index(END_SOURCE)
    nl = "\r\n" if region[s0:s0 + 2] == "\r\n" else "\n"
    return _unescape(region[s0 + len(nl):s1 - len(nl)]), nl


def compact_member(table: str, raw: bytes, stamps: dict | None = None) -> tuple[bytes, dict]:
    """(physical member, stats). stamps: every table's stamp, which config's stub needs; others ignore it."""
    need(isinstance(raw, bytes) and 0 < len(raw) <= MAX_MEMBER, f"{table}: member bounds")
    text = raw.decode("utf-8")
    need("DATABLOCK" not in text, f"{table}: the member already holds a data block")
    nl = newline_of(raw)
    a, b = function_span(text, TABLES[table]["sig"])
    span = text[a:b]
    body = span[span.index("{") + 1:span.rindex("}")]
    rows, extra = PARSE[table](body)
    if table == "menu":
        taken = [h for h in MENU_HELPERS if re.search(r"(?m)^" + h + r"\(", text)]
        need(not taken, f"menu: the member already defines {taken}")
    edits, own = [], len(rows)
    rows = list(rows)
    parsed = []
    for p in parts_of(table):
        taken = [h for h in PART_HELPERS.get(p, ()) if re.search(r"(?m)^" + h + r"\(", text)]
        need(not taken, f"{p}: the member already defines {taken}")
        pa, pb = function_span(text, PARTS[p]["sig"])
        pspan = text[pa:pb]
        prows, pextra = PARSE_PART[p](pspan[pspan.index("{") + 1:pspan.rindex("}")])
        parsed.append((p, pa, pb, pspan, pextra))
        rows += prows
        extra[f"{p}_rows"] = len(prows)
        extra.update({f"{p}_{k}": v for k, v in pextra.items() if not k.startswith("_") and k != "keys"})
    shared = shared_of([e for *_, e in parsed])
    for p, pa, pb, pspan, pextra in parsed:
        edits.append((pa, pb, nl.join([BEGIN_PART.format(p=p, t=table), part_stub(p, pextra, shared).replace("\n", nl),
                                       BEGIN_SOURCE, _escape(pspan), END_SOURCE, END_PART.format(p=p)])))
    extra["own_rows"] = own
    stamps = dict(stamps or {})
    stamps[table] = stamp_of(rows)
    if table == "config":
        need(all(t in stamps for t in CONFIG_ORDER), "config: the other tables' stamps are needed first")
    stub = stub_text(table, stamps, extra).replace("\n", nl)
    edits.append((a, b, nl.join([BEGIN_STUB.format(t=table), stub, BEGIN_SOURCE, _escape(span), END_SOURCE,
                                 block_text(table, rows, nl), END_STUB.format(t=table)])))
    edits.sort(reverse=True)
    need(all(edits[k + 1][1] <= edits[k][0] for k in range(len(edits) - 1)), f"{table}: two regions overlap")
    out = text
    for x, y, region in edits:
        out = out[:x] + region + out[y:]
    physical = out.encode("utf-8")
    need(len(physical) <= MAX_MEMBER, f"{table}: the staged member is over {MAX_MEMBER} bytes")
    back = restore_member(physical)
    need(back == raw, f"{table}: the staged member does not restore to its source")
    stats = {"table": table, "member": TABLES[table]["member"], "rows": len(rows), "stamp": stamps[table],
             "source_sha256": sha(raw), "staged_sha256": sha(physical),
             **{k: v for k, v in extra.items() if not k.startswith("_")}}
    return physical, stats


def restore_member(physical: bytes) -> bytes:
    """The source of a staged member, exactly; refuses a member whose block is not its source's rows."""
    text = physical.decode("utf-8")
    m = re.search(r"// DATABLOCK-STUB BEGIN (\w+) ", text)
    need(m is not None and m.group(1) in TABLES, "no stub region")
    table = m.group(1)
    part_rows, found = [], []
    for p in parts_of(table):
        begin, pend = BEGIN_PART.format(p=p, t=table), END_PART.format(p=p)
        if p in LEGACY_ABSENT_PARTS and begin not in text and pend not in text:
            continue
        need(text.count(begin) == 1 and text.count(pend) == 1, f"{p}: not one part region")
        pa, pb = text.index(begin), text.index(pend) + len(pend)
        pregion = text[pa:pb]
        pspan, pnl = _source_of(pregion)
        prows, pextra = PARSE_PART[p](pspan[pspan.index("{") + 1:pspan.rindex("}")])
        found.append((p, pa, pb, pregion, pspan, pnl, pextra))
        part_rows += prows
    shared = shared_of([f[-1] for f in found])
    for p, pa, pb, pregion, pspan, pnl, pextra in found:
        begin = BEGIN_PART.format(p=p, t=table)
        pstub = pregion[len(begin + pnl):pregion.index(BEGIN_SOURCE) - len(pnl)]
        need(pstub == part_stub(p, pextra, shared).replace("\n", pnl), f"{p}: the stub is not the codec's")
    for p, pa, pb, pregion, pspan, pnl, pextra in sorted(found, key=lambda f: -f[1]):
        text = text[:pa] + pspan + text[pb:]
    need("// DATABLOCK-PART BEGIN" not in text, f"{table}: a part region this table does not have")
    m = re.search(r"// DATABLOCK-STUB BEGIN (\w+) ", text)
    end = END_STUB.format(t=table)
    need(text.count(end) == 1 and text.count(BEGIN_SOURCE) == 1, f"{table}: not one stub region")
    a, b = m.start(), text.index(end) + len(end)
    region = text[a:b]
    span, nl = _source_of(region)
    raw = text[:a] + span + text[b:]
    body = span[span.index("{") + 1:span.rindex("}")]
    rows, extra = PARSE[table](body)
    got = parse_block(region)
    need(got["table"] == table and got["rows"] == list(rows) + part_rows, f"{table}: the block is not this source's rows")
    # the stub must be this codec's own, for these stamps: a stub edited by hand restores nothing
    head = BEGIN_STUB.format(t=table) + nl
    stub = region[len(head):region.index(BEGIN_SOURCE) - len(nl)]
    stamps = {table: got["stamp"]}
    if table == "config":
        by_member = gate_stamps(physical)
        stamps.update({t: by_member.get(TABLES[t]["member"], "") for t in CONFIG_ORDER})
        need(stamps["config"] == got["stamp"], "config: the gate's own stamp is not its block's")
    if table == "diff" and not found:
        expected = LEGACY_STUB_DIFF.replace("@OP@", OP).replace("@MEMBER@", TABLES["diff"]["member"])
    else:
        expected = stub_text(table, stamps, extra)
    need(stub == expected.replace("\n", nl), f"{table}: the stub is not the codec's")
    return raw.encode("utf-8")


def kit_jobs_boot(raw: bytes, stamp: str) -> bytes:
    """Open the kit table in the staged boot, just after the original table gate and bots_main check."""
    nl = newline_of(raw)
    anchor = nl.join((
        r'    if ( !maps\mp\bots\_bot_config::config_bind( "gate" ) ) return;   // the data tables unreadable: no bots',
        '    if ( !getdvarint( "bots_main" ) ) return;',
        "",
    )).encode("utf-8")
    need(raw.count(anchor) == 1, "kit jobs: staged _bot boot gate moved")
    lines = [
        f'    kit_job_status = [[ level.bot_builtins[ "{OP}" ] ]]( "datablock_open_v1", '
        f'"{TABLES["kit_jobs"]["member"]}", "{stamp}" );',
        '    if ( !isdefined( kit_job_status ) || kit_job_status != "ok" )',
        '    {',
        '        println( "Bot Warfare: kit job table unavailable" );',
        '        return;',
        '    }',
        '',
    ]
    return raw.replace(anchor, anchor + nl.join(lines).encode("utf-8"), 1)


def compact_tree(src, dest) -> dict:
    """Copy src with the five native table members, the kit boot guard and the declaration."""
    src, dest = Path(src), Path(dest)
    need(not dest.exists(), "destination exists")
    shutil.copytree(src, dest)
    stamps, out = {}, {}
    for t in ORDER:
        p = dest / TABLES[t]["member"]
        physical, st = compact_member(t, p.read_bytes(), stamps)
        stamps[t] = st["stamp"]
        p.write_bytes(physical)
        out[t] = st
    boot = dest / BOOT_MEMBER
    boot.write_bytes(kit_jobs_boot(boot.read_bytes(), stamps["kit_jobs"]))
    (dest / DECLARATION).write_text(json.dumps({"codec": CODEC, "contract": CONTRACT, "tables": out}, sort_keys=True,
                                               indent=1) + "\n", encoding="utf-8", newline="\n")
    return out


def check_member(table: str, physical: bytes) -> list[str]:
    """After every later stage (the shortener's included): the block is whole, its stamp is the one the gate hands
    the DLL, and its member line names this file. Problems, or an empty list."""
    out = []
    try:
        got = parse_block(physical.decode("utf-8"))
    except ValueError as e:
        return [f"{table}: {e}"]
    if got["member"] != TABLES[table]["member"] or got["table"] != table:
        out.append(f"{table}: the block names {got['member']} / {got['table']}")
    return out


def gate_stamps(config_physical: bytes) -> dict:
    """The stamps config's stub hands the DLL, read from the (possibly shortened) stub's own literals."""
    text = config_physical.decode("utf-8")
    pairs = re.findall(r'members\[ (\d+) \] = "([^"]+)";\s*stamps\[ \1 \] = "([0-9a-f]{16})";', text)
    return {m: s for _, m, s in pairs}


def staged_gate_stamps(stage: Path) -> dict:
    """Stamps used by the existing config gate and the additive staged kit boot guard."""
    stamps = gate_stamps((stage / TABLES["config"]["member"]).read_bytes())
    text = (stage / BOOT_MEMBER).read_text(encoding="utf-8")
    member = TABLES["kit_jobs"]["member"]
    pattern = r'"datablock_open_v1", "' + re.escape(member) + r'", "([0-9a-f]{16})"'
    matches = re.findall(pattern, text)
    if len(matches) == 1:
        stamps[member] = matches[0]
    return stamps


# ------------------------------------------------------------------ the install guard
DLL_OPS = ("datablock_open_v1", "datablock_rows_v1")


def pair_problems(botplay: str | None = None, adapter: bytes | None = None, dll: bytes | None = None) -> list[str]:
    """Why Bot-Play's pinned pair (tools/botplay.py PAIR) cannot answer the native data tables; empty when it can.
    build.py --install of a pack whose tables are native refuses on any of these: the pair names this tree's adapter,
    which carries the botnav_op_v1 row; its DLL is on disk (this tree or the main checkout) and is the pinned bytes;
    it answers both datablock ops; and it names every member this codec writes (the glue's kMembers: a member it does
    not name answers "unknown member" and the gate stops the bots). The pair's reading is weaponblock's own, since one
    pair serves both, but the weapon table's ops are not asked here: a tables-native pack may be weapons-pack."""
    import weaponblock as wb
    bp = botplay if botplay is not None else (wb.ROOT / wb.PROVE_READS["botplay"]).read_text(encoding="utf-8", errors="replace")
    ad = adapter if adapter is not None else (wb.ROOT / wb.PROVE_READS["adapter"]).read_bytes()
    at = bp.find("PAIR = {")
    pair = dict((k, (s, h)) for k, s, h in wb.PAIR_ROW.findall(bp[at:at + 600])) if at >= 0 else {}
    if set(pair) != {"dll", "adapter"}:
        return ["tools/botplay.py has no PAIR of a dll and an adapter"]
    out = []
    asrc, ash = pair["adapter"]
    dsrc, dsh = pair["dll"]
    if asrc != wb.PROVE_READS["adapter"] or ash != wb.sha(ad):
        out.append(f"its adapter is {asrc} {ash[:12]}, not this tree's {wb.PROVE_READS['adapter']} {wb.sha(ad)[:12]}")
    if not wb.ADAPTER_ROW.search(ad.decode("utf-8", "replace")):
        out.append("this tree's adapter carries no botnav_op_v1 row")
    where = wb.pinned(dsrc) if dll is None else None
    body = dll if dll is not None else (where.read_bytes() if where is not None else None)
    if body is None:
        out.append(f"its DLL {dsrc} is not on disk (neither in this tree nor in the main checkout)")
        return out
    if wb.sha(body) != dsh:
        out.append(f"its DLL {Path(dsrc).name} hashes to {wb.sha(body)[:12]}, not the pinned {dsh[:12]}")
    missing = [op for op in DLL_OPS if op.encode() not in body]
    if missing:
        out.append(f"its DLL {Path(dsrc).name} does not answer {missing[0]} ({len(missing)} of {len(DLL_OPS)} ops missing)")
    unknown = [TABLES[t]["member"] for t in ORDER if TABLES[t]["member"].encode() + b"\0" not in body]
    if unknown:
        out.append(f"its DLL {Path(dsrc).name} names no member {unknown[0]} ({len(unknown)} of {len(ORDER)}): the gate would "
                   "stop the bots")
    return out


# ------------------------------------------------------------------ selftest
def selftest(src: Path) -> int:
    fails = 0

    def check(ok, what):
        nonlocal fails
        print(("PASS  " if ok else "FAIL  ") + what)
        fails += 0 if ok else 1

    def refuses(fn, what):
        try:
            fn()
        except ValueError as e:
            check(True, f"{what} refuses ({str(e)[:90]})")
            return
        check(False, f"{what} was NOT refused")

    import tempfile
    tmp = Path(tempfile.mkdtemp(prefix="datablock-"))
    try:
        stats = compact_tree(src, tmp / "staged")
        for t in ORDER:
            raw = (src / TABLES[t]["member"]).read_bytes()
            phys = (tmp / "staged" / TABLES[t]["member"]).read_bytes()
            check(restore_member(phys) == raw, f"{t}: {stats[t]['rows']} rows, the staged member restores exactly "
                                                f"({len(raw)} -> {len(phys)} bytes, stamp {stats[t]['stamp']})")
            check(newline_of(phys) == newline_of(raw), f"{t}: line endings kept ({newline_of(raw)!r})")
            check(not check_member(t, phys), f"{t}: the block reads back whole")
        g = staged_gate_stamps(tmp / "staged")
        check(g == {TABLES[t]["member"]: stats[t]["stamp"] for t in ORDER},
              "config and kit boot: each staged table has its separate checked stamp")
        # The owning generator is independent of the native table parser.
        import sys
        from dataclasses import asdict
        sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
        try:
            from codlab.games.iw5 import kitjobs
        finally:
            sys.path.pop(0)
        stage = tmp / "staged"
        block = parse_block((stage / TABLES["kit_jobs"]["member"]).read_text(encoding="utf-8"))
        original_jobs = (kitjobs.GENERAL,) + kitjobs.JOBS
        fallback = kitjobs.Job(-1, "")
        def expected_kit_row(job):
            fields = {"jobs": len(kitjobs.JOBS), "variations": kitjobs.VARIATIONS, **asdict(job)}
            fields.pop("index")
            return [("s", value) if isinstance(value, str) else
                    ("f", repr(value)) if isinstance(value, float) and not value.is_integer() else
                    ("i", str(int(value))) for value in fields.values()]
        typed = expected_kit_row(fallback)
        check(block["rows"] == [("jobs", expected_kit_row(job)) for job in original_jobs] + [("jobs", typed)],
              "kit jobs: every defined field, type and fallback matches the owning generator")
        bad_kit = (src / TABLES["kit_jobs"]["member"]).read_bytes().replace(b"j.hip = 1.25;", b"j.hip = 1.5;")
        changed, _ = compact_member("kit_jobs", bad_kit)
        old_rows = block["rows"]
        changed_rows = parse_block(changed.decode("utf-8"))["rows"]
        check([i for i, (a, b) in enumerate(zip(old_rows, changed_rows)) if a != b] == [4] and
              changed_rows[4][1][5] == ("f", "1.5"), "kit jobs: planted job value differs only at index 4")
        # the rows, as typed (the reference reader against the parse of the source)
        d = parse_block((tmp / "staged" / TABLES["diff"]["member"]).read_text(encoding="utf-8"))
        check(stats["diff"]["levels"] == ["easy", "medium", "hard", "unfair"] and
              sorted({s for s, _ in d["rows"] if s != "diff.levels"}) == sorted(stats["diff"]["levels"]), "diff: four levels, each with rows")
        c = parse_block((tmp / "staged" / TABLES["config"]["member"]).read_text(encoding="utf-8"))
        first = c["rows"][0]
        check(first == ("gate", [("s", "bots_main"), ("i", "1"), ("s", "bool"), ("s", "gate"), ("s", "_bot"), ("s", "none")]),
              f"config: the first row is bots_main, true as i:1 ({first})")
        # the menu (menu-shrink): plain rows in sections, every other statement kept written in order
        mstat = stats["menu"]
        mb = parse_block((tmp / "staged" / TABLES["menu"]["member"]).read_text(encoding="utf-8"))
        check(mb["rows"][0] == ("0", [("s", "p"), ("s", "lll"), ("s", "man_bots"), ("i", "0"), ("s", "Manage bots")]),
              f"menu: the first row is the Manage bots page ({mb['rows'][0]})")
        kick = [f for s, f in mb["rows"] if ("s", "bots_manage_fill_kick") in f]
        check(kick == [[("s", "t"), ("s", "lllldl"), ("s", "man_bots"), ("i", "7"), ("s", "Toggle auto bot kicking: "),
                        ("s", "bots_manage_fill_kick"), ("s", "bots_manage_fill_kick"),
                        ("s", "Kicking bots when bots_fill is exceeded: ")]],
              "menu: a toggle row keeps its dvar's read as d (getdvarint), every other value as written")
        mraw = (src / TABLES["menu"]["member"]).read_bytes()
        mphys = (tmp / "staged" / TABLES["menu"]["member"]).read_text(encoding="utf-8")
        check(mstat["sections"] == len({s for s, _ in mb["rows"] if not s.startswith(PRESS_PREFIX)}) and mstat["callbacks"] and
              all(f'case "{c}":' in mphys and f"f = ::{c};" in mphys for c in mstat["callbacks"]),
              f"menu: {mstat['own_rows']} rows in {mstat['sections']} sections, {mstat['kept_statements']} statements kept "
              f"written, callbacks {mstat['callbacks']} each in the stub's switch")
        # no "word ::name" in the stub: shorten.py's inverse reads the word as a file path (return ::x, 11-10)
        stub_region = mphys[mphys.index("// DATABLOCK-STUB BEGIN menu"):mphys.index(BEGIN_SOURCE)]
        check(not re.search(r"\b[A-Za-z_]\w*[ \t]+::", stub_region), "menu: no 'word ::name' in the stub, which the shortener's inverse misreads")
        mtext = mraw.decode("utf-8")
        a0, b0 = function_span(mtext, "addOptions()")
        mbody = mtext[a0:b0][mtext[a0:b0].index("{") + 1:mtext[a0:b0].rindex("}")]
        _, mex = parse_menu(mbody)
        wrapped = mbody.replace('\tself AddMenu( "man_bots", 0, "Add 1 bot", ::menu_request_roster, "add", 1 );',
                                '\tif ( true )\r\n\t{\r\n\tself AddMenu( "man_bots", 0, "Add 1 bot", ::menu_request_roster, "add", 1 );\r\n\t}', 1)
        check(wrapped != mbody, "menu: the wrapped-row control was written")
        wrows, wex = parse_menu(wrapped)
        check(len(wrows) == mstat["own_rows"] - 1 and
              ("text", 'self AddMenu( "man_bots", 0, "Add 1 bot", ::menu_request_roster, "add", 1 );', 1) in wex["_plan"],
              "menu: a row inside a brace block stays written, at its depth, and leaves the block")
        refuses(lambda: parse_menu(mbody.replace('\tself menu_page( "man_bots", 0, "Manage bots" );',
                                                 '\tif ( true ) { self menu_page( "man_bots", 0, "Manage bots" ); }', 1)),
                "menu: a brace on a line with code")
        refuses(lambda: parse_menu(mbody.replace("if ( !menu_session_live( self.bot_menu_build ) ) return;", "", 1)),
                "menu: a body without the session guard first")
        refuses(lambda: compact_member("menu", mraw + b"\r\nmenu_block_cb( name )\r\n{\r\n}\r\n"),
                "menu: a member that already defines a stub helper")
        check(mex["kept_statements"] >= 1 and all(p[0] in ("rows", "text") for p in mex["_plan"]), "menu: the plan has rows and kept text only")
        # the menu's presses (W9c): bot_persona's plain cases are rows of the SAME block, after addOptions' own
        press = [(s, f) for s, f in mb["rows"] if s.startswith(PRESS_PREFIX)]
        check(len(press) == mstat["press_rows"] and mb["rows"][:mstat["own_rows"]] == [r for r in mb["rows"] if r not in press]
              and len(mb["rows"]) == mstat["own_rows"] + mstat["press_rows"],
              f"press: {mstat['press_rows']} rows after the menu's own {mstat['own_rows']}, in one block and one stamp; "
              f"{len(mstat['press_kept'])} cases kept written ({', '.join(mstat['press_kept'])})")
        want = {"persona:mood": [("s", "f"), ("s", "bots_personality_mood"), ("s", "Moods follow the scoreline: "), ("s", "")],
                "persona:replychance": [("s", "c"), ("s", "bots_banter_reply_chance"), ("s", "Reply chance: "), ("s", "%"),
                                        ("i", "20"), ("i", "100"), ("i", "0")],
                "persona:grudgekills": [("s", "i"), ("s", "bots_antics_grudge_kills"), ("s", "Deaths before a grudge: "),
                                        ("s", ""), ("i", "1"), ("i", "6"), ("i", "1")]}
        got = {s: f for s, f in press if s in want}
        check(got == want, "press: a flag (f), a step of 20 (c) and a b++ (i), typed as written, suffix \"\" where none")
        pstub = mphys[mphys.index("// DATABLOCK-PART BEGIN press"):]
        pstub = pstub[:pstub.index(BEGIN_SOURCE)]
        check(all(f'case "{k}":' in pstub for k in mstat["press_kept"]) and 'case "mood":' not in pstub,
              "press: every kept case is written in the stub's switch, and a row's case is not")
        pa0, pb0 = function_span(mtext, PARTS["press"]["sig"])
        pbody = mtext[pa0:pb0][mtext[pa0:pb0].index("{") + 1:mtext[pa0:pb0].rindex("}")]
        prows, pex = parse_press(pbody)
        old_say = 'self iprintln( "Moods follow the scoreline: " + !b );'
        check(pbody.count(old_say) == 1, "press: the shape control's line is in the source once")
        srows, sex = parse_press(pbody.replace(old_say, 'self iprintln( "Moods follow the scoreline: " + b );', 1))
        check(len(srows) == len(prows) - 1 and "mood" in sex["kept"],
              "press: a flag that says b, not !b, is not of the shape and stays written")
        drop = pbody.index("break;", pbody.index('case "mood":'))
        refuses(lambda: parse_press(pbody[:drop] + pbody[drop + len("break;"):]), "press: a case that falls into the next")
        refuses(lambda: parse_press(pbody.replace(PRESS_GUARD, "", 1)), "press: a body without the callback guard")
        refuses(lambda: compact_member("menu", mraw + b"\r\nmenu_block_press( section, b )\r\n{\r\n}\r\n"),
                "press: a member that already defines the press helper")
        mphys_b = (tmp / "staged" / TABLES["menu"]["member"]).read_bytes()
        refuses(lambda: restore_member(mphys_b.replace(b'case "force":', b'case "forced":', 1)), "press: a part stub edited by hand")
        mrows = parse_block(mphys)["rows"]
        forged = block_text("menu", [r for r in mrows if r[0] != "persona:mood"], "\r\n").encode()
        mold = block_text("menu", mrows, "\r\n").encode()
        check(mphys_b.count(mold) == 1, "press: the forged-block control found the block")
        refuses(lambda: restore_member(mphys_b.replace(mold, forged, 1)), "press: a block restamped without one press row")
        refuses(lambda: restore_member(mphys_b.replace(b"// DATABLOCK-PART END press", b"// DATABLOCK-PART END prest", 1)),
                "press: a part region without its end")
        # the roster (W9c): build_personalities' archetypes and add_personality's defaults are rows of the leans block
        lstat = stats["leans"]
        lraw = (src / TABLES["leans"]["member"]).read_bytes()
        lphys_b = (tmp / "staged" / TABLES["leans"]["member"]).read_bytes()
        lb = parse_block(lphys_b.decode("utf-8"))
        own, dfl, ros = lb["rows"][:lstat["own_rows"]], [r for r in lb["rows"] if r[0] == "defaults"], [r for r in lb["rows"] if r[0] == "roster"]
        check(all(s == "-" for s, _ in own) and lb["rows"] == own + dfl + ros and len(dfl) == lstat["pdefaults_rows"]
              and len(ros) == lstat["roster_rows"] == lstat["roster_archetypes"] + lstat["roster_stores"],
              f"roster: leans' own {lstat['own_rows']} rows, then {len(dfl)} defaults, then {lstat['roster_archetypes']} "
              f"archetypes with {lstat['roster_stores']} fields, one block and one stamp")
        check(ros[0] == ("roster", [("s", "a"), ("s", "rusher"), ("s", "Rusher"), ("i", "11")]) and
              ros[1] == ("roster", [("s", "f"), ("s", "w_push"), ("i", "650")]) and
              ("roster", [("s", "f"), ("s", "reload_mult"), ("f", "0.55")]) in ros and
              ("roster", [("s", "f"), ("s", "intents"), ("s", "close,mobile")]) in ros and
              ("defaults", [("s", "quickscope"), ("i", "0")]) in dfl and ("defaults", [("s", "b_strafe"), ("i", "-1")]) in dfl,
              "roster: an archetype, an int, a float, a string, false as i:0 and -1, typed as the compiler types them")
        ltext = lraw.decode("utf-8")
        ra, rb = function_span(ltext, PARTS["roster"]["sig"])
        rbody = ltext[ra:rb][ltext[ra:rb].index("{") + 1:ltext[ra:rb].rindex("}")]
        da, dbb = function_span(ltext, PARTS["pdefaults"]["sig"])
        dbody = ltext[da:dbb][ltext[da:dbb].index("{") + 1:ltext[da:dbb].rindex("}")]
        keys = sorted({f[1][1] for _, f in ros if f[0] == ("s", "f")} | {f[0][1] for _, f in dfl})
        lphys = lphys_b.decode("utf-8")
        rstub = lphys[lphys.index("// DATABLOCK-PART BEGIN roster"):]
        rstub = rstub[:rstub.index(BEGIN_SOURCE)]
        setter = rstub[rstub.index("persona_block_set( p, k, v )"):]
        check(sorted(re.findall(r'case "([a-z_0-9]+)":', setter)) == keys and all(f"p.{k} = v;" in setter for k in keys),
              f"roster: the setter's switch has one case for each of the {len(keys)} field names the rows carry, and no other")
        last = 'level.bot_roster_ids = [];'
        check(rbody.count(last) == 1 and rbody.count('\tp.panic = 5;') == 1, "roster: the control lines are in the source once")
        refuses(lambda: parse_roster(rbody.replace('\tp.panic = 5;', '', 1).replace(last, last + '\r\n\tp.panic = 5;', 1)),
                "roster: a store after the run's end")
        refuses(lambda: parse_roster(rbody.replace('add_personality( "camper", "Camper", 9 );', 'add_personality( "camper", "Camper" );', 1)),
                "roster: an archetype with two arguments")
        refuses(lambda: parse_roster(rbody.replace('\tp.panic = 5;', '\tp.panic = getdvarint( "x" );', 1)),
                "roster: a store that is not a literal, inside the run")
        refuses(lambda: parse_roster(rbody.replace(last, last + '\r\n\tlevel.x = p;', 1)), "roster: p read after the run")
        refuses(lambda: parse_pdefaults(dbody.replace("p = spawnstruct();", "p = spawnstruct( );", 1)),
                "pdefaults: a body that does not open on p = spawnstruct();")
        refuses(lambda: parse_pdefaults(dbody.replace("level.bot_personalities[ id ] = p;", "level.bot_personalities[ id ] = p;\r\n\tp.late = 1;", 1)),
                "pdefaults: a literal store after the filing")
        refuses(lambda: compact_member("leans", lraw + b"\r\npersona_block_set( p, k, v )\r\n{\r\n}\r\n"),
                "roster: a member that already defines the setter")
        refuses(lambda: restore_member(lphys_b.replace(b'\t\tcase "w_push":', b'\t\tcase "w_pull":', 1)), "roster: a setter edited by hand")
        forged = block_text("leans", [r for r in lb["rows"] if r != ros[1]], "\r\n").encode()
        lold = block_text("leans", lb["rows"], "\r\n").encode()
        check(lphys_b.count(lold) == 1, "roster: the forged-block control found the block")
        refuses(lambda: restore_member(lphys_b.replace(lold, forged, 1)), "roster: a block restamped without one roster row")
        # refusals: each shape, and the restore's own guard
        cfg = (src / TABLES["config"]["member"]).read_bytes()
        refuses(lambda: compact_member("config", cfg.replace(b'"bots_foot_step_units", 24,', b'"bots_foot_step_units", 12 * 2,', 1),
                                       {"diff": "0" * 16, "leans": "0" * 16}), "config: a value that is not a literal")
        refuses(lambda: compact_member("config", cfg.replace(b'config_entry( "bots_main", true, "bool", "gate", "_bot", "none", context );',
                                                             b'config_entry( "bots_main", true, "bool", "gate", "_bot", context );', 1),
                                       {"diff": "0" * 16, "leans": "0" * 16}), "config: a call with five values")
        dif = (src / TABLES["diff"]["member"]).read_bytes()
        refuses(lambda: compact_member("diff", dif.replace(b'row.skill[ "aim_time" ] = 0.55;', b'row.skill[ "aim_time" ] = x;', 1)),
                "diff: a store of a variable")
        refuses(lambda: compact_member("diff", dif.replace(b"\trow.title = title;", b"\trow.title = title;\r\n\trow.extra = 1;", 1)),
                "diff: a head that is not the known one")
        lea = (src / TABLES["leans"]["member"]).read_bytes()
        refuses(lambda: compact_member("leans", lea.replace(b'add_name_lean( "ttv", "streamer,loudmouth", 20 );',
                                                            b'add_name_lean( "ttv", "streamer,loudmouth" );', 1)),
                "leans: a lean with two arguments")
        phys = bytearray((tmp / "staged" / TABLES["diff"]["member"]).read_bytes())
        k = bytes(phys).index(b"row\tmedium\ts:skill\ts:aim_time\t")
        j = bytes(phys).index(b"\r\n", k)
        bad = bytes(phys[:k]) + bytes(phys[k:j]).replace(b"f:", b"i:", 1) + bytes(phys[j:])
        refuses(lambda: restore_member(bad), "diff: a block whose row was retyped")
        bad2 = bytes(phys).replace(b"\ts:aim_time\t", b"\ts:aim_tim\t", 1)
        refuses(lambda: restore_member(bad2), "diff: a block whose key was changed")
        # a literal just under the midpoint of two floats with an odd mantissa below: strtod lands ON the midpoint
        # (doubles hold it), and float() of that ties to even, up; strtof rounds the decimal once, down
        from decimal import Decimal, getcontext
        getcontext().prec = 60
        lo = struct.unpack("<f", struct.pack("<I", 0x3F800001))[0]          # 1 + 2^-23, mantissa odd
        hi = struct.unpack("<f", struct.pack("<I", 0x3F800002))[0]
        tricky = str((Decimal(lo) + Decimal(hi)) / 2 - Decimal(2) ** -70)
        check(_strtof(tricky) != struct.pack("<f", float(tricky)), "the double-rounding control: its two roundings differ")
        refuses(lambda: literal(tricky), "a float whose single and double roundings differ")
        # a block retyped AND restamped: the stamp holds, the source comparison does not
        rows = rows_of("diff", restore_member(bytes(phys)))
        forged = [(s, [(t if (s, f[1][1]) != ("medium", "aim_time") or n != 2 else "i", v) for n, (t, v) in enumerate(f)]) for s, f in rows]
        old_block = block_text("diff", rows, "\r\n")
        bad3 = bytes(phys).replace(old_block.encode(), block_text("diff", forged, "\r\n").encode(), 1)
        check(bad3 != bytes(phys), "the forged block was written")
        refuses(lambda: restore_member(bad3), "diff: a block retyped and restamped")
        # a stub edited by hand, and the proof mutants: each builds and restores under its own switch only
        bad4 = bytes(phys).replace(b"cells[ r[ 0 ] ][ r[ 1 ] ] = r[ 2 ];", b"cells[ r[ 0 ] ][ r[ 1 ] ] = 0;", 1)
        refuses(lambda: restore_member(bad4), "diff: a stub edited by hand")
        import os
        for t in ORDER:
            os.environ["DATABLOCK_MUTANT"] = t
            try:
                mt = compact_tree(src, tmp / f"mutant-{t}")
                mphys = (tmp / f"mutant-{t}" / TABLES[t]["member"]).read_bytes()
                check(MUTANTS[t][1].encode() in mphys and mt[t]["stamp"] == stats[t]["stamp"],
                      f"{t}: the mutant builds, its block unchanged, its stub wrong in its one way")
            finally:
                del os.environ["DATABLOCK_MUTANT"]
            refuses(lambda: restore_member(mphys), f"{t}: the mutant stub without its switch")
        for p in PARTS:
            os.environ["DATABLOCK_MUTANT"] = p
            try:
                mt = compact_tree(src, tmp / f"mutant-{p}")
                pt = PARTS[p]["table"]
                mphys = (tmp / f"mutant-{p}" / TABLES[pt]["member"]).read_bytes()
                check(MUTANTS[p][1].encode() in mphys and mt[pt]["stamp"] == stats[pt]["stamp"],
                      f"{p}: the mutant builds, the {pt} block unchanged, its part stub wrong in its one way")
            finally:
                del os.environ["DATABLOCK_MUTANT"]
            refuses(lambda: restore_member(mphys), f"{p}: the mutant part stub without its switch")
        # the install guard, both ways: this tree's pair answers every member (when its DLL is on disk); a DLL missing a
        # member, or the ops, is named
        import weaponblock as wb
        real = pair_problems()
        dll_on_disk = not any("is not on disk" in p for p in real)
        if dll_on_disk:
            missing_kit = f"names no member {TABLES['kit_jobs']['member']} (1 of {len(ORDER)})"
            check(not real or (len(real) == 1 and missing_kit in real[0]),
                  f"the install guard: current pair answers all tables or refuses the new kit member ({real})")
        else:
            print(f"SKIP  the install guard on this tree's pair: {real}")
        good = b"\0".join([op.encode() for op in DLL_OPS] + [TABLES[t]["member"].encode() for t in ORDER]) + b"\0"
        check(not [p for p in pair_problems(dll=good) if "names no member" in p or "does not answer" in p],
              "the install guard: a DLL with both ops and every member passes them (its pinned-sha line aside)")
        lacks = good.replace(TABLES["leans"]["member"].encode() + b"\0", b"")
        check(any("names no member " + TABLES["leans"]["member"] in p for p in pair_problems(dll=lacks)),
              "the install guard: a DLL that names no leans member is refused, naming it")
        noops = good.replace(b"datablock_rows_v1\0", b"")
        check(any("does not answer datablock_rows_v1" in p for p in pair_problems(dll=noops)),
              "the install guard: a DLL without datablock_rows_v1 is refused")
        check(pair_problems(botplay="PAIR = {}") == ["tools/botplay.py has no PAIR of a dll and an adapter"],
              "the install guard: a Bot-Play without a PAIR is refused")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print(f"datablock selftest: {'OK' if not fails else str(fails) + ' FAILED'}")
    return 1 if fails else 0


def main(argv) -> int:
    if argv[:1] == ["--selftest"]:
        src = Path(argv[1]) if len(argv) > 1 else Path(__file__).resolve().parent.parent / "src"
        return selftest(src)
    if argv[:1] == ["compact"] and len(argv) == 3:
        print(json.dumps(compact_tree(argv[1], argv[2]), indent=1))
        return 0
    if argv[:1] == ["restore"] and len(argv) == 3:
        Path(argv[2]).write_bytes(restore_member(Path(argv[1]).read_bytes()))
        return 0
    if argv[:1] == ["rows"] and len(argv) == 2:
        b = parse_block(Path(argv[1]).read_text(encoding="utf-8"))
        print(f"member {b['member']} table {b['table']} stamp {b['stamp']} rows {len(b['rows'])}")
        for s, f in b["rows"]:
            print(s, " ".join(f"{t}:{v}" for t, v in f))
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
