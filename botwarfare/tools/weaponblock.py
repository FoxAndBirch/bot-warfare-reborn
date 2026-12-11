"""The weapon table's NATIVE codec: the member maps/mp/bots/_bot_weapondata.gsc as a small stub plus a data
block that botnav.dll reads, made from (and restoring exactly to) the logical table botcal writes.
(native weapon-table data block encoder/decoder for botnav.dll.)

    python botwarfare/tools/weaponblock.py --selftest [LOGICAL.gsc]
    python botwarfare/tools/weaponblock.py compact LOGICAL.gsc OUT.gsc
    python botwarfare/tools/weaponblock.py --prove [--mutants]   end-to-end contract proof: see prove()

The interface is weaponpack.py's, so codlab/botpack.py can carry a calibration through it as it carries
one through the operand codec: decoder_contract(), compact_source(raw) -> (physical, stats),
restore_source(physical) -> raw (exact, or refuses), compact_tree(src, dest) for build.py's staging.

THE PHYSICAL MEMBER, in this order:
  1. the logical table botcal wrote, whole, in ONE comment ("BOTCAL-LOGICAL 1" .. "BOTCAL-LOGICAL END"),
     every backslash doubled and every comment end written "*\\/". It comes first, so every reader that
     takes the first stamp, form line or row slice (botcal.read_stamp, read_form, count_rows; the Lab's
     table_status) reads the logical table unchanged. A comment compiles to nothing.
  2. the data block ("BOTCAL-DATA 1" .. "BOTCAL-DATA END"), in its own comment: what the DLL reads
     (tools/plugin/botnav_offload_weapondata.hpp).
  3. the stub: the six functions _bot_weaponcal calls, each answering through
     "weapondata_*_v1" ops by way of level.bot_builtins[ "botnav_op_v1" ], the adapter's generic native
     row. Its stamp literal is the logical table's, and it
     hands it to the DLL, which refuses a block whose stamp differs.
ONE ROW BOUND (18-number rows): ROW_MAX is bot_cal_row's whole argument
list. The stub's call is generated from it, compaction refuses a wider row, and check_member refuses when
botnav.dll's kMaxRowNumbers or weaponpack's widest bot_cal_row family says another number. Before it, the
stub passed 16 and silently dropped zoom and two-shot reach.
When the DLL cannot answer (none, not armed, the block missing, its contract or stamp wrong) the stub says
why once a level and answers as an empty table so every gun falls back to stock stats.
"""
from __future__ import annotations

import hashlib
import json
import re
import shutil
import struct
import sys
import tempfile
from pathlib import Path

CODEC = "weapondata-block-v1"
TABLE = "maps/mp/bots/_bot_weapondata.gsc"
DECLARATION = "weapon-block.json"
CONTRACT = 2                    # the block's contract; botnav_offload_weapondata.hpp kContract
BEGIN_LOGICAL = "/* BOTCAL-LOGICAL 1\n"
END_LOGICAL = "\nBOTCAL-LOGICAL END */\n"
# THE MEMBER'S CAP: the most bytes the shipped member may hold, and botnav.dll's reader cap
# (tools/plugin/botnav_offload_weapondata.hpp kMaxMemberBytes, which dll_cap() reads so the two cannot
# drift). Measured against a worst-case full table (43 guns x 12 attachments, every pair named in both
# orders, every number at 8 digits), which produced a 2,722,596-byte member that booted and loaded cleanly.
# 3 MiB leaves 15% headroom above that worst case while rejecting oversized tables the DLL would refuse.
MAX_MEMBER = 3 << 20
MAX_SOURCE = MAX_MEMBER        # the logical table sits inside the member, so it can never be larger
DLL_HEADER = Path(__file__).resolve().parents[2] / "tools" / "plugin" / "botnav_offload_weapondata.hpp"
WEAPONPACK = Path(__file__).resolve().parent / "weaponpack.py"
# A row's numbers: bot_cal_row's nine multipliers at least, its whole argument list at most (9, 16 recoil,
# 17 zoom, 18 two-shot reach). botnav_offload_weapondata.hpp kMinRowNumbers and kMaxRowNumbers.
ROW_MIN = 9
ROW_MAX = 18
ROW_ARGS = ", ".join(f"r[ {i} ]" for i in range(1, ROW_MAX + 1))


def need(ok, why):
    if not ok:
        raise ValueError("weaponblock: " + why)


def sha(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


# ------------------------------------------------------------------ the logical table, read
def _body(text: str, name: str) -> str:
    m = re.search(r"(?m)^" + re.escape(name) + r"\([^)]*\)\s*\{", text)
    if not m:
        return ""
    i, d = m.end(), 1
    while d:
        need(i < len(text), "unbalanced function " + name)
        d += {"{": 1, "}": -1}.get(text[i], 0)
        i += 1
    return text[m.end():i - 1]


def parse_logical(raw: bytes) -> dict:
    """The logical table's statements, in file order, as botcal.render writes them."""
    text = raw.decode("utf-8").replace("\r\n", "\n")
    out: dict = {}
    s = re.search(r'bot_weapondata_stamp\(\)\s*\{\s*return "([^"]*)";', text)
    need(s is not None, "the table has no stamp")
    out["stamp"] = s.group(1)
    need("*/" not in out["stamp"] and "\n" not in out["stamp"], "a stamp that cannot sit in a comment line")
    row = re.compile(r'\tt\[ "([^"]+)" \] = bot_cal_row\( ([^)]*) \);')
    out["rows"] = [(k, [x.strip() for x in v.split(",")]) for k, v in row.findall(_body(text, "bot_weapondata_table"))]
    out["atts"] = [(k, [x.strip() for x in v.split(",")]) for k, v in row.findall(_body(text, "bot_weapondata_attachments"))]
    out["excl"] = re.findall(r'bot_cal_exclude\( "([^"]+)", "([^"]+)" \);', _body(text, "bot_weapondata_exclusions"))
    for kind, mask_fn, prefix, row_fn, caller in (
            ("kick", "bot_weapondata_kickmask", "bot_weapondata_kick", "bot_weapondata_kickrow", "bot_weapondata_table"),
            ("time", "bot_weapondata_timemask", "bot_weapondata_time", "bot_weapondata_timerow", "bot_weapondata_times")):
        out[kind + "bits"] = [(tok, int(bit)) for tok, bit in re.findall(r'case "([^"]+)":\s*m = m \| (\d+);', _body(text, mask_fn))]
        chunks = []
        for n in re.findall(r"t = " + re.escape(prefix) + r"(\d+)\( tokens\[ 1 \], m \);", _body(text, caller)):
            fn = _body(text, f"{prefix}{n}")
            guns = []
            for gm in re.finditer(r'\tif \( name == "([^"]+)" \)\n\t\{\n(.*?)\n\t\tt\[ 0 \] = 0;', fn, re.S):
                ifs = [(int(a), int(b), [x.strip() for x in nums.split(",")]) for a, b, nums in
                       re.findall(r"if \( \( m & (\d+) \) == (\d+) \)\s*\{\s*return " + re.escape(row_fn) + r"\( ([^)]*) \);",
                                  gm.group(2))]
                need(ifs, "a gun block with no answer: " + gm.group(1))
                guns.append((gm.group(1), ifs))
            chunks.append(guns)
        out[kind + "chunks"] = chunks
    kd = re.findall(r"\td\[ (\d+) \] = ([^;]+);", _body(text, "bot_weapondata_killdist"))
    out["killdist"] = [v.strip() for _, v in kd]
    need(out["rows"] and out["killdist"], "the table has no rows or no kill distances")
    for kind in ("kick", "time"):
        for guns in out[kind + "chunks"]:
            for gun, ifs in guns:
                for _, _, nums in ifs:
                    for x in nums:
                        need(re.fullmatch(r"-?[0-9][0-9.e+\-]*", x) is not None, f"a {kind} number that is not a literal: {x}")
    return out


def block(p: dict, contract: int = CONTRACT) -> str:
    lines = ["BOTCAL-DATA 1", f"stamp {p['stamp']}", f"contract {contract}"]
    lines += [f"row {k} {' '.join(v)}" for k, v in p["rows"]]
    lines += [f"att {k} {' '.join(v)}" for k, v in p["atts"]]
    lines += [f"excl {a} {b}" for a, b in p["excl"]]
    for kind in ("kick", "time"):
        lines += [f"{kind}bit {t} {b}" for t, b in p[kind + "bits"]]
        for guns in p[kind + "chunks"]:
            for gun, ifs in guns:
                lines += [f"{kind} {gun} {mask} {want} {' '.join(nums)}" for mask, want, nums in ifs]
    lines.append("BOTCAL-DATA END")
    text = "/*\n" + "\n".join(lines) + "\n*/\n"
    need(text.count("*/") == 1, "a data block that would end its comment early")
    return text


# ------------------------------------------------------------------ the stub
STUB = r"""
#include maps\mp\bots\_bot_weaponcal;

/*
	THE STUB (weapondata-block-v1, contract 2). Every number is in the block above, read by botnav.dll
	(tools/plugin/botnav_weapondata_glue.inl); the logical table botcal wrote is the first comment, whole.
	One line a level says why the DLL could not answer, and the bots then fight every gun as stock.
*/
bot_weapondata_open()
{
	f = undefined;
	status = "no DLL";
	s = "";

	if ( isdefined( level.bot_wd_status ) )
	{
		return level.bot_wd_status == "ok";
	}

	if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
	{
		f = level.bot_builtins[ "botnav_op_v1" ];
		status = [[ f ]]( "weapondata_open_v1", bot_weapondata_stamp() );

		if ( !isdefined( status ) )
		{
			status = "no DLL";
		}
	}

	level.bot_wd_status = status;

	if ( status != "ok" )
	{
		s = "Bot Warfare: WEAPON TABLE NOT READ (" + status + "): every gun fights as stock this level";
		println( s );
		logprint( s + "\n" );
	}

	return status == "ok";
}

bot_weapondata_ask( op, arg )
{
	return [[ level.bot_builtins[ "botnav_op_v1" ] ]]( op, arg );
}

// Every row of one kind, as the generated table built them. A row shorter than the call leaves the rest
// undefined, as an omitted argument does.
bot_weapondata_rows( op )
{
	t = [];
	rows = undefined;
	r = undefined;

	if ( !bot_weapondata_open() )
	{
		return t;
	}

	rows = bot_weapondata_ask( op, "" );

	for ( i = 0; i < rows.size; i++ )
	{
		r = rows[ i ];
		t[ r[ 0 ] ] = bot_cal_row( @ROWARGS@ );
	}

	return t;
}

bot_weapondata_table( raw )
{
	t = [];

	if ( !isdefined( raw ) )
	{
		return bot_weapondata_rows( "weapondata_rows_v1" );
	}

	if ( bot_weapondata_open() )
	{
		return bot_weapondata_ask( "weapondata_kick_v1", raw );
	}

	t[ 0 ] = 0;
	return t;
}

bot_weapondata_times( raw )
{
	t = [];
	t[ 0 ] = 0;

	if ( !isdefined( raw ) || !bot_weapondata_open() )
	{
		return t;
	}

	return bot_weapondata_ask( "weapondata_times_v1", raw );
}

bot_weapondata_killdist()
{
	d = [];
@KILLDIST@	return d;
}

bot_weapondata_attachments()
{
	return bot_weapondata_rows( "weapondata_atts_v1" );
}

bot_weapondata_exclusions()
{
	e = undefined;

	if ( !bot_weapondata_open() )
	{
		return;
	}

	e = bot_weapondata_ask( "weapondata_excl_v1", "" );

	for ( i = 0; i < e.size; i++ )
	{
		bot_cal_exclude( e[ i ][ 0 ], e[ i ][ 1 ] );
	}
}

bot_weapondata_stamp()
{
	return "@STAMP@";
}
"""


def stub_template() -> str:
    """The stub with its row call made from ROW_MAX, before the table's own stamp and kill distances."""
    return STUB.replace("@ROWARGS@", ROW_ARGS)


def stub(p: dict) -> str:
    kd = "".join(f"\td[ {i} ] = {v};\n" for i, v in enumerate(p["killdist"]))
    return stub_template().replace("@KILLDIST@", kd).replace("@STAMP@", p["stamp"]).lstrip("\n")


# ------------------------------------------------------------------ the codec
def _escape(raw: bytes) -> str:
    text = raw.decode("utf-8")
    out = text.replace("\\", "\\\\").replace("*/", "*\\/")
    need("*/" not in out, "the logical table could not be put inside one comment")
    return out


def _unescape(text: str) -> bytes:
    out, i = [], 0
    while i < len(text):
        c = text[i]
        if c == "\\":
            need(i + 1 < len(text) and text[i + 1] in "\\/", "a bad escape in the logical comment")
            out.append(text[i + 1]); i += 2
            continue
        out.append(c); i += 1
    return "".join(out).encode("utf-8")


def decoder_contract(helper=None):
    need(helper is None, "this codec has no helper member")
    return {"codec": CODEC, "table": TABLE, "contract": CONTRACT, "logical": "escaped-comment-first-v1",
            "block": "botcal-data-1", "rows": [ROW_MIN, ROW_MAX], "stub_sha256": sha(stub_template().encode("utf-8"))}


def row_problems(p: dict) -> list[str]:
    """A profile or attachment row the stub and botnav.dll would not carry whole: too few or too many numbers for
    bot_cal_row, or a word that is not a number literal (the DLL refuses the whole table for either)."""
    out = []
    for kind, rows in (("row", p["rows"]), ("attachment row", p["atts"])):
        for k, v in rows:
            if not ROW_MIN <= len(v) <= ROW_MAX:
                out.append(f"the {kind} {k} has {len(v)} numbers; the stub and botnav.dll carry {ROW_MIN} to {ROW_MAX} "
                           f"(weaponblock.ROW_MAX)")
            bad = [x for x in v if re.fullmatch(r"-?[0-9][0-9.e+\-]*", x) is None]
            if bad:
                out.append(f"the {kind} {k} holds words that are not number literals: {bad[:3]}")
    return out


def compact_source(raw, contract=None):
    need(contract is None or contract == decoder_contract(), "unknown codec contract")
    need(isinstance(raw, bytes) and 0 < len(raw) <= MAX_SOURCE, "source bounds")
    need(BEGIN_LOGICAL.strip() not in raw.decode("utf-8", "replace"), "the table already holds a logical comment")
    p = parse_logical(raw)
    rp = row_problems(p)
    need(not rp, "; ".join(rp[:3]))
    physical = (BEGIN_LOGICAL + _escape(raw) + END_LOGICAL + block(p) + stub(p)).encode("utf-8")
    need(size_problem(len(physical)) is None, str(size_problem(len(physical))))
    stats = {"codec": CODEC, "source_sha256": sha(raw), "staged_sha256": sha(physical), "source_bytes": len(raw),
             "staged_bytes": len(physical), "rows": len(p["rows"]), "atts": len(p["atts"]), "excl": len(p["excl"]),
             "kick_answers": sum(len(ifs) for g in p["kickchunks"] for _, ifs in g),
             "time_answers": sum(len(ifs) for g in p["timechunks"] for _, ifs in g), "stamp": p["stamp"]}
    return physical, stats


def restore_source(physical, contract=None):
    need(contract is None or contract == decoder_contract(), "unknown codec contract")
    need(isinstance(physical, bytes), "physical bytes")
    text = physical.decode("utf-8")
    need(text.startswith(BEGIN_LOGICAL) and text.count(END_LOGICAL) == 1, "no logical comment first")
    raw = _unescape(text[len(BEGIN_LOGICAL):text.index(END_LOGICAL)])
    again, _ = compact_source(raw, contract)
    need(again == physical, "the stub and block are not this logical table's; refusing")
    return raw


def compact_tree(src, dest):
    """build.py's staging: a copy of `src` whose table member is the native form, and the declaration."""
    src, dest = Path(src), Path(dest)
    need(not dest.exists(), "destination exists")
    raw = (src / TABLE).read_bytes()
    physical, stats = compact_source(raw)
    shutil.copytree(src, dest)
    (dest / TABLE).write_bytes(physical)
    (dest / DECLARATION).write_text(json.dumps(decoder_contract(), sort_keys=True, indent=1) + "\n",
                                    encoding="utf-8", newline="\n")
    need(restore_source((dest / TABLE).read_bytes()) == raw, "the staged table does not restore")
    return stats


def size_problem(n: int) -> str | None:
    """Why a member of n bytes cannot ship, or None."""
    if n > MAX_MEMBER:
        return f"the native member is {n:,} bytes, over the {MAX_MEMBER:,} botnav.dll reads (weaponblock.MAX_MEMBER)"
    return None


def dll_cap(header: Path | None = None) -> int | None:
    """botnav.dll's reader cap as its source states it (kMaxMemberBytes = Nu << S;), or None without the source.
    The paths default to DLL_HEADER and WEAPONPACK as they stand at the call, so the proof can point them elsewhere."""
    header = DLL_HEADER if header is None else header
    try:
        text = Path(header).read_text(encoding="utf-8")
    except OSError:
        return None
    m = re.search(r"constexpr std::size_t kMaxMemberBytes = (\d+)u << (\d+);", text)
    need(m is not None, f"{header}: no kMaxMemberBytes the build can read")
    return int(m.group(1)) << int(m.group(2))


def dll_rows(header: Path | None = None) -> tuple[int, int] | None:
    """botnav.dll's row bounds as its source states them (kMinRowNumbers, kMaxRowNumbers), or None without it."""
    header = DLL_HEADER if header is None else header
    try:
        text = Path(header).read_text(encoding="utf-8")
    except OSError:
        return None
    lo = re.search(r"constexpr std::size_t kMinRowNumbers = (\d+);", text)
    hi = re.search(r"constexpr std::size_t kMaxRowNumbers = (\d+);", text)
    need(lo is not None and hi is not None, f"{header}: no kMinRowNumbers and kMaxRowNumbers the build can read")
    return int(lo.group(1)), int(hi.group(1))


def pack_rows(path: Path | None = None) -> int | None:
    """The widest bot_cal_row family the operand codec knows (weaponpack.FAMILIES), or None without it."""
    path = WEAPONPACK if path is None else path
    try:
        text = Path(path).read_text(encoding="utf-8")
    except OSError:
        return None
    m = re.search(r'"bot_cal_row": \(\{([^}]*)\}', text)
    need(m is not None, f"{path}: no bot_cal_row family the build can read")
    return max(int(x) for x in re.findall(r"(\d+)\s*:", m.group(1)))


def bound_problems() -> list[str]:
    """ONE ROW BOUND: the stub, botnav.dll and the operand codec must name the same widest row. A side whose source
    is not there is a problem too: the build checks the tree it ships, and that tree has all three."""
    out = []
    dll, pack = dll_rows(), pack_rows()
    if dll is None:
        out.append(f"the build cannot read botnav.dll's row bound ({DLL_HEADER.name} is not beside it)")
    elif dll != (ROW_MIN, ROW_MAX):
        out.append(f"botnav.dll carries rows of {dll[0]} to {dll[1]} numbers but the stub passes {ROW_MIN} to "
                   f"{ROW_MAX} (weaponblock.ROW_MAX): one bound, two numbers")
    if pack is None:
        out.append(f"the build cannot read the operand codec's row families ({WEAPONPACK.name} is not beside it)")
    elif pack != ROW_MAX:
        out.append(f"the operand codec's widest bot_cal_row is {pack} numbers but the stub passes {ROW_MAX} "
                   f"(weaponblock.ROW_MAX): one bound, two numbers")
    return out


def check_member(member: bytes) -> list[str]:
    """Verify the final staged member survives all passes and stays within the cap the DLL
    reads, the stub, the DLL and the operand codec share one row bound, the member carries the block, the block's
    stamp is the stub's, and it restores to a logical table that makes it again."""
    problems = []
    if size_problem(len(member)):
        problems.append(size_problem(len(member)))
    cap = dll_cap()
    if cap is None:
        problems.append(f"the build cannot read botnav.dll's member cap ({DLL_HEADER.name} is not beside it)")
    elif cap != MAX_MEMBER:
        problems.append(f"botnav.dll reads at most {cap:,} bytes but the build allows {MAX_MEMBER:,}: one cap, two numbers")
    problems += bound_problems()
    text = member.decode("utf-8", "replace")
    # the stub and the block come after the logical comment, which holds the logical table's own functions
    if END_LOGICAL in text:
        text = text[text.index(END_LOGICAL) + len(END_LOGICAL):]
    stub_stamp = re.findall(r'^bot_weapondata_stamp\(\)\s*\{\s*return "([^"]*)";', text, re.M)
    block_stamp = re.findall(r"^stamp (.*)$", text[text.find("BOTCAL-DATA 1"):] if "BOTCAL-DATA 1" in text else "", re.M)
    if "BOTCAL-DATA 1" not in text:
        problems.append("the table member has no data block")
    if len(stub_stamp) != 1:
        problems.append("the stub's stamp function is not there exactly once")
    if block_stamp[:1] != stub_stamp[:1]:
        problems.append(f"the block's stamp {block_stamp[:1]} is not the stub's {stub_stamp[:1]}")
    if not problems:
        try:
            restore_source(member)
        except (ValueError, UnicodeError) as exc:
            problems.append(str(exc))
    return problems


# ------------------------------------------------------------------ the landing's proof
# SELF-PROOF: one command, run on whatever tree it sits in, that FAILS if the
# native weapon table is wrong anywhere it reaches. Each check prints its operands, not only its verdict.
#     python botwarfare/tools/weaponblock.py --prove             the tree, nine checks
#     python botwarfare/tools/weaponblock.py --prove --mutants   and each check broken once: exactly it must fail
ROOT = Path(__file__).resolve().parents[2]
#: every file the proof reads, by a short key; a mutant hands in other bytes for any of them
PROVE_READS = {
    "table": "botwarfare/src/" + TABLE,
    "weaponblock": "botwarfare/tools/weaponblock.py",
    "weaponpack": "botwarfare/tools/weaponpack.py",
    "build": "botwarfare/build.py",
    "hpp": "tools/plugin/botnav_offload_weapondata.hpp",
    "host": "tools/plugin/botnav_weapondata_host.cpp",
    "glue": "tools/plugin/botnav_weapondata_glue.inl",
    "plugin": "tools/plugin/botnav_plugin.cpp",
    "trace": "tools/plugin/iw5_trace_glue.inl",
    "reference": "tools/plugin/weapondata_block.py",
    "buildhost": "tools/plugin/buildhost.py",
    "adapter": "tools/plugin/botnav_adapter.gsc",
    "botplay": "tools/botplay.py",
    "botpack": "codlab/botpack.py",
    "jobs": "tools/agentlab/weapontable_jobs.py",
    "freeze": "tools/agentlab/freeze.py",
    "queue": "tools/agentlab/queue.py",
}
PROVE_CHECKS = ("member", "reader", "hook", "adapter", "bot-play", "default", "lab", "status", "queue")
OPS = ("weapondata_open_v1", "weapondata_rows_v1", "weapondata_atts_v1", "weapondata_excl_v1",
       "weapondata_kick_v1", "weapondata_times_v1")
ADAPTER_ROW = re.compile(r'level\.bot_builtins\[ "botnav_op_v1" \] = ::(\w+);')
STUB_CALL = 'level.bot_builtins[ "botnav_op_v1" ]'
PAIR_ROW = re.compile(r'"(dll|adapter)": \{"source": "([^"]+)",\s*"sha256": "([0-9a-f]{64})"\}')
GENERATION_ADAPTER = re.compile(r'if profile == navbake_profile\.PROFILE:(?:\s*#[^\n]*)*\s*expected = \{"plugins/botnav\.dll": '
                                r'"[0-9a-f]{64}",\s*"storage/iw5/scripts/mp/botnav_adapter\.gsc": "([0-9a-f]{64})"\}')


def pinned(rel: str) -> Path | None:
    """A pinned file (tools/plugin/pinned/...) by its path in the tree, else in this repository's main checkout.
    Pins are built and kept there and are not in git, so a fresh worktree (the landing's $T) has none of its own.
    Every caller checks the bytes against the sha the tree pins, so where they were read from cannot change a
    verdict."""
    import subprocess
    if (ROOT / rel).is_file():
        return ROOT / rel
    r = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], cwd=ROOT,
                       capture_output=True, text=True)
    main = Path(r.stdout.strip()).parent if r.returncode == 0 and r.stdout.strip() else None
    return main / rel if main is not None and (main / rel).is_file() else None


def pair_problems(botplay: str | None = None, adapter: bytes | None = None, dll: bytes | None = None) -> list[str]:
    """Why Bot-Play's pinned pair (tools/botplay.py PAIR) cannot answer the native table; empty when it can. Its
    adapter must be this tree's adapter, carrying the botnav_op_v1 row, and its DLL must be on disk, be the pinned
    bytes, and answer every weapondata op. build.py --install of a native pack refuses on any of these."""
    bp = botplay if botplay is not None else (ROOT / PROVE_READS["botplay"]).read_text(encoding="utf-8", errors="replace")
    ad = adapter if adapter is not None else (ROOT / PROVE_READS["adapter"]).read_bytes()
    at = bp.find("PAIR = {")
    pair = dict((k, (s, h)) for k, s, h in PAIR_ROW.findall(bp[at:at + 600])) if at >= 0 else {}
    if set(pair) != {"dll", "adapter"}:
        return ["tools/botplay.py has no PAIR of a dll and an adapter"]
    out = []
    asrc, ash = pair["adapter"]
    dsrc, dsh = pair["dll"]
    if asrc != PROVE_READS["adapter"] or ash != sha(ad):
        out.append(f"its adapter is {asrc} {ash[:12]}, not this tree's {PROVE_READS['adapter']} {sha(ad)[:12]}")
    if not ADAPTER_ROW.search(ad.decode("utf-8", "replace")):
        out.append("this tree's adapter carries no botnav_op_v1 row")
    where = pinned(dsrc) if dll is None else None
    body = dll if dll is not None else (where.read_bytes() if where is not None else None)
    if body is None:
        out.append(f"its DLL {dsrc} is not on disk (neither in this tree nor in the main checkout)")
    else:
        if sha(body) != dsh:
            out.append(f"its DLL {Path(dsrc).name} hashes to {sha(body)[:12]}, not the pinned {dsh[:12]}")
        missing = [op for op in OPS if op.encode() not in body]
        if missing:
            out.append(f"its DLL {Path(dsrc).name} does not answer {missing[0]} ({len(missing)} of {len(OPS)} ops missing)")
    return out


def _module(name: str, raw: bytes, path: Path):
    """A module from these bytes, as if it were the file at `path` (its own imports resolve beside it)."""
    import types
    module = types.ModuleType(name)
    module.__file__ = str(path)
    exec(compile(raw, str(path), "exec"), module.__dict__)
    return module


def _toolchain(buildhost: str) -> tuple[Path, dict]:
    """cl.exe and its environment, by tools/plugin/buildhost.py's own constants: that file builds when it is
    imported, so it is read, never imported."""
    import os
    def const(pattern):
        m = re.search(pattern, buildhost)
        need(m is not None, f"buildhost.py has no {pattern}")
        return m.group(1)
    vs = Path(const(r'VS = Path\(r"([^"]+)"\)'))
    msvc = vs / "VC" / "Tools" / "MSVC" / const(r'MSVC = VS / "VC" / "Tools" / "MSVC" / "([0-9.]+)"')
    sdk, ver = Path(const(r'SDK = Path\(r"([^"]+)"\)')), const(r'VER = "([0-9.]+)"')
    env = dict(os.environ)
    env["INCLUDE"] = ";".join(str(p) for p in (msvc / "include", sdk / "Include" / ver / "ucrt",
                                               sdk / "Include" / ver / "um", sdk / "Include" / ver / "shared"))
    env["LIB"] = ";".join(str(p) for p in (msvc / "lib" / "x86", sdk / "Lib" / ver / "ucrt" / "x86",
                                           sdk / "Lib" / ver / "um" / "x86"))
    cl = msvc / "bin" / "HostX64" / "x86" / "cl.exe"
    env["PATH"] = str(cl.parent) + ";" + env.get("PATH", "")
    return cl, env


_HOSTS: dict[str, Path] = {}
_HOST_DIR: list[Path] = []      # one folder for the process's hosts: a prove() call's own folder goes with it


def _host(hpp: bytes, source: bytes, buildhost: str) -> Path:
    """The reader's host, compiled from these bytes of botnav_offload_weapondata.hpp and its host source, once a
    process for each pair of sources (the mutants compile only the bound mutant again)."""
    import atexit
    import subprocess
    key = sha(hpp + b"\0" + source)
    if key in _HOSTS and _HOSTS[key].is_file():
        return _HOSTS[key]
    if not _HOST_DIR:
        _HOST_DIR.append(Path(tempfile.mkdtemp(prefix="weaponblock-hosts-")))
        atexit.register(shutil.rmtree, _HOST_DIR[0], True)
    d = _HOST_DIR[0] / ("host-" + key[:12])
    d.mkdir(exist_ok=True)
    (d / "botnav_offload_weapondata.hpp").write_bytes(hpp)
    (d / "botnav_weapondata_host.cpp").write_bytes(source)
    cl, env = _toolchain(buildhost)
    need(cl.is_file(), f"no compiler at {cl}")
    exe = d / "botnav_weapondata_host.exe"
    r = subprocess.run([str(cl), "/nologo", "/std:c++20", "/EHsc", "/MT", "/W3", "botnav_weapondata_host.cpp",
                        f"/Fo{d}\\", f"/Fe{exe}", "/link", "/MACHINE:X86"], cwd=d, env=env, capture_output=True, text=True)
    need(r.returncode == 0 and exe.is_file(), "the reader's host does not compile: " + (r.stdout + r.stderr)[-300:])
    _HOSTS[key] = exe
    return exe


class _Project:
    game = "iw5"

    def __init__(self, mod_id, version):
        self.mod_id, self.base_version = mod_id, version


class _App:
    """What botcal.table_status asks of the Weapon Lab: the open project and its unsaved count."""
    def __init__(self, mod_id, version):
        self.project = _Project(mod_id, version)

    def diff_against_stock(self, scope="session"):
        return {"count": 0}


def prove(swap: dict | None = None, edit=None, quiet: bool = False) -> list[str]:
    """Every check, on this tree's files (or `swap`'s bytes for some of them); the names of the checks that FAIL.
    `edit`, if given, changes the staged member before the Weapon Lab's two checks read it."""
    import contextlib
    import io
    import zipfile
    global DLL_HEADER, WEAPONPACK
    swap = swap or {}
    failed: list[str] = []

    def read(key: str) -> bytes:
        if key in swap:
            return swap[key]
        return (ROOT / PROVE_READS[key]).read_bytes()

    def text(key: str) -> str:
        return read(key).decode("utf-8", "replace")

    def say(name: str, ok: bool, detail: str):
        if not ok:
            failed.append(name)
        if not quiet:
            print(f"{'PASS' if ok else 'FAIL'}  {name:<9} {detail}")

    work = Path(tempfile.mkdtemp(prefix="weaponblock-prove-"))
    raw = read("table")
    physical = b""
    try:
        # 1. THE MEMBER: the tree's table compacts, restores byte for byte, and passes the build's final check with
        # this tree's DLL source and operand codec (one cap, one row bound, the block, the stub's stamp)
        try:
            physical, stats = compact_source(raw)
            (work / "hpp").write_bytes(read("hpp"))
            (work / "weaponpack.py").write_bytes(read("weaponpack"))
            keep = DLL_HEADER, WEAPONPACK
            DLL_HEADER, WEAPONPACK = work / "hpp", work / "weaponpack.py"
            try:
                problems = check_member(physical)
            finally:
                DLL_HEADER, WEAPONPACK = keep
            restores = restore_source(physical) == raw
            say("member", restores and not problems,
                f"{stats['rows']} rows, {stats['staged_bytes']:,} bytes, stamp [{stats['stamp']}], restores {restores}, "
                f"problems {problems}")
        except (ValueError, OSError) as exc:
            say("member", False, f"refused: {exc}")
        # 2. THE READER: botnav.dll's reader, compiled from this tree, answers every held name as the legacy GSC
        # does (weapondata_block.py's literal emulation), and its controls and the row bound hold
        try:
            exe = _host(read("hpp"), read("host"), text("buildhost"))
            (work / "legacy.gsc").write_bytes(raw)
            ref = _module("_prove_wdblock", read("reference"), ROOT / PROVE_READS["reference"])
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                rc = ref.selftest(str(exe), work / "legacy.gsc")
            say("reader", rc == 0, " | ".join(l.strip() for l in out.getvalue().splitlines() if l.strip()))
        except (ValueError, OSError, AssertionError) as exc:
            say("reader", False, f"refused: {exc}")
        # 3. THE HOOK in the DLL's source: the reader at global scope, its glue after the polygon glue (whose
        # Scr_AddFloat it calls), the dispatch first in trace_dispatch_body, the member it reads the table's
        plugin, trace, glue = text("plugin"), text("trace"), text("glue")
        inc_h = '#include "botnav_offload_weapondata.hpp"' in plugin
        poly, mine = plugin.find('#include "botnav_poly_glue.inl"'), plugin.find('#include "botnav_weapondata_glue.inl"')
        body = trace[trace.find("void trace_dispatch_body(const std::string& op) {"):]
        hook = body.find("if(trace_weapondata_dispatch(op))return;")
        ctx = body.find("const auto c=trace_context();")
        decl = trace.find("bool trace_weapondata_dispatch(const std::string& op);")
        member = re.search(r'constexpr const char\* kMember = "([^"]+)";', glue)
        ok = inc_h and 0 <= poly < mine and 0 <= hook < ctx and 0 <= decl < trace.find("void trace_dispatch_body(const std::string& op) {") \
            and member is not None and member.group(1) == TABLE
        say("hook", ok, f"reader included {inc_h}; glue after the polygon glue {0 <= poly < mine}; dispatch before the "
            f"context {0 <= hook < ctx}; declared first {decl >= 0}; member {member.group(1) if member else None}")
        # 4. THE ADAPTER'S ROW, which the stub calls, forwards to botnav_flood_next; the generation profile's pinned
        # adapter (queue.py, navbake_profile) is this adapter
        adapter_raw = read("adapter")
        adapter = adapter_raw.decode("utf-8", "replace")
        row = ADAPTER_ROW.search(adapter)
        fn = row and re.search(r"(?m)^" + re.escape(row.group(1)) + r"\( op, a, b, c \)\s*\{\s*return botnav_flood_next\( op, a, b, c \);",
                               adapter)
        calls = STUB_CALL in physical.decode("utf-8", "replace")
        gen = GENERATION_ADAPTER.search(text("queue"))
        gen_ok = gen is not None and gen.group(1) == sha(adapter_raw)
        say("adapter", bool(row and fn and calls and gen_ok),
            f"row {row.group(0) if row else None}; forwards {bool(fn)}; the stub calls it {calls}; adapter sha256 "
            f"{sha(adapter_raw)[:12]}, generation pins {gen.group(1)[:12] if gen else None}")
        # 5. PINNED PLUGIN PAIR: verify the adapter matches this tree, the DLL is on disk with the
        # pinned bytes, and it answers every weapondata op
        bp = text("botplay")
        problems = pair_problems(bp, adapter_raw, swap.get("pair_dll"))
        at = bp.find("PAIR = {")
        pair = dict((k, (s, h)) for k, s, h in PAIR_ROW.findall(bp[at:at + 600])) if at >= 0 else {}
        say("bot-play", not problems,
            f"PAIR dll {Path(pair['dll'][0]).name if 'dll' in pair else None}, adapter "
            f"{pair['adapter'][1][:12] if 'adapter' in pair else None}; problems {problems}")
        # 6. THE SHIPPED DEFAULT, asked of build.py itself (its module, not its text)
        try:
            build = _module("_prove_build", read("build"), ROOT / PROVE_READS["build"])
            got = (build.shipped_weapons(True, None), build.shipped_weapons(False, None), build.shipped_weapons(True, "pack"))
            say("default", got == ("native", "pack", "pack"), f"--shorten {got[0]}, ordinary {got[1]}, --shorten --weapons pack {got[2]}")
        except Exception as exc:  # noqa: BLE001 - a build.py that cannot answer is the failure being proved
            say("default", False, f"build.py cannot say: {exc!r}"[:300])
        # 7. THE WEAPON LAB'S READBACK: botpack's reviewed codec is this codec, and a pack carrying the native member
        # gives the calibration its logical table back and takes a new one, byte for byte
        member_bytes = edit(physical) if edit else physical
        pinned = re.search(r'BLOCK_CODEC_SHA256 = "([0-9a-f]{64})"', text("botpack"))
        codec_ok = pinned is not None and pinned.group(1) == sha(read("weaponblock"))
        lab_detail = f"botpack pins {pinned.group(1)[:12] if pinned else None}, the codec is {sha(read('weaponblock'))[:12]}"
        lab_ok = False
        if codec_ok and "botpack" not in swap and "weaponblock" not in swap:
            try:
                sys.path.insert(0, str(ROOT))
                from codlab import botpack
                iwd = work / "pack.iwd"
                with zipfile.ZipFile(iwd, "w") as z:
                    z.writestr(TABLE, member_bytes)
                    z.writestr(DECLARATION, json.dumps(decoder_contract(), sort_keys=True, indent=1) + "\n")
                pack = botpack.read_pack(iwd)
                same = botpack.prepare_calibration(pack, raw, ROOT / "botwarfare")
                # a calibration of the next saved version: the same table under its stamp's version plus one
                stamp = parse_logical(raw)["stamp"]
                bumped = re.sub(r" v(\d+) ", lambda m: f" v{int(m.group(1)) + 1} ", stamp, count=1)
                newer = raw.replace(stamp.encode(), bumped.encode())
                moved = botpack.prepare_calibration(pack, newer, ROOT / "botwarfare")
                lab_ok = (same.old_logical == raw and restore_source(same.physical) == raw and
                          moved.old_logical == raw and restore_source(moved.physical) == newer and newer != raw)
                lab_detail += (f"; the pack gives back its table {same.old_logical == raw}, a new table restores "
                               f"{restore_source(moved.physical) == newer}")
            except Exception as exc:  # noqa: BLE001 - botpack's refusal is the reading
                lab_detail += f"; botpack refused: {exc}"[:300]
        say("lab", lab_ok, lab_detail)
        # 8. TABLE_STATUS on the native member reads what it reads on the logical table, for the open mod, a newer
        # version of it and another mod: ok, stale, foreign (the Lab keeps calibrating bots after the flip)
        try:
            sys.path.insert(0, str(ROOT))
            from codlab.games.iw5 import botcal
            (work / "native.gsc").write_bytes(member_bytes)
            (work / "logical.gsc").write_bytes(raw)
            parts = botcal.parse_stamp(botcal.read_stamp(raw))
            seen, want = [], ["ok", "stale", "foreign"]
            same_info = True
            for app in (_App(parts["mod"], parts["version"]), _App(parts["mod"], parts["version"] + 1),
                        _App(parts["mod"] + "-other", parts["version"])):
                a = botcal.table_status(app, out=work / "native.gsc")
                b = botcal.table_status(app, out=work / "logical.gsc")
                seen.append(a["state"])
                same_info &= all(a[k] == b[k] for k in ("state", "stamp", "rows", "form", "zoomRows", "twoShotRows"))
            say("status", seen == want and same_info,
                f"native member reads {seen} (wanted {want}); the same as the logical table {same_info}")
        except Exception as exc:  # noqa: BLE001
            say("status", False, f"table_status could not read it: {exc!r}"[:300])
        # 9. THE QUEUE: every job says which table it ran and a run that fell back is INVALID (weapontable_jobs.py's
        # own selftest, both ways); freeze resolves through it and score_job judges through it
        try:
            jobs = _module("_prove_wtjobs", read("jobs"), ROOT / PROVE_READS["jobs"])
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                rc = jobs.selftest()
            wired_f = "weapontable_jobs.resolve(" in text("freeze")
            wired_q = "weapontable_jobs.judge(" in text("queue")
            say("queue", rc == 0 and wired_f and wired_q,
                f"{out.getvalue().strip().splitlines()[0] if out.getvalue().strip() else 'no selftest line'}; "
                f"freeze resolves through it {wired_f}; score_job judges through it {wired_q}")
        except Exception as exc:  # noqa: BLE001
            say("queue", False, f"weapontable_jobs could not run: {exc!r}"[:300])
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return failed


def prove_mutants(base: dict | None = None, old_dll: bytes | None = None) -> int:
    """Each check broken once, by one changed input: it, and only what it reaches, must fail. A proof that cannot
    fail proves nothing (every canary needs both known-good and known-bad inputs). `base` is a swap
    every mutant sits on (a stack's files read from elsewhere); `old_dll` the bytes of a DLL from before the hunk
    (by default an older pinned DLL predating the native weapondata ops)."""
    base = dict(base or {})
    old_path = "tools/plugin/pinned/botnav-e08f9dff2590.dll"
    if old_dll is None and pinned(old_path) is not None:
        old_dll = pinned(old_path).read_bytes()

    def raw(key):
        return base[key] if key in base else (ROOT / PROVE_READS[key]).read_bytes()

    def sub(key, old, new):
        data = raw(key)
        need(data.count(old) >= 1, f"the mutant for {key} found no {old[:60]!r}")
        return {**base, key: data.replace(old, new, 1)}

    def glue_first():
        data = raw("plugin")
        line = re.search(rb'(?m)^#include "botnav_weapondata_glue\.inl"[^\n]*\n', data)
        need(line is not None and b'#include "botnav_poly_glue.inl"' in data, "the mutant for plugin found no includes")
        data = data.replace(line.group(0), b"", 1)
        return {**base, "plugin": data.replace(b'#include "botnav_poly_glue.inl"',
                                               line.group(0) + b'#include "botnav_poly_glue.inl"', 1)}

    def old_pair():
        if old_dll is None:
            return None
        bp = raw("botplay").decode("utf-8")
        at = bp.index("PAIR = {")
        dsrc, dsh = next((s, h) for k, s, h in PAIR_ROW.findall(bp[at:at + 600]) if k == "dll")
        bp = bp.replace(dsrc, old_path, 1).replace(dsh, sha(old_dll), 1)
        return {**base, "botplay": bp.encode("utf-8"), "pair_dll": old_dll}

    def drop_rows(member: bytes) -> bytes:
        rows = re.findall(rb'\tt\[ "[^"]+" \] = bot_cal_row\([^\n]*\n', member[:member.find(END_LOGICAL.encode())])
        cut = b"".join(rows[:3])
        return member.replace(cut, b"", 1) if len(rows) >= 3 and cut in member else member[:-40]

    adapter_sha = sha(raw("adapter")).encode()
    old_adapter = b"4fd58449319d8a9b2a6847f32cbc56d88c4fd2906caf77f934ba4568efbeab8f"
    mutants = [
        ("the dispatch line taken out", sub("trace", b"    if(trace_weapondata_dispatch(op))return;", b"    "), None, {"hook"}),
        ("the glue included before the polygon glue", glue_first(), None, {"hook"}),
        ("the adapter without its row",
         sub("adapter", b'level.bot_builtins[ "botnav_op_v1" ]', b'level.bot_builtins[ "botnav_op_v0" ]'), None,
         {"adapter", "bot-play"}),
        ("Bot-Play's pair on the old adapter", sub("botplay", adapter_sha, old_adapter), None, {"bot-play"}),
        ("Bot-Play's pair on a DLL from before the hunk", old_pair(), None, {"bot-play"}),
        ("build.py shipping the operand table", sub("build", b'SHIPPED_WEAPONS = "native"', b'SHIPPED_WEAPONS = "pack"'), None,
         {"default"}),
        ("botpack on a stale codec", sub("botpack", sha(raw("weaponblock")).encode(), b"0" * 64), None, {"lab"}),
        ("the DLL's row bound at 16", sub("hpp", b"kMaxRowNumbers = 18;", b"kMaxRowNumbers = 16;"), None, {"member", "reader"}),
        ("the native member losing rows (the Lab's two readers)", dict(base), drop_rows, {"lab", "status"}),
        ("score_job not judging the table", sub("queue", b"weapontable_jobs.judge(", b"weapontable_jobs.judged("), None, {"queue"}),
        ("the generation profile on the old adapter", sub("queue", adapter_sha, old_adapter), None, {"adapter"}),
    ]
    bad = 0
    for name, swap, edit, want in mutants:
        if swap is None:
            print(f"SKIP  mutant: {name}: its input is not on disk")
            bad += 1
            continue
        got = set(prove(swap, edit, quiet=True))
        ok = got == want
        bad += not ok
        print(f"{'PASS' if ok else 'FAIL'}  mutant: {name}: failed {sorted(got)} (wanted {sorted(want)})")
    return bad


# ------------------------------------------------------------------ selftest
def selftest(logical: Path) -> int:
    n = 0
    raw = logical.read_bytes()
    physical, stats = compact_source(raw)
    assert restore_source(physical) == raw
    n += 1
    # the readers that take the first stamp, form line and row slice read the logical table unchanged
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from codlab.games.iw5 import botcal
    assert botcal.read_stamp(physical) == botcal.read_stamp(raw) and botcal.count_rows(physical) == botcal.count_rows(raw)
    assert botcal.read_form(physical) == botcal.read_form(raw)
    n += 3
    assert check_member(physical) == [], check_member(physical)
    n += 1
    # both ways: each damage is refused by its own word
    bad_stamp = physical.replace(b'return "' + stats["stamp"].encode() + b'";', b'return "another";')
    no_block = physical.replace(b"BOTCAL-DATA 1", b"BOTCAL-DATA 9")
    one_number = physical.replace(b"\ncontract 2\n", b"\ncontract 2\nrow iw5_extra " + b" ".join([b"1"] * 16) + b"\n")
    legacy = raw
    assert any("not the stub's" in p for p in check_member(bad_stamp)), check_member(bad_stamp)
    assert any("no data block" in p for p in check_member(no_block)), check_member(no_block)
    assert check_member(one_number) and check_member(legacy)
    for broken in (bad_stamp, one_number):
        try:
            restore_source(broken)
            raise AssertionError("a damaged member restored")
        except ValueError:
            pass
    n += 6
    # the escape round-trips backslashes and comment ends
    tricky = b'a \\ b */ c \\\\ d *\\/ e'
    assert _unescape(_escape(tricky)) == tricky and "*/" not in _escape(tricky)
    n += 1
    # THE CAP, both ways (3 MiB ceiling from max-size boot). One number on both sides: the DLL's
    # source states the same cap. A member at the cap passes, one byte over is refused, by the build's final
    # check and at compaction; a cap the DLL does not share is refused too.
    global MAX_MEMBER
    assert dll_cap() == MAX_MEMBER == 3 << 20, (dll_cap(), MAX_MEMBER)
    assert size_problem(MAX_MEMBER) is None and size_problem(MAX_MEMBER + 1) is not None
    assert any("over the" in p for p in check_member(physical + b" " * (MAX_MEMBER + 1 - len(physical))))
    assert not any("over the" in p for p in check_member(physical))
    keep = MAX_MEMBER
    try:
        MAX_MEMBER = len(physical)                     # exactly this member: compaction still passes
        assert compact_source(raw)[0] == physical
        MAX_MEMBER = len(physical) - 1                 # one byte under it: compaction refuses
        try:
            compact_source(raw)
            raise AssertionError("a member over the cap was compacted")
        except ValueError as exc:
            assert "over the" in str(exc), exc
        MAX_MEMBER = keep + 1                          # the build's cap moved, the DLL's did not
        assert any("one cap, two numbers" in p for p in check_member(physical))
    finally:
        MAX_MEMBER = keep
    n += 6
    # ONE ROW BOUND, both ways (weapon table, 11-09: the 11-05 stub passed 16 and dropped C5's zoom and two-shot
    # reach). The stub, the DLL's source and the operand codec name one widest row; the stub's call reaches
    # exactly r[ ROW_MAX ]; rows of 17 and 18 numbers are carried whole, one of 8 or 19 is refused at compaction.
    global ROW_MAX
    assert dll_rows() == (ROW_MIN, ROW_MAX) and pack_rows() == ROW_MAX == 18, (dll_rows(), pack_rows(), ROW_MAX)
    st = stub_template()
    assert st.count("bot_cal_row( ") == 1 and f"r[ {ROW_MAX} ] );" in st and f"r[ {ROW_MAX + 1} ]" not in st
    assert "@" not in stub(parse_logical(raw)), "a placeholder left in the stub"
    first = re.compile(rb'(\tt\[ "[^"]+" \] = bot_cal_row\( )([^)]*)( \);)')
    m = first.search(raw)
    nums = [x.strip() for x in m.group(2).split(b",")]
    widths = {}
    for k in (8, 9, 16, 17, 18, 19):
        row = (nums + [b"7"] * k)[:k]
        mutated = raw[:m.start(2)] + b", ".join(row) + raw[m.end(2):]
        try:
            ph, _ = compact_source(mutated)
            assert restore_source(ph) == mutated
            widths[k] = "carried" if ("row " + m.group(0).split(b'"')[1].decode() + " " +
                                      " ".join(x.decode() for x in row) + "\n") in ph.decode() else "LOST"
        except ValueError as exc:
            widths[k] = "refused" if "weaponblock.ROW_MAX" in str(exc) else f"other: {exc}"
    assert widths == {8: "refused", 9: "carried", 16: "carried", 17: "carried", 18: "carried", 19: "refused"}, widths
    keep_rows = ROW_MAX
    try:
        ROW_MAX = keep_rows + 1                        # the stub's bound moved, the DLL's and the codec's did not
        assert sum("one bound, two numbers" in p for p in check_member(physical)) == 2, check_member(physical)
    finally:
        ROW_MAX = keep_rows
    assert check_member(physical) == []
    n += 6
    # the stub compiles (gsc-tool, merged over stock): its calls are into _bot_weaponcal and the builtin map
    print(f"weaponblock selftest: {n} checks PASS ({stats['rows']} rows, {stats['kick_answers']} kick and "
          f"{stats['time_answers']} time answers; {stats['source_bytes']} -> {stats['staged_bytes']} bytes)")
    return 0


def main(argv):
    here = Path(__file__).resolve().parents[1] / "src" / TABLE
    if argv[:1] == ["--selftest"]:
        return selftest(Path(argv[1]) if len(argv) > 1 else here)
    if argv[:1] == ["--prove"]:
        print(f"weaponblock --prove: the native weapon table on {ROOT}")
        failed = prove()
        bad = prove_mutants() if "--mutants" in argv else 0
        print(f"PROVE {'PASS' if not failed and not bad else 'FAIL'}: {len(PROVE_CHECKS) - len(failed)} of "
              f"{len(PROVE_CHECKS)} checks" + (f"; failed {failed}" if failed else "") +
              (f"; mutants: {bad} wrong" if "--mutants" in argv else ""))
        return 0 if not failed and not bad else 1
    if argv[:1] == ["compact"]:
        physical, stats = compact_source(Path(argv[1]).read_bytes())
        Path(argv[2]).write_bytes(physical)
        print(json.dumps(stats))
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
