"""Build and selftest the bwded native binaries (bwded.dll, bwded-host.exe, bwded_shim_host.exe).

Usage:
    python tools/lan_ded/build_lan_ded.py               # box-gate, build all, verify exports, run selftests
    python tools/lan_ded/build_lan_ded.py --no-test     # build & verify exports only
    python tools/lan_ded/build_lan_ded.py --test-only   # run selftests on already-built binaries

Writes only into tools/lan_ded/. Never installs anything into Plutonium.
"""
import gzip
import hashlib
import json
import os
import struct
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
PLUGIN_SDK = REPO / "tools" / "plugin" / "sdk"

VS = Path(r"C:\Program Files\Microsoft Visual Studio\18\Community")
MSVC = VS / "VC" / "Tools" / "MSVC" / "14.44.35207"
SDKROOT = Path(r"C:\Program Files (x86)\Windows Kits\10")
SDKVER = "10.0.28000.0"
CL = MSVC / "bin" / "HostX64" / "x86" / "cl.exe"
DUMPBIN = CL.parent / "dumpbin.exe"

CREATE_NO_WINDOW = 0x08000000


def msvc_env() -> dict[str, str]:
    inc = [
        PLUGIN_SDK,
        HERE,
        MSVC / "include",
        SDKROOT / "Include" / SDKVER / "ucrt",
        SDKROOT / "Include" / SDKVER / "um",
        SDKROOT / "Include" / SDKVER / "shared",
        SDKROOT / "Include" / SDKVER / "winrt",
    ]
    lib = [
        MSVC / "lib" / "x86",
        SDKROOT / "Lib" / SDKVER / "ucrt" / "x86",
        SDKROOT / "Lib" / SDKVER / "um" / "x86",
    ]
    env = dict(os.environ)
    env["INCLUDE"] = ";".join(str(p) for p in inc)
    env["LIB"] = ";".join(str(p) for p in lib)
    env["PATH"] = str(CL.parent) + ";" + env.get("PATH", "")
    return env


def run_cmd(argv: list[str], cwd: Path, env: dict[str, str] | None = None) -> tuple[int, str]:
    r = subprocess.run(
        argv,
        cwd=cwd,
        env=env,
        capture_output=True,
        text=True,
        creationflags=CREATE_NO_WINDOW,
    )
    return r.returncode, (r.stdout + r.stderr).strip()


def check_box_build() -> bool:
    rc, out = run_cmd([sys.executable, str(REPO / "tools" / "agentlab" / "queue.py"), "box", "--build"], REPO)
    print("box --build:", out)
    if rc != 0 or "WAIT" in out.upper():
        print("REFUSED: box --build says WAIT; refusing to compile.")
        return False
    return True


def pe_info(path: Path) -> tuple[int, str, int]:
    b = path.read_bytes()
    pe = struct.unpack_from("<I", b, 0x3C)[0]
    machine = struct.unpack_from("<H", b, pe + 4)[0]
    return machine, hashlib.sha256(b).hexdigest(), len(b)


def check_binary_hygiene(path: Path) -> bool:
    """Verify compiled binaries contain zero local user/PDB path leaks (Release Plan Sec 6)."""
    raw = path.read_bytes()
    low = raw.lower()
    # Build tokens from segments so this source file never contains raw blocklist substrings.
    forbidden = [
        b"c:" + b"\\users\\",
        b"c:" + b"/users/",
        b"c:" + b"\\pluto" + b"lab",
        b"c:" + b"/pluto" + b"lab",
    ]
    user = os.environ.get("USERNAME", "").strip().lower()
    if len(user) >= 3:
        forbidden.append(user.encode("ascii", errors="ignore"))
    hits = [tok.decode("ascii") for tok in forbidden if tok and tok in low]
    if hits:
        print(f"FAIL: {path.name} leaked local path/user tokens: {hits}")
        return False
    return True


def build_all() -> bool:
    for gen_script in ("gen_dvars.py", "gen_name_families.py"):
        rc, out = run_cmd([sys.executable, str(HERE / gen_script), "--check"], REPO)
        print(out)
        if rc != 0:
            return False

    env = msvc_env()

    # 1. bwded.dll (x86 Plutonium plugin, /Brepro, /PDBALTPATH:%_PDB%)
    rc, out = run_cmd([
        str(CL), "/nologo", "/std:c++20", "/EHa", "/MT", "/W3", "/O2", "/LD",
        "/D_CRT_SECURE_NO_WARNINGS", "/Brepro", "bwded_shim.cpp",
        "/link", "/DLL", "/MACHINE:X86", "/Brepro", "/PDBALTPATH:%_PDB%", "/OUT:bwded.dll",
    ], HERE, env)
    if out:
        print(out)
    if rc != 0:
        print("FAIL: bwded.dll compile failed")
        return False

    dll = HERE / "bwded.dll"
    machine, digest, size = pe_info(dll)
    rc_e, out_e = run_cmd([str(DUMPBIN), "/exports", str(dll)], HERE, env)
    exp_lines = [ln.strip() for ln in out_e.splitlines() if "on_initialize" in ln]
    exp_ok = (machine == 0x014C) and any(ln.split()[-1] == "on_initialize" for ln in exp_lines)
    print(f"built bwded.dll: {size} B, machine=0x{machine:04x}, sha256={digest}")
    print("exports:", exp_lines if exp_lines else "on_initialize NOT FOUND")
    if not exp_ok:
        print("FAIL: bwded.dll missing x86 machine or undecorated on_initialize export")
        return False
    if not check_binary_hygiene(dll):
        return False

    # 2. bwded-host.exe (x86 session host, /Brepro, /PDBALTPATH:%_PDB%)
    rc, out = run_cmd([
        str(CL), "/nologo", "/std:c++20", "/EHsc", "/MT", "/W3", "/O2",
        "/D_CRT_SECURE_NO_WARNINGS", "/Brepro", "bwded_host.cpp",
        "/link", "/MACHINE:X86", "/Brepro", "/PDBALTPATH:%_PDB%", "/OUT:bwded-host.exe",
    ], HERE, env)
    if out:
        print(out)
    if rc != 0:
        print("FAIL: bwded-host.exe compile failed")
        return False
    host_exe = HERE / "bwded-host.exe"
    h_mach, h_sha, h_sz = pe_info(host_exe)
    print(f"built bwded-host.exe: {h_sz} B, machine=0x{h_mach:04x}, sha256={h_sha}")
    if h_mach != 0x014C:
        print("FAIL: bwded-host.exe is not x86")
        return False
    if not check_binary_hygiene(host_exe):
        return False

    # 3. bwded_shim_host.exe (offline unit test binary for bwded_shim_logic.hpp)
    rc, out = run_cmd([
        str(CL), "/nologo", "/std:c++20", "/EHsc", "/MT", "/W3", "/O2",
        "/D_CRT_SECURE_NO_WARNINGS", "/Brepro", "bwded_shim_host.cpp",
        "/link", "/MACHINE:X86", "/Brepro", "/PDBALTPATH:%_PDB%", "/OUT:bwded_shim_host.exe",
    ], HERE, env)
    if out:
        print(out)
    if rc != 0:
        print("FAIL: bwded_shim_host.exe compile failed")
        return False
    print("built bwded_shim_host.exe")
    return True


def verify_report_packer_zip() -> bool:
    """Independently cross-verify bwded-host.exe's ZIP and GZIP output using Python stdlib."""
    with tempfile.TemporaryDirectory(prefix="bwded_rep_check_") as td:
        rc, out = run_cmd([str(HERE / "bwded-host.exe"), "--selftest-report", td], REPO)
        if rc != 0:
            print("FAIL: --selftest-report exited non-zero:", out)
            return False
        kv = {}
        for ln in out.splitlines():
            if "=" in ln:
                k, v = ln.split("=", 1)
                kv[k.strip()] = v.strip()
        zpath = Path(kv.get("REPORT_ZIP", ""))
        gpath = Path(kv.get("REPORT_GZ", ""))
        if not zpath.is_file() or not gpath.is_file():
            print("FAIL: missing report artifacts:", out)
            return False
        if zpath.stat().st_size >= 10 * 1024 * 1024:
            print(f"FAIL: report zip exceeded 10 MB: {zpath.stat().st_size}")
            return False
        with zipfile.ZipFile(zpath, "r") as zf:
            bad = zf.testzip()
            if bad is not None:
                print(f"FAIL: corrupt zip member: {bad}")
                return False
            names = set(zf.namelist())
            req = {"match_meta.json", "bookmarks.txt", "trace_sliced.bbox.jsonl",
                   "server_tail.log", "botnav_tail.log", "theater.demo"}
            if not req.issubset(names):
                print(f"FAIL: zip missing members: {sorted(req - names)}")
                return False
            meta = json.loads(zf.read("match_meta.json").decode("utf-8"))
            if meta.get("bookmark_count") != 1 or meta.get("slice_window_sec") != 45 or not meta.get("demo_embedded"):
                print(f"FAIL: unexpected match_meta.json: {meta}")
                return False
            sliced = zf.read("trace_sliced.bbox.jsonl").decode("utf-8")
            if '"k":"BOOKMARK"' not in sliced or '"ms":75000' not in sliced or '"ms":165000' not in sliced:
                print("FAIL: trace_sliced.bbox.jsonl missing bookmark or +-45 s window bounds")
                return False
            if '"ms":10000,' in sliced or '"ms":230000,' in sliced:
                print("FAIL: trace_sliced.bbox.jsonl leaked lines outside +-45 s window")
                return False
            for member in ("match_meta.json", "bookmarks.txt", "trace_sliced.bbox.jsonl",
                           "server_tail.log", "botnav_tail.log"):
                txt = zf.read(member).decode("utf-8")
                for secret in ("SecretTester99", "192.168.7.55", "10.1.2.3", "AppData"):
                    if secret in txt:
                        print(f"FAIL: privacy leak {secret!r} found in {member}")
                        return False
        gz_text = gzip.decompress(gpath.read_bytes()).decode("utf-8")
        if '"ms":0,' not in gz_text or '"ms":240000,' not in gz_text or "SecretTester99" in gz_text:
            print("FAIL: full-match .bbox.jsonl.gz invalid or un-scrubbed")
            return False
        print(f"PASS python zipfile/gzip cross-check ({zpath.name}: {zpath.stat().st_size} B, "
              f"{len(names)} members, full gz: {gpath.stat().st_size} B)")
    return True


def run_tests() -> bool:
    ok = True
    for name, cmd in [
        ("bwded-host --selftest", [str(HERE / "bwded-host.exe"), "--selftest"]),
        ("bwded_shim_host", [str(HERE / "bwded_shim_host.exe")]),
        ("f1_read --selftest", [sys.executable, str(HERE / "f1_read.py"), "--selftest"]),
        ("stage_bundle --selftest", [sys.executable, str(HERE / "stage_bundle.py"), "--selftest"]),
    ]:
        print(f"--- {name} ---")
        rc, out = run_cmd(cmd, REPO)
        print(out)
        if rc != 0:
            ok = False
    print("--- python zipfile/gzip cross-check ---")
    if not verify_report_packer_zip():
        ok = False
    return ok


def main() -> int:
    test_only = "--test-only" in sys.argv
    no_test = "--no-test" in sys.argv
    if not test_only:
        if not check_box_build():
            return 2
        if not build_all():
            return 1
    if not no_test:
        if not run_tests():
            print("RESULT: FAIL")
            return 1
    print("RESULT: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
