"""Build bottickfix.dll and the fake host that runs it outside the game.

    python tools/plugin/build_bottickfix.py            # the DLL and bottickfix_fakehost.exe
    python tools/plugin/build_bottickfix.py --pin      # also pinned/bottickfix-<sha12>.dll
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


if __name__ == "__main__":
    if "--source" in sys.argv:
        name = sys.argv[sys.argv.index("--out") + 1]
        src = Path(sys.argv[sys.argv.index("--source") + 1])
        (HERE / (name + ".cpp")).write_bytes(src.read_bytes())
        ok = dll(name)
        (HERE / (name + ".cpp")).unlink()
        sys.exit(0 if ok else 1)
    ok = dll("bottickfix", "--pin" in sys.argv) and host()
    print("RESULT:", "OK" if ok else "FAIL")
    sys.exit(0 if ok else 1)
