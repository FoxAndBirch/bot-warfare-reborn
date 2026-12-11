"""The ship gate's per-map table: whether a pack may SHIP, map by map, from the script pool measured on each map.

    python botwarfare/tools/poolgate.py --selftest
    python botwarfare/tools/poolgate.py --reweigh          every measured pack weighed again against the table
    python botwarfare/tools/poolgate.py --may-install IWD  the install rule for one pack, decided and explained

The rule, the reserve and the readings are in pool-ceilings.json beside this file, so nobody re-derives them
(per-map pool ceiling gate):

    ship room(map) = ceiling(map) + extras(map) - reserve - charged(the pack, on that map's load)
    ceiling(map)   = the lowest, over its measured modes, of charged(measured pack) + free + script_extra
                     + beside_charged - adapter

BESIDE AND THE ADAPTER. Every measuring run placed a script beside the pack (the botnav
adapter, 1,284 B), and his game loads one too: the adapter Bot-Play places each session (tools/botplay.py PAIR's,
356 B at 7bf409c7). The 11-05 rule left both out as if they weighed the same. They do not, so a mode row records
beside_charged, what its job placed (weighed once, frozen with the scripts' shas in beside_scripts, since runs/ is
disposable), and the ship room subtracts the adapter's LIVE charge (adapter_charge: PAIR's source, checked against its
pinned sha, weighed on packweigh's scale). A heavier adapter shrinks the room. A mode without beside_charged, or an
adapter that cannot be weighed, takes the term as 0.

A map ships when its row is complete (every mode read back, or the transferred delta), its slot baseline is
the table's, the installed loose scripts match the ones it was measured with (the placed adapter
expected, by the sha botplay.py pins), the weapon table's growth bound is known (until that table is
native), and its ship room is at least 0. Anything else is refused for shipping and says why.

THE INSTALL RULE: a NEW pack installs only if every map load fits within ceiling. A previously
verified pack -- the one installed, a backup kept beside it as z_svr_bots.iwd.bak-<sha12> (every install
keeps the pack it replaces), or one recorded in loaded-packs.json -- may go back at any time.
build.py --install asks may_install() before it copies anything. The Weapon Lab's calibrate button is not
such a path: it swaps the table member through codlab/botpack.py, whose pool-cost refusal is its gate.
"""
from __future__ import annotations

import hashlib
import json
import os
import re
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
TABLE = HERE / "pool-ceilings.json"
SCHEMA = "pool-ceilings-v1"
RESERVE_FLOOR = 8192          # twice the 4,096 a second load of one map was seen to take
IWD_NAME = "z_svr_bots.iwd"
# DEVELOPER MAPS: test maps not part of normal rotation. With no row such a map is unmeasured and NOT GATED, and every
# gate print says so in one line, so the gap stays visible; with a row it is gated like any other map.
DEVELOPER_MAPS = ("mp_test",)


class GateError(ValueError):
    pass


def load(path: Path = TABLE) -> dict:
    t = json.loads(Path(path).read_text(encoding="utf-8"))
    if t.get("schema") != SCHEMA or not isinstance(t.get("reserve"), int):
        raise GateError(f"{path}: not a {SCHEMA} table with a reserve")
    if t["reserve"] < RESERVE_FLOOR:
        raise GateError(f"{path}: reserve {t['reserve']} is below its floor {RESERVE_FLOOR}")
    for m, row in t.get("maps", {}).items():
        modes = row.get("modes")
        if not isinstance(modes, dict) or not modes:
            raise GateError(f"{path}: {m} has no measured mode")
        for mode, r in modes.items():
            for k in ("charged", "free", "script_extra"):
                if not isinstance(r.get(k), int) or r[k] < 0:
                    raise GateError(f"{path}: {m} {mode}.{k} must be a whole number of bytes")
            if "beside_charged" in r:
                if not isinstance(r["beside_charged"], int) or r["beside_charged"] < 0:
                    raise GateError(f"{path}: {m} {mode}.beside_charged must be a whole number of bytes")
                shas = r.get("beside_scripts")
                if not isinstance(shas, dict) or not shas or not all(
                        isinstance(v, str) and re.fullmatch(r"[0-9a-f]{64}", v) for v in shas.values()):
                    raise GateError(f"{path}: {m} {mode}.beside_charged needs beside_scripts, each placed script's sha256")
    return t


def ceiling(row: dict) -> tuple[int, str]:
    """(the map's ceiling, the mode that sets it): its tightest measured mode, as measured (no adapter term)."""
    return min((r["charged"] + r["free"] + r["script_extra"], mode) for mode, r in row["modes"].items())


def ship_ceiling(row: dict, adapter: int | None) -> tuple[int, str, int]:
    """(the map's ceiling in HIS game, the mode that sets it, that mode's adapter term): per mode the measured ceiling
    plus beside_charged less the adapter Bot-Play places; the term is 0 for a mode without beside_charged or when the
    adapter could not be weighed (adapter None)."""
    best = None
    for mode, r in row["modes"].items():
        term = r["beside_charged"] - adapter if adapter is not None and isinstance(r.get("beside_charged"), int) else 0
        c = r["charged"] + r["free"] + r["script_extra"] + term
        if best is None or (c, mode) < (best[0], best[1]):
            best = (c, mode, term)
    return best


def adapter_charge(repo: Path | None = None) -> tuple[int | None, str]:
    """The LIVE charge of the adapter Bot-Play places beside the pack: tools/botplay.py PAIR's source, only when its
    bytes are the pinned sha, weighed on packweigh's scale (tools/agentlab/labscore.weigh, the queue's per-script
    weigher). (None, why) when it cannot be weighed."""
    repo = repo or HERE.parent.parent
    try:
        text = (repo / "tools" / "botplay.py").read_text(encoding="utf-8")
    except OSError as e:
        return None, f"tools/botplay.py cannot be read ({e.__class__.__name__})"
    m = re.search(r'"adapter":\s*\{"source":\s*"([^"]+)",\s*"sha256":\s*"([0-9a-f]{64})"', text)
    if not m:
        return None, "tools/botplay.py has no PAIR adapter"
    src = repo / m.group(1)
    if not src.is_file():
        return None, f"PAIR's adapter {m.group(1)} is not on disk"
    if sha_file(src) != m.group(2):
        return None, f"PAIR's adapter {m.group(1)} is not its pinned {m.group(2)[:12]}"
    try:
        sys.path.insert(0, str(repo / "tools" / "agentlab"))
        import labscore  # noqa: PLC0415
        _, charged, _ = labscore.weigh(src.read_text(encoding="utf-8", errors="replace"))
    except Exception as e:  # noqa: BLE001
        return None, f"PAIR's adapter could not be weighed: {str(e)[:120]}"
    return int(charged), f"{m.group(1)} {m.group(2)[:12]}"


_LIVE = object()


# The folders of storage/iw5 whose .gsc the game compiles into the pool: Plutonium's scripts/, and loose
# overrides of game scripts under the engine's own two roots (maps/mp/ may hold loose
# overrides (478,521 bytes: _class, _gamelogic, the killstreaks, mp_rust and others) that pinning scripts/
# alone missed, so a change there would have moved the pool while the table still read "measured".
# Named folders only, never a walk of storage/iw5: demonware/ beside them is closed to walks.
LOOSE_ROOTS = ("scripts", "maps", "common_scripts")


def owner_scripts(root: Path | None = None) -> dict[str, str] | None:
    """Installed loose scripts as the game loads them: every .gsc under storage/iw5's LOOSE_ROOTS, by
    sha256. None when storage/iw5 cannot be read on this machine (read-only)."""
    if root is None:
        local = os.environ.get("LOCALAPPDATA")
        if not local:
            return None
        root = Path(local) / "Plutonium" / "storage" / "iw5"
    if not root.is_dir():
        return None
    return {p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for name in LOOSE_ROOTS if (root / name).is_dir()
            for p in sorted((root / name).rglob("*.gsc")) if p.is_file()}


def botplay_adapter(repo: Path | None = None) -> dict[str, str]:
    """What Bot-Play places in his scripts folder for a session: its adapter, by the sha botplay.py pins."""
    repo = repo or HERE.parent.parent
    try:
        text = (repo / "tools" / "botplay.py").read_text(encoding="utf-8")
    except OSError:
        return {}
    name = re.search(r'^ADAPTER_NAME = "([^"]+)"', text, re.M)
    sha = re.search(r'"adapter":\s*\{"source":\s*"[^"]+",\s*"sha256":\s*"([0-9a-f]{64})"', text)
    return {f"scripts/mp/{name.group(1)}": sha.group(1)} if name and sha else {}


def scripts_match(now: dict[str, str] | None, table: dict, adapter: dict[str, str]) -> bool:
    """His loose scripts are the measured set, alone or with Bot-Play's placed adapter beside it."""
    base = table.get("owner_loose_scripts") or {}
    return now is not None and (now == base or (bool(adapter) and now == {**base, **adapter}))


def rows(loads: list[tuple[str, int, int]], table: dict, scripts: dict[str, str] | None,
         adapter: dict[str, str] | None = None, *, adapter_charged=_LIVE) -> list[dict]:
    """One verdict a map load: (map, bytecode, charged) as packweigh.loads gives them. adapter_charged: the charge of
    Bot-Play's adapter, weighed live (adapter_charge) unless given; None leaves both adapters out."""
    out = []
    reserve = table["reserve"]
    bound = (table.get("weapon_table_bound") or {}).get("charged")
    adapter = botplay_adapter() if adapter is None else adapter
    if adapter_charged is _LIVE:
        beside = any("beside_charged" in r for row in table.get("maps", {}).values() for r in row.get("modes", {}).values())
        adapter_charged = adapter_charge()[0] if beside else None
    for m, _, charged in loads:
        row = table.get("maps", {}).get(m)
        r = {"map": m, "charged": charged, "ceiling": None, "mode": None, "ship_room": None, "verdict": "UNMEASURED",
             "why": [], "adapter_term": 0}
        if row is None and m in DEVELOPER_MAPS:
            r["verdict"] = "NOT GATED"
            r["why"].append("a developer map: unmeasured and not gated (planner 11-11)")
            out.append(r)
            continue
        if row is None:
            r["why"].append("no reading of this map's pool")
            out.append(r)
            continue
        ceil, mode, term = ship_ceiling(row, adapter_charged)
        extra = int(row.get("extras_charged", 0))
        room = ceil + extra - reserve - (bound or 0) - charged
        r.update(ceiling=ceil, mode=mode, ship_room=room, adapter_term=term)
        # a row carried onto its slot's new baseline (poolclass.slot_transfer_plan; the planner 11-12 02:57) is measured,
        # and printed as the transfer it is
        moved = next((x["identity_transfer"] for x in row.get("modes", {}).values()
                      if isinstance(x, dict) and isinstance(x.get("identity_transfer"), dict)), None)
        if moved:
            r["identity_transfer"] = str(moved.get("label") or "an identity transfer")
        if not row.get("complete"):
            r["why"].append("not every mode measured: " + str(row.get("missing", "?")))
        if row.get("slot_baseline", table.get("slot_baseline")) != table.get("slot_baseline"):
            r["why"].append("measured under another slot baseline")
        if scripts is None:
            r["why"].append("the owner's loose scripts cannot be read here")
        elif not scripts_match(scripts, table, adapter):
            r["why"].append("the owner's loose scripts differ from the ones it was measured with")
        if bound is None:
            r["why"].append("the weapon table's growth bound is not measured")
        r["verdict"] = "UNMEASURED" if r["why"] else ("SHIPS" if room >= 0 else "REFUSED")
        out.append(r)
    return out


def line(r: dict) -> str:
    if r["ceiling"] is None:
        return f"  ship {r['map']}: charged {r['charged']}, {r['verdict']} ({'; '.join(r['why'])})"
    term = r.get("adapter_term") or 0
    s = (f"  ship {r['map']}: charged {r['charged']}, ceiling {r['ceiling']} ({r['mode']}"
         + (f", beside less the adapter {term:+}" if term else "") + f"), ship room {r['ship_room']}: {r['verdict']}"
         + (f" [{r['identity_transfer']}]" if r.get("identity_transfer") else ""))
    return s + (f" ({'; '.join(r['why'])})" if r["why"] else "")


def summary(rs: list[dict]) -> str:
    ships = sum(r["verdict"] == "SHIPS" for r in rs)
    tight = [r for r in rs if r["ship_room"] is not None]
    worst = min(tight, key=lambda r: r["ship_room"]) if tight else None
    return (f"ship gate: {ships} of {len(rs)} map loads ship"
            + (f"; tightest measured {worst['map']} ship room {worst['ship_room']}" if worst else "")
            + f"; {sum(r['verdict'] == 'UNMEASURED' for r in rs)} unmeasured, {sum(r['verdict'] == 'REFUSED' for r in rs)} refused"
            + "".join(f"; {r['map']} not gated (a developer map, unmeasured)" for r in rs if r["verdict"] == "NOT GATED"))


def sha_file(p: Path) -> str:
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def ran_before(sha: str, storage: Path, repo: Path | None = None) -> str | None:
    """Why this pack is one he has run, or None: installed now, kept beside the pack by an earlier install,
    or on the coordinator's list of loaded packs."""
    repo = repo or HERE.parent.parent
    target = storage / IWD_NAME
    if target.is_file() and sha_file(target) == sha:
        return "it is the pack installed now"
    kept = storage / f"{IWD_NAME}.bak-{sha[:12]}"
    if kept.is_file() and sha_file(kept) == sha:
        return f"an earlier install kept it as {kept.name}"
    try:
        listed = json.loads((repo / "headless-queue" / "loaded-packs.json").read_text(encoding="utf-8"))
        if any(isinstance(r, dict) and r.get("sha256") == sha for r in listed.get("packs", [])):
            return "it is on headless-queue/loaded-packs.json"
    except (OSError, ValueError):
        pass
    return None


def pack_loads(iwd: Path) -> list[tuple[str, int, int]]:
    """The pack's own load on every map, weighed as the gate weighs (packweigh)."""
    import shutil
    import zipfile
    sys.path.insert(0, str(HERE))
    import packweigh
    work = Path(tempfile.mkdtemp(prefix="poolgate-"))
    try:
        with zipfile.ZipFile(iwd) as z:
            for n in z.namelist():
                if n.lower().endswith(".gsc"):
                    z.extract(n, work / "src")
        weighed = packweigh.weigh_tree(work / "src")
        if weighed["holes"]:
            raise GateError("the pack cannot be weighed: " + ", ".join(sorted(weighed["holes"])[:5]))
        return packweigh.loads(weighed)
    finally:
        shutil.rmtree(work, ignore_errors=True)


def may_install(iwd: Path, storage: Path, repo: Path | None = None, *, loads=None,
                scripts: dict[str, str] | None = None, table: dict | None = None) -> tuple[bool, list[str]]:
    """Whether this pack may go into his game, and the lines that say why."""
    sha = sha_file(iwd)
    why = ran_before(sha, storage, repo)
    if why:
        return True, [f"install gate: {sha[:12]} may go back, {why}"]
    table = load() if table is None else table
    loads = pack_loads(iwd) if loads is None else loads
    scripts = owner_scripts(storage) if scripts is None else scripts
    rs = rows(loads, table, scripts)
    out = [line(r) for r in rs if r["map"] in table.get("maps", {}) or r["verdict"] == "NOT GATED"] + [summary(rs)]
    ok = bool(rs) and all(r["verdict"] in ("SHIPS", "NOT GATED") for r in rs)
    out.append(f"install gate: {sha[:12]} is a NEW pack and " + ("ships on every map" if ok else
               "may not go into his game: not every map load ships (build.py --ship says the same)"))
    return ok, out


def reweigh(table: dict) -> int:
    """Weigh every measured pack again (packweigh, the gate's own model) and compare with the table."""
    import subprocess
    repo = HERE.parent.parent
    roots = {repo}
    common = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], cwd=repo,
                            capture_output=True, text=True).stdout.strip()
    if common:
        roots.add(Path(common).parent)        # a worktree's frozen candidates live in the main checkout's runs/
    cands = sorted(c for r in roots for c in (r / "runs" / "headless-queue" / "candidates").rglob(IWD_NAME))
    by_sha, bad = {}, 0
    for m, row in table["maps"].items():
        for mode, r in row["modes"].items():
            sha = r.get("pack_sha256")
            if sha not in by_sha:
                hit = next((c for c in cands if sha_file(c) == sha), None)
                by_sha[sha] = None if hit is None else {mm: c for mm, _, c in pack_loads(hit)}
                if hit is None:
                    print(f"  {m} {mode}: the measured pack {str(sha)[:12]} is not among the frozen candidates; not checked")
            if by_sha[sha] is None:
                continue
            got = by_sha[sha].get(m)
            ok = got == r["charged"]
            bad += not ok
            print(f"  {m} {mode}: table charged {r['charged']}, weighed {got}: {'same' if ok else 'DIFFERS'}")
    return 1 if bad else 0


def selftest() -> int:
    n = 0
    base_scripts = {"scripts/mp/weaponlab_perks.gsc": "ab" * 32}
    adapter = {"scripts/mp/botplay_adapter.gsc": "cd" * 32}
    t = {"schema": SCHEMA, "reserve": 12000, "weapon_table_bound": {"charged": 0}, "slot_baseline": "b" * 64,
         "owner_loose_scripts": base_scripts,
         "maps": {"mp_x": {"complete": True, "extras_charged": 100,
                           "modes": {"war": {"charged": 600000, "free": 20000, "script_extra": 0},
                                     "sd": {"charged": 600000, "free": 15000, "script_extra": 104}}},
                  "mp_y": {"complete": False, "missing": "dom", "modes": {"war": {"charged": 1, "free": 1, "script_extra": 0}}}}}
    # the tightest mode sets the ceiling, with its script added back
    assert ceiling(t["maps"]["mp_x"]) == (615104, "sd")
    n += 1
    line_at = 615104 + 100 - 12000            # 603,204: the most a pack may charge on mp_x and ship
    under, = rows([("mp_x", 0, line_at)], t, base_scripts, adapter)
    over, = rows([("mp_x", 0, line_at + 1)], t, base_scripts, adapter)
    assert under["verdict"] == "SHIPS" and under["ship_room"] == 0, under
    assert over["verdict"] == "REFUSED" and over["ship_room"] == -1, over
    n += 2
    # Bot-Play's placed adapter is expected; any other change to his scripts makes the map unmeasured
    assert rows([("mp_x", 0, 10)], t, {**base_scripts, **adapter}, adapter)[0]["verdict"] == "SHIPS"
    assert rows([("mp_x", 0, 10)], t, {**base_scripts, "scripts/mp/botplay_adapter.gsc": "ee" * 32}, adapter)[0]["verdict"] == "UNMEASURED"
    assert rows([("mp_x", 0, 10)], t, {"scripts/mp/weaponlab_perks.gsc": "cd" * 32}, adapter)[0]["verdict"] == "UNMEASURED"
    assert rows([("mp_x", 0, 10)], t, None, adapter)[0]["verdict"] == "UNMEASURED"
    n += 4
    # an incomplete row, a map with no row, an unknown weapon bound: unmeasured; a known bound comes out of the room
    assert rows([("mp_y", 0, 10)], t, base_scripts, adapter)[0]["verdict"] == "UNMEASURED"
    assert rows([("mp_z", 0, 10)], t, base_scripts, adapter)[0]["verdict"] == "UNMEASURED"
    t2 = json.loads(json.dumps(t)); t2["weapon_table_bound"]["charged"] = None
    assert rows([("mp_x", 0, 10)], t2, base_scripts, adapter)[0]["verdict"] == "UNMEASURED"
    t3 = json.loads(json.dumps(t)); t3["weapon_table_bound"]["charged"] = 1
    assert rows([("mp_x", 0, line_at)], t3, base_scripts, adapter)[0]["verdict"] == "REFUSED"
    n += 4
    # BESIDE AND THE ADAPTER: the baseline 1,284 B adapter charge beside the pack, less the live adapter
    tb = json.loads(json.dumps(t))
    for mode in ("war", "sd"):
        tb["maps"]["mp_x"]["modes"][mode].update(beside_charged=1284, beside_scripts={"scripts/mp/botnav_adapter.gsc": "ae" * 32})
    light, = rows([("mp_x", 0, line_at)], tb, base_scripts, adapter, adapter_charged=356)
    heavy, = rows([("mp_x", 0, line_at)], tb, base_scripts, adapter, adapter_charged=2000)
    same, = rows([("mp_x", 0, line_at)], tb, base_scripts, adapter, adapter_charged=1284)
    unweighed, = rows([("mp_x", 0, line_at)], tb, base_scripts, adapter, adapter_charged=None)
    assert light["ship_room"] == 928 and light["adapter_term"] == 928 and light["verdict"] == "SHIPS", light
    assert heavy["ship_room"] == -716 and heavy["verdict"] == "REFUSED", heavy
    assert same["ship_room"] == 0 and unweighed["ship_room"] == 0 and unweighed["adapter_term"] == 0, (same, unweighed)
    n += 3
    # a mode without beside_charged takes the term as 0, and the tightest mode is found after the term
    tm2 = json.loads(json.dumps(tb))
    del tm2["maps"]["mp_x"]["modes"]["sd"]["beside_charged"], tm2["maps"]["mp_x"]["modes"]["sd"]["beside_scripts"]
    tm2["maps"]["mp_x"]["modes"]["war"]["free"] = 15000 + 104 - 500     # war is 500 under sd as measured
    mixed, = rows([("mp_x", 0, line_at)], tm2, base_scripts, adapter, adapter_charged=356)
    assert mixed["mode"] == "sd" and mixed["adapter_term"] == 0 and mixed["ship_room"] == 0, mixed
    assert ship_ceiling(tm2["maps"]["mp_x"], 356) == (615104, "sd", 0)
    assert ship_ceiling(tm2["maps"]["mp_x"], 2000) == (615104 - 500 - 716, "war", -716)
    n += 3
    # the loader refuses a beside_charged without its scripts' shas
    work = Path(tempfile.mkdtemp(prefix="poolgate-selftest-"))
    try:
        for bad, what in ((dict(beside_charged=-1, beside_scripts={"a.gsc": "ae" * 32}), "a negative beside"),
                          (dict(beside_charged=1284), "beside without its shas"),
                          (dict(beside_charged=1284, beside_scripts={"a.gsc": "xyz"}), "a bad sha")):
            tx = json.loads(json.dumps(t))
            tx["maps"]["mp_x"]["modes"]["war"].update(bad)
            (work / "bad.json").write_text(json.dumps(tx), encoding="utf-8")
            try:
                load(work / "bad.json")
                raise AssertionError(f"the loader took {what}")
            except GateError:
                n += 1
        (work / "good.json").write_text(json.dumps(tb), encoding="utf-8")
        assert load(work / "good.json")["maps"]["mp_x"]["modes"]["war"]["beside_charged"] == 1284
        n += 1
        # adapter_charge: a PAIR whose adapter is not its pinned bytes, or is gone, cannot be weighed
        fr = work / "fakerepo"
        (fr / "tools" / "plugin").mkdir(parents=True)
        (fr / "tools" / "plugin" / "botnav_adapter.gsc").write_bytes(b"init() {}\n")
        pin = hashlib.sha256(b"something else").hexdigest()
        (fr / "tools" / "botplay.py").write_text(
            'PAIR = {\n    "adapter": {"source": "tools/plugin/botnav_adapter.gsc",\n                "sha256": "' + pin + '"},\n}\n',
            encoding="utf-8")
        got, why = adapter_charge(fr)
        assert got is None and "not its pinned" in why, (got, why)
        (fr / "tools" / "plugin" / "botnav_adapter.gsc").unlink()
        got, why = adapter_charge(fr)
        assert got is None and "not on disk" in why, (got, why)
        (fr / "tools" / "botplay.py").write_text("PAIR = {}\n", encoding="utf-8")
        assert adapter_charge(fr)[0] is None
        n += 3
    finally:
        import shutil
        shutil.rmtree(work, ignore_errors=True)
    # the reserve has a floor
    work = Path(tempfile.mkdtemp(prefix="poolgate-selftest-"))
    try:
        low = json.loads(json.dumps(t)); low["reserve"] = RESERVE_FLOOR - 1
        (work / "low.json").write_text(json.dumps(low), encoding="utf-8")
        try:
            load(work / "low.json")
            raise AssertionError("a reserve below its floor was taken")
        except GateError:
            n += 1
        # the install rule: a pack he ran goes back; a new one only if every map ships
        storage = work / "storage"
        storage.mkdir()
        installed, kept, new = work / "a.iwd", work / "b.iwd", work / "c.iwd"
        for p, b in ((installed, b"installed"), (kept, b"kept"), (new, b"new")):
            p.write_bytes(b)
        (storage / IWD_NAME).write_bytes(b"installed")
        (storage / f"{IWD_NAME}.bak-{sha_file(kept)[:12]}").write_bytes(b"kept")
        repo = work / "repo"
        (repo / "headless-queue").mkdir(parents=True)
        (repo / "headless-queue" / "loaded-packs.json").write_text('{"packs": []}', encoding="utf-8")
        ok_i, _ = may_install(installed, storage, repo, loads=[], scripts=base_scripts, table=t)
        ok_k, _ = may_install(kept, storage, repo, loads=[], scripts=base_scripts, table=t)
        ok_new_ships, _ = may_install(new, storage, repo, loads=[("mp_x", 0, line_at)], scripts=base_scripts, table=t)
        ok_new_over, msg = may_install(new, storage, repo, loads=[("mp_x", 0, line_at + 1)], scripts=base_scripts, table=t)
        ok_new_unmeasured, _ = may_install(new, storage, repo, loads=[("mp_x", 0, 10), ("mp_z", 0, 10)], scripts=base_scripts, table=t)
        assert ok_i and ok_k and ok_new_ships and not ok_new_over and not ok_new_unmeasured, (ok_i, ok_k, ok_new_ships, msg)
        n += 5
        # DEVELOPER MAPS (planner 11-11), both ways: mp_test absent ships, and says so in one line; any other map absent
        # still refuses; mp_test WITH a row is gated like any map (an incomplete row refuses)
        ok_dev, dev_lines = may_install(new, storage, repo, loads=[("mp_x", 0, line_at), ("mp_test", 0, 10)],
                                        scripts=base_scripts, table=t)
        said = [x for x in dev_lines if x.startswith("  ship mp_test:")]
        assert ok_dev and len(said) == 1 and "NOT GATED (a developer map: unmeasured and not gated" in said[0], dev_lines
        assert "mp_test not gated (a developer map, unmeasured)" in dev_lines[-2], dev_lines
        ok_other, _ = may_install(new, storage, repo, loads=[("mp_x", 0, line_at), ("mp_q", 0, 10)], scripts=base_scripts, table=t)
        td = json.loads(json.dumps(t)); td["maps"]["mp_test"] = json.loads(json.dumps(t["maps"]["mp_y"]))
        ok_dev_row, _ = may_install(new, storage, repo, loads=[("mp_x", 0, line_at), ("mp_test", 0, 10)], scripts=base_scripts, table=td)
        assert not ok_other and not ok_dev_row, (ok_other, ok_dev_row)
        n += 4
        # a kept file whose bytes are not the pack its name says is no proof
        (storage / f"{IWD_NAME}.bak-{sha_file(new)[:12]}").write_bytes(b"something else")
        assert ran_before(sha_file(new), storage, repo) is None
        n += 1
        # the loose scripts are read from the game's script roots by name (including maps/mp/ overrides),
        # and nothing else: not a .gsc beside them in another folder, not a file that only ends in .gsc.stale
        fake = work / "iw5"
        for rel in ("scripts/mp/a.gsc", "maps/mp/gametypes/_class.gsc", "maps/mp/killstreaks/_nuke.gsc.stale",
                    "demonware/x.gsc", "common_scripts/_fx.gsc"):
            (fake / rel).parent.mkdir(parents=True, exist_ok=True)
            (fake / rel).write_bytes(rel.encode())
        got = owner_scripts(fake)
        assert sorted(got) == ["common_scripts/_fx.gsc", "maps/mp/gametypes/_class.gsc", "scripts/mp/a.gsc"], got
        assert owner_scripts(work / "no-such-folder") is None
        n += 2
        # both ways on a maps/ override: the measured set matches; one byte changed there unmeasures the map
        tm = json.loads(json.dumps(t)); tm["owner_loose_scripts"] = dict(got)
        assert rows([("mp_x", 0, 10)], tm, owner_scripts(fake), adapter)[0]["verdict"] == "SHIPS"
        (fake / "maps/mp/gametypes/_class.gsc").write_bytes(b"changed")
        changed = rows([("mp_x", 0, 10)], tm, owner_scripts(fake), adapter)[0]
        assert changed["verdict"] == "UNMEASURED" and any("loose scripts differ" in w for w in changed["why"]), changed
        n += 2
    finally:
        import shutil
        shutil.rmtree(work, ignore_errors=True)
    # Verify the real table loads and judges both ways, whatever rows it holds:
    # a pack charged far past every ceiling ships on no map, an empty one ships wherever every started mode is
    # measured, and the rows' verdicts are the four the gate knows
    real = load()
    his = owner_scripts()
    maps = ("mp_highrise", "mp_rust", "mp_dome")
    huge = rows([(m, 0, 50_000_000) for m in maps], real, his)
    assert all(r["verdict"] in ("REFUSED", "UNMEASURED") for r in huge), huge
    empty = rows([(m, 0, 0) for m in maps], real, his)
    assert all(r["verdict"] in ("SHIPS", "UNMEASURED") for r in empty), empty
    assert all(r["verdict"] == "SHIPS" or r["why"] for r in empty), empty   # never unmeasured without a reason
    if his is not None and scripts_match(his, real, {}):
        assert any(r["verdict"] == "SHIPS" for r in empty), empty      # a complete table and his own files: it ships
    today = rows([("mp_highrise", 0, 633540), ("mp_rust", 0, 640772), ("mp_dome", 0, 600000)], real, his)
    assert all(r["verdict"] in ("SHIPS", "REFUSED", "UNMEASURED", "NOT GATED") for r in today), today
    # the boundary on the real table, for every row it measures: a charge of exactly its room ships, one byte more
    # refuses (Highrise at 633,540 is such a refusal on today's table, -7,100)
    for r in today:
        if r["ship_room"] is None:
            continue
        edge = r["charged"] + r["ship_room"]
        at, past = rows([(r["map"], 0, edge)], real, his)[0], rows([(r["map"], 0, edge + 1)], real, his)[0]
        assert at["verdict"] == "SHIPS" and at["ship_room"] == 0, at
        assert past["verdict"] == "REFUSED" and past["ship_room"] == -1, past
    for r in today:
        print(line(r))
    n += 1
    # on his own files, where they can be read: the table pins exactly what is there today, maps/mp/ included,
    # and one maps/ override's hash changed is caught
    if his is not None:
        assert scripts_match(his, real, {}), sorted(set(his) ^ set(real["owner_loose_scripts"]))
        maps = sorted(k for k in his if k.startswith("maps/"))
        assert maps, "his maps/ overrides are not in what owner_scripts read"
        assert not scripts_match({**his, maps[0]: "0" * 64}, real, {})
        print(f"  his loose scripts: {len(his)} pinned and matching ({len(maps)} under maps/); one changed is caught")
        n += 2
    # AN IDENTITY TRANSFER (the planner 11-12 02:57), both ways: a carried row is measured like any other and printed
    # as a transfer; the same row without the record prints none
    tt = json.loads(json.dumps(t))
    tt["maps"]["mp_x"]["modes"]["war"]["identity_transfer"] = {"label": "transfer from e08bc92f (test)"}
    got, plain = (rows([("mp_x", 0, 500000)], x, base_scripts, {}, adapter_charged=None) for x in (tt, t))
    assert got[0]["verdict"] == plain[0]["verdict"] and got[0]["ship_room"] == plain[0]["ship_room"], (got, plain)
    assert "[transfer from e08bc92f (test)]" in line(got[0]) and "transfer" not in line(plain[0]), (line(got[0]), line(plain[0]))
    n += 2
    print(f"poolgate selftest: {n} checks PASS")
    return 0


if __name__ == "__main__":
    if "--selftest" in sys.argv:
        sys.exit(selftest())
    if "--reweigh" in sys.argv:
        sys.exit(reweigh(load()))
    if "--may-install" in sys.argv:
        local = os.environ.get("LOCALAPPDATA", "")
        storage = Path(sys.argv[sys.argv.index("--may-install") + 2]) if len(sys.argv) > sys.argv.index("--may-install") + 2 \
            else Path(local) / "Plutonium" / "storage" / "iw5"
        ok, lines = may_install(Path(sys.argv[sys.argv.index("--may-install") + 1]), storage)
        print("\n".join(lines))
        sys.exit(0 if ok else 1)
    print(__doc__)
    sys.exit(2)
