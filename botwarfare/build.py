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


def main() -> None:
    ap = argparse.ArgumentParser()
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
