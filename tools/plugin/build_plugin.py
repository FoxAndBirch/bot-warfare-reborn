"""Build one single-file Plutonium plugin, reproducibly, and optionally pin it by hash.

    python tools/plugin/build_plugin.py canon_probe          # canon_probe.cpp -> canon_probe.dll
    python tools/plugin/build_plugin.py canon_probe --pin    # also pinned/canon_probe-<sha12>.dll

Same toolchain facts as build.py (toolset 14.44.35207; 14.51 has no bin directory), the
same checks (x86, on_initialize exported undecorated), and /Brepro so the same source gives
the same bytes: the queue pins a plugin job's DLL by sha256. Writes only into this
directory. botnav.dll is two source files and has its own builder, build_botnav.py.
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
VS = Path(r"C:\Program Files\Microsoft Visual Studio\18\Community")
MSVC = VS / "VC" / "Tools" / "MSVC" / "14.44.35207"
SDKROOT = Path(r"C:\Program Files (x86)\Windows Kits\10")
SDKVER = "10.0.28000.0"
CL = MSVC / "bin" / "HostX64" / "x86" / "cl.exe"

args = [a for a in sys.argv[1:] if not a.startswith("--")]
if len(args) != 1 or not (HERE / (args[0] + ".cpp")).is_file():
    print("usage: build_plugin.py <name> [--pin]   (expects <name>.cpp beside this file)")
    sys.exit(2)
name = args[0]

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
    """Reject local user paths, lab paths, or full .pdb paths in compiled binary bytes."""
    raw = path.read_bytes()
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


# /EHa: plugins here read engine memory under SEH (__try/__except) alongside C++.
r = subprocess.run([
    str(CL), "/nologo", "/std:c++20", "/EHa", "/MT", "/W3", "/O2", "/LD", "/D_CRT_SECURE_NO_WARNINGS",
    "/Brepro", name + ".cpp", "/link", "/DLL", "/MACHINE:X86", "/Brepro", "/PDBALTPATH:%_PDB%", f"/OUT:{name}.dll",
], cwd=HERE, env=env, capture_output=True, text=True)
out = (r.stdout + r.stderr).strip()
if out:
    print(out)
if r.returncode:
    print("cl exit code:", r.returncode)
    sys.exit(r.returncode)

dll = HERE / (name + ".dll")
b = dll.read_bytes()
pe = struct.unpack_from("<I", b, 0x3C)[0]
machine = struct.unpack_from("<H", b, pe + 4)[0]
digest = hashlib.sha256(b).hexdigest()
print(f"built {dll.name}: {len(b)} bytes, PE machine 0x{machine:04x}")
print(f"{dll.name} sha256 {digest}")
d = subprocess.run([str(CL.parent / "dumpbin.exe"), "/exports", str(dll)], env=env,
                   capture_output=True, text=True)
lines = [ln.strip() for ln in d.stdout.splitlines() if "on_initialize" in ln]
print("exports:", lines if lines else "on_initialize NOT FOUND")
hygiene_ok = check_binary_hygiene(dll)
ok = hygiene_ok and machine == 0x14C and any(ln.split()[-1] == "on_initialize" for ln in lines)
if ok and "--pin" in sys.argv:
    pinned = HERE / "pinned" / f"{name}-{digest[:12]}.dll"
    pinned.parent.mkdir(exist_ok=True)
    shutil.copy2(dll, pinned)
    print(f"pinned {pinned.relative_to(HERE.parent.parent).as_posix()}")
print("RESULT:", "OK" if ok else "FAIL")
sys.exit(0 if ok else 1)
