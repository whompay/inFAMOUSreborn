# inFamous PC: US disc (BCUS98119), experimental

This builds the game from your own US disc dump. The installer in the main README supports only the European disc.
**This repository contains no game code or data**, and what the build generates from your disc must not be shared.

## Requirements
- Your US disc dumped to a folder (the one containing `PS3_GAME`), with a decrypted `PS3_GAME\USRDIR\EBOOT.elf`.
  If you only have `EBOOT.BIN`, open [RPCS3](https://rpcs3.net), choose **Utilities > Decrypt PS3 Binaries** and pick
  it. Keep `EBOOT.BIN` where it is.
- Windows 10 or 11 and the hardware listed in the [main README](../README.md#requirements).
- [Python 3.11 or newer](https://www.python.org/downloads/) with "Add python.exe to PATH" ticked.
- [Visual Studio 2022 Build Tools](https://visualstudio.microsoft.com/downloads/) with the **Desktop development
  with C++** workload, including **C++ Clang Compiler for Windows** and **C++ CMake tools for Windows**.
- About 10 GB of free disk space, 16 GB of RAM, and an internet connection for the first run (Python packages).

## Build
Open a Command Prompt in the folder that contains this repository's `README.md`:

    python us\setup.py "D:\Dumps\inFamous"

The first run takes a while (15 minutes on the PC it was tested on). If it stops, fix what it reports and run it again; finished stages are skipped.
Keep your dump where it is, because the game reads its data from there.

## Play
Double-click `us\play.bat`. **F11** switches borderless fullscreen, **F1** shows the frame rate
and **F10** opens the trainer. Settings are in the pause menu.

## Update
Get the new source, then run the same setup command. It regenerates and recompiles what changed.
`--regen` forces the game code to be generated again.

## Known limitations
- Less tested than the European version: it boots, plays and shows story cutscenes, but not every feature has been tried.
  Try the trainer on a save you can afford to lose.
- No installer, shortcut or self-update.

## Troubleshooting
- Build failures: see `us\work\build.log` or `us\work\configure.log`.
- Game crashes: see `infamous-recomp\play.err.log`.

## For maintainers
`setup.py` generates the code with the steps in `installer/infamous.toml` (`relocate/pipeline.py` overrides the few
that differ), then moves the European patches in `installer/patches/` onto the US code:

| Script in `relocate/` | Job |
|---|---|
| `align.py` | Finds where each European PPU patch block belongs in the US lift |
| `apply.py` | Applies them, translating addresses |
| `spupatch.py` | Applies the SPU patches and checks the results against `installer/generated.lock` |
| `addrmap.py` | Maps European functions to US functions |
| `profmap.py` | Renames the functions in the European performance profile |

The scripts stop if a patch no longer applies. `apply.py` expects exactly three comment-only blocks to be left over,
and has one jump target set by hand.

Hand-written source holds both regions' values as `RGN(european, us)` (`ps3recomp/include/port_region.h`);
`-DPORT_REGION=US` selects the US ones and the `*.us.txt` function lists. Europe is the default.
`python us/check_eu.py` confirms the European values and settings match upstream commit `06a6555`. The European
build has not been compiled or run with these changes.

Inferred rather than proven for the US disc: the trainer's global variables sit at the European addresses, and the
pause menu's native function descriptor is 0x48 lower. Source comments still quote European addresses.
