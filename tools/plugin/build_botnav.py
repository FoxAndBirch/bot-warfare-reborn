"""Build the navigation plugin's offline host and, when its source exists, the DLL.

    python tools/plugin/build_botnav.py                 # IW5 (default): host, botnav.dll, botnav_fakehost.exe
    python tools/plugin/build_botnav.py --game t4       # T4 (WaW): botnav_host_t4.exe + games/t4/botnav_t4.dll
    python tools/plugin/build_botnav.py --host          # offline host only (--game iw5|t4)
    python tools/plugin/build_botnav.py --pin           # a STAGED build, pinned: pinned/botnav-<sha12>.dll, its host
                                                        # pinned/botnav_host-<sha12>.exe and pinned/botnav-<sha12>.sources.json
    python tools/plugin/build_botnav.py --staged        # a staged build, not pinned (both: tools/plugin/staged.py; options
                                                        # --wait-lock S, --break-stale-lock, --allow-dirty for a test)

Both are x86 and both compile the SAME botnav_core.cpp, which is the point: a
route the host prints is the route the builtin returns. Toolchain facts as in
build.py: toolset 14.44.35207, because 14.51 has no bin directory. Writes only
into this directory; nothing here installs anything.
"""
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).parent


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


GAME = _parse_game(sys.argv[1:])

# STAGED: MSVC hashes the .cpp's path into its anonymous-namespace names, so a pin is built
# from ONE fixed folder (tools/plugin/staged.py: lock, exact mirror of the tracked files, digests before and after), and
# is then the same bytes from any checkout of its commit. The stage runs this same script with --in-stage.
if ("--pin" in sys.argv or "--staged" in sys.argv) and "--in-stage" not in sys.argv:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import staged
    if GAME == "t4":
        sys.exit(staged.run("botnav_t4", Path(__file__).resolve().parent, sys.argv[1:],
                            outputs=["botnav_host_t4.exe", "games/t4/botnav_t4.dll", "games/t4/t4_probe_host.exe"],
                            dll_name="games/t4/botnav_t4.dll", pin_stem="botnav_t4",
                            host_name="botnav_host_t4.exe"))
    sys.exit(staged.run("botnav", Path(__file__).resolve().parent, sys.argv[1:],
                        outputs=["botnav_host.exe", "botnav.dll", "botnav_fakehost.exe"], dll_name="botnav.dll",
                        pin_stem="botnav", host_name="botnav_host.exe"))

VS = Path(r"C:\Program Files\Microsoft Visual Studio\18\Community")
MSVC = VS / "VC" / "Tools" / "MSVC" / "14.44.35207"
SDKROOT = Path(r"C:\Program Files (x86)\Windows Kits\10")
SDKVER = "10.0.28000.0"
PLUTO_SDK = HERE / "sdk"
CL = MSVC / "bin" / "HostX64" / "x86" / "cl.exe"

LINK = MSVC / "bin" / "HostX64" / "x86" / "link.exe"

EHA_TUS = [
    "botnav_plugin.cpp",
    "botnav_eyes_glue.cpp",
    "botnav_body_glue.cpp",
    "botnav_brain_glue.cpp",
    "botnav_aux_glue.cpp",
]
EHSC_TUS = [
    "botnav_poly_tu.cpp",
    "botnav_belief_tu.cpp",
    "botnav_body_tu.cpp",
    "botnav_brain_tu.cpp",
]

for p in (MSVC, SDKROOT / "Include" / SDKVER, CL, LINK, HERE / "botnav_core.cpp", HERE / "botnav_host.cpp"):
    if not p.exists():
        print("ABORT: missing", p)
        sys.exit(1)

hyg_r = subprocess.run([sys.executable, str(HERE / "check_hal_hygiene.py")],
                       cwd=HERE, capture_output=True, text=True)
if hyg_r.stdout.strip():
    print(hyg_r.stdout.strip())
if hyg_r.returncode != 0:
    print(hyg_r.stderr.strip(), file=sys.stderr)
    sys.exit(hyg_r.returncode)

inc = [
    PLUTO_SDK, MSVC / "include", SDKROOT / "Include" / SDKVER / "ucrt",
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


def run(cmd):
    r = subprocess.run(cmd, cwd=HERE, env=env, capture_output=True, text=True)
    out = (r.stdout + r.stderr).strip()
    if out:
        print(out)
    if r.returncode:
        print("cl exit code:", r.returncode)
        sys.exit(r.returncode)


def machine(path):
    b = path.read_bytes()
    pe = struct.unpack_from("<I", b, 0x3C)[0]
    return struct.unpack_from("<H", b, pe + 4)[0], len(b)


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


# /Brepro as on the DLL below: a pin's host (pinned/botnav_host-<sha12>.exe) is the
# proof that a DLL came from the same compile, and without it the host carried a timestamp and never reproduced.
if GAME == "t4":
    run([str(CL), "/nologo", "/std:c++20", "/EHsc", "/MT", "/W3", "/O2", "/D_CRT_SECURE_NO_WARNINGS",
         "/DBOTNAV_GAME_T4", "/Brepro", "botnav_host.cpp", "botnav_core.cpp", "/Fe:botnav_host_t4.exe",
         "/link", "/MACHINE:X86", "/Brepro", "/PDBALTPATH:%_PDB%"])
    m, n = machine(HERE / "botnav_host_t4.exe")
    print(f"built botnav_host_t4.exe: {n} bytes, PE machine 0x{m:04x}")
    ok = m == 0x14C and check_binary_hygiene(HERE / "botnav_host_t4.exe")
    if "--host" not in sys.argv:
        t4_builder = HERE / "games" / "t4" / "build_botnav_t4.py"
        if not t4_builder.exists():
            print("ABORT: missing", t4_builder)
            sys.exit(1)
        r_t4 = subprocess.run([sys.executable, str(t4_builder)], cwd=HERE, capture_output=True, text=True)
        out_t4 = (r_t4.stdout + r_t4.stderr).strip()
        if out_t4:
            print(out_t4)
        ok = ok and (r_t4.returncode == 0)
        t4_dll = HERE / "games" / "t4" / "botnav_t4.dll"
        if ok and t4_dll.exists():
            m_d, n_d = machine(t4_dll)
            hyg_d = check_binary_hygiene(t4_dll)
            digest = hashlib.sha256(t4_dll.read_bytes()).hexdigest()
            print(f"verified games/t4/botnav_t4.dll: {n_d} bytes, PE machine 0x{m_d:04x}, sha256 {digest}")
            ok = ok and (m_d == 0x14C) and hyg_d
    print("RESULT:", "OK" if ok else "FAIL")
    sys.exit(0 if ok else 1)

run([str(CL), "/nologo", "/std:c++20", "/EHsc", "/MT", "/W3", "/O2", "/D_CRT_SECURE_NO_WARNINGS", "/Brepro",
     "botnav_host.cpp", "botnav_core.cpp", "/Fe:botnav_host.exe", "/link", "/MACHINE:X86", "/Brepro",
     "/PDBALTPATH:%_PDB%"])
m, n = machine(HERE / "botnav_host.exe")
print(f"built botnav_host.exe: {n} bytes, PE machine 0x{m:04x}")
ok = m == 0x14C and check_binary_hygiene(HERE / "botnav_host.exe")

if "--host" not in sys.argv and (HERE / "botnav_plugin.cpp").exists():
    # Modular TU split:
    #   * EHSC_TUS: pure-math TUs compiled with /EHsc (zero SEH, zero Windows/engine headers).
    #   * EHA_TUS:  engine-memory & SEH glue TUs compiled with /EHa alongside C++.
    #   * /Brepro:  no timestamps in the objects or the image, so the same source gives the
    #               same bytes across rebuilds and staged pins.
    run([str(CL), "/nologo", "/c", "/MP", "/std:c++20", "/EHsc", "/MT", "/W3", "/O2",
         "/D_CRT_SECURE_NO_WARNINGS", "/DBOTNAV_USE_SPLIT_TU", "/Brepro", *EHSC_TUS])
    run([str(CL), "/nologo", "/c", "/MP", "/std:c++20", "/EHa", "/MT", "/W3", "/O2",
         "/D_CRT_SECURE_NO_WARNINGS", "/DBOTNAV_USE_SPLIT_TU", "/Brepro", *EHA_TUS])
    objs = [Path(src).with_suffix(".obj").name for src in (*EHA_TUS, *EHSC_TUS)]
    run([str(LINK), "/nologo", "/DLL", "/MACHINE:X86", "/Brepro", "/PDBALTPATH:%_PDB%",
         "/OUT:botnav.dll", *objs])
    m, n = machine(HERE / "botnav.dll")
    digest = hashlib.sha256((HERE / "botnav.dll").read_bytes()).hexdigest()
    print(f"built botnav.dll: {n} bytes, PE machine 0x{m:04x}")
    print(f"botnav.dll sha256 {digest}")
    hygiene_ok = check_binary_hygiene(HERE / "botnav.dll")
    if hygiene_ok and "--pin" in sys.argv:
        # A copy the selftest never overwrites, named by its own hash: what a job points at.
        pinned = HERE / "pinned" / f"botnav-{digest[:12]}.dll"
        pinned.parent.mkdir(exist_ok=True)
        shutil.copy2(HERE / "botnav.dll", pinned)
        print(f"pinned {pinned.relative_to(HERE.parent.parent).as_posix()}")
    d = subprocess.run([str(CL.parent / "dumpbin.exe"), "/exports", str(HERE / "botnav.dll")],
                       env=env, capture_output=True, text=True)
    lines = [ln.strip() for ln in d.stdout.splitlines() if "on_initialize" in ln]
    print("exports:", lines if lines else "on_initialize NOT FOUND")
    ok = ok and hygiene_ok and m == 0x14C and any(ln.split()[-1] == "on_initialize" for ln in lines)

    # The fake host that loads the DLL outside the game (botnav_selftest.py runs it).
    run([str(CL), "/nologo", "/std:c++20", "/EHa", "/MT", "/W3", "/O2", "botnav_fakehost.cpp",
         "/Fe:botnav_fakehost.exe", "/link", "/MACHINE:X86", "/PDBALTPATH:%_PDB%"])
    m, n = machine(HERE / "botnav_fakehost.exe")
    print(f"built botnav_fakehost.exe: {n} bytes, PE machine 0x{m:04x}")
    ok = ok and m == 0x14C and check_binary_hygiene(HERE / "botnav_fakehost.exe")

print("RESULT:", "OK" if ok else "FAIL")
sys.exit(0 if ok else 1)
