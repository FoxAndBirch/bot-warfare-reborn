"""Build bottickfix.dll and the fake host that runs it outside the game.

    python tools/plugin/build_bottickfix.py                # IW5 (default): bottickfix.dll + bottickfix_fakehost.exe
    python tools/plugin/build_bottickfix.py --game t4      # T4 (WaW): games/t4/bottickfix_t4.dll (or --host for offline T4 host)
    python tools/plugin/build_bottickfix.py --pin          # also pinned/bottickfix-<sha12>.dll
    python tools/plugin/build_bottickfix.py --source X.cpp --out X   # one more DLL from another source (the selftest's)

The DLL goes through build_plugin.py (the same flags, /Brepro, the export check). The host is
linked at 0x400000 and NOT relocatable, because it lays a made-up piece of the game's image
at the addresses the DLL uses (inside its own two megabytes of empty data), and the DLL refuses
an image that is not at its own base.
Writes only into this directory; nothing here installs anything.
"""
import os
import re
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).parent
VS = Path(r"C:\Program Files\Microsoft Visual Studio\18\Community")
MSVC = VS / "VC" / "Tools" / "MSVC" / "14.44.35207"
SDKROOT = Path(r"C:\Program Files (x86)\Windows Kits\10")
SDKVER = "10.0.28000.0"
CL = MSVC / "bin" / "HostX64" / "x86" / "cl.exe"

inc = [
    HERE / "sdk", MSVC / "include", SDKROOT / "Include" / SDKVER / "ucrt",
    SDKROOT / "Include" / SDKVER / "um", SDKROOT / "Include" / SDKVER / "shared",
    SDKROOT / "Include" / SDKVER / "winrt",
]
lib = [
    MSVC / "lib" / "x86", SDKROOT / "Lib" / SDKVER / "ucrt" / "x86",
    SDKROOT / "Lib" / SDKVER / "um" / "x86",
]
env = dict(os.environ)
env["INCLUDE"] = ";".join(str(p) for p in inc)
env["LIB"] = ";".join(str(p) for p in lib)
env["PATH"] = str(CL.parent) + ";" + env.get("PATH", "")


def check_binary_hygiene(path: Path) -> bool:
    """Reject local user paths, lab paths, full .pdb paths, or non-v143 PE linker versions."""
    raw = path.read_bytes()
    pe = struct.unpack_from("<I", raw, 0x3C)[0]
    maj, min_ = raw[pe + 26], raw[pe + 27]
    if not (maj == 14 and 30 <= min_ <= 49):
        print(f"HYGIENE FAIL {path.name}: PE linker {maj}.{min_:02d} outside v143 range 14.30..14.49")
        return False
    low = raw.lower()
    hits = []
    for needle in (b"c:\\users\\", b"c:/users/", b"c:\\pluto" + b"lab", b"c:/pluto" + b"lab"):
        if needle in low:
            hits.append(needle.decode("ascii"))
        u16 = needle.decode("ascii").encode("utf-16-le")
        if u16 in raw.lower():
            hits.append(f"utf16:{needle.decode('ascii')}")
    for m in re.finditer(rb"[a-zA-Z]:[\\/][^\x00\"'\r\n<>|]{1,260}\.pdb", raw):
        hits.append(m.group(0).decode("ascii", errors="replace"))
    if hits:
        print(f"HYGIENE FAIL {path.name}: forbidden byte sequence(s): {hits[:5]}")
        return False
    return True


def dll(name, pin=False):
    r = subprocess.run([sys.executable, str(HERE / "build_plugin.py"), name] + (["--pin"] if pin else []),
                       capture_output=True, text=True)
    out = (r.stdout + r.stderr).strip()
    print(out)
    return r.returncode == 0 and check_binary_hygiene(HERE / (name + ".dll"))


def host():
    r = subprocess.run([
        str(CL), "/nologo", "/std:c++20", "/EHa", "/MT", "/W3", "/O2", "bottickfix_fakehost.cpp",
        "/Fe:bottickfix_fakehost.exe", "/link", "/MACHINE:X86", "/BASE:0x400000", "/DYNAMICBASE:NO", "/FIXED",
        "/PDBALTPATH:%_PDB%",
    ], cwd=HERE, env=env, capture_output=True, text=True)
    out = (r.stdout + r.stderr).strip()
    if out:
        print(out)
    if r.returncode:
        return False
    b = (HERE / "bottickfix_fakehost.exe").read_bytes()
    pe = struct.unpack_from("<I", b, 0x3C)[0]
    base = struct.unpack_from("<I", b, pe + 24 + 28)[0]
    size = struct.unpack_from("<I", b, pe + 24 + 56)[0]
    ok = base == 0x400000 and base + size >= 0x66F000 and check_binary_hygiene(HERE / "bottickfix_fakehost.exe")
    print("built bottickfix_fakehost.exe: %d bytes, image 0x%x..0x%x (%s 0x66f000, the last code page it lays out)" % (
        len(b), base, base + size, "reaches past" if ok else "DOES NOT REACH"))
    return ok


def _parse_game(argv) -> str:
    game = "iw5"
    for i, a in enumerate(argv):
        if a == "--game" and i + 1 < len(argv):
            game = argv[i + 1].strip().lower()
        elif a.startswith("--game="):
            game = a.split("=", 1)[1].strip().lower()
    if game not in ("iw5", "t4"):
        print(f"ABORT: unsupported --game {game!r} (expected iw5 or t4)")
        sys.exit(2)
    return game


def build_t4(host_only: bool) -> bool:
    t4_host_src = HERE / "t4_hal_stage1_host.cpp"
    r = subprocess.run([
        str(CL), "/nologo", "/std:c++20", "/EHsc", "/MT", "/W4", "/WX", "/O2",
        "/D_CRT_SECURE_NO_WARNINGS", "/DBOTNAV_GAME_T4", "/Brepro",
        str(t4_host_src), "/Fe:t4_tickfix_host.exe",
        "/link", "/MACHINE:X86", "/Brepro", "/PDBALTPATH:%_PDB%",
    ], cwd=HERE, env=env, capture_output=True, text=True)
    out = (r.stdout + r.stderr).strip()
    if out:
        print(out)
    if r.returncode != 0:
        return False
    ok = check_binary_hygiene(HERE / "t4_tickfix_host.exe")
    run_h = subprocess.run([str(HERE / "t4_tickfix_host.exe")], cwd=HERE, capture_output=True, text=True)
    if run_h.stdout.strip():
        print(run_h.stdout.strip())
    ok = ok and (run_h.returncode == 0)
    if host_only:
        return ok
    t4_dll_src = HERE / "games" / "t4" / "bottickfix_t4.cpp"
    if not t4_dll_src.exists():
        print(f"ABORT: missing {t4_dll_src} (use --game t4 --host before Stage 5)")
        return False
    r_d = subprocess.run([
        str(CL), "/nologo", "/LD", "/std:c++20", "/EHa", "/MT", "/W3", "/O2",
        "/D_CRT_SECURE_NO_WARNINGS", "/DBOTNAV_GAME_T4", "/Brepro",
        f"/I{HERE / 'games' / 't4'}", f"/I{HERE}",
        str(t4_dll_src), "/Fe:games\\t4\\bottickfix_t4.dll",
        "/link", "/MACHINE:X86", "/Brepro", "/PDBALTPATH:%_PDB%",
    ], cwd=HERE, env=env, capture_output=True, text=True)
    out_d = (r_d.stdout + r_d.stderr).strip()
    if out_d:
        print(out_d)
    if r_d.returncode != 0:
        return False
    t4_dll = HERE / "games" / "t4" / "bottickfix_t4.dll"
    ok = ok and check_binary_hygiene(t4_dll)
    dumpbin = MSVC / "bin" / "HostX64" / "x86" / "dumpbin.exe"
    r_imp = subprocess.run([str(dumpbin), "/dependents", str(t4_dll)], env=env, capture_output=True, text=True)
    bad_deps = [ln.strip() for ln in (r_imp.stdout + r_imp.stderr).splitlines()
                if any(k in ln.lower() for k in ("vcruntime", "msvcp", "ucrtbase"))]
    if bad_deps:
        print("CRT DEPENDENCY FAIL (bottickfix_t4.dll must be static /MT v143):", bad_deps)
        ok = False
    else:
        print("bottickfix_t4.dll dependents check: static /MT v143 clean")

    # Build and execute the fixed-base 0x400000 x86 fakehost against real bottickfix_t4.dll!
    t4_fh_src = HERE / "games" / "t4" / "bottickfix_t4_fakehost.cpp"
    if t4_fh_src.exists():
        r_fh = subprocess.run([
            str(CL), "/nologo", "/std:c++20", "/EHa", "/MT", "/W3", "/O2",
            "/D_CRT_SECURE_NO_WARNINGS", "/DBOTNAV_GAME_T4", "/Brepro",
            f"/I{HERE / 'games' / 't4'}", f"/I{HERE}",
            str(t4_fh_src), "/Fe:games\\t4\\bottickfix_t4_fakehost.exe",
            "/link", "/MACHINE:X86", "/BASE:0x400000", "/DYNAMICBASE:NO", "/FIXED",
            "/Brepro", "/PDBALTPATH:%_PDB%",
        ], cwd=HERE, env=env, capture_output=True, text=True)
        out_fh = (r_fh.stdout + r_fh.stderr).strip()
        if out_fh:
            print(out_fh)
        if r_fh.returncode != 0:
            return False
        t4_fh = HERE / "games" / "t4" / "bottickfix_t4_fakehost.exe"
        ok = ok and check_binary_hygiene(t4_fh)
        run_fh = subprocess.run([str(t4_fh)], cwd=HERE / "games" / "t4", capture_output=True, text=True)
        if run_fh.stdout.strip():
            print(run_fh.stdout.strip())
        if run_fh.stderr.strip():
            print(run_fh.stderr.strip())
        ok = ok and (run_fh.returncode == 0)

    for tmp in (
        HERE / "bottickfix_t4.obj", HERE / "bottickfix_t4_fakehost.obj",
        HERE / "t4_hal_stage1_host.obj",
        HERE / "games" / "t4" / "bottickfix_t4.lib", HERE / "games" / "t4" / "bottickfix_t4.exp",
    ):
        if tmp.exists():
            tmp.unlink()
    for lg in (HERE / "games" / "t4").glob("bottickfix_t4_*.log"):
        lg.unlink()
    return ok


if __name__ == "__main__":
    if "--source" in sys.argv:
        name = sys.argv[sys.argv.index("--out") + 1]
        src = Path(sys.argv[sys.argv.index("--source") + 1])
        (HERE / (name + ".cpp")).write_bytes(src.read_bytes())
        ok = dll(name)
        (HERE / (name + ".cpp")).unlink()
        sys.exit(0 if ok else 1)
    hyg = subprocess.run([sys.executable, str(HERE / "check_hal_hygiene.py")],
                         cwd=HERE, capture_output=True, text=True)
    if hyg.stdout.strip():
        print(hyg.stdout.strip())
    if hyg.returncode != 0:
        print(hyg.stderr.strip(), file=sys.stderr)
        sys.exit(hyg.returncode)
    game = _parse_game(sys.argv[1:])
    if game == "t4":
        ok = build_t4("--host" in sys.argv)
        print("RESULT:", "OK" if ok else "FAIL")
        sys.exit(0 if ok else 1)
    ok = dll("bottickfix", "--pin" in sys.argv) and host()
    print("RESULT:", "OK" if ok else "FAIL")
    sys.exit(0 if ok else 1)
