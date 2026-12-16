"""Pack src/ into z_svr_bots.iwd and optionally install it.

An .iwd is a plain zip, so this is a zip of src/ with the paths the game
expects.  The output deliberately keeps the upstream filename: Plutonium loads
every .iwd in storage/iw5, so shipping this under a new name would load both
copies of the mod at once.

    python build.py            # -> dist/z_svr_bots.iwd
    python build.py --install  # also copies it into the Plutonium storage folder
    python build.py --check    # validate the GSC first (also run before install)
    python build.py --check --shorten   # compact navigation data, shorten names, enforce bytecode budget
    python build.py --check --ships ordinary   # the name table of the UNSHORTENED pack must fit
    python build.py --install-menu-probes
    python build.py --remove-menu-probes

--install REFUSES a dirty src/ and names the paths; --force-dirty overrides it.
--allow-dirty PATH exempts that one path and nothing else. Weapon Lab's bot
calibration writes its generated table into src/ and then installs, so without
it the gate refuses the very file it was asked to ship.

The two menu-probe commands stage only the three P1-P4 Lua sources under
storage/iw5/ui_mp/.  They neither build nor install the IWD.  They refuse to
overwrite a same-named file, and removal refuses a file whose bytes differ
from the tracked probe source.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
SRC = HERE / "src"
DIST = HERE / "dist"
NAME = "z_svr_bots.iwd"
#: Identity written into the archive; codlab/botmod.py reads it.
VERSION_NAME = "version.txt"
#: Where --shorten packs. Never dist/ itself: dist/z_svr_bots.iwd is the pack of the
#: source, a recovery point the Weapon Lab and NOTES lean on. The map sits beside the
#: shortened pack under this name, and inside it as names.txt.
DIST_SHORT = DIST / "shortened"
NAMES_BESIDE = "z_svr_bots.names.txt"
MENU_PROBE_DIR = HERE / "ui" / "probes"
MENU_PROBE_NAMES = (
    "bwprobe.lua",
    "bwprobe_main.lua",
    "menu_xboxlive_privatelobby.lua",
)
FINAL_MENU_DIR = HERE / "ui"
FINAL_MENU_NAMES = (
    "bots_ingame.lua",
    "bots_nextmatch.lua",
    "bots_warfare.lua",
    "bw_ded_status.lua",
    "menu_xboxlive_privatelobby.lua",
)
T4_ROOT = HERE / "games" / "t4"
T4_DIST_ROOT = DIST / "t4"
T4_DIST_RAW = T4_DIST_ROOT / "raw"
T4_MOD_NAME = "mp_bwr"
T4_MOD_DESCRIPTION = "BWR"
T4_LEGACY_MOD_NAMES = ("mp_botwarfare",)
T4_DIST_UI_FF = T4_DIST_ROOT / "mods" / T4_MOD_NAME / "mod.ff"


def storage_dir() -> Path:
    local = os.environ.get("LOCALAPPDATA")
    if not local:
        raise SystemExit("LOCALAPPDATA is not set; pass the path with --dest")
    return Path(local) / "Plutonium" / "storage" / "iw5"


#: Set by check() when the source fits the table that ships and NOT the ordinary one.
ORDINARY_OVER: list[str] = []


def canon_gate(tree: Path, ships: str) -> tuple[int, str]:
    """canoncheck on `tree`, failing only for the table named: (exit code, what it printed)."""
    r = subprocess.run([sys.executable, str(HERE / "tools" / "canoncheck.py"), str(tree), "--ships", ships],
                       capture_output=True, text=True)
    return r.returncode, (r.stdout or "") + (r.stderr or "")


def check(tree: Path = SRC, ships: str = "shortened") -> None:
    # `tree` is src/, or a staged copy of it with the function names shortened
    # (--shorten). The four passes that read scripts take the tree. The menu schema
    # and the calibration constants are about the SOURCE, found there by name, and
    # are never asked of a renamed tree.
    if tree == SRC:
        # The lobby schema is generated from _menu.gsc rather than edited by hand.
        # It is not packed into the IWD yet, but a GSC-menu change must not silently
        # leave its future front end stale.
        r = subprocess.run([sys.executable, str(HERE.parent / "tools" / "botmenu.py"),
                            "--check"])
        if r.returncode:
            raise SystemExit("bot menu schema check failed; not building")

    r = subprocess.run([sys.executable, str(HERE / "tools" / "gsccheck.py"), str(tree), "bots"])
    if r.returncode:
        raise SystemExit("gsccheck failed; not building")

    # Second pass: the real IW5 front end -- parse always, and a full compile
    # when a stock GSC tree is available.  gsccheck is a text-level check and
    # cannot see anything the grammar would catch, which is the failure a
    # generated file is most likely to have.  Skips itself if the tool is absent.
    r = subprocess.run([sys.executable, str(HERE / "tools" / "gsctool.py"), str(tree)])
    if r.returncode:
        raise SystemExit("gsc-tool failed; not building")

    # xsk's local-stack trap: a `break` out of a block that created a local
    # shifts every local read after the loop, and nothing errors at the misread
    # Compiles and disassembles every file and checks every jump,
    # after proving on its own canaries that it still catches the trap.
    r = subprocess.run([sys.executable, str(HERE / "tools" / "localbalance.py"), str(tree)])
    if r.returncode:
        raise SystemExit("localbalance failed; not building")

    # A builtin METHOD with no multiplayer handler compiles and links, and its first call kills the
    # server at address 0 (e.g. calling dodamage on an entity with no MP handler).
    # About 300 such names; tools/nullmethods.py refuses any call of one in the tree.
    r = subprocess.run([sys.executable, str(HERE.parent / "tools" / "nullmethods.py"), str(tree)])
    if r.returncode:
        raise SystemExit("nullmethods failed: a method with no MP handler is called; not building")

    # A call through level.bot_builtins wider than its adapter wrapper loses its extra arguments: the engine prints
    # OP_checkclearparams, drops them and goes on, so the DLL answers a call that lost its
    # values. The recoil twin's first job stormed 192,851 times on it (2026-11-11). tools/callshape.py checks every
    # builtin call against the shipped adapter's wrapper widths and each declared op against its glue.
    r = subprocess.run([sys.executable, str(HERE / "tools" / "callshape.py"), str(tree)])
    if r.returncode:
        raise SystemExit("callshape failed: a builtin call does not fit its adapter wrapper; not building")

    # The engine's own limit, which none of the passes above can see: every script name with
    # no built-in id shares one 49,152-byte buffer per level load, and a build over it
    # compiles clean and then does not boot (49,152-byte canonical string buffer). On
    # 2026-10-02 four function names did that to the whole mod.
    #
    # The gate sits on the table of the pack THIS invocation makes for a game (`ships`). The
    # mod has shipped shortened since 2026-10-02, and until 2026-10-06 the source was judged
    # on the ordinary table all the same: with --shorten too, ahead of the shortened build,
    # so a source 594 bytes over on the ordinary table could not be packed although the
    # shortened one had 21,383 bytes left. A staged tree is judged as it is packed whatever
    # `ships` says.
    code, said = canon_gate(tree, ships)
    sys.stdout.write(said)
    sys.stdout.flush()
    if code:
        raise SystemExit(f"canoncheck failed: the script names no longer fit the engine's {ships} table, "
                         "or it could not be computed (the lines above say which); not building")
    if tree == SRC and "note: the ordinary table would NOT load" in said:
        ORDINARY_OVER.append(said)

    if tree == SRC:
        check_constants()


def check_constants() -> None:
    """Third pass: the class medians the calibration table is normalised against.

    **This guard existed and was not in the path anyone runs.**
    `botcal.check_mod_constants()` has always covered `bot_reload_secs` and
    `bot_reload_need`, and NOTES says so -- but it was wired only into
    `tools/check.py`, the Weapon Lab's web/Python pre-flight. The documented
    gate before touching the mod is `build.py --check`, which ran gsccheck and
    gsc-tool and never this. So the one coupling in the project that NOTES
    calls out as "not a lying panel, it is a wrong decision in game" was
    checked by a command nobody editing GSC has a reason to run.

    Why these two constants are special, and why the answer is NOT to move them
    into the generated table: they are the stock class MEDIANS that botcal
    normalises `cal.reload` and `cal.need` against. The per-weapon fact is
    already in the table as the multiplier; the median is the denominator that
    multiplier was measured against. Move it and every row in the shipped table
    silently becomes a multiplier on a different quantity.

    Non-fatal on an import failure. The mod tree has to stay buildable without
    the Weapon Lab's dependencies -- a gate that cannot run must not become a
    gate that blocks.
    """
    try:
        sys.path.insert(0, str(HERE.parent))
        from codlab.games.iw5.botcal import check_mod_constants
    except Exception as exc:  # noqa: BLE001
        print(f"MOD_CONSTANTS: skipped ({exc.__class__.__name__}: {exc})")
        return

    drift = check_mod_constants(SRC)
    if drift:
        for d in drift:
            print(f"  DRIFT  {d}")
        raise SystemExit(
            "MOD_CONSTANTS drifted from the GSC; not building. These are the "
            "class medians the calibration table is normalised against -- a "
            "mismatch means every reload multiplier in the shipped table is a "
            "multiplier on a different quantity. Fix the GSC or update "
            "MOD_CONSTANTS in codlab/games/iw5/botcal.py, whichever is wrong.")
    print("MOD_CONSTANTS: in step with the GSC")


def sha12(p: Path) -> str:
    """The first 12 hex of a file's sha256: enough to compare two builds by eye."""
    h = hashlib.sha256()
    with p.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()[:12]


def source_stamp() -> str:
    """The commit src/ was packed from, with a marker when that tree is dirty.

    A dirty tree is NOT an error: installing a worktree carrying uncommitted probe
    edits is ordinary here. The marker exists so the claim "I installed <hash>" is
    never made silently about bytes that are not that hash.
    """
    def git(*args: str) -> str | None:
        try:
            r = subprocess.run(["git", "-C", str(HERE), *args],
                               capture_output=True, text=True, timeout=20)
        except (OSError, subprocess.SubprocessError):
            return None
        return r.stdout.strip() if r.returncode == 0 else None

    head = git("rev-parse", "--short=12", "HEAD")
    if head is None:
        return "nogit"
    dirty = git("status", "--porcelain", "--", str(SRC))
    return head + ("+dirty" if dirty else "")


def release_tag() -> str:
    """The tag this build is on, or "" when the commit is not tagged.

    Only an exact tag counts. `git describe` would answer
    "v1.0.0-7-gabc1234" for any commit after a tag, and a user reading
    "you are running v1.0.0" about a build seven commits past it is worse
    than being told nothing.
    """
    try:
        r = subprocess.run(["git", "-C", str(HERE), "describe", "--tags",
                            "--exact-match"],
                           capture_output=True, text=True, timeout=20)
    except (OSError, subprocess.SubprocessError):
        return ""
    return r.stdout.strip() if r.returncode == 0 else ""


def version_member() -> bytes:
    """Identity for the archive, so an installed mod can name itself.

    codlab reads this to tell Lively from upstream Bot Warfare and to show
    which release is installed. Without it a shipped .iwd is anonymous and
    the only way to recognise this fork is to sniff for a function name --
    which works, but cannot tell 1.0 from 1.4.

    **No build date, deliberately.** The fixed ZipInfo timestamps below
    exist so the same source gives the same bytes, and that cost two
    sessions to establish (2026-09-14). A date here would undo it: every
    build of one commit would hash differently again. Both fields are
    functions of the commit, so they preserve it.

    `key=value` lines, because codlab ignores keys it does not know and
    this file can then grow without a matching change over there.
    """
    return (f"version={release_tag()}\r\n"
            f"src={source_stamp()}\r\n").encode("utf-8")

def src_dirty(where: Path = SRC) -> list[str] | None:
    """Uncommitted paths under src/ (or `where`), or None when git could not answer.

    Same scope as source_stamp: the bytes being packed come from src/, so a dirty
    tools/ or a dirty document is not a reason to block an install. Untracked paths
    count -- a new .gsc nobody has added yet is exactly what a reader needs to know
    about -- and runs/ is nowhere near src/, so there is no noise to filter.
    """
    try:
        r = subprocess.run(["git", "-C", str(HERE), "--no-optional-locks", "status",
                            "--porcelain", "--", str(where)],
                           capture_output=True, text=True, timeout=20)
    except (OSError, subprocess.SubprocessError):
        return None
    if r.returncode:
        return None
    return [ln for ln in r.stdout.splitlines() if ln.strip()]


def refuse_if_dirty(force: bool = False, allow: tuple[Path, ...] = ()) -> None:
    """Stop an install whose bytes are not the commit its stamp will name.

    **This lives in install(), not in main().** A guard that covers one entry point
    reads from inside exactly like a guard: the helper this replaces was real, worked,
    and guarded the chain path while four hand-installs went round it in a day without
    one error message. Any future caller reaching for install() gets the gate too.

    Why at the moment of the copy rather than by looking first: several sessions share
    this tree, and "it was clean when I checked" has a shelf life of minutes -- the
    answer changed three times during one exchange on 2026-09-19.

    A tree git cannot describe is not a tree shown clean, so that refuses too, with its
    own text. Both refusals print the override, because a reader meets them in a hurry.
    """
    paths = src_dirty()

    if paths is None:
        if force:
            print("--force-dirty: git could not describe src/; installing anyway")
            return
        raise SystemExit(
            "REFUSING to install: git could not describe src/, so this tree cannot be\n"
            "shown clean. A tree that cannot be shown clean is not a clean tree.\n"
            "Pass --force-dirty to install anyway.")

    # --allow-dirty. Git resolves each exempt path itself, so the comparison is
    # between two lines of its own porcelain output, which are always relative to
    # the repo root: no spelling of the path (slashes, relative to where) can make
    # an exemption silently miss, or silently cover a second file.
    exempt: set[str] = set()
    for p in allow:
        exempt.update(src_dirty(p) or ())
    allowed = [p for p in paths if p in exempt]
    paths = [p for p in paths if p not in exempt]
    if allowed:
        print(f"--allow-dirty: installing {len(allowed)} uncommitted path(s) "
              "by request:")
        print("\n".join("  " + p for p in allowed))

    if not paths:
        return

    shown = paths[:20]
    more = len(paths) - len(shown)
    listing = "\n".join("  " + p for p in shown)

    if force:
        print(f"--force-dirty: installing from a DIRTY src/ -- {len(paths)} "
              f"uncommitted path(s), which may not all be yours:")
        print(listing)
        if more:
            print(f"  ... and {more} more")
        return

    raise SystemExit(
        f"REFUSING to install: {len(paths)} uncommitted path(s) under src/ --\n"
        + listing
        + (f"\n  ... and {more} more" if more else "")
        + "\nThe installed bytes would not be the commit the stamp names, and with"
          "\nseveral sessions sharing this tree they may not be yours. Commit or stash"
          "\nthem, install from a clean worktree, or pass --force-dirty to install"
          "\nanyway.")


def build(tree: Path = SRC, out_dir: Path = DIST, *, diagnostics=None) -> Path:
    """Pack src/ into dist/z_svr_bots.iwd, atomically.

    `tree` and `out_dir` exist for --shorten, which packs a staged copy of src/ into
    dist/shortened/. dist/z_svr_bots.iwd itself is only ever the pack of the source.

    **Written to a temporary name in the same directory and then replaced**, so a
    reader never sees a half-written archive. --install copies this file, and
    Plutonium loads whatever .iwd it finds, so a partial write here is an installed
    partial mod: the game would load a truncated zip, or an install would copy one.
    Two checks running at once on one checkout is enough to cause it, which with
    several sessions and background chains is routine rather than exotic (the same
    day, 2026-09-14, that a shared merged tree cost two incidents; see
    tools/gsctool.py merged_tree).

    os.replace is atomic on the same volume, and dist/ is the same directory, which
    is why the temporary file is made here rather than in the system temp folder.
    """
    out_dir.mkdir(parents=True, exist_ok=True)
    out = out_dir / NAME
    files = sorted(p for p in tree.rglob("*") if p.is_file())

    fd, tmpname = tempfile.mkstemp(prefix=NAME + ".", suffix=".part", dir=out_dir)
    os.close(fd)
    tmp = Path(tmpname)
    try:
        with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED) as z:
            for p in files:
                # A FIXED timestamp, so the same source gives the same bytes.
                # zipfile stamps each entry with the file mtime, and a fresh git
                # checkout sets mtimes at checkout time, so the same commit built
                # in two worktrees produced two different hashes (measured
                # 2026-09-14: adb65fb710ad against b07a20958fb5 for one commit).
                # That made the hash name a build instance rather than a source,
                # and two sessions comparing hashes to decide whether batches are
                # poolable would have rejected a legitimate pool. Dropping the
                # mtimes loses nothing: no mod loader reads them, Plutonium loads
                # every .iwd in storage by name.
                zi = zipfile.ZipInfo(p.relative_to(tree).as_posix(),
                                     date_time=(1980, 1, 1, 0, 0, 0))
                zi.compress_type = zipfile.ZIP_DEFLATED
                zi.create_system = 3          # the host OS is not part of the mod
                zi.external_attr = 0o644 << 16
                z.writestr(zi, p.read_bytes())
            # Identity, on the same fixed timestamp as everything else so it
            # cannot be the one member that makes two builds of one commit
            # differ. Last, so it never shadows a real source file.
            vi = zipfile.ZipInfo(VERSION_NAME, date_time=(1980, 1, 1, 0, 0, 0))
            vi.compress_type = zipfile.ZIP_DEFLATED
            vi.create_system = 3
            vi.external_attr = 0o644 << 16
            if diagnostics is not None:
                import diagnostic_manifest
                version = version_member()
                mi = zipfile.ZipInfo(diagnostic_manifest.MEMBER, date_time=(1980, 1, 1, 0, 0, 0))
                mi.compress_type = zipfile.ZIP_DEFLATED
                mi.create_system = 3
                mi.external_attr = 0o644 << 16
                z.writestr(mi, diagnostic_manifest.selected_bytes(tree, diagnostics, version))
                z.writestr(vi, version)
            else:
                z.writestr(vi, version_member())
        os.replace(tmp, out)
    except BaseException:
        tmp.unlink(missing_ok=True)
        raise

    kb = out.stat().st_size / 1024
    print(f"{out}  ({len(files)} files, {kb:.0f} KB)")
    # The same sha an --install will print, so a build and the install that
    # follows it can be compared without hashing anything by hand.
    print(f"build: sha {sha12(out)} src {source_stamp()}")
    return out


#: --weapons: "pack" stages the weapon table through tools/weaponpack.py (the operand codec, as before);
#: "native" through tools/weaponblock.py (a stub and a data block botnav.dll reads; weapon-table-native).
WEAPONS = "pack"

#: The weapon table a --shorten build stages when --weapons does not say (native weapon-table
#: 11-09 Q2 and the 11-10 slot): the shipped pack is native. botnav.dll answers it through the adapter's
#: botnav_op_v1 row, and Bot-Play's pinned pair (tools/botplay.py PAIR) carries both. An ordinary build stages
#: no table at all, so it keeps its source's operand table ("pack"). tools/agentlab/freeze.py reads this line
#: (weapontable_jobs.SHIPS_NATIVE) to tell a pin that ships native from one that does not.
SHIPPED_WEAPONS = "native"


def shipped_weapons(shorten: bool, asked: str | None) -> str:
    """The weapon table this build stages: what --weapons asked, else SHIPPED_WEAPONS for --shorten, else pack."""
    return asked or (SHIPPED_WEAPONS if shorten else "pack")


#: --tables: "source" compiles the data tables as written; "native" through tools/datablock.py (config_schema,
#: diff_add and build_name_leans as stubs whose rows botnav.dll reads from their members' blocks; gsc-to-dll).
TABLES = "source"

#: The data tables a --shorten build stages when --tables does not say: the shipped pack is
#: native, as the weapon table is. botnav.dll answers them through the adapter's botnav_op_v1 row (datablock_open_v1,
#: datablock_rows_v1), and Bot-Play's pinned pair (tools/botplay.py PAIR) carries both; --install refuses unless that
#: pair answers every member (datablock.pair_problems). An ordinary build compiles them as written ("source").
SHIPPED_TABLES = "native"


def shipped_tables(shorten: bool, asked: str | None) -> str:
    """The data tables this build stages: what --tables asked, else SHIPPED_TABLES for --shorten, else source."""
    return asked or (SHIPPED_TABLES if shorten else "source")


#: --nativecut: "cut" stages tools/nativecut.py over the tree first, so every function botnav.dll answers ships with
#: only its native first line, its GSC body cut (nativecut.json names them;
#: ruling 11-11); "none" packs the bodies, the parity build a lab twin compares the DLL against. A cut pack whose
#: DLL cannot answer runs that subsystem OFF, so --install of a cut pack refuses unless Bot-Play's pair serves it.
NATIVECUT = "none"

#: What a --shorten build stages when --nativecut does not say: the shipped pack is cut. A lab twin's candidate asks
#: for "none" (its job's nativecut), since the twin runs the GSC body beside the DLL.
SHIPPED_NATIVECUT = "cut"


def shipped_nativecut(shorten: bool, asked: str | None) -> str:
    """The cut this build stages: what --nativecut asked, else SHIPPED_NATIVECUT for --shorten, else none."""
    return asked or (SHIPPED_NATIVECUT if shorten else "none")


def check_shipped_bytecode(tree: Path) -> dict:
    """Reject a shipping tree whose heaviest map misses the engine's margin."""
    sys.path.insert(0, str(HERE / "tools"))
    import packweigh

    weighed = packweigh.weigh_tree(tree)
    if weighed["holes"]:
        raise SystemExit("shipping bytecode budget incomplete: " + str(weighed["holes"]))
    loads = packweigh.loads(weighed)
    if not loads:
        raise SystemExit("shipping bytecode budget has no map exposure")
    heaviest, _, charged = loads[0]
    word, room = packweigh.verdict(charged)
    print(f"shipping bytecode: {heaviest} charged {charged}, ceiling {packweigh.CEILING_CHARGED}, "
          f"room {room}, required {packweigh.REFUSE_WITHIN}: {word}")
    if word != "FITS":
        raise SystemExit("shipping bytecode budget failed; nothing packed")
    return {"profile": "compact-navigation-data-and-shortened-functions", "heaviest_map": heaviest,
            "ceiling_charged": packweigh.CEILING_CHARGED, "minimum_room": packweigh.REFUSE_WITHIN,
            "room": room, "maps": [{"map": m, "bytecode": b, "charged": c} for m, b, c in loads],
            "known_compiler_exceptions": sorted(weighed["known"])}


def build_diagnostics(selection: str, shortened: bool) -> Path:
    """Validated staging only: source and the legacy all archive stay untouched."""
    sys.path.insert(0, str(HERE / "tools"))
    import diagnosticpack
    import diagnostic_manifest
    if selection == "all":
        out = build_shortened() if shortened else build()
    else:
        with tempfile.TemporaryDirectory(prefix="botwarfare-diagnostics-") as work:
            result = diagnosticpack.stage(SRC, Path(work) / "selected", selection=selection)
            target = DIST / "diagnostics" / diagnostic_manifest.variant(result.manifest) / ("shortened" if shortened else "ordinary")
            if shortened:
                out = build_shortened(result.tree, target, diagnostics=result.manifest)
            else:
                check(result.tree, ships="ordinary")
                check_shipped_bytecode(result.tree)
                out = build(result.tree, target, diagnostics=result.manifest)
    diagnostic_manifest.sidecar(out)  # outside the IWD; legacy capabilities remain UNKNOWN
    return out


def build_shortened(tree: Path = SRC, out_dir: Path = DIST_SHORT, *, diagnostics=None) -> Path:
    """Pack lossless navigation/weapon operands and shortened names, checked first.

    Original waypoint and area literals stay in src/. Strict staging encoders keep
    every field, ordered link and provider operand while replacing assignment
    bytecode with data. Manifests travel as waypoints.json and areas.json.
    The final tree must satisfy the
    unchanged all-map bytecode ceiling and margin before any archive is written.

    The engine keeps every script name it has no id for in one 49,152-byte table per
    level load, and the mod's function names are two thirds of it (the
    canonical string buffer"). tools/shorten.py stages a copy of src/ with those names
    replaced by short ones and refuses unless gsc-tool's listing of every staged file
    equals the source's under the map. src/ itself is never changed.

    The staged tree then goes through the same four script passes as the source, so
    canoncheck judges the names that are actually packed. The map travels inside the
    iwd as names.txt and is written beside it, for tools/unshorten.py: a script error
    from this pack shows short names.

    It is written to dist/shortened/, never to dist/z_svr_bots.iwd: that path is the
    pack of the source, which a recovery copies by hand with no refusal in the way.
    """
    sys.path.insert(0, str(HERE / "tools"))
    import shorten
    import waypointpack
    import areapack
    import weaponpack
    import defaultpack
    import fieldpack
    import packweigh
    import gsctool
    import json
    has_stock = gsctool.stock_tree() is not None

    work = Path(tempfile.mkdtemp(prefix="botwarfare-shorten-"))
    staged = work / "src"
    try:
        try:
            if NATIVECUT == "cut":
                # First, so every later stage, the budget and the checks see the pack as it ships.
                import nativecut
                manifest = nativecut.load_manifest()
                cut_stats = nativecut.cut_tree(tree, work / "nativecut", sorted(manifest["subsystems"]), manifest)
                tree = work / "nativecut"
                print(f"nativecut: {json.dumps(cut_stats, sort_keys=True)} (the shipped cut; --nativecut none packs the bodies)")
            compacted = work / "waypoints"
            data_manifest = waypointpack.compact_tree(tree, compacted)
            (compacted / "waypoints.json").write_text(
                json.dumps(data_manifest, sort_keys=True, indent=2) + "\n", encoding="utf-8", newline="\n")
            print(f"waypointpack: {len(data_manifest['waypoints'])} literal tables; original sources unchanged")
            area_stage = work / "area"
            area_manifest = areapack.compact_tree(compacted, area_stage)
            (area_stage / "areas.json").write_text(
                json.dumps(area_manifest, sort_keys=True, indent=2) + "\n", encoding="utf-8", newline="\n")
            print("areapack: literal provider operands staged; callbacks and source data unchanged")
            # Compile the ORIGINAL literal table before its numbers become strings.
            # This is not a raw-tree budget judgment; the final physical tree is weighed below.
            if has_stock:
                logical_code, _ = packweigh.file_bytecode(weaponpack.TABLE, area_stage)
                print(f"weaponpack logical compile: {weaponpack.TABLE} bytecode {logical_code}")
            weapon_stage = work / "weapons"
            if WEAPONS == "native":
                import weaponblock
                block_stats = weaponblock.compact_tree(area_stage, weapon_stage)
                print(f"weaponblock: {block_stats['rows']} rows, {block_stats['kick_answers']} kick and "
                      f"{block_stats['time_answers']} time answers in the data block; the logical table restores exactly")
                # The operand helper is called only by the operand table. With the stub in its place nothing calls
                # it, and the pool gate weighs every script of the tree, so it leaves the native pack: a script
                # still naming it refuses the build instead.
                callers = [p.relative_to(weapon_stage).as_posix() for p in weapon_stage.rglob("*.gsc")
                           if p.relative_to(weapon_stage).as_posix() != weaponpack.HELPER and
                           "_bot_weaponpack" in p.read_text(encoding="utf-8", errors="replace")]
                if callers:
                    raise ValueError(f"the native table leaves the operand helper uncalled, but {callers[:3]} name it")
                if has_stock:
                    helper_code, _ = packweigh.file_bytecode(weaponpack.HELPER, weapon_stage)
                    (weapon_stage / weaponpack.HELPER).unlink()
                    print(f"weaponblock: the operand helper {weaponpack.HELPER} is called by nothing and left out "
                          f"(bytecode {helper_code})")
                else:
                    (weapon_stage / weaponpack.HELPER).unlink()
                    print(f"weaponblock: the operand helper {weaponpack.HELPER} is called by nothing and left out")
            else:
                weapon_manifest = weaponpack.compact_tree(area_stage, weapon_stage)
                print(f"weaponpack: {weapon_manifest['table']['numeric_operands']} typed operands; original source and constructors unchanged")
            table_stage = weapon_stage
            if TABLES == "native":
                import datablock
                table_stage = work / "tables"
                table_stats = datablock.compact_tree(weapon_stage, table_stage)
                if datablock.mutant():
                    print(f"datablock: PROOF MUTANT {datablock.mutant()} (DATABLOCK_MUTANT): this pack is wrong on "
                          f"purpose, for the lab comparison to catch; it never ships")
                print("datablock: " + ", ".join(f"{t} {s['rows']} rows (stamp {s['stamp']})" for t, s in table_stats.items()) +
                      "; each member restores to its source exactly")
            default_stage = work / "defaults"
            default_manifest = defaultpack.compact_tree(table_stage, default_stage, protect=shorten.REPLACEABLE)
            print(f"defaultpack: {default_manifest['sites']} literal guards in {len(default_manifest['modules'])} scripts; replaceable tables unchanged")
            field_stage = work / "fields"
            field_manifest = fieldpack.compact_tree(default_stage, field_stage, protect=shorten.REPLACEABLE)
            print(f"fieldpack: {field_manifest['groups']} eight-field groups in {len(field_manifest['modules'])} scripts; all outputs unchanged by design")
            plan = shorten.shorten(field_stage, staged)
        except (shorten.Refuse, ValueError, packweigh.WeighError) as exc:
            raise SystemExit(f"data staging/shorten refused; not building: {exc}")
        print("shorten: " + shorten.summary(plan))
        check(staged)
        if WEAPONS == "native":
            # Invariant check: the weapon data block survives every stage, the
            # shortener's included; its stamp is the stub's; the member is under the DLL's cap; and the stub,
            # botnav.dll's source and the operand codec name one widest bot_cal_row.
            import weaponblock
            problems = weaponblock.check_member((staged / weaponblock.TABLE).read_bytes())
            if problems:
                raise SystemExit("the native weapon table did not survive staging: " + "; ".join(problems) + "; nothing packed")
            print(f"weaponblock: the staged member carries its block, its stamp is the stub's, rows up to {weaponblock.ROW_MAX} on every side")
        if TABLES == "native":
            # The blocks survive every stage, the shortener's included, and the gate hands botnav.dll each block's
            # own stamp (exact match, refused per shape, single gate).
            import datablock
            problems = []
            blocks = {}
            for t, spec in datablock.TABLES.items():
                raw = (staged / spec["member"]).read_bytes()
                problems += datablock.check_member(t, raw)
                if not problems:
                    blocks[spec["member"]] = datablock.parse_block(raw.decode("utf-8"))["stamp"]
            gate = datablock.staged_gate_stamps(staged)
            if not problems and gate != blocks:
                problems.append(f"the gate hands {gate}, the blocks carry {blocks}")
            if problems:
                raise SystemExit("the native data tables did not survive staging: " + "; ".join(problems) + "; nothing packed")
            print(f"datablock: {len(blocks)} staged members carry their blocks, and the gate hands each its stamp")
        if has_stock:
            budget = check_shipped_bytecode(staged)
            (staged / "bytecode-budget.json").write_text(
                json.dumps(budget, sort_keys=True, indent=2) + "\n", encoding="utf-8", newline="\n")
        else:
            print("shipping bytecode: skipped -- no stock IW5 GSC tree")
        out = build(staged, out_dir, diagnostics=diagnostics)
        shutil.copy2(staged / shorten.MAP_NAME, out_dir / NAMES_BESIDE)
        # A second line the queue reads, beside "build: sha ...": two builds of one
        # commit, one shortened and one not, must never be taken for each other.
        print(f"build: shortened 1 names {len(plan.mapping)} map {shorten.map_hash(plan)}")
        return out
    finally:
        shutil.rmtree(work, ignore_errors=True)


def install(iwd: Path, dest: Path | None, names: bool = False,
            force_dirty: bool = False, allow_dirty: tuple[Path, ...] = ()) -> None:
    # Before the backup, before the copy: a refusal must leave the installed mod
    # exactly as it was.
    refuse_if_dirty(force_dirty, allow_dirty)

    dest = dest or storage_dir()
    if not dest.is_dir():
        raise SystemExit(f"{dest} does not exist -- is Plutonium installed and run once?")

    # THE SHIP GATE (tools/poolgate.py): a NEW pack installs only if every
    # map load ships by the per-map table; a pack he has already run (installed now, kept beside it as
    # .bak-<sha12>, or on headless-queue/loaded-packs.json) may go back at any time. Before the backup,
    # before the copy, like every refusal here.
    sys.path.insert(0, str(HERE / "tools"))
    import poolgate
    try:
        may, lines = poolgate.may_install(iwd, dest, HERE.parent)
    except (poolgate.GateError, OSError, ValueError) as exc:
        raise SystemExit(f"REFUSING to install: the ship gate could not decide ({exc}); nothing was copied.")
    for text in lines:
        print(text)
    if not may:
        raise SystemExit("REFUSING to install a pack that does not ship on every map (tools/poolgate.py, "
                         "botwarfare/tools/pool-ceilings.json); nothing was copied.")

    target = dest / NAME
    backup = dest / (NAME + ".stock")

    # Keep one copy of whatever was there before, so uninstalling is a rename.
    if target.exists() and not backup.exists():
        shutil.copy2(target, backup)
        print(f"backed up the existing mod to {backup.name}")

    shutil.copy2(iwd, target)
    # Hashed from the INSTALLED file, not from the source: this line exists
    # because on 2026-09-14 a chain installed a stale iwd, eight servers ran a
    # build nobody had reviewed, and every run spec recorded the hash the chain
    # believed it had installed. Printing both at the moment of the copy makes
    # that mismatch visible immediately rather than after the servers have run.
    print(f"install: sha {sha12(target)} src {source_stamp()}")
    print(f"installed to {target}")

    install_names(dest, force=names)


def install_names(dest: Path, force: bool = False) -> None:
    """Drop in the bot name list, if the user does not already have one.

    Names are Plutonium's business, not the mod's: addtestclient() assigns them
    from storage/iw5/bots.txt and no GSC builtin changes them afterwards.  The
    mod reads them back and lets them bias which archetype a bot gets, so the
    list is worth shipping -- but never worth overwriting without being asked,
    because an existing one is somebody's own.  --names says to overwrite.

    Order in that file matters more than it looks: Plutonium hands out names
    from the top, so the first dozen lines *are* a twelve-bot lobby.  The
    shipped list is interleaved across the archetype leanings for exactly that
    reason -- grouping it by category, which is how it reads most naturally,
    produces a lobby that is half TTV handles.
    """
    src = HERE / "assets" / "bots.txt"
    if not src.is_file():
        return

    target = dest / "bots.txt"
    if target.exists() and not force:
        print(f"kept your existing {target.name} ({target.stat().st_size} bytes)"
              " -- pass --names to replace it")
        return

    shutil.copy2(src, target)
    n = sum(1 for line in src.read_text().splitlines() if line.strip())
    print(f"installed {n} bot names to {target}")


def menu_probe_sources() -> list[Path]:
    """Return the exact P1-P4 Lua source set, or stop before any copy."""
    sources = [MENU_PROBE_DIR / name for name in MENU_PROBE_NAMES]
    missing = [str(source) for source in sources if not source.is_file()]
    if missing:
        raise SystemExit("missing Bot Warfare menu probe source(s):\n  "
                         + "\n  ".join(missing))
    return sources


def final_menu_sources() -> list[Path]:
    """Return the complete final Lua-menu source set, or stop before any copy."""
    sources = [FINAL_MENU_DIR / name for name in FINAL_MENU_NAMES]
    missing = [str(source) for source in sources if not source.is_file()]
    if missing:
        raise SystemExit("missing Bot Warfare final menu source(s):\n  "
                         + "\n  ".join(missing))
    return sources


def menu_probe_target(dest: Path) -> Path:
    """Return the existing Lua-menu directory beneath a storage root."""
    if not dest.is_dir():
        raise SystemExit(f"{dest} does not exist -- is Plutonium installed and run once?")
    target = dest / "ui_mp"
    if not target.is_dir():
        raise SystemExit(f"{target} does not exist -- refusing to create a guessed UI path")
    return target


def stage_menu_files(sources: list[Path], dest: Path, label: str) -> None:
    """Copy a named Lua set atomically enough for a live menu directory."""
    target = menu_probe_target(dest)
    occupied = [target / source.name for source in sources if (target / source.name).exists()]
    if occupied:
        raise SystemExit(f"REFUSING to stage {label}; target name(s) already exist:\n  "
                         + "\n  ".join(str(path) for path in occupied)
                         + "\nRemove or inspect them manually; this command never overwrites Lua files.")

    copied: list[Path] = []
    try:
        for source in sources:
            installed_path = target / source.name
            shutil.copy2(source, installed_path)
            copied.append(installed_path)
    except BaseException:
        # The collision check above avoids ordinary partial copies; this closes
        # the remaining disk-error or interruption path before it can leave an
        # incomplete probe set in the live UI directory.
        for installed_path in copied:
            installed_path.unlink(missing_ok=True)
        raise
    print(f"staged {len(sources)} {label} in {target}")
    print("Start IW5 only after confirming it is closed during the copy; see BOT-MENU.md.")


def remove_menu_files(sources: list[Path], dest: Path, label: str) -> None:
    """Remove only unchanged files that this source tree could have staged."""
    target = menu_probe_target(dest)
    installed = [(source, target / source.name) for source in sources
                 if (target / source.name).exists()]
    if not installed:
        print(f"no {label} found in {target}")
        return

    changed = [installed_path for source, installed_path in installed
               if source.read_bytes() != installed_path.read_bytes()]
    if changed:
        raise SystemExit(f"REFUSING to remove changed {label} file(s):\n  "
                         + "\n  ".join(str(path) for path in changed)
                         + "\nTheir bytes no longer match this source tree.")

    for _, installed_path in installed:
        installed_path.unlink()
    print(f"removed {len(installed)} {label} from {target}")


def install_menu_probes(dest: Path) -> None:
    """Stage the live P1-P4 probes without touching the IWD or stock Lua files."""
    stage_menu_files(menu_probe_sources(), dest, "Bot Warfare P1-P4 menu probes")


def remove_menu_probes(dest: Path) -> None:
    """Remove only unchanged P1-P4 files that this source tree could have staged."""
    remove_menu_files(menu_probe_sources(), dest, "Bot Warfare P1-P4 menu probes")


def install_final_menu(dest: Path) -> None:
    """Stage the final lobby UI and its generated schema as one named Lua set."""
    r = subprocess.run([sys.executable, str(HERE.parent / "tools" / "botmenu.py"),
                        "--check"])
    if r.returncode:
        raise SystemExit("bot menu schema check failed; refusing to stage final menu")
    stage_menu_files(final_menu_sources(), dest, "Bot Warfare final menu files")


def remove_final_menu(dest: Path) -> None:
    """Remove only unchanged final lobby UI files from a prior staging run."""
    remove_menu_files(final_menu_sources(), dest, "Bot Warfare final menu files")


def selftest_menu_files(sources: list[Path], label: str) -> None:
    """Exercise one named Lua set's all-or-nothing staging contract."""
    with tempfile.TemporaryDirectory() as td:
        dest = Path(td) / "storage"
        target = dest / "ui_mp"
        target.mkdir(parents=True)

        stage_menu_files(sources, dest, label)
        copied = [target / source.name for source in sources]
        if any(not path.is_file() for path in copied):
            raise SystemExit(f"{label} selftest: staging did not copy every source")
        if any(source.read_bytes() != copied[index].read_bytes()
               for index, source in enumerate(sources)):
            raise SystemExit(f"{label} selftest: staged bytes differ from source")

        try:
            stage_menu_files(sources, dest, label)
        except SystemExit:
            pass
        else:
            raise SystemExit(f"{label} selftest: staging overwrote an existing file")

        copied[0].write_bytes(copied[0].read_bytes() + b"-- changed\n")
        try:
            remove_menu_files(sources, dest, label)
        except SystemExit:
            pass
        else:
            raise SystemExit(f"{label} selftest: removal deleted a changed file")
        if not copied[0].is_file():
            raise SystemExit(f"{label} selftest: changed file disappeared")

        copied[0].write_bytes(sources[0].read_bytes())
        remove_menu_files(sources, dest, label)
        if any(path.exists() for path in copied):
            raise SystemExit(f"{label} selftest: removal left a tracked file behind")

        copy2 = shutil.copy2
        copies = 0

        def fail_second_copy(source: Path, installed_path: Path) -> Path:
            nonlocal copies
            copies += 1
            if copies == 2:
                raise OSError("fixture copy failure")
            return copy2(source, installed_path)

        shutil.copy2 = fail_second_copy
        try:
            try:
                stage_menu_files(sources, dest, label)
            except OSError:
                pass
            else:
                raise SystemExit(f"{label} selftest: fixture copy did not fail")
        finally:
            shutil.copy2 = copy2
        if any(path.exists() for path in copied):
            raise SystemExit(f"{label} selftest: failed staging left a partial file set")


def selftest_canon_gate() -> None:
    """The name-table gate fires when the pack that ships would overflow, and does not
    over-fire on today's source. Three inputs, each asked both ways, on scratch copies.

    The probes are sized from today's own room and not fixed, so that the day the ordinary
    table does go over (which this change exists to survive) the test still asks its question
    and is not itself the false alarm."""
    def left(said: str, label: str) -> tuple[int, int]:
        m = re.search(rf"canoncheck: {label}\s.*-- (-?\d+) bytes, (-?\d+) names left", said)
        if not m:
            raise SystemExit(f"name-table gate selftest: no '{label}' line to read:\n{said}")
        return int(m.group(1)), int(m.group(2))

    def tree_with(base: Path, name: str, functions: list[str]) -> Path:
        dest = base / name / "src"
        shutil.copytree(SRC, dest)
        (dest / "maps" / "mp" / "bots" / "_zz_gateprobe.gsc").write_text(
            "".join(f"{fn}()\n{{\n\treturn 1;\n}}\n\n" for fn in functions), encoding="utf-8", newline="\n")
        return dest

    def expect(what: str, ok: bool, said: str) -> None:
        if not ok:
            raise SystemExit(f"name-table gate selftest FAILED: {what}\n{said}")

    # 1. Today's source. On the table that ships it must pass: a refusal here is the gate
    #    over-firing or the source really not fitting, and the build would say the same.
    code, said = canon_gate(SRC, "shortened")
    expect("today's source is refused on the table that ships", code == 0, said)
    ordinary_bytes, _ = left(said, "ordinary")
    _, names = left(said, "shortened")
    # Short names in use. Since 2026-10-29 functions of files that never see each other share
    # them (tools/shorten.py), so K new functions in ONE new file cost K minus these.
    shared = re.search(r"into (\d+) short names", said)
    shorts = int(shared.group(1)) if shared else 0
    code_o, said_o = canon_gate(SRC, "ordinary")
    expect("on the ordinary table the exit code disagrees with the room it prints",
           code_o == (1 if min(left(said_o, "ordinary")) < 0 else 0), said_o)

    work = Path(tempfile.mkdtemp(prefix="botwarfare-gate-"))
    try:
        # 2. Enough 30-character functions to put the ORDINARY table over (31 bytes each there,
        #    5 shortened): the shortened pack still fits, and says the ordinary one would not load.
        count = max(ordinary_bytes, 0) // 31 + 2
        longer = tree_with(work, "bytes", [f"gateprobe_a_long_function_n{i:03d}" for i in range(count)])
        code, said = canon_gate(longer, "shortened")
        expect(f"{count} long functions: the shortened table should still pass, with the note",
               code == 0 and "note: the ordinary table would NOT load" in said, said)
        code, said = canon_gate(longer, "ordinary")
        expect(f"{count} long functions: the ordinary table should be refused", code == 1 and "FAIL" in said, said)
        # 3. More functions than there are slots left: over on NAMES. They are in one file, which
        #    sees them all, so each needs its own short name; the short names already in the pack
        #    can be reused and no more, so it takes that many more to be over.
        many_n = names + shorts + 3
        many = tree_with(work, "names", [f"gp{i:04d}" for i in range(many_n)])
        for ships in ("shortened", "ordinary"):
            code, said = canon_gate(many, ships)
            expect(f"{many_n} functions: the {ships} table should be refused for names",
                   code == 1 and "names over" in said, said)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print(f"name-table gate selftest: OK -- today's source passes on the table that ships; {count} long "
          f"functions pass shortened and fail ordinary; {many_n} functions in one file fail both")


def selftest() -> None:
    """Exercise both probe and final Lua staging contracts in temporary trees."""
    selftest_menu_files(menu_probe_sources(), "Bot Warfare P1-P4 menu probes")
    selftest_menu_files(final_menu_sources(), "Bot Warfare final menu files")

    print("menu staging selftest: OK")
    selftest_canon_gate()


def storage_dir_t4() -> Path:
    local = os.environ.get("LOCALAPPDATA")
    if not local:
        raise SystemExit("LOCALAPPDATA is not set; pass the path with --dest")
    return Path(local) / "Plutonium" / "storage" / "t4"


def t4_stage_plan(t4_root: Path = T4_ROOT) -> list[tuple[Path, Path]]:
    """Return (source_path, relative_storage_path) pairs to stage under `storage/t4/`.

    Mod-scoped layout: all MP bot `.gsc` scripts (`scripts/mp/botwarfare.gsc` +
    `maps/mp/bots/*.gsc`) stage inside `mods/mp_bwr/` alongside `mod.ff` and
    `description.txt` so vanilla/online launches (`fs_game=""`, plugins disabled)
    NEVER autoload Bot Warfare scripts or crash compiling `botnav_t4_op()`, while
    `botchat.t4.txt` and `botcal.dat` stay under `raw/` where `botnav_t4.dll` reads them.
    """
    plan: list[tuple[Path, Path]] = []
    mod_rel_root = Path("mods") / T4_MOD_NAME
    src_dir = t4_root / "src"
    if src_dir.is_dir():
        for src in sorted(p for p in src_dir.rglob("*") if p.is_file()):
            plan.append((src, mod_rel_root / src.relative_to(src_dir)))
    botchat = t4_root / "botchat.t4.txt"
    if botchat.is_file():
        plan.append((botchat, Path("raw") / "botchat.t4.txt"))
    botcal = t4_root / "raw" / "botcal.dat"
    if botcal.is_file():
        plan.append((botcal, Path("raw") / "botcal.dat"))
    return plan


def check_t4(t4_root: Path = T4_ROOT) -> tuple[int, int]:
    """Validate T4 GSC scripts and compile-check/lint raw `.menu`/`.txt` files."""
    src_dir = t4_root / "src"
    gsc_files = sorted(src_dir.rglob("*.gsc")) if src_dir.is_dir() else []
    if gsc_files:
        r = subprocess.run([sys.executable, str(HERE / "tools" / "gsccheck.py"), str(src_dir)])
        if r.returncode:
            raise SystemExit("T4 gsccheck failed; not staging")
        rb = subprocess.run([sys.executable, str(HERE / "tools" / "t4_builtin_check.py"), str(src_dir)])
        if rb.returncode:
            raise SystemExit("T4 builtin/method check failed; not staging")

    menu_targets: list[Path] = []
    for ui_sub in ("ui_mp", "ui"):
        ui_dir = t4_root / ui_sub
        if ui_dir.is_dir():
            for ext in ("*.menu", "*.txt"):
                menu_targets.extend(sorted(ui_dir.rglob(ext)))

    if menu_targets:
        lint_script = HERE.parent / "tools" / "t4_menu_lint.py"
        r = subprocess.run([
            sys.executable,
            str(lint_script),
            "--raw-root",
            str(t4_root),
            *[str(p) for p in menu_targets],
        ])
        if r.returncode:
            raise SystemExit("T4 menu lint / OAT Linker check failed; not staging")

    print(f"T4 check: OK ({len(gsc_files)} .gsc, {len(menu_targets)} .menu/.txt under {t4_root})")
    return len(gsc_files), len(menu_targets)


def stage_t4(t4_root: Path, dest: Path, *, dry_run: bool = False) -> list[tuple[Path, Path]]:
    """Stage T4 mod-scoped scripts (`mods/mp_bwr/`) and data files (`raw/`) into `dest` (`storage/t4/`), or dry-run print."""
    plan = t4_stage_plan(t4_root)
    if dry_run:
        if not plan:
            print(f"T4 dry-run: 0 files under {t4_root} -> {dest}")
            return plan
        for src, rel in plan:
            out = dest / rel
            print(f"DRY-RUN  {rel.as_posix()}  ({src.stat().st_size} B, sha {sha12(src)}) -> {out}")
        print(f"T4 dry-run: {len(plan)} file(s) would be staged into {dest} (0 bytes written)")
        return plan

    for src, rel in plan:
        out = dest / rel
        out.parent.mkdir(parents=True, exist_ok=True)
        fd, tmpname = tempfile.mkstemp(prefix=out.name + ".", suffix=".part", dir=out.parent)
        os.close(fd)
        tmp = Path(tmpname)
        try:
            shutil.copy2(src, tmp)
            os.replace(tmp, out)
        except BaseException:
            tmp.unlink(missing_ok=True)
            raise
    print(f"T4 staged: {len(plan)} file(s) -> {dest}")
    return plan


def t4_ui_menulist_entries(t4_root: Path = T4_ROOT) -> list[tuple[Path, str]]:
    """Return (source_path, zone_rel_posix) menulist entries under `ui_mp/`.

    Includes `.txt` menulists (e.g. `ui_mp/mod.txt` loaded by Plutonium T4
    UI_AddMenuList right after `ui_mp/menus_plutonium.txt`) plus standalone `.menu` files
    not already referenced by a `.txt` menulist's `loadMenu { "..." }`.
    """
    ui_dir = t4_root / "ui_mp"
    if not ui_dir.is_dir():
        return []
    txts = sorted(ui_dir.rglob("*.txt"))
    menus = sorted(ui_dir.rglob("*.menu"))
    loaded_by_txt: set[str] = set()
    entries: list[tuple[Path, str]] = []
    for txt in txts:
        raw = txt.read_text(encoding="utf-8", errors="replace")
        raw_no_comments = re.sub(r"//[^\n]*|/\*.*?\*/", "", raw, flags=re.S)
        for m in re.finditer(r'loadMenu\s*\{\s*"([^"]+)"\s*\}', raw_no_comments, re.I):
            loaded_by_txt.add(m.group(1).replace("\\", "/").lower())
        entries.append((txt, txt.relative_to(t4_root).as_posix()))
    for menu in menus:
        rel = menu.relative_to(t4_root).as_posix()
        if rel.lower() not in loaded_by_txt:
            entries.append((menu, rel))
    return entries


def pack_t4_ui_ff(
    t4_root: Path = T4_ROOT,
    out_ff: Path = T4_DIST_UI_FF,
    *,
    dry_run: bool = False,
) -> Path:
    """Compile T4 `.menu`/`.txt` screens into a menu-only `mod.ff` via OAT Linker.exe (`>game,T4`).

    Loaded cleanly in Plutonium T4 with `+set fs_game mods/mp_bwr +set modStats 0`
    (zero cheat flags, zero Level-1 profile reset).
    """
    ui_dir = t4_root / "ui_mp"
    entries = t4_ui_menulist_entries(t4_root)
    if not entries:
        raise SystemExit(f"T4 --pack-ui-ff: no .menu/.txt files found under {ui_dir}")

    rels = [rel for _, rel in entries]
    if dry_run:
        for src, rel in entries:
            print(f"DRY-RUN UI-FF  menulist,{rel}  ({src.stat().st_size} B, sha {sha12(src)})")
        print(f"T4 dry-run: would compile {len(rels)} menulist(s) -> {out_ff} (0 bytes written)")
        return out_ff

    linker = HERE.parent / "tools" / "oat" / "Linker.exe"
    unlinker = HERE.parent / "tools" / "oat" / "Unlinker.exe"
    if not linker.is_file():
        raise SystemExit(f"T4 --pack-ui-ff: OAT Linker.exe not found at {linker}")

    cflags = 0x08000000 if os.name == "nt" else 0
    work = Path(tempfile.mkdtemp(prefix="botwarfare-t4-uiff-"))
    try:
        stage_raw = work / "raw"
        zone_src = work / "zone_source"
        zone_src.mkdir(parents=True, exist_ok=True)
        shutil.copytree(t4_root, stage_raw, dirs_exist_ok=True)

        # Ensure ui/menudef.h fallback exists if t4_root does not include one
        menudef = stage_raw / "ui" / "menudef.h"
        if not menudef.is_file():
            sys.path.insert(0, str(HERE.parent / "tools"))
            import t4_menu_lint
            menudef.parent.mkdir(parents=True, exist_ok=True)
            menudef.write_text(t4_menu_lint.BUILTIN_MENUDEF_H, encoding="ascii", newline="\n")

        zone_lines = [">game,T4"] + [f"menulist,{rel}" for rel in rels]
        (zone_src / "mod.zone").write_text("\n".join(zone_lines) + "\n", encoding="ascii", newline="\n")

        proc = subprocess.run(
            [str(linker), "--no-color", "-b", str(work), "mod"],
            capture_output=True,
            text=True,
            creationflags=cflags,
            timeout=60,
        )
        if proc.returncode != 0:
            raise SystemExit(
                f"T4 --pack-ui-ff: OAT Linker.exe failed (rc={proc.returncode}):\n"
                + (proc.stdout or "")
                + (proc.stderr or "")
            )

        built = work / "zone_out" / "mod" / "mod.ff"
        if not built.is_file():
            raise SystemExit(f"T4 --pack-ui-ff: expected output missing at {built}")
        hdr = built.read_bytes()[:8]
        if hdr != b"IWffu100":
            raise SystemExit(f"T4 --pack-ui-ff: unexpected fastfile header {hdr!r}")

        if unlinker.is_file():
            ul = subprocess.run(
                [str(unlinker), "--no-color", "--list", str(built)],
                capture_output=True,
                text=True,
                creationflags=cflags,
                timeout=30,
            )
            if ul.returncode != 0:
                raise SystemExit(f"T4 --pack-ui-ff: Unlinker --list failed (rc={ul.returncode})")
            listed = ul.stdout or ""
            missing = [rel for rel in rels if f"menulist, {rel}" not in listed]
            if missing:
                raise SystemExit(f"T4 --pack-ui-ff: compiled mod.ff missing menulist(s): {missing}")

        out_ff.parent.mkdir(parents=True, exist_ok=True)
        fd, tmpname = tempfile.mkstemp(prefix=out_ff.name + ".", suffix=".part", dir=out_ff.parent)
        os.close(fd)
        tmp = Path(tmpname)
        try:
            shutil.copy2(built, tmp)
            os.replace(tmp, out_ff)
        except BaseException:
            tmp.unlink(missing_ok=True)
            raise
    finally:
        shutil.rmtree(work, ignore_errors=True)

    sz = out_ff.stat().st_size
    print(f"T4 UI fastfile: {out_ff}  ({len(rels)} menus, {sz} B, sha {sha12(out_ff)})")
    return out_ff


def stage_t4_mod_description(
    mod_dir: Path,
    *,
    dry_run: bool = False,
) -> Path:
    """Stage pure-ASCII `description.txt` (`BWR`, no trailing newline) read by FS_GetModList (0x569830)."""
    out_desc = mod_dir / "description.txt"
    payload = T4_MOD_DESCRIPTION.encode("ascii")
    if dry_run:
        print(f"DRY-RUN MOD-DESC  mods/{mod_dir.name}/description.txt  ({len(payload)} B, {T4_MOD_DESCRIPTION!r}) -> {out_desc}")
        return out_desc
    out_desc.parent.mkdir(parents=True, exist_ok=True)
    fd, tmpname = tempfile.mkstemp(prefix=out_desc.name + ".", suffix=".part", dir=out_desc.parent)
    os.close(fd)
    tmp = Path(tmpname)
    try:
        tmp.write_bytes(payload)
        os.replace(tmp, out_desc)
    except BaseException:
        tmp.unlink(missing_ok=True)
        raise
    print(f"T4 mod description: {out_desc}  ({len(payload)} B, {T4_MOD_DESCRIPTION!r})")
    return out_desc


def stage_t4_bundle(
    t4_root: Path,
    storage_root: Path,
    *,
    dry_run: bool = False,
) -> tuple[list[tuple[Path, Path]], Path | None]:
    """Stage `storage/t4/mods/mp_bwr/` scripts/mod.ff/description.txt and `storage/t4/raw/` data files."""
    plan = stage_t4(t4_root, storage_root, dry_run=dry_run)
    ui_dir = t4_root / "ui_mp"
    out_ff: Path | None = None
    if ui_dir.is_dir() and list(ui_dir.rglob("*.menu")):
        mod_dir = storage_root / "mods" / T4_MOD_NAME
        out_ff = pack_t4_ui_ff(
            t4_root,
            mod_dir / "mod.ff",
            dry_run=dry_run,
        )
        stage_t4_mod_description(mod_dir, dry_run=dry_run)
    return plan, out_ff


def install_t4_safe(
    t4_root: Path,
    storage_root: Path,
    *,
    dry_run: bool = False,
    check_running: bool = True,
) -> Path | None:
    """Install Bot Warfare T4 with MW3 safety parity: image-name running-game guard,
    hash-verified backup + JSON rollback manifest, and stale scripts/mp/*.gsc cleanup.
    NEVER reads process command lines and NEVER touches storage/demonware.
    """
    import datetime
    import json
    sys.path.insert(0, str(T4_ROOT))
    import launch_t4_lan

    if check_running and not dry_run:
        running = launch_t4_lan.running_game_images()
        if running:
            raise SystemExit(f"REFUSING T4 install while game/launcher is running: {running}")

    if dry_run:
        stage_t4_bundle(t4_root, storage_root, dry_run=True)
        return None

    plan = t4_stage_plan(t4_root)
    planned_rel = {rel.as_posix() for _, rel in plan}
    raw_dest = storage_root / "raw"
    mod_dir = storage_root / "mods" / T4_MOD_NAME
    ff_dest = mod_dir / "mod.ff"
    desc_dest = mod_dir / "description.txt"

    # Collect existing files that will be overwritten, legacy mod files to retire,
    # legacy global raw/ Bot Warfare scripts to retire (never touching SP/Zombies or non-BW scripts!),
    # and stale mod-scoped scripts inside mods/mp_bwr/.
    to_backup: list[tuple[Path, str, str]] = []
    if ff_dest.is_file():
        to_backup.append((ff_dest, f"mods/{T4_MOD_NAME}/mod.ff", "overwrite"))
    if desc_dest.is_file():
        to_backup.append((desc_dest, f"mods/{T4_MOD_NAME}/description.txt", "overwrite"))
    legacy_mod_files: list[tuple[Path, Path]] = []
    for legacy_name in T4_LEGACY_MOD_NAMES:
        legacy_dir = storage_root / "mods" / legacy_name
        if legacy_dir.is_dir():
            for lf_path in sorted(p for p in legacy_dir.rglob("*") if p.is_file()):
                rel_legacy = lf_path.relative_to(storage_root).as_posix()
                legacy_mod_files.append((lf_path, legacy_dir))
                to_backup.append((lf_path, rel_legacy, "removed_legacy_mod"))
    for _, rel in plan:
        cur = storage_root / rel
        if cur.is_file():
            to_backup.append((cur, rel.as_posix(), "overwrite"))

    # Retire legacy global raw/ Bot Warfare MP scripts so vanilla/online launches (mod="") never crash.
    # Strictly scoped to BW MP entrypoints + raw/maps/mp/bots/*.gsc; NEVER touches raw/scripts/sp/ or other mods.
    legacy_raw_scripts: list[Path] = []
    shipped_mp_names = {
        p.name for p in (t4_root / "src" / "scripts" / "mp").glob("*.gsc")
    } if (t4_root / "src" / "scripts" / "mp").is_dir() else set()
    raw_scripts_mp = raw_dest / "scripts" / "mp"
    if raw_scripts_mp.is_dir():
        for existing in sorted(raw_scripts_mp.glob("*.gsc")):
            if (
                existing.name in shipped_mp_names
                or existing.name == "botwarfare.gsc"
                or existing.name.startswith("bw_t4_")
            ):
                rel_p = existing.relative_to(storage_root).as_posix()
                legacy_raw_scripts.append(existing)
                to_backup.append((existing, rel_p, "removed_legacy_raw_script"))
    raw_bots_dir = raw_dest / "maps" / "mp" / "bots"
    if raw_bots_dir.is_dir():
        for existing in sorted(raw_bots_dir.glob("*.gsc")):
            rel_p = existing.relative_to(storage_root).as_posix()
            legacy_raw_scripts.append(existing)
            to_backup.append((existing, rel_p, "removed_legacy_raw_script"))

    stale_scripts: list[Path] = []
    for sub in (mod_dir / "scripts" / "mp", mod_dir / "maps" / "mp" / "bots"):
        if sub.is_dir():
            for existing in sorted(sub.glob("*.gsc")):
                rel_p = existing.relative_to(storage_root).as_posix()
                if rel_p not in planned_rel:
                    stale_scripts.append(existing)
                    to_backup.append((existing, rel_p, "removed_stale"))

    manifest_path: Path | None = None
    if to_backup:
        stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
        bdir = storage_root / f"bw_t4_backup_{stamp}"
        bdir.mkdir(parents=True, exist_ok=True)
        entries = []
        for src_p, rel_key, action in to_backup:
            b_out = bdir / rel_key
            b_out.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src_p, b_out)
            src_sha = launch_t4_lan.sha256_file(src_p)
            bak_sha = launch_t4_lan.sha256_file(b_out)
            if src_sha != bak_sha:
                raise SystemExit(f"REFUSING T4 install: backup hash mismatch on {rel_key}")
            entries.append({"rel": rel_key, "action": action, "sha256": src_sha, "bytes": src_p.stat().st_size})
        manifest_path = bdir / "rollback_manifest.json"
        manifest_path.write_text(
            json.dumps({"timestamp": stamp, "storage_root": str(storage_root), "files": entries}, indent=2) + "\n",
            encoding="utf-8",
            newline="\n",
        )
        print(f"T4 backup: {len(entries)} file(s) saved -> {manifest_path}")

    for leg_raw in legacy_raw_scripts:
        leg_raw.unlink(missing_ok=True)
        print(f"T4 retired legacy global raw script: {leg_raw}")
    if raw_bots_dir.is_dir():
        try:
            raw_bots_dir.rmdir()
            print(f"T4 removed empty legacy dir: {raw_bots_dir}")
        except OSError:
            pass

    for stale in stale_scripts:
        stale.unlink(missing_ok=True)
        print(f"T4 cleaned stale mod script: {stale.name}")

    removed_legacy_dirs: set[Path] = set()
    for legacy_file, legacy_dir in legacy_mod_files:
        legacy_file.unlink(missing_ok=True)
        removed_legacy_dirs.add(legacy_dir)
        print(f"T4 retired legacy mod file: {legacy_file}")
    for legacy_dir in sorted(removed_legacy_dirs):
        try:
            legacy_dir.rmdir()
            print(f"T4 removed empty legacy mod dir: {legacy_dir}")
        except OSError:
            pass

    stage_t4_bundle(t4_root, storage_root, dry_run=False)
    return manifest_path


def preflight_t4_playtest(
    storage_root: Path,
    *,
    plugins_dir: Path | None = None,
    nav_dir: Path | None = None,
    src_root: Path | None = None,
    strict: bool = True,
) -> bool:
    """Run read-only Phase 7 T4 playtest bundle preflight (mod.ff + raw + botchat + DLL hashes + 23-map nav)."""
    sys.path.insert(0, str(T4_ROOT))
    import launch_t4_lan

    ref_dlls = (HERE.parent / "tools" / "plugin" / "games" / "t4").resolve()
    if plugins_dir is not None:
        plug_dir = plugins_dir.resolve()
    elif (
        storage_root.name.lower() == "t4"
        and storage_root.parent.name.lower() == "storage"
        and (storage_root.parents[1] / "plugins").is_dir()
    ):
        # Target is a live or sandbox <Plutonium>/storage/t4 tree: compare its sibling plugins/ against pinned ref DLLs.
        plug_dir = (storage_root.parents[1] / "plugins").resolve()
    else:
        # Target is an offline repo staging dir (e.g. botwarfare/dist/t4): inspect repo build DLLs without self-comparing.
        plug_dir = ref_dlls

    nav_root = nav_dir or launch_t4_lan.DEFAULT_NAV_DATA_DIR
    compare_ref = ref_dlls if (ref_dlls.is_dir() and plug_dir != ref_dlls) else None
    ok, lines = launch_t4_lan.run_preflight(
        storage_root,
        plug_dir,
        nav_root,
        plugin_ref_dir=compare_ref,
        src_root=src_root,
    )
    if compare_ref is None and plug_dir == ref_dlls:
        lines.append("NOTE: offline repo-bundle preflight only (live Plutonium plugins/ checked via launch_t4_lan.py --preflight after dispatch install).")
    for ln in lines:
        print(ln)
    if strict and not ok:
        raise SystemExit("T4 playtest preflight failed")
    return ok


def selftest_t4() -> None:
    """Exercise T4 builtin check, menu lint, check_t4, dry-run, and raw staging in temporary trees."""
    builtin_script = HERE / "tools" / "t4_builtin_check.py"
    rb = subprocess.run([sys.executable, str(builtin_script), "--selftest"])
    if rb.returncode:
        raise SystemExit("T4 selftest: botwarfare/tools/t4_builtin_check.py --selftest failed")

    lint_script = HERE.parent / "tools" / "t4_menu_lint.py"
    r = subprocess.run([sys.executable, str(lint_script), "--selftest"])
    if r.returncode:
        raise SystemExit("T4 selftest: tools/t4_menu_lint.py --selftest failed")

    work = Path(tempfile.mkdtemp(prefix="botwarfare-t4-selftest-"))
    try:
        t4_root = work / "t4_src"
        gsc = t4_root / "src" / "scripts" / "mp" / "bw_t4_smoke.gsc"
        gsc.parent.mkdir(parents=True, exist_ok=True)
        gsc.write_text("init()\n{\n    level.bw_t4_smoke = 1;\n}\n", encoding="utf-8", newline="\n")

        menu = t4_root / "ui_mp" / "scriptmenus" / "bw_smoke.menu"
        menu.parent.mkdir(parents=True, exist_ok=True)
        menu.write_text(
            '#include "ui/menudef.h"\n'
            "{\n"
            "    menuDef\n"
            "    {\n"
            '        name "bw_smoke"\n'
            "        rect 0 0 640 480\n"
            "        itemDef\n"
            "        {\n"
            '            name "btn"\n'
            "            type ITEM_TYPE_BUTTON\n"
            "            rect 20 20 120 20\n"
            "            visible 1\n"
            '            action { play "mouse_click"; scriptMenuResponse "bw_ping"; }\n'
            "        }\n"
            "    }\n"
            "}\n",
            encoding="ascii",
            newline="\n",
        )

        botchat = t4_root / "botchat.t4.txt"
        botchat.write_text("[general]\nHold the line!\n", encoding="ascii", newline="\n")

        botcal = t4_root / "raw" / "botcal.dat"
        botcal.parent.mkdir(parents=True, exist_ok=True)
        botcal.write_text(
            "/*\nBOTCAL-DATA 1\nstamp waw-stock v1 [relative/flat] (t4)\ncontract 2\n"
            "row mp40 1.000 1.000 1.000 1.000 1.000 1.000 1.000 1.000 1.000\n"
            "BOTCAL-DATA END\n*/\n",
            encoding="ascii",
            newline="\n",
        )

        lobby_menu = t4_root / "ui_mp" / "bw_lobby_settings.menu"
        lobby_menu.write_text(
            '#include "ui/menudef.h"\n'
            "{\n"
            "    menuDef\n"
            "    {\n"
            '        name "bw_lobby_settings"\n'
            "        rect 0 0 640 480\n"
            "        itemDef\n"
            "        {\n"
            '            name "fill"\n'
            "            type ITEM_TYPE_MULTI\n"
            "            rect 76 112 488 23 HORIZONTAL_ALIGN_LEFT VERTICAL_ALIGN_TOP\n"
            '            dvar "bots_manage_fill"\n'
            '            dvarFloatList { "Off" 0 "18" 18 "64" 64 }\n'
            "            visible 1\n"
            '            action { play "mouse_click"; }\n'
            "        }\n"
            "    }\n"
            "}\n",
            encoding="ascii",
            newline="\n",
        )
        mod_txt = t4_root / "ui_mp" / "mod.txt"
        mod_txt.write_text('{\n    loadMenu { "ui_mp/bw_lobby_settings.menu" }\n}\n', encoding="ascii", newline="\n")

        n_gsc, n_menu = check_t4(t4_root)
        if (n_gsc, n_menu) != (1, 3):
            raise SystemExit(f"T4 selftest: expected (1, 3) checked files, got {(n_gsc, n_menu)}")

        dest = work / "storage_t4"
        stage_t4_bundle(t4_root, dest, dry_run=True)
        if dest.exists():
            raise SystemExit("T4 selftest: --dry-run created destination directory")

        stage_t4_bundle(t4_root, dest, dry_run=False)
        staged_gsc = dest / "mods" / T4_MOD_NAME / "scripts" / "mp" / "bw_t4_smoke.gsc"
        unwanted_raw_gsc = dest / "raw" / "scripts" / "mp" / "bw_t4_smoke.gsc"
        staged_chat = dest / "raw" / "botchat.t4.txt"
        staged_cal = dest / "raw" / "botcal.dat"
        staged_ff = dest / "mods" / T4_MOD_NAME / "mod.ff"
        staged_desc = dest / "mods" / T4_MOD_NAME / "description.txt"
        if not staged_gsc.is_file() or staged_gsc.read_bytes() != gsc.read_bytes():
            raise SystemExit("T4 selftest: staged mod-scoped GSC missing or byte mismatch")
        if unwanted_raw_gsc.exists():
            raise SystemExit("T4 selftest: MP GSC must NOT be staged into global storage/t4/raw/")
        if not staged_chat.is_file() or staged_chat.read_bytes() != botchat.read_bytes():
            raise SystemExit("T4 selftest: staged botchat.t4.txt missing or byte mismatch")
        if not staged_cal.is_file() or staged_cal.read_bytes() != botcal.read_bytes():
            raise SystemExit("T4 selftest: staged botcal.dat missing or byte mismatch")
        if not staged_ff.is_file() or staged_ff.read_bytes()[:8] != b"IWffu100":
            raise SystemExit("T4 selftest: unified staging did not emit a valid IWffu100 mod.ff")
        if not staged_desc.is_file() or staged_desc.read_bytes() != T4_MOD_DESCRIPTION.encode("ascii"):
            raise SystemExit("T4 selftest: unified staging did not emit exact ASCII BWR description.txt")

        # Test install_t4_safe: hash-verified backup manifest + stale mod scripts + legacy global raw/ BW cleanup
        # + legacy mp_botwarfare retirement + strict preservation of owner SP/Zombies & non-BW MP scripts!
        stale_gsc = dest / "mods" / T4_MOD_NAME / "scripts" / "mp" / "old_stale_test.gsc"
        stale_gsc.write_text("init(){}\n", encoding="ascii", newline="\n")
        legacy_raw_entry = dest / "raw" / "scripts" / "mp" / "botwarfare.gsc"
        legacy_raw_entry.parent.mkdir(parents=True, exist_ok=True)
        legacy_raw_entry.write_text("init(){}\n", encoding="ascii", newline="\n")
        legacy_raw_bot = dest / "raw" / "maps" / "mp" / "bots" / "_bot.gsc"
        legacy_raw_bot.parent.mkdir(parents=True, exist_ok=True)
        legacy_raw_bot.write_text("init(){}\n", encoding="ascii", newline="\n")
        owner_sp = dest / "raw" / "scripts" / "sp" / "owner_zombies_mod.gsc"
        owner_sp.parent.mkdir(parents=True, exist_ok=True)
        owner_sp.write_text("main(){ /* zombies */ }\n", encoding="ascii", newline="\n")
        owner_mp = dest / "raw" / "scripts" / "mp" / "owner_custom_hud.gsc"
        owner_mp.write_text("init(){ /* custom */ }\n", encoding="ascii", newline="\n")
        legacy_dir = dest / "mods" / "mp_botwarfare"
        legacy_dir.mkdir(parents=True, exist_ok=True)
        legacy_ff = legacy_dir / "mod.ff"
        legacy_ff.write_bytes(b"IWffu100LEGACY")
        man_path = install_t4_safe(t4_root, dest, dry_run=False, check_running=False)
        if man_path is None or not man_path.is_file():
            raise SystemExit("T4 selftest: install_t4_safe did not write rollback_manifest.json")
        if stale_gsc.exists():
            raise SystemExit("T4 selftest: install_t4_safe did not remove stale mod scripts/mp/*.gsc")
        if legacy_raw_entry.exists() or legacy_raw_bot.exists():
            raise SystemExit("T4 selftest: install_t4_safe did not retire legacy global raw/ BW scripts")
        if not owner_sp.is_file() or not owner_mp.is_file():
            raise SystemExit("T4 selftest: install_t4_safe touched non-BW owner SP/MP scripts!")
        if legacy_ff.exists() or legacy_dir.exists():
            raise SystemExit("T4 selftest: install_t4_safe did not retire legacy mods/mp_botwarfare")
        man_txt = man_path.read_text(encoding="utf-8")
        if "old_stale_test.gsc" not in man_txt:
            raise SystemExit("T4 selftest: rollback_manifest.json missing removed stale script record")
        if "raw/scripts/mp/botwarfare.gsc" not in man_txt or "removed_legacy_raw_script" not in man_txt:
            raise SystemExit("T4 selftest: rollback_manifest.json missing removed_legacy_raw_script record")
        if "raw/maps/mp/bots/_bot.gsc" not in man_txt:
            raise SystemExit("T4 selftest: rollback_manifest.json missing raw/maps/mp/bots/_bot.gsc record")
        if "mods/mp_botwarfare/mod.ff" not in man_txt or "removed_legacy_mod" not in man_txt:
            raise SystemExit("T4 selftest: rollback_manifest.json missing removed_legacy_mod record")

        # Test standalone --pack-ui-ff dry-run and real OAT mod.ff compile
        ff_out = work / "standalone" / "mods" / T4_MOD_NAME / "mod.ff"
        pack_t4_ui_ff(t4_root, ff_out, dry_run=True)
        if ff_out.exists():
            raise SystemExit("T4 selftest: --pack-ui-ff --dry-run created mod.ff")
        pack_t4_ui_ff(t4_root, ff_out, dry_run=False)
        if not ff_out.is_file() or ff_out.read_bytes()[:8] != b"IWffu100":
            raise SystemExit("T4 selftest: --pack-ui-ff did not emit a valid IWffu100 mod.ff")

        # Known-bad menu must fail check_t4
        menu.write_text(
            menu.read_text(encoding="ascii").replace('"bw_ping"', '"back"'),
            encoding="ascii",
            newline="\n",
        )
        try:
            check_t4(t4_root)
        except SystemExit:
            pass
        else:
            raise SystemExit("T4 selftest: check_t4 accepted colliding scriptMenuResponse 'back'")
    finally:
        shutil.rmtree(work, ignore_errors=True)
    launch_helper = T4_ROOT / "launch_t4_lan.py"
    if launch_helper.is_file():
        lr = subprocess.run([sys.executable, str(launch_helper), "--selftest"])
        if lr.returncode:
            raise SystemExit("T4 selftest: launch_t4_lan.py --selftest failed")
    print("T4 build/staging selftest: OK")


def run_t4(args: argparse.Namespace) -> None:
    """Handle `--game t4` check, dry-run, staging, and selftest without touching IW5."""
    iw5_only = [
        flag for flag, active in (
            ("--shorten", args.shorten),
            ("--install-menu-probes", args.install_menu_probes),
            ("--remove-menu-probes", args.remove_menu_probes),
            ("--install-menu", args.install_menu),
            ("--remove-menu", args.remove_menu),
            ("--names", args.names),
            ("--weapons", args.weapons is not None),
            ("--tables", args.tables is not None),
            ("--nativecut", args.nativecut is not None),
            ("--ships", args.ships is not None),
        ) if active
    ]
    if iw5_only:
        raise SystemExit(f"--game t4 does not use IW5-only option(s): {', '.join(iw5_only)}")

    if args.selftest:
        selftest_t4()
        return

    t4_root = args.t4_root or T4_ROOT
    storage_root = args.dest or (storage_dir_t4() if args.install else T4_DIST_ROOT)

    if args.check or args.install or args.pack_ui_ff:
        check_t4(t4_root)

    if args.check and not args.install and not args.dry_run and not args.preflight and not args.pack_ui_ff and args.dest is None:
        return

    if args.install and not args.dry_run:
        dirty = src_dirty(t4_root)
        if dirty is None and not args.force_dirty:
            raise SystemExit("REFUSING T4 install: git could not describe T4 source tree; pass --force-dirty to override")
        if dirty and not args.force_dirty:
            raise SystemExit(
                f"REFUSING T4 install: {len(dirty)} uncommitted path(s) under {t4_root}:\n"
                + "\n".join("  " + ln for ln in dirty[:20])
                + "\nCommit them first or pass --force-dirty."
            )

    if args.preflight and args.dry_run:
        stage_t4_bundle(t4_root, storage_root, dry_run=True)
        preflight_t4_playtest(storage_root, src_root=t4_root, strict=False)
        return

    if args.preflight and not args.install:
        if (
            not (storage_root / "mods" / T4_MOD_NAME / "mod.ff").is_file()
            or not (storage_root / "mods" / T4_MOD_NAME / "description.txt").is_file()
            or not (storage_root / "mods" / T4_MOD_NAME / "scripts" / "mp" / "botwarfare.gsc").is_file()
            or not (storage_root / "mods" / T4_MOD_NAME / "maps" / "mp" / "bots" / "_bot.gsc").is_file()
            or not (storage_root / "raw" / "botcal.dat").is_file()
        ):
            stage_t4_bundle(t4_root, storage_root, dry_run=False)
        preflight_t4_playtest(storage_root, src_root=t4_root, strict=True)
        return

    if args.install:
        install_t4_safe(t4_root, storage_root, dry_run=args.dry_run)
        if not args.dry_run:
            preflight_t4_playtest(storage_root, src_root=t4_root, strict=True)
    else:
        stage_t4_bundle(t4_root, storage_root, dry_run=args.dry_run)
    if args.dry_run:
        ref_dlls = HERE.parent / "tools" / "plugin" / "games" / "t4"
        sys.path.insert(0, str(T4_ROOT))
        import launch_t4_lan
        hashes, pl_probs = launch_t4_lan.verify_plugins_preflight(ref_dlls)
        nav_info = launch_t4_lan.verify_nav_23maps(launch_t4_lan.DEFAULT_NAV_DATA_DIR)
        dll_str = ", ".join(f"{k}={v[:12]}" for k, v in sorted(hashes.items())) if hashes else "none"
        print(f"T4 preflight (read-only): plugins({dll_str}, probs={len(pl_probs)}) | nav({nav_info['present_count']}/{nav_info['total']} maps, {len(nav_info['tank_bvt1_present'])}/4 .bvt1)")
    if args.install and not args.dry_run:
        print("T4 note: launch with `-lan +set fs_game mods/mp_bwr +set modStats 0` (or Start WAW Bot Warfare (LAN).bat) to load menus + scripts without resetting profile stats.")


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", choices=("iw5", "t4"), default="iw5",
                    help="target game (default: iw5; t4 checks/stages raw scripts & .menu files)")
    ap.add_argument("--dry-run", action="store_true",
                    help="for --game t4: print staging plan without writing files")
    ap.add_argument("--t4-root", type=Path, default=None,
                    help="for --game t4: override source root (default: botwarfare/games/t4)")
    ap.add_argument("--pack-ui-ff", action="store_true",
                    help="for --game t4: compile ui_mp/*.menu into menu-only dist/t4/mods/mp_bwr/mod.ff via OAT Linker")
    ap.add_argument("--preflight", action="store_true",
                    help="for --game t4: verify staged mod.ff + raw GSCs + botchat.t4.txt + botcal.dat + T4 DLL hashes + 23-map nav")
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--install", action="store_true", help="copy the IWD into Plutonium storage")
    mode.add_argument("--install-menu-probes", action="store_true",
                      help="stage only the P1-P4 Lua probes under storage/iw5/ui_mp")
    mode.add_argument("--remove-menu-probes", action="store_true",
                      help="remove unchanged P1-P4 Lua probes staged by this source tree")
    mode.add_argument("--install-menu", action="store_true",
                      help="stage the final Bot Warfare lobby UI under storage/iw5/ui_mp")
    mode.add_argument("--remove-menu", action="store_true",
                      help="remove unchanged final Bot Warfare lobby UI files")
    ap.add_argument("--dest", type=Path, help="override the install directory")
    ap.add_argument("--check", action="store_true", help="run tools/gsccheck.py first")
    ap.add_argument("--names", action="store_true",
                    help="also replace storage/iw5/bots.txt with the shipped list")
    ap.add_argument("--force-dirty", action="store_true",
                    help="install even though src/ has uncommitted changes")
    ap.add_argument("--allow-dirty", type=Path, action="append", default=[],
                    metavar="PATH",
                    help="install even though PATH has uncommitted changes; every "
                         "other dirty path under src/ still refuses. Repeatable")
    ap.add_argument("--ships", choices=("ordinary", "shortened"), default=None,
                    help="the name table that must fit: the one of the pack this run makes for a "
                         "game. Default shortened (the mod ships shortened); --install without "
                         "--shorten installs the ordinary pack and is always judged on ordinary")
    ap.add_argument("--shorten", action="store_true",
                    help="pack with the mod's function names shortened (tools/shorten.py); "
                         "runs the checks on the source and again on the shortened tree")
    ap.add_argument("--owner-approved-shortened-install", action="store_true",
                    help="required with --install --shorten: the owner has said a shortened "
                         "pack may go into his game")
    ap.add_argument("--selftest", action="store_true",
                    help="exercise probe and final menu staging in temporary directories")
    ap.add_argument("--diagnostics", default="all", metavar="all|minimal|GROUPS",
                    help="all preserves the legacy pack; minimal or comma-separated reviewed groups stages a distinct manifest-bearing variant")
    ap.add_argument("--weapons", default=None, choices=("pack", "native"),
                    help="native: a stub and a data block botnav.dll reads (tools/weaponblock.py), the default for "
                         "--shorten (SHIPPED_WEAPONS); pack: the weapon table through the operand codec, the default "
                         "without it. native needs --shorten")
    ap.add_argument("--tables", default=None, choices=("source", "native"),
                    help="native: config_schema, diff_add and build_name_leans as stubs whose rows botnav.dll reads "
                         "(tools/datablock.py), the default for --shorten (SHIPPED_TABLES); source: the data tables "
                         "compile as written, the default without it. native needs --shorten")
    ap.add_argument("--nativecut", default=None, choices=("cut", "none"),
                    help="cut: every subsystem botnav.dll answers ships without its GSC body (tools/nativecut.py), the "
                         "default for --shorten (SHIPPED_NATIVECUT); none: the bodies are packed, the default without "
                         "it and the lab twin's parity build. cut needs --shorten")
    args = ap.parse_args()

    if args.game == "t4":
        run_t4(args)
        return
    if args.dry_run or args.t4_root is not None or args.pack_ui_ff or args.preflight:
        raise SystemExit("--dry-run, --t4-root, --pack-ui-ff, and --preflight are only valid with --game t4")

    global WEAPONS, TABLES, NATIVECUT
    WEAPONS = shipped_weapons(args.shorten, args.weapons)
    TABLES = shipped_tables(args.shorten, args.tables)
    NATIVECUT = shipped_nativecut(args.shorten, args.nativecut)
    if NATIVECUT == "cut" and not args.shorten:
        raise SystemExit("--nativecut cut stages the shortened pack: add --shorten")
    if NATIVECUT == "cut" and args.install:
        # A cut pack has no GSC body to fall back on: a pair whose DLL cannot answer a cut subsystem runs it OFF in his
        # game and in Bot-Play, so the install refuses instead, as the weapon table's and the data tables' guards do.
        sys.path.insert(0, str(HERE / "tools"))
        import nativecut
        problems = nativecut.pair_problems(sorted(nativecut.load_manifest()["subsystems"]))
        if problems:
            raise SystemExit("REFUSING to install a cut pack: Bot-Play's pair cannot serve it (" + "; ".join(problems)
                             + "). Build with --nativecut none, or move the pair.")
    if TABLES == "native" and not args.shorten:
        raise SystemExit("--tables native stages the shortened pack: add --shorten")
    if TABLES == "native" and args.install:
        # Bot-Play serves the pack he installs with its own pinned pair; a pair whose DLL cannot answer a member leaves
        # the gate stopping the bots, so the install refuses instead (same guard as the weapon table).
        sys.path.insert(0, str(HERE / "tools"))
        import datablock
        problems = datablock.pair_problems()
        if problems:
            raise SystemExit("REFUSING to install a pack with the native data tables: Bot-Play's pair cannot "
                             "answer them (" + "; ".join(problems) + "). Build with --tables source, or move the pair.")
    if WEAPONS == "native" and not args.shorten:
        raise SystemExit("--weapons native stages the shortened pack: add --shorten")
    if WEAPONS == "native" and args.install:
        # His game and Bot-Play read the pack he installs, and Bot-Play serves it with its own pinned DLL and
        # adapter (tools/botplay.py PAIR). A pair that cannot answer the native table leaves every bot fighting
        # every gun as stock, which is a Bot-Play fault (owner, 11-03), so the install refuses instead.
        sys.path.insert(0, str(HERE / "tools"))
        import weaponblock
        problems = weaponblock.pair_problems()
        if problems:
            raise SystemExit("REFUSING to install a pack with the native weapon table: Bot-Play's pair cannot "
                             "answer it (" + "; ".join(problems) + "). Build with --weapons pack, or move the pair.")

    if args.selftest:
        selftest()
        return

    if args.install_menu_probes:
        install_menu_probes(args.dest or storage_dir())
        return

    if args.remove_menu_probes:
        remove_menu_probes(args.dest or storage_dir())
        return

    if args.install_menu:
        install_final_menu(args.dest or storage_dir())
        return

    if args.remove_menu:
        remove_final_menu(args.dest or storage_dir())
        return

    if args.shorten and args.install and not args.owner_approved_shortened_install:
        raise SystemExit(
            "REFUSING to install a shortened pack. Nothing shortened goes into the owner's\n"
            "game before it has been verified there (the name table read by the probe, a\n"
            "load in Infected, a batch equal to the unshortened build, the plugin job) and\n"
            "he has said so. Build it with --check --shorten (it goes to dist/shortened/)\n"
            "and hand it to the queue; add --owner-approved-shortened-install only on his\n"
            "word.")

    plain_install = args.install and not args.shorten
    if plain_install and args.ships == "shortened":
        raise SystemExit("--install without --shorten installs the ORDINARY pack, so the ordinary name "
                         "table is the one that must fit; --ships shortened cannot be asked of it.")
    if args.shorten and args.ships == "ordinary":
        raise SystemExit("--shorten packs the shortened table; --ships ordinary contradicts it. To "
                         "require the ordinary table of this source, run --check --ships ordinary.")
    ships = "ordinary" if plain_install else (args.ships or "shortened")

    if args.check or args.install or args.shorten or args.diagnostics != "all":
        check(ships=ships)

    iwd = build_diagnostics(args.diagnostics, args.shorten)

    if ORDINARY_OVER:
        # Last, so that it is not lost above the pack lines: nothing here failed.
        print("build.py: WARNING -- this source does not fit the ORDINARY name table: only the shortened pack "
              "loads in a game. " + ("" if args.shorten else "dist/z_svr_bots.iwd is the recovery copy of the "
              "source and would NOT load. ") + "A queue job needs \"shorten\": true.")

    if args.install:
        # Resolved here, against the caller's directory: git -C would read a
        # relative path against botwarfare/ and exempt nothing.
        install(iwd, args.dest, names=args.names, force_dirty=args.force_dirty,
                allow_dirty=tuple(p.resolve() for p in args.allow_dirty))


if __name__ == "__main__":
    main()
