# inFamous PC

> **Official repo: [github.com/whompay/inFAMOUSreborn](https://github.com/whompay/inFAMOUSreborn).**
> Only download inFamous.exe from the [Releases page](https://github.com/whompay/inFAMOUSreborn/releases) here.
> Forks are not supported, and bugs from forks won't be fixed.

An unofficial native Windows port of **inFamous** (PlayStation 3, 2009, European
releases `BCES00220` and `BCES00609`). The game's PowerPC (PPU) and SPU code is statically
recompiled to x86-64 C/C++ with [ps3recomp](https://github.com/sp00nznet/ps3recomp),
so it runs as a normal Windows program rather than under an emulator.

**You need your own copy of the game.** You build the game yourself, on your own PC, from that copy. The game and
its data files are not included here; the patches quote parts of its translated code.

## What's new

The performance work and most of the fixes below were made by **[dombom645](https://github.com/dombom645)** in
[inFAMOUSreborn-tuned](https://github.com/dombom645/inFAMOUSreborn-tuned), which is now part of this project.

- **Much higher frame rates.** On the test PC (8-core CPU, mid-range RTX card, 1080p) the busy plaza at the
  start went from 38.5 fps in the previous version to about 155 fps. Other PCs will see other numbers.
  The heaviest parts of the game's code are rewritten by hand, unmoving scenery and its shadows are no
  longer sent to the graphics card from scratch every frame, and more work runs in parallel.
- **Less CPU work.** Unlimited, that mostly turns into a higher frame rate. With a frame rate limit it means a less
  busy CPU. [How it runs with fewer cores](#fewer-cpu-cores-simulated) is below.
- **Fewer stutters** while the city loads in, and shaders are prepared before the game starts.
- **Fixes:** missing map markers and mission icons, a crash when buying upgrades, "device lost" crashes, chirps and
  crackling in the sound, and Cole being thrown high into the air from the edge of a pillar or wall at high frame rates.
- **Picture mods** made for the PS3 game, such as Xbox buttons or other clothes for Cole, with a switch for each
  ([see below](#picture-mods-optional)).
- **Mods and saves in the launcher:** add mods and switch them before you play, back up saves and go back to an earlier one.
- **Options:** shadow quality and distance, distance blur, detail distances, frame rate limits up to 240, controller
  dead zones and camera acceleration, skip intro, FSR 1.0 (built in) and DLSS / DLAA (optional,
  [see below](#dlss-and-fsr-optional)). DLSS works better than before in areas without power.
- **Graphics settings apply while you play.** The menu moves to the side, so you can see the change right away.

**The whole game has not been tested with these changes yet.** So far the first 9 missions and most of the side missions
on the first island have been completed, and only on an Evil playthrough. Later missions and a Good playthrough may have
unknown problems. If you find one, please report it [here](https://github.com/whompay/inFAMOUSreborn/issues) and say
which mission you were in.

Known problem: the game froze once in a long session, and the cause has not been found.

## Install

1. Download **inFamous.exe** from the [Releases page](https://github.com/whompay/inFAMOUSreborn/releases) and start it.
   Windows may warn about an unknown publisher, because the program is not signed.
2. Follow the pages: it checks for Python and the C++ build tools (and can install them for you), asks for your own
   copy of the game (a disc image or a game folder) and where to install.
3. It builds the game on your PC, which took about 8 minutes on the test PC and takes longer on slower ones. If something interrupts it, start it again and
   it continues where it stopped.

From then on **inFamous.exe** is the game's launcher: **Play**, **Settings**, **Mods**, **Saves** and **Updates**. An installation made with
an older Setup can be updated in place (see [Updating](#updating)).

Without the window: download this repository (**Code**, then **Download ZIP**), unpack it where the game should live and run

```bat
installer\bin\infamous-installer.exe install --root . --game "D:\Dumps\inFamous"
```

## Updating

Open **Updates** in the launcher. It compares every file with this repository, downloads only what changed, regenerates
the game code only if needed and recompiles only the affected parts. **Repair** on the same page checks the
game code and builds what is missing or damaged again. `Update inFamous.cmd` in the install folder does the same as **Update now** without the window.
An install from an older Setup updates the same way; the first time, it regenerates the game code and compiles everything again.

## Requirements

- Your own inFamous disc dump, European release (`BCES00220` or `BCES00609`).
- Windows 10 or 11 (64-bit) and a GPU with Direct3D 12 support.
- A CPU with AVX2: Intel Core since 2013 or any AMD Ryzen. Many Pentium and Celeron models do not have it.
  On a CPU without AVX2 the installer builds a slower version by itself (it still needs SSE4.1). **That version is
  experimental.** It has only been run on the test PC, where it reached about 80% of the normal version's frame rate.
  Nobody has tried it on a real older CPU yet, so a report either way helps.
- The new version has been tested mainly on one PC, and an earlier build also ran on a second one (Ryzen 7 5700X, RTX 3080 Ti).
  Both have 8-core, 16-thread CPUs.
- [Python 3.10+](https://www.python.org/downloads/) with "Add python.exe to
  PATH" ticked.
- [Visual Studio 2022 Build Tools](https://visualstudio.microsoft.com/downloads/)
  with the **Desktop development with C++** workload and the **C++ Clang
  Compiler for Windows** component.
- [RPCS3](https://rpcs3.net), only if your `PS3_GAME\USRDIR` has `EBOOT.BIN`
  but no decrypted `EBOOT.elf`. Setup uses it to decrypt the executable.
- About 12 GB of free disk space and 16 GB of RAM.

## Fewer CPU cores (simulated)

There was no older PC to test on. Instead, cores of the test PC's CPU were switched off for the game, and everything
else stayed the same:

| Cores / threads left | Average | Slowest 1% |
|---|---|---|
| 8 / 16 (all) | 156 fps | 109 fps |
| 6 / 12 | 140 fps | 96 fps |
| 4 / 8 | 109 fps | 74 fps |
| 4 / 4 | 77 fps | 45 fps |

Please read these as a rough guide, not as a promise:

- The cores that were left are still those of a fast, recent CPU with an unusually large 96 MB cache. **A real older
  CPU has slower cores and much less cache, so it will be slower than this.** How much slower has not been measured.
- It is one place: the plaza at the start, 1080p, no frame rate limit. Other places can be heavier, and big explosions
  are.
- Each row is one run of about half a minute (two for the first row), with nothing else running on the PC. The same
  test can differ by a few percent from run to run.

With 4 cores and 4 threads the frame rate was uneven, so a frame rate limit may feel better there. With all cores and
a 60 fps limit the game kept about 4 of the 16 threads busy.

## Building the installer

```bat
cd installer
cargo build --release
```

This makes `infamous-launch.exe` (the launcher, published as `inFamous.exe`) and `infamous-installer.exe` (the command-line
tool behind it). `infamous-installer doctor` checks the requirements only. Finished steps are
skipped when you run it again, so an interrupted install continues where it
stopped. See [installer/README.md](installer/README.md) for every step and the
maintainer commands.

## Playing

Start **inFamous.exe** and press **Play**. Its **Settings** open into Video, Graphics, Controls and Game, saved to
`settings.ini`; the same settings are in the game's pause menu under **Settings**.
**Saves** shows how far each save is, makes backups, restores them and copies saves from another install of this port.
Saves that are replaced are backed up first. Backups are in `infamous-recomp\gamedata\save-backups`.
`inFamous.exe --play` or `Play inFamous.cmd` starts the game straight away. The first start prepares the shaders,
so it takes a little longer. Controllers work as on the console, and keyboard and mouse are supported.

**F10** opens the in-game trainer: God Mode, Infinite Energy, Refill Health,
Max Health x2/x5/x10, Add XP, Karma +/-, Kill Enemies / Civilians, Super Speed
and Player Model (play as Zeke, Trish, Kessler, Alden or John). Set `TRAINER=0`
to turn it off.

**F12** opens the settings while you play, without the pause menu. **F1** shows the frame rate, a second press shows
details (a graph of the frame times, the slowest 1% and 0.1%, graphics card and CPU use) and a third press hides it.
**F11** switches full screen. **F3** to **F9** are test keys that are still active:
F4, F5, F6 and F8 change how the city is drawn, and F3, F7 and F9 write test recordings into the game folder. If part
of the city disappears after pressing **F4**, press it twice more.

## Picture mods (optional)

Mods for the PS3 game that replace pictures work here: other button prompts, a recoloured HUD, new clothes for Cole. You
can recognise them by a `texture_patches` folder inside. They belong to their authors and are not included.

1. Open **Mods** in the launcher, press **Add a mod...** and choose the file you downloaded.
2. Switch it on or off there and press **Play**.

You can also unpack a mod yourself, into a folder of its own in `mods` in your inFamous install folder (**Open mods
folder** creates it), and press **Refresh**:

```
inFamous\
  mods\
    Some Mod\
      mod.json
      texture_patches\
  infamous-recomp\
  ps3recomp\
  ...
```

In the game, every mod also has a row in the **Mods** tab of the settings (F12 or pause menu > Settings), where you can
switch it on and off while playing. If two mods replace the same picture, the upper one is shown. No game file is changed.

The mods were made for the digital version of the game, which stores its pictures in a different order. The game therefore
compares each picture of a mod with its own ones to find out which one it replaces. That works well for recoloured and
partly redrawn pictures; one that looks nothing like the original can be missed or land in the wrong place. The game's Mods tab
shows how many were found. If one is wrong, a text file `mods\places.txt` can correct it, one line per picture: the pack,
the place in the mod's file name and the right place in this version, for example `core.xpp 04ebb080 04f261a0`.
`shadercache\picmods.txt` in `infamous-recomp` lists what was found.

Good to know:

- With other button prompts, the lines on the game's Controls page keep their places from the PlayStation 3 controller, so a
  few of them point at the wrong part.
- Mods that replace whole `.xpp` files (new models, for example) do not work.

## DLSS and FSR (optional)

The game can use NVIDIA DLSS / DLAA or AMD FSR for upscaling, and AMD FSR frame generation.
They are not included in the download because NVIDIA and AMD distribute their SDKs themselves,
but both are free and take a few minutes to add. Only FSR 1.0 is built in and needs none of this.

These steps have not been tested with the new launcher yet.

- **DLSS** needs an NVIDIA RTX graphics card.
- **FSR** works on any modern GPU (NVIDIA, AMD or Intel). FSR 4 needs a Radeon RX 9000 card;
  other cards get FSR 3.1 automatically.

**1. Download the SDK(s) you want.** You need the **source code**, not a Windows or Linux demo.
On the page, click the green **Code** button, then **Download ZIP**. If you go through the
Releases page instead, pick **Source code (zip)**, not the files with "demo" or "samples" in the name.

| For | Download | Rename the extracted folder to |
|---|---|---|
| DLSS / DLAA | [github.com/NVIDIA/DLSS](https://github.com/NVIDIA/DLSS) | `dlss-sdk` |
| FSR and frame generation | [github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) | `fsr-sdk` |

**2. Put the folder(s) in your inFamous install folder**, next to `infamous-recomp` and
`ps3recomp`:

```
inFamous\
  dlss-sdk\        <- contains include\ and lib\
  fsr-sdk\         <- contains Kits\
  infamous-recomp\
  ps3recomp\
  ...
```

Make sure you don't end up with a folder inside a folder (`dlss-sdk\DLSS-main\include`).
`include` (DLSS) or `Kits` (FSR) must be directly inside.

**3. Rebuild the game once.** Open a Command Prompt in the install folder and run:

```bat
type nul > .installer\update.pending
"Update inFamous.cmd"
```

This rebuilds the game with the SDK(s), which takes a while. Any later update also picks them up
automatically, so you only do this once.

**4. Turn it on in game:** pause, then **Settings**, then the **Video** tab: **Upscaling** (DLAA, DLSS Quality /
Balanced / Performance, FSR Native AA / Quality / Balanced / Performance) and **Frame
Generation**. The same options are on the launcher's **Settings** page. Upscaling changes right away; frame
generation applies after a restart, and while it is on, so do resolution and upscaling.

If **Upscaling** only offers FSR 1.0, the build didn't find the SDK: check the folder names and
layout from step 2, then repeat step 3.

## How it works

| Path | Contents |
|---|---|
| `ps3recomp` | The recompiler toolkit and runtime: PPU and SPU lifters, HLE system libraries, RSX on Direct3D 12, audio and input |
| `infamous-recomp` | The inFamous-specific parts: program entry, game stubs and fixes, asset tools |
| `installer` | The installer: reads the disc, regenerates the code from your game, applies `installer/base-patches`, runs the performance passes, builds |
| `installer/infamous.toml` | Everything about the game and the port: pipeline steps, generated files, build and launch settings |
| `installer/base-patches` | The port's base patches for the lifted code, and the hashes of its files |
| `installer/generated.lock` | Hashes of the finished generated files |
| `infamous-recomp/spu/*/native.h`, `infamous-recomp/main_*.h` | Hand-written replacements for the heaviest parts of the game code |

## Credits

- **[dombom645](https://github.com/dombom645)**, for the performance rewrite, the new launcher, picture mods and many fixes
  ([inFAMOUSreborn-tuned](https://github.com/dombom645/inFAMOUSreborn-tuned)).
- [alicezuberg930](https://github.com/alicezuberg930), for finding and fixing the cause of a "device lost" black screen (#100).
- [ps3recomp](https://github.com/sp00nznet/ps3recomp) by sp00nznet and
  contributors (see [ps3recomp/CONTRIBUTORS.md](ps3recomp/CONTRIBUTORS.md)).
- [RPCS3](https://rpcs3.net), used to decrypt the game executable.
- Sucker Punch Productions, for the game.
- [Lorenzo Aiello](https://github.com/aiellolorenzo23) and [ibrahimpuri](https://github.com/ibrahimpuri), for their support.
