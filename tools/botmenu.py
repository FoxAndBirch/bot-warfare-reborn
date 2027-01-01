#!/usr/bin/env python
"""Generate the Bot Warfare lobby-menu schema from the in-game GSC menu.

The Lua client menu has to name every dvar exactly.  Keeping that inventory by
hand made it immediately stale as the GSC menu grew.  This tool reads the
current ``addOptions()`` rows in ``_menu.gsc`` and the registered defaults in
the rest of the mod, then writes the data-only Lua table consumed by the
future front-end menu.

    python tools/botmenu.py             # regenerate botwarfare/ui/bots_settings.lua
    python tools/botmenu.py --check     # fail when the generated table is stale
    python tools/botmenu.py --selftest  # exercise the parser and Lua renderer

It deliberately does not install the Lua file or load Plutonium.  Numeric and
enum ladders come only from the callback and case named by each menu row.  A
writer the small extractor cannot prove remains at its current default with
``editable = false``; writing an invented range from the lobby would be a
bot-behaviour change.
"""

from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass
from pathlib import Path

import dvars


ROOT = Path(__file__).resolve().parents[1]
MENU = ROOT / "botwarfare" / "src" / "maps" / "mp" / "bots" / "_menu.gsc"
DIFFICULTY = ROOT / "botwarfare" / "src" / "maps" / "mp" / "bots" / "_bot_difficulty.gsc"
PERSONALITY = ROOT / "botwarfare" / "src" / "maps" / "mp" / "bots" / "_bot_personality.gsc"
OUT = ROOT / "botwarfare" / "ui" / "bots_settings.lua"
RUNTIME = ROOT / "botwarfare" / "ui" / "bots_warfare.lua"
UI_DIR = ROOT / "botwarfare" / "ui"
SCHEMA_BEGIN = "-- BOTMENU GENERATED SETTINGS BEGIN"
SCHEMA_END = "-- BOTMENU GENERATED SETTINGS END"

# Plutonium IW5 Lua opens ZERO Lua standard library tables/globals (type, tonumber,
# tostring, pairs, ipairs, next, pcall, xpcall, select, unpack, string.*, table.*,
# math.*, os.* are ALL nil at runtime; only core Lua 5.3 syntax + Game.* + UI.* exist).
RE_LUA_STDLIB = re.compile(
    r"\b(?:type|tonumber|tostring|pairs|ipairs|next|pcall|xpcall|select|unpack|"
    r"require|load|loadstring|print|error|assert|rawget|rawset|rawequal|"
    r"getmetatable|setmetatable|collectgarbage|dofile|loadfile)\s*\("
    r"|\b(?:string|table|math|os|io|debug|coroutine|utf8|package)\s*\."
)
# Known engine integer/boolean dvars that must be read with Game.GetDvarInt, never GetDvarString.
RE_LUA_INT_DVAR_AS_STRING = re.compile(
    r'Game\.GetDvarString\s*\(\s*["\']'
    r'(party_partyPlayerCountNum|party_maxplayers|sv_maxclients|dedicated|cl_ingame)'
    r'["\']\s*\)'
)
# Custom set-created BWR/bot dvars are type-7 strings; Game.GetDvarInt returns dvar->current.integer
# (the raw const char* string-pool pointer address, NOT atoi(str)). Must use Game.GetDvarString.
RE_LUA_CUSTOM_DVAR_AS_INT = re.compile(
    r'Game\.GetDvarInt\s*\(\s*["\']((?:bw_|bots_|bwig_|bwnm_)[A-Za-z0-9_]+)["\']\s*\)'
)
# Per-frame Kaguya C++->Lua callbacks leak VA on Plutonium IW5; show/hide via SetRect instead.
RE_LUA_ISVISIBLE = re.compile(r":IsVisible\s*\(")
RE_LUA_ONFRAME = re.compile(r":OnFrame\s*\(")
# Kaguya UI.Item:SetRect binds C++ int parameters; Lua 5.3 floats throw a runtime type error.
RE_LUA_SETRECT_FLOAT = re.compile(r":SetRect\s*\([^)\n]*\d+\.\d+")
# Unstored local UI.Menu/MenuOverlay handles get collected by Lua GC after ~5-10 s, wiping overlay items.
RE_LUA_LOCAL_MENU_NEW = re.compile(r"\blocal\s+([A-Za-z_][A-Za-z0-9_]*)\s*=\s*UI\.Menu(?:Overlay)?\.new\s*\(")
# Plutonium SetPopup(true) (0x12a751e0) closes the menu on any click outside the menu's own SetRect.
RE_LUA_SETPOPUP_TRUE = re.compile(r":SetPopup\s*\(\s*true\s*\)")
# -scores is only in the keybind action table, not a Cmd_AddCommand console command.
RE_LUA_EXEC_MINUS_SCORES = re.compile(r'Game\.ExecuteCommand\s*\([^)\n]*-scores')
# IW5 color codes ^0 (black), ^8 (map/faction team color, turns black in lobbies), and ^9 (dark grey)
# become unreadable on dark menu cards; shipped UI strings must use ^7/^3/^2 instead.
RE_LUA_DARK_COLOR_CODE = re.compile(r"\^[089]")
RE_NM_MAP_ROW = re.compile(r'\{\s*id\s*=\s*"([^"]+)"\s*,\s*name\s*=\s*"([^"]+)"\s*\}')
RE_NM_MODE_ROW = re.compile(r'\{\s*id\s*=\s*"([^"]+)"\s*,\s*name\s*=\s*"([^"]+)"\s*,\s*short\s*=\s*"([^"]+)"\s*\}')

# These are the labels already presented by the in-game menu.  They make the
# generated table independent of a row's location, while the source line is
# retained below for review.
CATEGORIES = {
    "man_bots": "Lobby & Bots",
    "man_team": "Teams & Difficulty",
    "man_loadout": "Loadouts & Grenades",
    "man_streaks": "Killstreaks & Sky",
    "man_persona": "Personalities & Chat",
    "man_living": "Living Bots & Squads",
    "man_senses": "Senses & Movement",
}

# These controls make the in-game GSC menu exist, lay it out, and print its
# diagnostic line.  They are read by _menu.gsc but are not settings rows, so
# the lobby schema deliberately excludes them.  Every other bots_* dvar read
# by _menu.gsc must have exactly one schema row.  This catches a new submenu
# that the row parser does not know about before somebody regenerates a
# smaller, apparently current table.
MENU_INTERNAL_DVARS = frozenset({
    "bots_main_menu",
    "bots_menu_rows",
    "bots_menu_debug",
    # names the one bot a lab may hand the menu to (_menu.gsc menu_host); never a setting
    "bots_menu_lab",
})

# Match-time actions do not belong in a pre-match settings screen.  Keep each
# omission explicit so a newly added GSC row still fails the coverage check.
# The one there was, bots_manage_add (a queue the lobby consumes after a match
# has started), left the GSC menu with the owned lobby; the selftest keeps it as
# its fixture omission.
FRONTEND_OMIT_DVARS = frozenset()

# Curated player-facing system controls live on their domain pages (Killstreaks & Sky,
# Loadouts & Grenades, Living Bots & Squads, Senses & Movement, Teams & Difficulty) rather
# than a separate Custom Systems dump. Keep this inventory explicit: adding a replacement
# ``*_model`` must either be exposed here or listed as an internal model below.
CUSTOM_SYSTEMS_DVARS = frozenset({
    "bots_ks_aa_share",
    "bots_sky_guns",
    "bots_sky_shadow",
    "bots_rides",
    "bots_nade_tempo",
    "bots_launcher_tempo",
    "bots_mine_tempo",
    "bots_living_rework",
    "bots_hearing_v2",
    "bots_quiet_approach",
})

# Implementation-only or retired ``*_model`` switches stay off the player menu. Naming them
# here is a review decision; an unlisted registered ``*_model`` fails ``--check``.
CUSTOM_SYSTEMS_INTERNAL_MODELS = frozenset({
    "bots_aim_response_model",
    "bots_sight_wait_model",
    "bots_recoil_pacing_model",
    "bots_memory_model",
    "bots_equip_model",
    "bots_ks_model",
})
RE_CUSTOM_FORBIDDEN = re.compile(r"_(?:debug|probe|test)(?:_|$)")

RE_DVAR = re.compile(r'getdvar(?:int|float)?\(\s*"(bots_[A-Za-z0-9_]+)"')
RE_TEMP = re.compile(
    r'\b_[A-Za-z0-9]+\s*=\s*getdvar(?:int|float)?\(\s*"(bots_[A-Za-z0-9_]+)"'
)
# The row forms of _menu.gsc (its "THE ROW FORMS" note). menu_page( page, num, title ) is a
# page's top-row entry and its way back, so it opens the page as AddBack does. menu_count,
# menu_choice and menu_flag( page, num, label, ::func, action, arg, ... ) are AddMenu with the
# row's value kept beside its fixed label (a number, or a word of a few), so each reads exactly
# as an AddMenu row. menu_toggle( page, num, label, dvar, now, ... ) has no handler of its own:
# the generic menu_flip writes the dvar the row names.
RE_BACK = re.compile(r'self\s+(?:AddBack|menu_page)\(\s*"([^"]+)"')
RE_ADD = re.compile(
    r'self\s+(?:AddMenu|menu_flag|menu_count|menu_choice)\(\s*"([^"]+)"\s*,\s*\d+\s*,\s*"([^"]*)".*?'
    r',\s*::([A-Za-z0-9_]+)\s*,\s*"([^"]*)"\s*,', re.S
)
RE_TOGGLE = re.compile(
    r'self\s+menu_toggle\(\s*"([^"]+)"\s*,\s*\d+\s*,\s*"([^"]*)"\s*,\s*"(bots_[A-Za-z0-9_]+)"\s*,',
    re.S,
)
GENERIC_FLIP = "menu_flip"
RE_EVENT = re.compile(
    r'\b_[A-Za-z0-9]+\s*=\s*getdvar(?:int|float)?\(\s*"bots_[A-Za-z0-9_]+"[^;]*;'
    r'|self\s+(?:AddBack|menu_page)\(\s*"[^"]+"[^;]*;'
    r'|self\s+(?:AddMenu|menu_flag|menu_count|menu_choice|menu_toggle)\(.*?\);',
    re.S,
)

# A few useful lobby controls intentionally do not have finite GSC cycles: the
# in-game menu increments/decrements them without a bound, or delegates the
# cycle to another source-owned registry.  The front end needs finite ladders,
# so these four are handled explicitly and checked against their real source.
# Seventeen is IW5's maximum bot population with one human in the 18-player
# lobby; offering negative or unreachable counts would only create misleading
# choices.  Labels describe the dvar rather than the particular in-game row
# ("Increase..."), since the Lua page has both previous and next controls.
FRONTEND_LABELS = {
    "bots_manage_fill": "Bot fill amount: ",
    "bots_manage_fill_mode": "Fill behavior: ",
    "bots_team_amount": "Bots assigned to Axis: ",
    "bots_skill": "Difficulty: ",
    "bots_skill_own_team": "Own-Team Level: ",
    "bots_personality_force": "Selected personality: ",
}


@dataclass(frozen=True)
class Row:
    category: str
    dvar: str
    label: str
    default: str
    values: tuple[str, ...]
    editable: bool
    source_line: int


def function_body(text: str, name: str) -> tuple[str, int]:
    """Return a column-zero GSC function body and its source offset."""
    match = re.search(rf'^{re.escape(name)}\s*\([^)]*\)\s*\n\s*\{{', text, re.M)
    if not match:
        raise ValueError(f"could not find {name}()")
    begin = text.find("{", match.start())
    depth = 0
    for pos in range(begin, len(text)):
        if text[pos] == "{":
            depth += 1
        elif text[pos] == "}":
            depth -= 1
            if depth == 0:
                return text[begin + 1:pos], begin + 1
    raise ValueError(f"{name}() has no closing brace")


def source_line(text: str, offset: int) -> int:
    return text.count("\n", 0, offset) + 1


def helper_dvar(text: str) -> str:
    for helper, dvar in dvars.READ_HELPERS.items():
        if re.search(rf'\b{re.escape(helper)}\s*\(\s*\)', text):
            return dvar
    return ""


def menu_rows(source: str) -> list[tuple[str, str, str, str, str, int]]:
    """Return submenu, dvar, label, callback, action and line for GSC rows."""
    code = dvars.strip_comments(source)
    body, body_offset = function_body(code, "addOptions")
    raw_body = source[body_offset:body_offset + len(body)]
    current = ""
    last_dvar = ""
    rows: list[tuple[str, str, str, int]] = []

    for event in RE_EVENT.finditer(body):
        back = RE_BACK.search(event.group(0))
        if back:
            current = back.group(1)
            continue

        temp = RE_TEMP.search(event.group(0))
        if temp:
            last_dvar = temp.group(1)
            continue

        found = RE_DVAR.findall(event.group(0))
        toggle = RE_TOGGLE.search(event.group(0))
        if toggle:
            submenu, label, dvar = toggle.groups()
            # The row writes the dvar it names and shows the one it reads; a row whose two
            # differ would flip one setting and display another, so it is refused outright.
            if found != [dvar]:
                raise ValueError(
                    f"menu_toggle row for {dvar} at _menu.gsc:"
                    f"{source_line(source, body_offset + event.start())} reads {found}")
            if submenu not in CATEGORIES:
                continue
            if current and current != submenu:
                raise ValueError(f"{submenu} row appeared before its AddBack()")
            rows.append((submenu, dvar, label, GENERIC_FLIP, dvar,
                         source_line(source, body_offset + event.start())))
            continue

        add = RE_ADD.search(event.group(0))
        if not add:
            continue
        submenu, label, callback, action = add.groups()
        if submenu == "Main" or submenu not in CATEGORIES:
            continue
        dvar = found[-1] if found else (helper_dvar(event.group(0)) or last_dvar)
        if not dvar:
            # Action-only rows (add/kick/report/reroll) have no dvar to carry
            # to the front-end settings page.
            continue
        if current and current != submenu:
            raise ValueError(f"{submenu} row appeared before its AddBack()")
        rows.append((submenu, dvar, label, callback, action,
                     source_line(source, body_offset + event.start())))
    return rows


def current_rows(info: dict[str, dict] | None = None) -> list[Row]:
    source = MENU.read_text(encoding="utf-8")
    info = dvars.scan() if info is None else info
    seen: set[str] = set()
    rows: list[Row] = []
    for submenu, name, label, callback, action, line in menu_rows(source):
        if name in FRONTEND_OMIT_DVARS:
            continue
        if name in seen:
            continue
        seen.add(name)
        if name not in info or info[name]["default"] is None:
            raise ValueError(f"{name} at _menu.gsc:{line} has no registered default")
        default = normalise_default(info[name]["default"])
        values, editable = values_for(name, default, source, callback, action)
        curated = frontend_values(name, default)
        if curated is not None:
            values, editable = curated
            label = FRONTEND_LABELS[name]
        rows.append(Row(CATEGORIES[submenu], name, label, default, values, editable, line))
    return rows


def frontend_values(name: str, default: str) -> tuple[tuple[str, ...], bool] | None:
    """Return a reviewed finite front-end ladder for a data-driven GSC row.

    This is deliberately a tiny allowlist.  A new unbounded writer remains
    locked until somebody gives it the same source-backed treatment.
    """
    if name == "bots_manage_fill":
        return _accept_ladder([str(value) for value in range(19)], default)

    if name == "bots_team_amount":
        return _accept_ladder([str(value) for value in range(18)], default)

    if name == "bots_manage_fill_mode":
        return _accept_ladder(["0", "1", "4"], default)

    if name == "bots_skill":
        source = dvars.strip_comments(DIFFICULTY.read_text(encoding="utf-8"))
        try:
            body, _ = function_body(source, "diff_menu_values")
        except ValueError:
            return (default,), False
        ids = re.findall(r'"([^"]+)"', body)
        ids = list(dict.fromkeys(ids))
        if not ids:
            return (default,), False
        return _accept_ladder(ids, default)

    if name == "bots_skill_own_team":
        source = dvars.strip_comments(DIFFICULTY.read_text(encoding="utf-8"))
        try:
            body, _ = function_body(source, "diff_own_team_values")
        except ValueError:
            return (default,), False
        ids = re.findall(r'"([^"]+)"', body)
        ids = list(dict.fromkeys(ids))
        if not ids:
            return (default,), False
        return _accept_ladder(ids, default)

    if name == "bots_personality_force":
        source = dvars.strip_comments(PERSONALITY.read_text(encoding="utf-8"))
        ids = re.findall(r'\badd_personality\(\s*"([^"]+)"\s*,', source)
        ids = list(dict.fromkeys(ids))
        if not ids:
            return (default,), False
        return _accept_ladder(ids, default)

    return None


def lua_quote(value: str) -> str:
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"') + '"'


def normalise_default(default: str) -> str:
    """Turn a GSC literal captured by dvars.py into its dvar string value."""
    if len(default) >= 2 and default[0] == '"' and default[-1] == '"':
        return default[1:-1].replace(r'\"', '"').replace(r'\\', '\\')
    return default


def _brace_depths(text: str) -> list[int]:
    """Depth before each character, ignoring braces inside GSC strings."""
    depths = [0] * (len(text) + 1)
    depth = 0
    quoted = False
    escaped = False
    for pos, char in enumerate(text):
        depths[pos] = depth
        if quoted:
            if escaped:
                escaped = False
            elif char == "\\":
                escaped = True
            elif char == '"':
                quoted = False
        elif char == '"':
            quoted = True
        elif char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
    depths[len(text)] = depth
    return depths


def case_body(source: str, callback: str, action: str) -> str | None:
    """Return one top-level string case from a callback, or fail closed."""
    try:
        body, _ = function_body(source, callback)
    except ValueError:
        return None
    depths = _brace_depths(body)
    cases = [(match, depths[match.start()]) for match in re.finditer(
        r'\bcase\s+"([^"]+)"\s*:', body
    )]
    if not cases:
        return None
    top = min(depth for _, depth in cases)
    peers = [(match, depth) for match, depth in cases if depth == top]
    wanted = [index for index, (match, _) in enumerate(peers)
              if match.group(1) == action]
    if len(wanted) != 1:
        return None
    index = wanted[0]
    start = peers[index][0].end()
    end = peers[index + 1][0].start() if index + 1 < len(peers) else len(body)
    if index + 1 == len(peers):
        # Exclude the closing brace of the outer switch.  Any function tail is
        # irrelevant and could contain another writer with the same name.
        for pos in range(start, len(body)):
            if depths[pos] < top:
                end = pos
                break
    return body[start:end]


def _literal(expression: str) -> str | None:
    expression = expression.strip()
    if re.fullmatch(r'-?(?:\d+(?:\.\d*)?|\.\d+)', expression):
        return expression
    if re.fullmatch(r'"(?:[^"\\]|\\.)*"', expression):
        return normalise_default(expression)
    return None


def _number(value: str):
    """Parse a finite decimal without making float spelling part of proof."""
    from decimal import Decimal, InvalidOperation
    try:
        return Decimal(value)
    except InvalidOperation:
        return None


def _format_number(value, decimal: bool = False) -> str:
    result = format(value, "f")
    if "." in result:
        result = result.rstrip("0").rstrip(".")
    if decimal and "." not in result:
        result += ".0"
    return result


def _accept_ladder(values: list[str], default: str) -> tuple[tuple[str, ...], bool]:
    """Require a finite cycle with the registered default on it."""
    values = list(dict.fromkeys(values))
    if len(values) < 2:
        return (default,), False
    if default in values:
        return tuple(values), True
    if default in {"false", "true"} and values == ["0", "1"]:
        return tuple(values), True
    default_number = _number(default)
    if default_number is None:
        return (default,), False
    matches = [i for i, value in enumerate(values) if _number(value) == default_number]
    if len(matches) != 1:
        return (default,), False
    # Keep the registered spelling (notably 1.0) so reset and lookup use the
    # exact same string as the schema default.
    values[matches[0]] = default
    return tuple(values), True


def _additive_ladder(block: str, writer: str, default: str):
    if writer.strip() != "b":
        return None
    increments = re.findall(
        r'\bb\s*(\+\+|\+=\s*(-?(?:\d+(?:\.\d*)?|\.\d+)))\s*;', block
    )
    wraps = re.findall(
        r'if\s*\(\s*b\s*>\s*(-?(?:\d+(?:\.\d*)?|\.\d+))\s*\)\s*'
        r'\{\s*b\s*=\s*(-?(?:\d+(?:\.\d*)?|\.\d+))\s*;', block, re.S
    )
    if len(increments) != 1 or len(wraps) != 1:
        return None
    step_text = "1" if increments[0][0] == "++" else increments[0][1]
    step, maximum, wrap = map(_number, (step_text, wraps[0][0], wraps[0][1]))
    if None in (step, maximum, wrap) or step <= 0 or wrap > maximum:
        return None
    default_number = _number(default)
    if default_number is None or not wrap <= default_number <= maximum:
        return None
    # Some registered defaults are deliberately between the regular rungs.
    # Follow both the wrap point and that proven default until each path joins
    # a cycle; this captures every value the current handler can reach from a
    # state that the mod itself creates.
    numbers = set()
    for seed in (wrap, default_number):
        value = seed
        for _ in range(256):
            if value in numbers:
                break
            numbers.add(value)
            value += step
            if value > maximum:
                value = wrap
        else:
            return None
    values = [_format_number(value) for value in sorted(numbers)]
    for index, value in enumerate(values):
        if _number(value) == default_number:
            values[index] = default
            break
    return _accept_ladder(values, default)


def _multiplicative_ladder(block: str, writer: str, default: str):
    if writer.strip() != "b":
        return None
    match = re.search(
        r'if\s*\(\s*b\s*<=\s*(-?(?:\d+(?:\.\d*)?|\.\d+))\s*\)\s*'
        r'\{\s*b\s*=\s*(-?(?:\d+(?:\.\d*)?|\.\d+))\s*;\s*\}\s*'
        r'else\s+if\s*\(\s*b\s*>=\s*(-?(?:\d+(?:\.\d*)?|\.\d+))\s*\)\s*'
        r'\{\s*b\s*=\s*(-?(?:\d+(?:\.\d*)?|\.\d+))\s*;\s*\}\s*'
        r'else\s*\{\s*b\s*\*=\s*(-?(?:\d+(?:\.\d*)?|\.\d+))\s*;',
        block, re.S,
    )
    if not match:
        return None
    lower, start, maximum, wrap, factor = map(_number, match.groups())
    if None in (lower, start, maximum, wrap, factor):
        return None
    if wrap > lower or start <= lower or start > maximum or factor <= 1:
        return None
    values = []
    value = start
    for _ in range(256):
        if value > maximum:
            return None
        values.append(_format_number(value, decimal=True))
        if value == maximum:
            break
        value *= factor
    else:
        return None
    values.append(_format_number(wrap, decimal=True))
    return _accept_ladder(values, default)


def generic_flip_values(name: str, default: str, source: str,
                        action: str) -> tuple[tuple[str, ...], bool]:
    """A menu_toggle row's ladder, proven from the one handler every such row shares.

    The handler has no case per setting: it writes the dvar its first argument names. So
    the proof is the row naming this dvar, and the handler's only dvar write being
    ``setdvar( <first parameter>, !<second parameter> )``. Any other write in it, or any
    other shape of that one, locks the row as an unknown writer would.
    """
    if action != name:
        return (default,), False
    code = dvars.strip_comments(source)
    header = re.search(rf'^{GENERIC_FLIP}\s*\(([^)]*)\)\s*\n\s*\{{', code, re.M)
    if not header:
        return (default,), False
    params = [p.strip() for p in header.group(1).split(",")]
    try:
        body, _ = function_body(code, GENERIC_FLIP)
    except ValueError:
        return (default,), False
    if len(params) < 2 or len(re.findall(r'\bsetdvar\s*\(', body)) != 1:
        return (default,), False
    writer = re.search(r'\bsetdvar\(\s*([A-Za-z_][A-Za-z0-9_]*)\s*,\s*!\s*'
                       r'([A-Za-z_][A-Za-z0-9_]*)\s*\)\s*;', body)
    if not writer or writer.groups() != (params[0], params[1]):
        return (default,), False
    return _accept_ladder(["0", "1"], default)


def values_for(name: str, default: str, source: str, callback: str,
               action: str) -> tuple[tuple[str, ...], bool]:
    """Extract only the finite ladder proven by this row's exact handler."""
    if callback == GENERIC_FLIP:
        return generic_flip_values(name, default, source, action)
    block = case_body(dvars.strip_comments(source), callback, action)
    if block is None:
        return (default,), False
    writers = re.findall(
        rf'setdvar\(\s*"{re.escape(name)}"\s*,\s*(.*?)\s*\)\s*;', block, re.S
    )
    if not writers:
        return (default,), False

    # Every writer in the selected case has to fit one derivation.  A mixture
    # of literals and computed expressions is deliberately treated as unknown.
    if len(writers) == 1 and re.fullmatch(r'!\s*b', writers[0].strip()):
        return _accept_ladder(["0", "1"], default)

    literals = [_literal(writer) for writer in writers]
    if len(writers) >= 2 and all(value is not None for value in literals):
        return _accept_ladder([value for value in literals if value is not None], default)

    if len(writers) == 1:
        writer = writers[0].strip()
        modulo = re.fullmatch(r'\(\s*b\s*\+\s*1\s*\)\s*%\s*(\d+)', writer)
        if modulo and int(modulo.group(1)) > 1:
            return _accept_ladder(
                [str(value) for value in range(int(modulo.group(1)))], default
            )

        additive = _additive_ladder(block, writer, default)
        if additive is not None:
            return additive
        multiplicative = _multiplicative_ladder(block, writer, default)
        if multiplicative is not None:
            return multiplicative

        # A local enum is safe only when every assignment to the value written
        # is either the current dvar or a literal.  This covers the explicit
        # force-primary chain while rejecting a computed or data-driven value.
        if re.fullmatch(r'[A-Za-z_][A-Za-z0-9_]*', writer) and writer != "b":
            assignments = re.findall(
                rf'\b{re.escape(writer)}\s*=(?!=)\s*(.*?)\s*;', block, re.S
            )
            allowed_current = re.compile(
                rf'getdvar(?:int|float)?\(\s*"{re.escape(name)}"\s*\)'
            )
            enum_values = []
            for expression in assignments:
                if allowed_current.fullmatch(expression.strip()):
                    continue
                value = _literal(expression)
                if value is None:
                    return (default,), False
                enum_values.append(value)
            if enum_values:
                return _accept_ladder(enum_values, default)

    return (default,), False


def render_table(rows: list[Row]) -> str:
    out = ["BW_Settings = {"]
    for row in rows:
        values, editable = row.values, row.editable
        value_text = ", ".join(lua_quote(v) for v in values)
        out.append(
            "    { category = %s, dvar = %s, label = %s, default = %s, "
            "values = { %s }, editable = %s, source_line = %d },"
            % (
                lua_quote(row.category), lua_quote(row.dvar), lua_quote(row.label),
                lua_quote(row.default), value_text, "true" if editable else "false",
                row.source_line,
            )
        )
    out.append("}")
    return "\n".join(out)


def render(rows: list[Row]) -> str:
    return "\n".join([
        "-- Generated by tools/botmenu.py from _menu.gsc; do not hand-edit.",
        "-- Audit artifact; the same table is embedded in bots_warfare.lua.",
        render_table(rows),
        "",
        "return BW_Settings",
        "",
    ])


def render_runtime(rows: list[Row], current: str) -> str:
    """Embed the schema in the registered menu's own isolated Lua chunk."""
    if current.count(SCHEMA_BEGIN) != 1 or current.count(SCHEMA_END) != 1:
        raise ValueError("bots_warfare.lua is missing unique generated-schema markers")
    before, remainder = current.split(SCHEMA_BEGIN, 1)
    _, after = remainder.split(SCHEMA_END, 1)
    return (before + SCHEMA_BEGIN + "\n" + render_table(rows) + "\n"
            + SCHEMA_END + after)


def coverage_problems(rows: list[Row], info: dict[str, dict],
                      omit: frozenset = FRONTEND_OMIT_DVARS) -> list[str]:
    """Check the schema against every bots_* dvar the GSC menu reads.

    ``--check`` previously compared the committed Lua output only with a fresh
    render.  That detects an unregenerated change, but it could bless a fresh
    render that silently omitted a new submenu because ``menu_rows()`` only
    recognises the known category identifiers.  dvars.scan() independently
    sees every read in _menu.gsc, which makes it the contract source for the
    complete setting set.
    """
    schema = {row.dvar for row in rows}
    menu = {name for name, dvar in info.items() if dvar["menu"]}
    settings = menu - MENU_INTERNAL_DVARS - omit
    problems = []

    stale_omissions = sorted(omit - menu)
    exposed_omissions = sorted(schema & omit)
    if stale_omissions:
        problems.append("front-end omission is no longer a menu dvar: "
                        + ", ".join(stale_omissions))
    if exposed_omissions:
        problems.append("schema exposes deliberately omitted dvar(s): "
                        + ", ".join(exposed_omissions))

    missing = sorted(settings - schema)
    extra = sorted(schema - settings - omit)
    if missing:
        problems.append("schema omits menu dvar(s): " + ", ".join(missing))
    if extra:
        problems.append("schema has non-menu dvar(s): " + ", ".join(extra))

    present_categories = {row.category for row in rows}
    missing_categories = [label for label in CATEGORIES.values()
                          if label not in present_categories]
    if missing_categories:
        problems.append("schema omits menu category/categories: "
                        + ", ".join(missing_categories))
    return problems


def custom_systems_problems(rows: list[Row], info: dict[str, dict]) -> list[str]:
    """Keep curated owner controls visible and block diagnostic/unreviewed model dvars."""
    schema = {row.dvar for row in rows}
    problems = []

    missing = sorted(CUSTOM_SYSTEMS_DVARS - schema)
    if missing:
        problems.append("Menu omits curated system dvar(s): " + ", ".join(missing))
    forbidden = sorted(name for name in schema if RE_CUSTOM_FORBIDDEN.search(name))
    if forbidden:
        problems.append("Menu exposes diagnostic dvar(s): " + ", ".join(forbidden))

    registered_models = {
        name for name, dvar in info.items()
        if dvar["default"] is not None and name.endswith("_model")
    }
    unreviewed_models = sorted(
        registered_models - CUSTOM_SYSTEMS_DVARS - CUSTOM_SYSTEMS_INTERNAL_MODELS
    )
    if unreviewed_models:
        problems.append("replacement model(s) need menu review or an internal allowlist: "
                        + ", ".join(unreviewed_models))
    return problems


def strip_lua_comments_and_strings(source: str) -> list[tuple[int, str]]:
    """Return (1-based line_no, code_without_comments_or_string_bodies) per line."""
    out: list[tuple[int, str]] = []
    in_block = False
    for lineno, raw in enumerate(source.splitlines(), 1):
        res: list[str] = []
        i = 0
        n = len(raw)
        in_q: str | None = None
        while i < n:
            if in_block:
                end_pos = raw.find("]]", i)
                if end_pos < 0:
                    break
                in_block = False
                i = end_pos + 2
                continue
            ch = raw[i]
            if in_q is not None:
                if ch == "\\" and i + 1 < n:
                    i += 2
                    continue
                if ch == in_q:
                    in_q = None
                    res.append(ch)
                i += 1
                continue
            if ch == "-" and i + 1 < n and raw[i + 1] == "-":
                if raw[i + 2 : i + 4] == "[[":
                    in_block = True
                    i += 4
                    continue
                break
            if ch in ('"', "'"):
                in_q = ch
                res.append(ch)
                i += 1
                continue
            res.append(ch)
            i += 1
        out.append((lineno, "".join(res)))
    return out


def _lua_string_literals(source: str) -> list[tuple[int, str]]:
    """Return (1-based line_no, quoted_string_body) for every string literal outside Lua comments."""
    out: list[tuple[int, str]] = []
    in_block = False
    for lineno, raw in enumerate(source.splitlines(), 1):
        i = 0
        n = len(raw)
        while i < n:
            if in_block:
                end_pos = raw.find("]]", i)
                if end_pos < 0:
                    break
                in_block = False
                i = end_pos + 2
                continue
            ch = raw[i]
            if ch == "-" and i + 1 < n and raw[i + 1] == "-":
                if raw[i + 2 : i + 4] == "[[":
                    in_block = True
                    i += 4
                    continue
                break
            if ch in ('"', "'"):
                q = ch
                i += 1
                start = i
                while i < n:
                    if raw[i] == "\\" and i + 1 < n:
                        i += 2
                        continue
                    if raw[i] == q:
                        out.append((lineno, raw[start:i]))
                        i += 1
                        break
                    i += 1
                continue
            i += 1
    return out


def lua_source_problems(label: str, source: str) -> list[str]:
    """Enforce zero-stdlib core Lua 5.3 + proper GetDvarInt usage for Plutonium IW5 UI scripts."""
    problems: list[str] = []
    raw_lines = source.splitlines()
    stripped = strip_lua_comments_and_strings(source)
    for lineno, code in stripped:
        for m in RE_LUA_STDLIB.finditer(code):
            problems.append(
                f"{label}:{lineno}: forbidden Lua stdlib call/table '{m.group(0).strip()}' "
                "(Plutonium IW5 Lua opens no stdlib)"
            )
        if RE_LUA_ISVISIBLE.search(code):
            problems.append(
                f"{label}:{lineno}: forbidden per-frame ':IsVisible(' callback "
                "(leaks Kaguya VA; show/hide via SetRect instead)"
            )
        if label.endswith("bots_warfare.lua") and RE_LUA_ONFRAME.search(code):
            problems.append(
                f"{label}:{lineno}: forbidden ':OnFrame(' callback in bots_warfare.lua "
                "(refresh inside OnOpen/OnClick instead)"
            )
        if RE_LUA_SETRECT_FLOAT.search(code):
            problems.append(
                f"{label}:{lineno}: float literal inside ':SetRect(' "
                "(Plutonium Kaguya SetRect expects strict Lua 5.3 integers)"
            )
    # Guard against unstored local UI.Menu/UI.MenuOverlay handles that Lua GC would free.
    full_code = "\n".join(code for _, code in stripped)
    for lineno, code in stripped:
        for m in RE_LUA_LOCAL_MENU_NEW.finditer(code):
            var = m.group(1)
            anchored = re.search(
                rf"(?m)^[ \t]*(?!local\b)[A-Za-z_][A-Za-z0-9_.\[\]]*\s*=\s*{re.escape(var)}\b",
                full_code,
            )
            if not anchored:
                problems.append(
                    f"{label}:{lineno}: local menu handle '{var}' from UI.Menu/MenuOverlay.new "
                    "is never stored in a global (Lua GC will free it and wipe its items)"
                )
    for lineno, raw in enumerate(raw_lines, 1):
        # Strip -- line comment outside quotes before checking GetDvarString("int_dvar")
        code_line = raw.split("--", 1)[0]
        m = RE_LUA_INT_DVAR_AS_STRING.search(code_line)
        if m:
            problems.append(
                f"{label}:{lineno}: engine int dvar '{m.group(1)}' read via Game.GetDvarString "
                "(must use Game.GetDvarInt)"
            )
        m_custom = RE_LUA_CUSTOM_DVAR_AS_INT.search(code_line)
        if m_custom:
            problems.append(
                f"{label}:{lineno}: custom type-7 string dvar '{m_custom.group(1)}' read via Game.GetDvarInt "
                "(returns string pointer address, not integer; must use Game.GetDvarString)"
            )
        if RE_LUA_EXEC_MINUS_SCORES.search(code_line):
            problems.append(
                f"{label}:{lineno}: forbidden Game.ExecuteCommand('-scores') "
                "(-scores is keybind-only, not a console command; bwded.dll calls CG_ScoresUp(0))"
            )
    for lineno, body in _lua_string_literals(source):
        m_dark = RE_LUA_DARK_COLOR_CODE.search(body)
        if m_dark:
            problems.append(
                f"{label}:{lineno}: forbidden dark/team-dependent IW5 color code '{m_dark.group(0)}' "
                "in UI string (^0/^8/^9 turn unreadable on dark cards; use ^7/^3/^2 instead)"
            )
    return problems


def _extract_lua_table_body(source: str, table_name: str) -> str | None:
    m = re.search(rf"(?m)^{re.escape(table_name)}\s*=\s*\{{", source)
    if not m:
        return None
    depth = 1
    i = m.end()
    while i < len(source) and depth > 0:
        if source[i] == "{":
            depth += 1
        elif source[i] == "}":
            depth -= 1
            if depth == 0:
                return source[m.end():i]
        i += 1
    return None


def _canonical_nextmatch_catalog() -> tuple[list[tuple[str, str]] | None, list[tuple[str, str]] | None]:
    if str(ROOT) not in sys.path:
        sys.path.insert(0, str(ROOT))
    if str(ROOT / "tools") not in sys.path:
        sys.path.insert(0, str(ROOT / "tools"))
    try:
        import botplay as bp  # type: ignore
        from codlab.games.iw5 import nextmatch as nmpage  # type: ignore
    except (ImportError, ModuleNotFoundError):
        return None, None

    lists = nmpage.page_lists(
        bp.next_match_map_choices(),
        {k: v["name"] for k, v in bp.BOTPLAY_MODES.items()},
        bp._rules_for,
    )
    maps = [(mid, mname) for mid, mname in lists["maps"]]
    modes = [(gid, gname) for gid, gname, _ in lists["modes"]]
    return maps, modes


def nextmatch_lua_problems(
    label: str,
    source: str,
    expected_maps: list[tuple[str, str]] | None = None,
    expected_modes: list[tuple[str, str]] | None = None,
) -> list[str]:
    """Verify bots_nextmatch.lua map/mode tables and non-popup contract."""
    problems: list[str] = []
    for lineno, code in strip_lua_comments_and_strings(source):
        if RE_LUA_SETPOPUP_TRUE.search(code):
            problems.append(
                f"{label}:{lineno}: forbidden ':SetPopup(true)' "
                "(Plutonium closes popup menus on any click outside the menu's own SetRect)"
            )
    if expected_maps is None or expected_modes is None:
        canon_maps, canon_modes = _canonical_nextmatch_catalog()
        if expected_maps is None:
            expected_maps = canon_maps
        if expected_modes is None:
            expected_modes = canon_modes

    maps_body = _extract_lua_table_body(source, "BW_NMMaps")
    if maps_body is None:
        problems.append(f"{label}: missing BW_NMMaps table")
    else:
        got_maps = RE_NM_MAP_ROW.findall(maps_body)
        if expected_maps is not None:
            if got_maps != expected_maps:
                problems.append(
                    f"{label}: BW_NMMaps ({len(got_maps)}) drifted from canonical nextmatch catalog ({len(expected_maps)})"
                )
        else:
            if len(got_maps) < 40:
                problems.append(f"{label}: BW_NMMaps has only {len(got_maps)} entries (expected >= 40)")
            seen_maps: set[str] = set()
            dup_maps = [mid for mid, _ in got_maps if mid in seen_maps or seen_maps.add(mid)]
            if dup_maps:
                problems.append(f"{label}: BW_NMMaps has duplicate map ids: {dup_maps[:5]}")

    modes_body = _extract_lua_table_body(source, "BW_NMModes")
    if modes_body is None:
        problems.append(f"{label}: missing BW_NMModes table")
    else:
        got_modes = [(gid, gname) for gid, gname, _ in RE_NM_MODE_ROW.findall(modes_body)]
        if expected_modes is not None:
            if got_modes != expected_modes:
                problems.append(
                    f"{label}: BW_NMModes ({len(got_modes)}) drifted from canonical nextmatch catalog ({len(expected_modes)})"
                )
        else:
            if len(got_modes) < 10:
                problems.append(f"{label}: BW_NMModes has only {len(got_modes)} entries (expected >= 10)")
            seen_modes: set[str] = set()
            dup_modes = [gid for gid, _ in got_modes if gid in seen_modes or seen_modes.add(gid)]
            if dup_modes:
                problems.append(f"{label}: BW_NMModes has duplicate mode ids: {dup_modes[:5]}")
    return problems


def ingame_lua_problems(label: str, source: str) -> list[str]:
    """Verify bots_ingame.lua non-popup contract, tab schema, row bounds, and protocol."""
    problems: list[str] = []
    for lineno, code in strip_lua_comments_and_strings(source):
        if RE_LUA_SETPOPUP_TRUE.search(code):
            problems.append(
                f"{label}:{lineno}: forbidden ':SetPopup(true)' "
                "(Plutonium closes popup menus on any click outside the menu's own SetRect)"
            )
    if 'BW_IGMenuName = "bots_ingame"' not in source:
        problems.append(f"{label}: missing BW_IGMenuName = \"bots_ingame\"")
    if "BW_IGMenu = menu" not in source:
        problems.append(f"{label}: missing global BW_IGMenu anchor (Lua GC safety)")
    tabs_body = _extract_lua_table_body(source, "BW_IGTabs")
    if tabs_body is None:
        problems.append(f"{label}: missing BW_IGTabs table")
    else:
        got_ids = [int(m) for m in re.findall(r'\bid\s*=\s*(\d+)', tabs_body)]
        if sorted(got_ids) != list(range(10)):
            problems.append(f"{label}: BW_IGTabs ids {got_ids} != expected set 0..9")
    rows_body = _extract_lua_table_body(source, "BW_IGTabRows")
    if rows_body is None:
        problems.append(f"{label}: missing BW_IGTabRows table")
    else:
        gsc_rows = [int(m) for m in re.findall(r'\bgsc_row\s*=\s*(-?\d+)', rows_body)]
        if not gsc_rows:
            problems.append(f"{label}: BW_IGTabRows has no gsc_row entries")
        bad_rows = [r for r in gsc_rows if r < 0 or r > 15]
        if bad_rows:
            problems.append(f"{label}: BW_IGTabRows has out-of-range gsc_row values {bad_rows} (must be 0..15)")
    for req in ("bwig_ready", "bwig_close", "bw_ig_open"):
        if f'"{req}"' not in source:
            problems.append(f"{label}: missing required protocol token '{req}'")
    return problems


def warfare_lua_problems(
    label: str,
    source: str,
    expected_categories: tuple[str, ...] | None = None,
    rows: list[Row] | None = None,
) -> list[str]:
    """Verify bots_warfare.lua BW_SidebarTabs covers every category and every tab fits <= BW_MaxRows."""
    problems: list[str] = []
    tabs_body = _extract_lua_table_body(source, "BW_SidebarTabs")
    if tabs_body is None:
        problems.append(f"{label}: missing BW_SidebarTabs table")
        return problems
    tab_ids = set(re.findall(r'\bid\s*=\s*"([^"]+)"', tabs_body))
    cats = expected_categories if expected_categories is not None else tuple(CATEGORIES.values())
    missing = [c for c in cats if c not in tab_ids]
    if missing:
        problems.append(
            f"{label}: BW_SidebarTabs missing category id(s) {missing} "
            "(update BW_SidebarTabs to match botmenu.CATEGORIES)"
        )
    max_rows_m = re.search(r'\bBW_MaxRows\s*=\s*(\d+)', source)
    if max_rows_m is None:
        problems.append(f"{label}: missing BW_MaxRows constant")
        return problems
    max_rows = int(max_rows_m.group(1))
    counts: dict[str, int] = {}
    has_pf_in_lobby = False
    has_personality = False
    if rows is not None:
        for r in rows:
            if r.category == "Lobby & Bots" and r.dvar == "bots_personality_force":
                has_pf_in_lobby = True
                continue
            counts[r.category] = counts.get(r.category, 0) + 1
            if r.category == "Personalities & Chat" and r.dvar == "bots_personality":
                has_personality = True
    else:
        settings_body = _extract_lua_table_body(source, "BW_Settings")
        if settings_body is not None:
            for cat, dv in re.findall(r'category\s*=\s*"([^"]+)"\s*,\s*dvar\s*=\s*"([^"]+)"', settings_body):
                if cat == "Lobby & Bots" and dv == "bots_personality_force":
                    has_pf_in_lobby = True
                    continue
                counts[cat] = counts.get(cat, 0) + 1
                if cat == "Personalities & Chat" and dv == "bots_personality":
                    has_personality = True
    # Mirror BW_rows_for_tab() injected virtual rows on Lobby & Bots,
    # and bots_personality_force moved right under bots_personality on Personalities & Chat.
    for v_sym in ("BW_RandomNamesSetting", "BW_LobbyShowArchSetting", "BW_LobbyShowChemSetting"):
        if v_sym in source:
            counts["Lobby & Bots"] = counts.get("Lobby & Bots", 0) + 1
    if has_pf_in_lobby and has_personality:
        counts["Personalities & Chat"] = counts.get("Personalities & Chat", 0) + 1
    for cat, n in sorted(counts.items()):
        if n > max_rows:
            problems.append(
                f"{label}: tab '{cat}' renders {n} rows > BW_MaxRows ({max_rows})"
            )
    return problems


def lua_ui_problems(ui_dir: Path = UI_DIR, rows: list[Row] | None = None) -> list[str]:
    problems: list[str] = []
    if not ui_dir.is_dir():
        return problems
    for path in sorted(ui_dir.glob("*.lua")):
        rel = str(path.relative_to(ROOT)) if path.is_relative_to(ROOT) else path.name
        text = path.read_text(encoding="utf-8")
        problems.extend(lua_source_problems(rel, text))
        if path.name == "bots_nextmatch.lua":
            problems.extend(nextmatch_lua_problems(rel, text))
        elif path.name == "bots_ingame.lua":
            problems.extend(ingame_lua_problems(rel, text))
        elif path.name == "bots_warfare.lua":
            problems.extend(warfare_lua_problems(rel, text, rows=rows))
    return problems


def check(rows: list[Row], expected: str, info: dict[str, dict]) -> list[str]:
    problems = []
    actual = OUT.read_text(encoding="utf-8") if OUT.is_file() else ""
    if actual != expected:
        problems.append(f"{OUT.relative_to(ROOT)} is stale; run python tools/botmenu.py")
    if not RUNTIME.is_file():
        problems.append(f"{RUNTIME.relative_to(ROOT)} is missing")
    else:
        runtime = RUNTIME.read_text(encoding="utf-8")
        try:
            expected_runtime = render_runtime(rows, runtime)
        except ValueError as exc:
            problems.append(str(exc))
        else:
            if runtime != expected_runtime:
                problems.append(
                    f"{RUNTIME.relative_to(ROOT)} has a stale embedded schema; "
                    "run python tools/botmenu.py"
                )
    names = {row.dvar for row in rows}
    if len(names) != len(rows):
        problems.append("generated schema contains duplicate dvars")
    problems.extend(coverage_problems(rows, info))
    problems.extend(custom_systems_problems(rows, info))
    problems.extend(lua_ui_problems(rows=rows))
    return problems


def selftest() -> int:
    fixture = '''addOptions()
{
    self AddMenu( "Main", 0, "Test", ::OpenSub, "man_loadout", "" );
    self AddBack( "man_loadout", "Main" );
    _tempDvar = getdvarint( "bots_bool" );
    self AddMenu( "man_loadout", 0, "Boolean: " + _temp, ::bot_func, "bool", _tempDvar );
    self AddMenu( "man_loadout", 1, "Number: " + getdvarint( "bots_number" ), ::bot_func, "number", getdvarint( "bots_number" ) );
}
'''
    got = menu_rows(fixture)
    expected = [("man_loadout", "bots_bool", "Boolean: ", "bot_func", "bool", 6),
                ("man_loadout", "bots_number", "Number: ", "bot_func", "number", 7)]
    ok = got == expected
    print(f"  {'PASS' if ok else 'FAIL'}  parses temporary and inline dvars")
    # The row forms _menu.gsc writes today, copied from its addOptions (a page, a flag with
    # its own handler and named words, a toggle on the generic flip, a three-way label split
    # over lines) and the generic handler as it stands there.
    forms = '''addOptions()
{
    self menu_page( "man_loadout", 0, "Test" );
    self menu_flag( "man_loadout", 0, "Flag: ", ::bot_func, "flag", getdvarint( "bots_flag" ), "YES", "no" );
    self menu_toggle( "man_loadout", 1, "Toggle: ", "bots_toggle", getdvarint( "bots_toggle" ), "Toggled: " );
    self menu_choice( "man_loadout", 2, "Pick: ", ::bot_func, "pick", getdvarint( "bots_pick" ),
        menu_pick( getdvarint( "bots_pick" ), 0, "a", 1, "b", 2, "c" ) );
    self menu_count( "man_loadout", 3, "Count %: ", ::bot_func, "count", getdvarint( "bots_count" ) );
}

menu_flip( dvar, now )
{
    if ( !self menu_callback_live() ) return;
    d = self.bot_menu_dispatch;
    setdvar( dvar, !now );
    say = d.session.option[ "Say" ];
}
'''
    forms_ok = menu_rows(forms) == [
        ("man_loadout", "bots_flag", "Flag: ", "bot_func", "flag", 4),
        ("man_loadout", "bots_toggle", "Toggle: ", "menu_flip", "bots_toggle", 5),
        ("man_loadout", "bots_pick", "Pick: ", "bot_func", "pick", 6),
        ("man_loadout", "bots_count", "Count %: ", "bot_func", "count", 8),
    ] and values_for("bots_toggle", "true", forms, "menu_flip", "bots_toggle") == (("0", "1"), True)
    # ... and what it refuses: a toggle showing one dvar and flipping another, a toggle
    # naming another dvar than the row asked about, and a generic handler that writes
    # anything but the opposite of its second argument into the dvar of its first.
    try:
        menu_rows(forms.replace('getdvarint( "bots_toggle" )', 'getdvarint( "bots_other" )'))
        mixed_refused = False
    except ValueError:
        mixed_refused = True
    forms_closed = (
        mixed_refused
        and values_for("bots_toggle", "1", forms, "menu_flip", "bots_other") == (("1",), False)
        and values_for("bots_toggle", "1", forms.replace("!now", "now + 1"),
                       "menu_flip", "bots_toggle") == (("1",), False)
        and values_for("bots_toggle", "1", forms.replace(
            "setdvar( dvar, !now );", "setdvar( dvar, !now ); setdvar( \"bots_x\", 1 );"),
            "menu_flip", "bots_toggle") == (("1",), False)
    )
    print(f"  {'PASS' if forms_ok else 'FAIL'}  parses page, flag, toggle and split rows")
    print(f"  {'PASS' if forms_closed else 'FAIL'}  locks mismatched toggles and a changed flip")
    ok = ok and forms_ok and forms_closed
    handlers = '''bot_func( a, b )
{
    switch ( a )
    {
        case "bool":
            setdvar( "bots_bool", !b );
            break;
        case "number":
            b += 10;
            if ( b > 60 )
            {
                b = 0;
            }
            setdvar( "bots_number", b );
            break;
        case "mode":
            setdvar( "bots_mode", ( b + 1 ) % 3 );
            break;
        case "team":
            if ( b == "one" )
            {
                setdvar( "bots_team", "two" );
            }
            else
            {
                setdvar( "bots_team", "one" );
            }
            break;
        case "ambiguous":
            if ( b )
            {
                setdvar( "bots_bad", b );
            }
            else
            {
                setdvar( "bots_bad", b + 1 );
            }
            break;
    }
}
'''
    ladders_ok = (
        values_for("bots_bool", "true", handlers, "bot_func", "bool")
        == (("0", "1"), True)
        and values_for("bots_number", "18", handlers, "bot_func", "number")
        == (("0", "10", "18", "20", "28", "30", "38", "40", "48",
             "50", "58", "60"), True)
        and values_for("bots_mode", "1", handlers, "bot_func", "mode")
        == (("0", "1", "2"), True)
        and values_for("bots_team", "one", handlers, "bot_func", "team")
        == (("two", "one"), True)
    )
    print(f"  {'PASS' if ladders_ok else 'FAIL'}  extracts handler-proven ladders")
    ambiguous = values_for(
        "bots_bad", "0", handlers, "bot_func", "ambiguous"
    ) == (("0",), False)
    wrong_case = values_for(
        "bots_bool", "true", handlers, "bot_func", "number"
    ) == (("true",), False)
    closed_ok = ambiguous and wrong_case
    print(f"  {'PASS' if closed_ok else 'FAIL'}  locks ambiguous and mismatched writers")
    front_end_ok = (
        frontend_values("bots_manage_fill", "0")
        == (tuple(str(value) for value in range(19)), True)
        and frontend_values("bots_team_amount", "0")
        == (tuple(str(value) for value in range(18)), True)
        and frontend_values("bots_skill", "regular")
        == (("mixed", "rookie", "casual", "regular", "veteran", "elite",
             "legend", "unc", "unfair", "aim_only"), True)
        and frontend_values("bots_skill_own_team", "same")
        == (("same", "mixed", "rookie", "casual", "regular", "veteran",
             "elite", "legend", "unc", "unfair", "aim_only"), True)
        and frontend_values("bots_personality_force", "rusher")
        == (("rusher", "camper", "sniper", "quickscoper", "demolitionist",
             "rambo", "sweat", "bot", "teamplayer", "coward", "loudmouth",
             "streamer", "gremlin", "rifleman", "lurker", "pointman", "heavy",
             "marksman", "rat", "femboy"), True)
    )
    print(f"  {'PASS' if front_end_ok else 'FAIL'}  derives reviewed lobby ladders")
    rendered = render([Row("Bot settings", "bots_bool", "Boolean: ", "true",
                           ("0", "1"), True, 6)])
    quoted = 'values = { "0", "1" }, editable = true' in rendered
    print(f"  {'PASS' if quoted else 'FAIL'}  renders proven boolean ladder")
    embedded = render_runtime(
        [Row("Bot settings", "bots_bool", "Boolean: ", "true",
             ("0", "1"), True, 6)],
        "head\n" + SCHEMA_BEGIN + "\nstale\n" + SCHEMA_END + "\ntail\n",
    )
    embed_ok = (embedded.startswith("head\n" + SCHEMA_BEGIN + "\nBW_Settings = {")
                and "stale" not in embedded and embedded.endswith("\ntail\n"))
    print(f"  {'PASS' if embed_ok else 'FAIL'}  embeds schema in registered Lua chunk")
    contract_rows = [
        Row(label, f"bots_fixture_{submenu}", "Fixture: ", "0",
            ("0", "1"), True, 6)
        for submenu, label in CATEGORIES.items()
    ]
    contract_info = {
        row.dvar: {"menu": ["fixture:6"]}
        for row in contract_rows
    }
    contract_info["bots_main_menu"] = {"menu": ["fixture:1"]}
    contract_info["bots_manage_add"] = {"menu": ["fixture:2"]}
    fixture_omit = frozenset({"bots_manage_add"})
    contract_ok = not coverage_problems(contract_rows, contract_info, fixture_omit)
    contract_bad = coverage_problems(
        contract_rows,
        {**contract_info, "bots_missing": {"menu": ["fixture:7"]}},
        fixture_omit,
    )
    catches_omission = contract_bad == ["schema omits menu dvar(s): bots_missing"]
    missing_category = coverage_problems(
        contract_rows[1:],
        {
            **{row.dvar: {"menu": ["fixture:6"]} for row in contract_rows[1:]},
            "bots_manage_add": {"menu": ["fixture:2"]},
        },
        fixture_omit,
    )
    catches_category = missing_category == [
        "schema omits menu category/categories: Lobby & Bots"
    ]
    exposed_omit = coverage_problems(
        contract_rows + [Row("Lobby & Bots", "bots_manage_add", "Add: ", "0",
                             ("0",), False, 2)],
        contract_info,
        fixture_omit,
    )
    catches_exposed_omit = exposed_omit == [
        "schema exposes deliberately omitted dvar(s): bots_manage_add"
    ]
    coverage_ok = (contract_ok and catches_omission and catches_category
                   and catches_exposed_omit)
    print(f"  {'PASS' if coverage_ok else 'FAIL'}  checks menu/schema coverage")
    custom_rows = [
        Row(CATEGORIES["man_streaks"], name, "System: ", "0", ("0", "1"), True, 6)
        for name in CUSTOM_SYSTEMS_DVARS
    ]
    custom_info = {
        row.dvar: {"default": "0", "menu": ["fixture:6"]}
        for row in custom_rows
    }
    custom_ok = not custom_systems_problems(custom_rows, custom_info)
    model_missing = custom_systems_problems(
        custom_rows,
        {**custom_info, "bots_future_model": {"default": "0", "menu": []}},
    )
    model_caught = any("bots_future_model" in problem for problem in model_missing)
    diagnostic_rows = custom_rows + [
        Row(CATEGORIES["man_streaks"], "bots_fixture_debug", "Debug: ", "0",
            ("0", "1"), True, 6)
    ]
    diagnostic_caught = any(
        "diagnostic" in problem
        for problem in custom_systems_problems(diagnostic_rows, custom_info)
    )
    custom_contract_ok = custom_ok and model_caught and diagnostic_caught
    print(f"  {'PASS' if custom_contract_ok else 'FAIL'}  guards curated system controls")
    read_default_src = (
        'addOptions()\n{\n'
        '  self menu_page( "man_streaks", 3, "Killstreaks" );\n'
        '  self menu_count( "man_streaks", 6, "Permanent anti-air carriers %: ", ::custom_systems, "aashare", maps\\mp\\bots\\_bot_streaks::ks_aa_share() );\n'
        '}\n'
    )
    rd_rows = menu_rows(read_default_src)
    read_default_ok = (len(rd_rows) == 1 and rd_rows[0][0] == "man_streaks" and rd_rows[0][1] == "bots_ks_aa_share"
                       and rd_rows[0][3] == "custom_systems" and rd_rows[0][4] == "aashare")
    print(f"  {'PASS' if read_default_ok else 'FAIL'}  parses read-time-default menu row")
    lua_clean = not lua_source_problems(
        "clean.lua",
        '-- type(x) tonumber(x) string.gsub math.floor ^0 ^8 ^9\n'
        'local s = "pairs(t) os.clock() ^7white ^3amber ^2green"\n'
        'local n = Game.GetDvarInt("party_partyPlayerCountNum")\n'
        'local t = "" .. n\n',
    )
    lua_catches_stdlib = len(lua_source_problems(
        "bots_warfare.lua",
        'local a = type(x)\n'
        'local b = tonumber("1")\n'
        'local c = tostring(1)\n'
        'for k, v in pairs(t) do end\n'
        'local d = string.gsub(s, "a", "b")\n'
        'local e = math.floor(1.5)\n'
        'local f = table.concat(t, "|")\n'
        'local g = os.clock()\n'
        'local h = Game.GetDvarString("party_partyPlayerCountNum")\n'
        'btn:IsVisible(fn)\n'
        'banner:OnFrame(fn)\n'
        'row:SetRect(-281.333, 35, 281, 19.5, 3, 1)\n'
        'local m = UI.MenuOverlay.new("menu_xboxlive_privatelobby")\n'
        'Game.ExecuteCommand("-scores")\n'
        'local clk = Game.GetDvarInt("bw_lobby_clock_ms")\n'
        'local fill = Game.GetDvarInt("bots_manage_fill")\n'
        'local c0 = "^0black"\n'
        'local c8 = "^8team"\n'
        'local c9 = "^9grey"\n',
    )) == 19
    lua_guard_ok = lua_clean and lua_catches_stdlib
    print(f"  {'PASS' if lua_guard_ok else 'FAIL'}  enforces zero-stdlib Plutonium Lua & GetDvarInt gate")
    nm_good = not nextmatch_lua_problems(
        "bots_nextmatch.lua",
        'BW_NMMaps = {\n    { id = "mp_dome", name = "Dome" },\n}\n'
        'BW_NMModes = {\n    { id = "war", name = "Team Deathmatch", short = "TDM" },\n}\n',
        expected_maps=[("mp_dome", "Dome")],
        expected_modes=[("war", "Team Deathmatch")],
    )
    nm_bad = len(nextmatch_lua_problems(
        "bots_nextmatch.lua",
        'menu:SetPopup(true)\n'
        'BW_NMMaps = {\n    { id = "mp_rust", name = "Rust" },\n}\n'
        'BW_NMModes = {\n    { id = "dom", name = "Domination", short = "Dom" },\n}\n',
        expected_maps=[("mp_dome", "Dome")],
        expected_modes=[("war", "Team Deathmatch")],
    )) == 3
    nm_parity_ok = nm_good and nm_bad
    print(f"  {'PASS' if nm_parity_ok else 'FAIL'}  enforces Next Match 41-map/12-mode parity & no-SetPopup gate")
    ig_good = not ingame_lua_problems(
        "bots_ingame.lua",
        'BW_IGMenuName = "bots_ingame"\n'
        'BW_IGMenu = menu\n'
        'BW_IGTabs = {\n'
        + "".join(f'    {{ id = {i}, name = "T{i}" }},\n' for i in range(10))
        + '}\n'
        'BW_IGTabRows = {\n    { { gsc_row = 0, kind = "toggle", label = "X" } },\n}\n'
        'local a = "bwig_ready"; local b = "bwig_close"; local c = "bw_ig_open"\n',
    )
    ig_bad = len(ingame_lua_problems(
        "bots_ingame.lua",
        'menu:SetPopup(true)\n'
        'BW_IGMenuName = "wrong"\n'
        'BW_IGTabs = { { id = 0, name = "OnlyOne" } }\n'
        'BW_IGTabRows = { { { gsc_row = 19, kind = "step", label = "Bad" } } }\n',
    )) == 8
    ig_guard_ok = ig_good and ig_bad
    print(f"  {'PASS' if ig_guard_ok else 'FAIL'}  enforces In-Game Bot Menu tabs/bounds/no-SetPopup/protocol gate")
    wf_good = not warfare_lua_problems(
        "bots_warfare.lua",
        'BW_MaxRows = 15\n'
        'BW_Settings = {\n'
        + "".join(f'    {{ category = "Senses & Movement", dvar = "bots_s{i}" }},\n' for i in range(15))
        + '    { category = "Lobby & Bots", dvar = "bots_personality_force" },\n'
        + '    { category = "Personalities & Chat", dvar = "bots_personality" },\n'
        + '}\n'
        'BW_RandomNamesSetting = {}\n'
        'BW_SidebarTabs = {\n'
        + "".join(f'    {{ id = "{c}", label = "{c}" }},\n' for c in CATEGORIES.values())
        + '}\n',
    )
    wf_bad_cat = len(warfare_lua_problems(
        "bots_warfare.lua",
        'BW_MaxRows = 15\n'
        'BW_SidebarTabs = {\n    { id = "Senses & Hearing", label = "Old" },\n}\n',
        expected_categories=("Senses & Movement",),
    )) == 1
    wf_bad_overflow = len(warfare_lua_problems(
        "bots_warfare.lua",
        'BW_MaxRows = 15\n'
        'BW_Settings = {\n'
        + "".join(f'    {{ category = "Personalities & Chat", dvar = "bots_p{i}" }},\n' for i in range(14))
        + '    { category = "Personalities & Chat", dvar = "bots_personality" },\n'
        + '    { category = "Lobby & Bots", dvar = "bots_personality_force" },\n'
        + '}\n'
        'BW_SidebarTabs = {\n'
        + "".join(f'    {{ id = "{c}", label = "{c}" }},\n' for c in CATEGORIES.values())
        + '}\n',
    )) == 1
    wf_guard_ok = wf_good and wf_bad_cat and wf_bad_overflow
    print(f"  {'PASS' if wf_guard_ok else 'FAIL'}  enforces Lobby BW_SidebarTabs category-match & <= BW_MaxRows gate")
    all_ok = (ok and ladders_ok and closed_ok and front_end_ok and quoted and embed_ok
              and coverage_ok and custom_contract_ok and read_default_ok and lua_guard_ok
              and nm_parity_ok and ig_guard_ok and wf_guard_ok)
    print("selftest:", "OK" if all_ok else "BROKEN")
    return 0 if all_ok else 1


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--write", action="store_true", help="regenerate bots_settings.lua and bots_warfare.lua (default)")
    parser.add_argument("--check", action="store_true", help="refuse a stale generated schema")
    parser.add_argument("--selftest", action="store_true", help="exercise the parser and renderer")
    args = parser.parse_args()
    if args.selftest:
        return selftest()

    try:
        info = dvars.scan()
        rows = current_rows(info)
    except ValueError as exc:
        print(f"botmenu: {exc}", file=sys.stderr)
        return 1
    generated = render(rows)
    try:
        runtime = render_runtime(rows, RUNTIME.read_text(encoding="utf-8"))
    except (OSError, ValueError) as exc:
        print(f"botmenu: {exc}", file=sys.stderr)
        return 1
    if args.check:
        problems = check(rows, generated, info)
        for problem in problems:
            print(f"  ** {problem}")
        print(f"botmenu: {len(rows)} dvars, {len(problems)} problem(s)")
        return 1 if problems else 0

    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(generated, encoding="utf-8", newline="\n")
    RUNTIME.write_text(runtime, encoding="utf-8", newline="\n")
    print(f"{OUT.relative_to(ROOT)} + {RUNTIME.relative_to(ROOT)}: {len(rows)} dvars")
    return 0


if __name__ == "__main__":
    sys.exit(main())
