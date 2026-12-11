# Contributing to Bot Warfare Reborn

Thanks for helping improve Bot Warfare Reborn! This guide covers building the mod pack, compiling the native C++ plugins, and verifying changes cleanly before opening a pull request.

---

## Prerequisites

- **Windows 10 / 11 (64-bit)**
- **Python 3.11 - 3.13**
- **Visual Studio 2022** with the **Desktop development with C++** workload (MSVC C++20, **Win32 / x86** toolset: IW5 dedicated servers and Plutonium client plugins are 32-bit x86 DLLs)
- **`gsc-tool.exe` (GPL-3.0, upstream release binary):**
  - `gsc-tool.exe` is not committed to this repository.
  - Download the official upstream release from [xensik/gsc-tool](https://github.com/xensik/gsc-tool/releases) and place `gsc-tool.exe` on your `PATH` or in `botwarfare/tools/`.

---

## Building the GSC Mod Pack (`z_svr_bots.iwd`)

MW3 enforces strict script name-table (49 KB) and bytecode ceilings. Raw unshortened GSC sources exceed those stock limits, so shipping builds always run with `--shorten`:

```powershell
# 1. Verify lobby Lua menu schema matches _menu.gsc and _bot_config.gsc
python tools/botmenu.py --check
python tools/botmenu.py --selftest

# 2. Check and build the shortened mod pack (runs gsccheck, gsc-tool parse/compile,
#    localbalance, nullmethods, callshape, datablock, canoncheck, and bytecode budget)
python botwarfare/build.py --check --shorten
```

If you add, rename, or change any menu row in `botwarfare/src/maps/mp/bots/_menu.gsc` or default in `_bot_config.gsc`:

1. Regenerate the Lua schema with `python tools/botmenu.py`.
2. Re-sync the dedicated-launcher dvar table (`bwded_dvars.inc`) if dvar names changed.
3. Re-run `python tools/botmenu.py --check --selftest` and `python botwarfare/build.py --check --shorten`.

---

## Building the Native C++ Plugins (x86 / Win32)

All native plugins target **32-bit x86** with `/O2 /arch:SSE2 /W4 /WX` and strip local debug paths using `/PDBALTPATH:%_PDB%`:

- **`botnav.dll`** (dedicated server navigation, tactical sight/belief/brain/body runtime)
- **`bottickfix.dll`** (dedicated server 3 ms bot tick shim)
- **`bwded.dll` & `bwded-host.exe`** (LAN Private Match dedicated-server launcher)

Build from a **Visual Studio x86 Native Tools Command Prompt** (or via the provided Python build scripts in `tools/plugin/` and `tools/lan_ded/`). Run any host-side unit/selftest executables before testing live in a local LAN dedicated match.

---

## Line Endings & Style Rules

- **Preserve exact line endings:** `.gitattributes` sets `* -text`. Keep CRLF on files that already use CRLF (such as `_menu.gsc`) and LF on LF files (such as Lua UI files and Python scripts).
- **Keep Lua UI files pure ASCII:** MW3's bitmap menu fonts do not render UTF-8 multi-byte symbols reliably. Use plain ASCII punctuation (`-`, `<`, `>`) and standard CoD color codes (`^2`, `^3`, `^7`, `^8`).
- **Respect IW5 HUD budgets:** An IW5 client holds 31 archived and 31 non-archived HUD elements shared with stock HUD items. Never exceed the archived budget when updating `_menu.gsc`.
- **Keep online safety intact:** Never add online-mode DLL hooks, external memory injection, or client-side activation of server DLLs.

---

## Pull Request Checklist

- [ ] `python tools/botmenu.py --check --selftest` passes with 0 problems
- [ ] `python botwarfare/build.py --check --shorten` passes with 0 warnings/errors and fits bytecode/name-table budgets
- [ ] Any modified C++ plugin builds cleanly under MSVC x86 `/W4 /WX`
- [ ] Tested in a local LAN match with clean startup, gameplay, and clean return to lobby
- [ ] No personal paths, credentials, or extracted retail game files included
