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
    sdk_bin = SDKROOT / "bin" / SDKVER / "x64"
    env["PATH"] = str(CL.parent) + ";" + str(sdk_bin) + ";" + env.get("PATH", "")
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
    # /LARGEADDRESSAWARE: 4 GB instead of 2 GB on 64-bit Windows, so packing a long match's playtest report has room.
    rc, out = run_cmd([
        str(CL), "/nologo", "/std:c++20", "/EHsc", "/MT", "/W3", "/O2",
        "/D_CRT_SECURE_NO_WARNINGS", "/Brepro", "bwded_host.cpp",
        "/link", "/MACHINE:X86", "/LARGEADDRESSAWARE", "/Brepro", "/PDBALTPATH:%_PDB%", "/OUT:bwded-host.exe",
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

    # 4. bwr-updater.exe (standalone native Win32 auto-updater, SUBSYSTEM:WINDOWS, zero Python/DLL deps)
    # Embed explicit asInvoker UAC manifest so Windows Installer Detection never triggers WinError 740
    # on filenames containing "updater" when spawned by bwded.dll (--check-only / --apply).
    rc, out = run_cmd([
        str(CL), "/nologo", "/std:c++20", "/EHsc", "/MT", "/W3", "/O2",
        "/D_CRT_SECURE_NO_WARNINGS", "/Brepro", "bwr_updater.cpp",
        "/link", "/MACHINE:X86", "/SUBSYSTEM:WINDOWS", "/Brepro", "/PDBALTPATH:%_PDB%",
        "/MANIFEST:EMBED", "/MANIFESTUAC:level='asInvoker' uiAccess='false'",
        "winhttp.lib", "bcrypt.lib", "shell32.lib", "user32.lib", "gdi32.lib", "comctl32.lib", "advapi32.lib",
        "/OUT:bwr-updater.exe",
    ], HERE, env)
    if out:
        print(out)
    if rc != 0:
        print("FAIL: bwr-updater.exe compile failed")
        return False
    upd_exe = HERE / "bwr-updater.exe"
    u_mach, u_sha, u_sz = pe_info(upd_exe)
    print(f"built bwr-updater.exe: {u_sz} B, machine=0x{u_mach:04x}, sha256={u_sha}")
    if u_mach != 0x014C:
        print("FAIL: bwr-updater.exe is not x86")
        return False
    if not check_binary_hygiene(upd_exe):
        return False

    # 5. bwr_updater_host.exe (offline unit test binary for bwr_updater_core.hpp & bwr_inflate.hpp)
    rc, out = run_cmd([
        str(CL), "/nologo", "/std:c++20", "/EHsc", "/MT", "/W3", "/O2",
        "/D_CRT_SECURE_NO_WARNINGS", "/Brepro", "bwr_updater_host.cpp",
        "/link", "/MACHINE:X86", "/Brepro", "/PDBALTPATH:%_PDB%",
        "/MANIFEST:EMBED", "/MANIFESTUAC:level='asInvoker' uiAccess='false'", "bcrypt.lib",
        "/OUT:bwr_updater_host.exe",
    ], HERE, env)
    if out:
        print(out)
    if rc != 0:
        print("FAIL: bwr_updater_host.exe compile failed")
        return False
    print("built bwr_updater_host.exe")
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


def verify_multimember_gzip_and_multimap() -> bool:
    """Cross-verify multi-member 4 MB chunked .bbox.jsonl.gz, multi-map isolation, and 256 MB cap."""
    with tempfile.TemporaryDirectory(prefix="bwded_mm_check_") as td:
        rc, out = run_cmd([str(HERE / "bwded-host.exe"), "--selftest-report-multimember", td], REPO)
        if rc != 0:
            print("FAIL: --selftest-report-multimember exited non-zero:", out)
            return False
        kv = dict(ln.split("=", 1) for ln in out.splitlines() if "=" in ln)
        zpath = Path(kv.get("REPORT_ZIP", "").strip())
        gpath = Path(kv.get("REPORT_GZ", "").strip())
        exp_lines = int(kv.get("EXPECTED_LINES", "0").strip())
        if not zpath.is_file() or not gpath.is_file() or exp_lines < 1000:
            print("FAIL: multimember report artifacts missing:", out)
            return False
        leftover_tmps = list(gpath.parent.glob("*.tmp"))
        if leftover_tmps:
            print("FAIL: leftover .tmp files in reports_out:", leftover_tmps)
            return False
        raw_gz = gpath.read_bytes()
        # Verify >=2 concatenated RFC 1952 gzip members (magic 1f 8b 08)
        member_magic_count = raw_gz.count(b"\x1f\x8b\x08\x00\x00\x00\x00\x00\x00\x03")
        if member_magic_count < 2:
            print(f"FAIL: expected >=2 RFC 1952 gzip members for >5 MB trace, saw {member_magic_count}")
            return False
        gz_text = gzip.decompress(raw_gz).decode("utf-8")
        got_lines = gz_text.splitlines()
        if len(got_lines) != exp_lines:
            print(f"FAIL: multimember gzip line count mismatch: got={len(got_lines)} expected={exp_lines}")
            return False
        for secret in ("BoundarySecret99", "192.168.7.55"):
            if secret in gz_text:
                print(f"FAIL: PII leak {secret!r} across 4 MB gzip chunk boundary")
                return False
        with zipfile.ZipFile(zpath, "r") as zf:
            if zf.testzip() is not None or zpath.stat().st_size >= 10 * 1024 * 1024:
                print("FAIL: multimember report zip invalid or >= 10 MB")
                return False
        print(f"PASS multimember gzip cross-check ({member_magic_count} RFC 1952 members, "
              f"{len(got_lines)} lines, {gpath.stat().st_size} B gz, 0 PII leaks)")

    with tempfile.TemporaryDirectory(prefix="bwded_mmap_check_") as td:
        rc, out = run_cmd([str(HERE / "bwded-host.exe"), "--selftest-report-multimap", td], REPO)
        if rc != 0:
            print("FAIL: --selftest-report-multimap exited non-zero:", out)
            return False
        kv = dict(ln.split("=", 1) for ln in out.splitlines() if "=" in ln)
        z_bug = Path(kv.get("ZIP_BUG", "").strip())
        z_nobm = Path(kv.get("ZIP_NOBM", "").strip())
        z_cap = Path(kv.get("ZIP_CAP", "").strip())
        z_v2 = Path(kv.get("ZIP_V2", "").strip())
        cap_gz = kv.get("CAP_GZ", "").strip()
        if not z_bug.is_file() or not z_nobm.is_file() or not z_cap.is_file() or not z_v2.is_file() or cap_gz:
            print("FAIL: multimap report artifacts unexpected:", out)
            return False

        with zipfile.ZipFile(z_bug, "r") as zf:
            if zf.testzip() is not None:
                print("FAIL: ZIP_BUG corrupt")
                return False
            sl = zf.read("trace_sliced.bbox.jsonl").decode("utf-8")
            if "MAP_ALPHA_HIT" not in sl or '"k":"BOOKMARK"' not in sl:
                print("FAIL: ZIP_BUG missing mp_alpha slice or BOOKMARK")
                return False
            if "MAP_TERM_ONLY" in sl or "MAP_DOME_P1" in sl or "MAP_DOME_P2" in sl:
                print("FAIL: ZIP_BUG leaked body lines from non-bookmark maps")
                return False

        with zipfile.ZipFile(z_nobm, "r") as zf:
            if zf.testzip() is not None:
                print("FAIL: ZIP_NOBM corrupt")
                return False
            sl = zf.read("trace_sliced.bbox.jsonl").decode("utf-8")
            if "MAP_DOME_P2" not in sl or "MAP_DOME_P1" not in sl or '"seed":777' not in sl:
                print("FAIL: ZIP_NOBM missing chronological tail (mp_dome p1+p2) or k:lobby seed")
                return False
            # Verify chronological series order (series 1 terminal -> 2 alpha -> 3 dome p1 -> 3 dome p2)
            p_term = sl.rfind("MAP_TERM_ONLY")
            p_alpha = sl.rfind("MAP_ALPHA_HIT")
            p_dp1 = sl.rfind("MAP_DOME_P1")
            p_dp2 = sl.rfind("MAP_DOME_P2")
            if not (p_term < p_alpha < p_dp1 < p_dp2):
                print(f"FAIL: ZIP_NOBM not in chronological series order: {p_term}, {p_alpha}, {p_dp1}, {p_dp2}")
                return False

        with zipfile.ZipFile(z_cap, "r") as zf:
            if zf.testzip() is not None:
                print("FAIL: ZIP_CAP corrupt")
                return False
            meta = json.loads(zf.read("match_meta.json").decode("utf-8"))
            bms = zf.read("bookmarks.txt").decode("utf-8")
            if meta.get("full_trace_gz_written") is not False or not meta.get("full_trace_gz_skipped_reason"):
                print("FAIL: ZIP_CAP match_meta.json missing cap skip metadata:", meta)
                return False
            if "Full-match .bbox.jsonl.gz was skipped" not in bms:
                print("FAIL: ZIP_CAP bookmarks.txt missing cap skip note")
                return False

        with zipfile.ZipFile(z_v2, "r") as zf:
            if zf.testzip() is not None:
                print("FAIL: ZIP_V2 corrupt")
                return False
            v2_win = int(kv.get("V2_WIN", "45").strip())
            if v2_win >= 45:
                print(f"FAIL: ZIP_V2 did not step down window as expected (V2_WIN={v2_win})")
                return False
            sl = zf.read("trace_sliced.bbox.jsonl").decode("utf-8")
            for must in ('"type":"head"', '"type":"rules"', '"type":"phase"', '"type":"lobby"', '"seed":888',
                         '"type":"end"', '"V2P_100"', '"V2R_100"', '"V2P_320"', '"V2R_320"', '"note":"bm1"', '"note":"bm2"'):
                if must not in sl:
                    print(f"FAIL: ZIP_V2 missing {must} (Blackbox v2 inherited ms or multi-bookmark fairness broken)")
                    return False
            for forbid in ('"V2R_10"', '"V2R_210"', '"V2R_395"'):
                if forbid in sl:
                    print(f"FAIL: ZIP_V2 leaked out-of-window row {forbid}")
                    return False
        print(f"PASS multimap chronological sort, !bug map isolation, Blackbox v2 multi-bookmark fairness (step-down win={v2_win}s), and 256 MB cap cross-check")
    return True


def verify_updater_cross_sign() -> bool:
    """Cross-verify ECDSA-P256 signature generated by tools/sign_release.py inside C++ BCryptVerifySignature."""
    tools_dir = str(REPO / "tools")
    if tools_dir not in sys.path:
        sys.path.insert(0, tools_dir)
    import sign_release as sr

    with tempfile.TemporaryDirectory(prefix="bwr_xsign_") as td:
        root = Path(td)
        pem, pub_hex = sr.generate_keypair()
        payload = b'{"schema_version":1,"key_id":"foxandbirch-release-2026-1","repo":"FoxAndBirch/bot-warfare-reborn","version":"1.2.0"}\n'
        sig_b64 = sr.sign_payload(payload, pem)
        p_json = root / "latest.json"
        p_sig = root / "latest.json.sig"
        p_json.write_bytes(payload)
        p_sig.write_text(sig_b64, encoding="utf-8", newline="\n")

        rc_ok, out_ok = run_cmd(
            [str(HERE / "bwr_updater_host.exe"), "--verify-external", str(p_json), str(p_sig), pub_hex],
            REPO,
        )
        if rc_ok != 0:
            print("FAIL: C++ BCryptVerifySignature rejected valid sign_release.py signature:", out_ok)
            return False

        # Known-bad: flip 1 byte in latest.json -> C++ must reject!
        bad_payload = bytearray(payload)
        bad_payload[15] ^= 0x01
        p_bad = root / "latest_bad.json"
        p_bad.write_bytes(bytes(bad_payload))
        rc_bad, out_bad = run_cmd(
            [str(HERE / "bwr_updater_host.exe"), "--verify-external", str(p_bad), str(p_sig), pub_hex],
            REPO,
        )
        if rc_bad == 0:
            print("FAIL: C++ BCryptVerifySignature accepted 1-byte tampered payload:", out_bad)
            return False

        # Cross-verify C++ RFC 1951 dynamic-Huffman inflate on a real Python zipfile.ZIP_DEFLATED blob
        dyn_payload = (
            b"Bot Warfare Reborn dynamic Huffman deflate test payload! " * 300
            + bytes((i * 37 + (i >> 3)) & 0xFF for i in range(8192))
        )
        dyn_sha = hashlib.sha256(dyn_payload).hexdigest()
        dyn_zip = root / "py_deflated.zip"
        with zipfile.ZipFile(dyn_zip, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
            zf.writestr("plugins/bwded/data/mp_dome.bna", dyn_payload)
        rc_zip, out_zip = run_cmd(
            [str(HERE / "bwr_updater_host.exe"), "--verify-zip", str(dyn_zip),
             "plugins/bwded/data/mp_dome.bna", dyn_sha],
            REPO,
        )
        if rc_zip != 0:
            print("FAIL: C++ inflate failed on Python ZIP_DEFLATED dynamic Huffman blob:", out_zip)
            return False
        print("PASS Python sign_release.py <-> C++ CNG & Python ZIP_DEFLATED <-> C++ RFC 1951 inflate cross-check")
    return True


def run_tests() -> bool:
    ok = True
    for name, cmd in [
        ("bwded-host --selftest", [str(HERE / "bwded-host.exe"), "--selftest"]),
        ("bwded_shim_host", [str(HERE / "bwded_shim_host.exe")]),
        ("bwr_updater_host", [str(HERE / "bwr_updater_host.exe")]),
        ("f1_read --selftest", [sys.executable, str(HERE / "f1_read.py"), "--selftest"]),
        ("stage_bundle --selftest", [sys.executable, str(HERE / "stage_bundle.py"), "--selftest"]),
        ("sign_release --selftest", [sys.executable, str(REPO / "tools" / "sign_release.py"), "--selftest"]),
    ]:
        print(f"--- {name} ---")
        rc, out = run_cmd(cmd, REPO)
        print(out)
        if rc != 0:
            ok = False
    print("--- python zipfile/gzip cross-check ---")
    if not verify_report_packer_zip():
        ok = False
    print("--- python multimember gzip + multimap + cap cross-check ---")
    if not verify_multimember_gzip_and_multimap():
        ok = False
    print("--- python sign_release <-> C++ CNG cross-check ---")
    if not verify_updater_cross_sign():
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
