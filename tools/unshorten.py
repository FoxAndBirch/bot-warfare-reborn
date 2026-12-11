#!/usr/bin/env python
"""Turn the short function names of a shortened bot-mod pack back into the source's names.

    python tools/unshorten.py console.log                 # prints the text with names restored
    python tools/unshorten.py --map PATH console.log      # PATH: names.txt, an .iwd holding one, or a folder
    python tools/unshorten.py --file maps/mp/bots/_bot.gsc staged.gsc   # a bare short name means this file's
    some command | python tools/unshorten.py

A pack built with `build.py --shorten` carries short function names (an underscore and three
characters) and a map, `names.txt`, inside the iwd and beside it in
`botwarfare/dist/shortened/`. A script error's stack frames, or anything else the GAME prints
about a function, shows the short name. This puts the long one back, whole words only.

**Since 2026-10-29 one short name can stand for several functions**, in files that never see
each other (botwarfare/tools/shorten.py). The game names the file beside the function, and
that is what says which:

    at function "_2v0" in file "maps/mp/bots/_bot_choose.gsc"                   a stack frame
    Scr_EmitFunction: function "_fe4" in file "..." referenced unknown function _x1y from script ...
    LinkFile: ... referenced unknown function _x1y (8a2c) from script ...
    maps\\mp\\bots\\_bot_utility::_x1y                                            a qualified name in GSC text

A short name with no file beside it is decoded when it stands for one function, and otherwise
written as all of them, `{bot_one|bot_two}` -- never as a guess. Both forms of names.txt are
read: the old `short long` lines (one function each, whatever the file) and format 2's
`short long file...`.

Without --map it looks for `botwarfare/dist/shortened/z_svr_bots.names.txt`, then for the map inside
the installed `storage/iw5/z_svr_bots.iwd`. USE THE MAP OF THE PACK THAT RAN: two builds of
different commits give one short name to different functions.
"""
from __future__ import annotations

import os
import re
import sys
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
MAP_NAME = "names.txt"
SHORT_WORD = re.compile(r"(?<![A-Za-z0-9_])_[0-9a-z]{3}(?![A-Za-z0-9_])")
#: A function and its file, as the game prints them together.
IN_FILE = re.compile(r'function "(?P<fn>[^"\s]+)" in file "(?P<file>[^"]+)"')
FROM_SCRIPT = re.compile(r"function (?P<fn>[A-Za-z0-9_]+)(?: \([0-9A-Fa-f]+\))? from script (?P<file>[^\s\"']+)")
#: A qualified name in GSC text: the path before `::` is the file it is looked up in.
QUALIFIED = re.compile(r"(?<![A-Za-z0-9_\\/])(?P<file>[A-Za-z_][A-Za-z0-9_]*(?:[\\/][A-Za-z_][A-Za-z0-9_]*)*)"
                       r"[ \t]*::[ \t]*(?P<fn>_[0-9a-z]{3})(?![A-Za-z0-9_])")

Entry = tuple[str, tuple[str, ...]]          # (long name, the files that define it; () if not known)


def norm_file(path: str) -> str:
    """A script path the way names.txt writes it: forward slashes, lower case, `.gsc`."""
    p = path.strip().strip("'\"").replace("\\", "/").lower()
    while p.startswith("./"):
        p = p[2:]
    return p if p.endswith(".gsc") else p + ".gsc"


def parse_map(text: str) -> dict[str, list[Entry]]:
    """short -> [(long, files)], from the lines of a names.txt of either form; comment lines start
    with #. An old `short long` line has no files."""
    out: dict[str, list[Entry]] = {}
    for line in text.splitlines():
        parts = line.split()
        if len(parts) >= 2 and not line.startswith("#"):
            out.setdefault(parts[0], []).append((parts[1], tuple(norm_file(f) for f in parts[2:])))
    return out


def load_map(path: Path) -> dict[str, list[Entry]]:
    path = Path(path)
    if path.is_dir():
        path = path / MAP_NAME
    if path.suffix.lower() == ".iwd":
        with zipfile.ZipFile(path) as z:
            if MAP_NAME not in z.namelist():
                return {}                      # a pack that was not shortened: nothing to turn back
            return parse_map(z.read(MAP_NAME).decode("ascii", "replace"))
    return parse_map(path.read_text(encoding="ascii", errors="replace"))


def default_map() -> dict[str, list[Entry]]:
    beside = REPO / "botwarfare" / "dist" / "shortened" / "z_svr_bots.names.txt"
    if beside.is_file():
        return load_map(beside)
    local = os.environ.get("LOCALAPPDATA")
    if local:
        iwd = Path(local) / "Plutonium" / "storage" / "iw5" / "z_svr_bots.iwd"
        if iwd.is_file():
            return load_map(iwd)
    return {}


def _entries(mapping, short: str) -> list[Entry]:
    got = mapping.get(short)
    if got is None:
        return []
    if isinstance(got, str):                   # a plain {short: long}, built by hand
        return [(got, ())]
    return list(got)


def resolve(mapping, short: str, file: str | None = None) -> str | None:
    """The long name of `short`, in `file` if one is given; None if the map does not have it.
    Several functions and nothing to tell them apart: `{one|two}`."""
    entries = _entries(mapping, short)
    if not entries:
        return None
    if file:
        f = norm_file(file)
        hit = sorted({name for name, files in entries if f in files})
        if len(hit) == 1:
            return hit[0]
    names = sorted({name for name, _ in entries})
    return names[0] if len(names) == 1 else "{" + "|".join(names) + "}"


def unshorten(text: str, mapping, file: str | None = None) -> str:
    """`text` with every whole-word short name that is in `mapping` replaced by its long name: by
    the file the game prints beside it where there is one, else by `file`, else only where the
    short name stands for one function. `mapping` is load_map()'s, or a plain {short: long}."""
    if not mapping:
        return text
    out = []
    for line in text.splitlines(keepends=True):
        where: dict[int, str] = {}             # start of a short word -> the file it belongs to
        for rx in (IN_FILE, FROM_SCRIPT, QUALIFIED):
            for m in rx.finditer(line):
                if SHORT_WORD.fullmatch(m.group("fn")):
                    where.setdefault(m.start("fn"), m.group("file"))

        def back(m):
            name = resolve(mapping, m.group(), where.get(m.start(), file))
            return m.group() if name is None else name
        out.append(SHORT_WORD.sub(back, line))
    return "".join(out)


def main(argv: list[str]) -> int:
    mapping = None
    file = None
    files = []
    k = 0
    while k < len(argv):
        if argv[k] == "--map" and k + 1 < len(argv):
            mapping = load_map(Path(argv[k + 1]))
            k += 2
        elif argv[k] == "--file" and k + 1 < len(argv):
            file = argv[k + 1]
            k += 2
        elif argv[k] in ("-h", "--help"):
            print(__doc__)
            return 0
        else:
            files.append(argv[k])
            k += 1
    if mapping is None:
        mapping = default_map()
    if not mapping:
        print("unshorten: no map found (or the pack was not shortened); text passed through unchanged",
              file=sys.stderr)
    sources = [Path(f).read_bytes().decode("latin1") for f in files] if files else [sys.stdin.read()]
    for text in sources:
        sys.stdout.write(unshorten(text, mapping, file))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
