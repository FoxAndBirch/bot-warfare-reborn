"""Run xensik's gsc-tool over the mod: parse always, compile when it can.

`gsccheck.py` is a text-level check -- balanced delimiters, unterminated
strings, cross-file `::` targets, `#include` paths.  It cannot see anything the
grammar would catch, and a *generated* file is exactly the input most likely to
get the grammar wrong.  This runs the real IW5 front end instead.

Two passes, because they need different things:

  parse    needs nothing but the mod.  Always runs.  Catches syntax, with a
           line and column.
  compile  additionally resolves every `#include`, so it needs the *stock game*
           scripts -- `common_scripts/utility`, `maps/mp/_utility`,
           `maps/mp/gametypes/_hud_util`.

What compile adds over parse, measured rather than assumed:

  * an **unqualified call to a function that exists nowhere** -- not in the
    file, not in any `#include`d file, not in the builtin table.  This is the
    one that matters: it is the likeliest codegen bug after plain syntax, and
    neither parse nor gsccheck can see it (gsccheck checks unqualified calls
    per file and treats every include as external).
  * a **bad `#include` path**, including one into the stock tree, which
    gsccheck deliberately skips as external.

What it does **not** catch, so do not rely on it for these: argument counts,
into builtins or into the mod's own functions; and `file::function()` calls
naming a function that does not exist -- GSC resolves those at runtime, so the
compiler accepts any path.  gsccheck still covers `::` targets inside the tree,
which is why both tools run.

gsc-tool resolves includes from `.gsc` **source** when it is present; the
"couldn't open ...gscbin" in its error is only the last candidate it tried, so
nothing needs pre-compiling.  All the compile pass needs is a tree with the
stock scripts and the mod overlaid on top -- which is what `merged_tree()`
builds.

Point it at a checkout of the Plutonium IW5 GSC source (the **master** branch of
github.com/SkyN9ne/Plutonium-IW5-GSC) with `IW5_GSC_STOCK`, or drop it at one of
`SEARCH`.  Absent, the compile pass reports how to enable itself and is skipped;
parse still runs.  A stock tree that *is* present and unhappy is fatal.

Usage:  python tools/gsctool.py src
"""

from __future__ import annotations

import atexit
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
TOOL = REPO / "tools" / "gsc" / "gsc-tool.exe"

SEARCH = [
    Path.home() / "Downloads" / "Plutonium-IW5-GSC-master",
    REPO / "tools" / "iw5-gsc",
]

# Plutonium's added bot builtins.  gsc-tool knows retail IW5's builtin table and
# nothing else, so every one of these is reported as "couldn't determine
# function call type" -- a false positive, not a bug.  They live in exactly one
# file (maps/mp/bots/_bot_engine.gsc), which is what makes allowing them by
# *name* safe: any other error in that file still fails the build.
PLUTO_BUILTINS = {
    "botaction", "botstop", "botmovement",
    "botmeleeparams", "botremoteangles", "botangles",
}

UNKNOWN_CALL = re.compile(
    r"^\[ERROR\]:compiler:(?P<file>.+?):(?P<line>\d+):(?P<col>\d+): "
    r"couldn't determine function call type")


def stock_tree() -> Path | None:
    env = os.environ.get("IW5_GSC_STOCK")
    cands = ([Path(env)] if env else []) + SEARCH
    for c in cands:
        if (c / "common_scripts" / "utility.gsc").is_file():
            return c
    return None


# One merged tree per (src, stock) per PROCESS, so two checks cannot clobber each
# other's compiled output; removed at exit.
_MERGED: dict[tuple[str, str], Path] = {}
_MERGE_PREFIX = "botwarfare-gscmerge-"
_STALE_SECONDS = 2 * 60 * 60


def _stock_base(stock: Path) -> Path:
    """The read-only 20 MB stock copy, shared and created once.

    Built in a staging directory and renamed into place, so a process that loses
    the race throws its own copy away rather than writing into a tree somebody
    else is already reading.  Nothing ever deletes this, which is what makes it
    safe to share.
    """
    base = Path(tempfile.gettempdir()) / "botwarfare-gscstock"
    if (base / "common_scripts" / "utility.gsc").is_file():
        return base
    staging = Path(tempfile.mkdtemp(prefix="botwarfare-gscstock-new-"))
    try:
        shutil.copytree(stock, staging, dirs_exist_ok=True)
        os.replace(staging, base)
    except OSError:
        shutil.rmtree(staging, ignore_errors=True)
        if not (base / "common_scripts" / "utility.gsc").is_file():
            raise
    return base


def _sweep_stale() -> None:
    """Drop merged trees older than two hours, whose process is long gone."""
    root = Path(tempfile.gettempdir())
    now = time.time()
    for d in root.glob(_MERGE_PREFIX + "*"):
        try:
            if d.is_dir() and now - d.stat().st_mtime > _STALE_SECONDS:
                shutil.rmtree(d, ignore_errors=True)
        except OSError:
            pass


def merged_tree(src: Path, stock: Path) -> Path:
    """Stock scripts with the mod overlaid, in a tree private to this process.

    The mod is copied *last* so a file overriding a stock one wins, which is the
    precedence the game itself uses.

    **Why private**: a shared directory races when concurrent checks or builds
    rebuild, clean, or read the same compiled output at once (causing missing
    files or PermissionError failures). Giving each invocation a private temp
    tree keeps parallel builds isolated.

    The stock half is still shared, because it is read-only and identical for
    everyone: it is hardlinked into this tree, so a private tree costs directory
    entries rather than 20 MB.  Only the mod files are real copies.  Building from
    nothing each run also removes the staleness the old manifest existed to
    prevent: a file deleted or renamed in src cannot live on here and satisfy an
    `#include` that the game would then fail.

    Cached per (src, stock) within the process, so a second call does not rebuild.
    """
    key = (str(src.resolve()), str(stock.resolve()))
    hit = _MERGED.get(key)
    if hit is not None and (hit / "common_scripts" / "utility.gsc").is_file():
        return hit

    _sweep_stale()
    base = _stock_base(stock)
    cache = Path(tempfile.mkdtemp(prefix=_MERGE_PREFIX + str(os.getpid()) + "-"))

    for p in base.rglob("*"):
        dst = cache / p.relative_to(base)
        if p.is_dir():
            dst.mkdir(parents=True, exist_ok=True)
            continue
        dst.parent.mkdir(parents=True, exist_ok=True)
        try:
            os.link(p, dst)          # same volume: no copy, and no writer
        except OSError:
            shutil.copy2(p, dst)

    for p in src.rglob("*"):
        if not p.is_file():
            continue
        dst = cache / p.relative_to(src)
        dst.parent.mkdir(parents=True, exist_ok=True)
        if dst.exists():
            dst.unlink()             # never write through a hardlink into the base
        shutil.copy2(p, dst)

    _MERGED[key] = cache
    atexit.register(shutil.rmtree, cache, True)
    return cache


def is_false_positive(src: Path, detail: str) -> bool:
    """True for a Plutonium builtin gsc-tool has never heard of."""
    m = UNKNOWN_CALL.match(detail.strip())
    if not m:
        return False
    if Path(m.group("file")).as_posix() != "maps/mp/bots/_bot_engine.gsc":
        return False
    p = src / m.group("file")
    if not p.is_file():
        return False
    lines = p.read_text(encoding="utf-8", errors="replace").splitlines()
    i = int(m.group("line")) - 1
    if not 0 <= i < len(lines):
        return False
    called = re.findall(r"([A-Za-z_]\w*)\s*\(", lines[i])
    return any(c in PLUTO_BUILTINS for c in called)


def run(mode: str, files: list[Path], src: Path, cwd: Path,
        allow_false_positives: bool) -> list[str]:
    errs = []
    for p in files:
        rel = p.relative_to(src).as_posix()
        # Relative path with cwd at the tree root: gsc-tool resolves both the
        # script and its includes against the working directory.
        r = subprocess.run(
            [str(TOOL), "-m", mode, "-g", "iw5", "-s", "pc", "-y", rel],
            cwd=cwd, capture_output=True, text=True)
        if not r.returncode:
            continue
        out = (r.stdout + r.stderr).strip().splitlines()
        detail = next((ln for ln in out if "ERROR" in ln), out[-1] if out else "")
        if allow_false_positives and is_false_positive(src, detail):
            continue
        errs.append(f"{rel}: {detail.strip()}")
    return errs


def main(root: str) -> int:
    src = Path(root).resolve()
    if not src.is_dir():
        print(f"{src} is not a directory")
        return 1

    if not TOOL.is_file():
        print(f"gsc-tool not found at {TOOL} -- skipping both passes.\n"
              f"Get it from https://github.com/xensik/gsc-tool/releases "
              f"(windows-x64) and unzip it there.")
        return 0

    files = sorted(src.rglob("*.gsc"))

    errs = run("parse", files, src, src, allow_false_positives=False)
    for e in errs:
        print(e)
    print(f"gsc-tool parse:   {len(files)} file(s), {len(errs)} problem(s)")
    if errs:
        return 1

    stock = stock_tree()
    if stock is None:
        print("gsc-tool compile: skipped -- no stock IW5 GSC tree.\n"
              "  Clone github.com/SkyN9ne/Plutonium-IW5-GSC (master branch) and\n"
              "  set IW5_GSC_STOCK to it, or put it at tools/iw5-gsc/.")
        return 0

    cwd = merged_tree(src, stock)
    errs = run("comp", files, src, cwd, allow_false_positives=True)
    for e in errs:
        print(e)
    print(f"gsc-tool compile: {len(files)} file(s), {len(errs)} problem(s)  "
          f"[stock: {stock}]")
    return 1 if errs else 0


if __name__ == "__main__":
    args = sys.argv[1:]
    sys.exit(main(args[0] if args else "src"))
