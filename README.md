# inFAMOUSreborn Tuned

A fork of [inFAMOUSreborn](https://github.com/whompay/inFAMOUSreborn) by whompay and contributors, with performance
improvements and bug fixes. The port itself is their work. This version builds on it and is published with the
developer's permission.

> Report problems with this version **here**, not in the original repository.

An unofficial native Windows port of **inFamous** (PlayStation 3, 2009, European
release `BCES00220` or US release `BCUS98119`). The game's PowerPC (PPU) and SPU code is statically
recompiled to x86-64 C/C++ with [ps3recomp](https://github.com/sp00nznet/ps3recomp),
so it runs as a normal Windows program rather than under an emulator.

**You need your own copy of the game.** You build the game yourself, on your own PC, from that copy. The game and
its data files are not included here; the patches quote parts of its translated code.

## What this version changes

- **Much higher frame rates.** On the test PC (8-core CPU, mid-range RTX card, 1080p) the busy plaza at the
  start went from 38.5 fps in the original to about 140 fps, measured the same way in both. Other PCs will see other numbers.
  The heaviest parts of the game's code are rewritten by hand, unmoving scenery and its shadows are no
  longer sent to the graphics card from scratch every frame, and more work runs in parallel.
- **Less CPU work.** Unlimited, that mostly turns into a higher frame rate. With a frame rate limit it means a less
  busy CPU. [How it runs with fewer cores](#fewer-cpu-cores-simulated) is below.
- **Less work for the graphics card at high resolutions.** At 4K the test PC (RTX 4060 Ti) reaches about 130 fps with DLSS
  Quality and about 100 fps with DLAA at the same plaza.
- **Low Latency** setting (Settings, Video): the picture follows the controller sooner, with NVIDIA Reflex as an extra choice on
  cards that have it. Pictures are also shown as soon as they are finished, no longer up to one frame late.
- **Even frame pacing** with a frame rate limit, also while the camera turns, and a frame time graph drawn as a line on a
  fixed scale (F1 twice).
- **Fewer stutters** while the city loads in and on fast rides along the train tracks. Shaders are prepared before the game
  starts, now also those of areas and enemies you have not met yet.
- **More of the city in full detail** (Detailed City Blocks, under Settings, Graphics). The original keeps the 8 nearest blocks
  in full detail and shows blurry stand-ins behind them; up to 16 are possible now. It costs frame rate, most of all from
  high up.
- **Skip Covered Scenery**: scenery that stands fully behind buildings is not drawn, which raises the frame rate when the CPU
  is the limit. How much depends on the view and your settings. On by default. It still needs more testing, so switch it
  off if you have problems (Settings, Graphics).
- **Fixes:** missing map markers and mission icons, a crash when buying upgrades, "device lost" crashes, chirps and
  crackling in the sound, Cole being thrown high into the air from the edge of a pillar or wall at high frame rates,
  shadows of whole buildings flickering at long draw distances, the picture standing still for seconds in very busy
  views at a high detail distance, a large drop when the camera spins quickly there, and Continue loading an older
  autosave when a newer save was there, green or wrong textures on some starts, a crash while saving destroying the
  save, and a controller being ignored when Windows lists another one first.
- **Better picture with DLSS / DLAA:** cars, people and the train are less blurry in the distance, pedestrians are no longer
  transparent at a distance, and trash on the water at the coast no longer flashes black.
- **The US disc works too**, not only the European one.
- **Button icons for your controller** in high resolution: DualShock 3 and 4, DualSense, Xbox 360, One and Series, and Switch
  Pro. The game picks the set by itself, or you choose one under **Settings**, **Controls**. Button mods are
  prioritized. They are not official icons: we drew them ourselves and tried to
  stay close to the style of the original game.
- **Picture mods** made for the PS3 game, such as Xbox buttons or other clothes for Cole, with a switch for each
  ([see below](#picture-mods-optional)).
- **Saving and loading inside the game's own menu** instead of a Windows box: choose a save to write over or make a new one,
  load or delete one, with the autosave on top. Stay on a save for a second to see its details, such as dead drops, blast
  shards and stunts. Starting a New Game from the pause menu still shows a box over the game to confirm the save.
- **Mods and saves in the launcher:** add mods and switch them before you play, back up saves and go back to an earlier one.
- **Options:** shadow quality and distance, distance blur, detail distances, buffering, graphics memory (as needed or
  reserved), frame rate limits up to 240, controller dead zones and camera acceleration, skip intro, FSR 1.0 (built in).
- **DLSS / DLAA and newer FSR from the launcher:** pick the option, accept the license of NVIDIA or AMD, and the launcher
  downloads the files from them and builds the game again ([see below](#dlss-and-fsr-optional)). The original supports DLSS
  and FSR too, but the files have to be added by hand; this version also makes DLSS work better in areas without power.
- **Graphics settings apply while you play.** The menu moves to the side, so you can see the change right away.

**This is a test version, and the whole game has not been tested yet.** So far the story up to the
second island and all of the side missions on the first island have been completed on an Evil playthrough. Later missions
may have unknown problems, and a Good playthrough has not been verified yet. If you find a problem, please report it
[here](https://github.com/dombom645/inFAMOUSreborn-tuned/issues) and say which mission you were in.

Known problems: the game froze once in a long session, and once the graphics card stopped responding while the pause menu was
open. Neither cause has been found or reproduced.

## Install

1. Download **inFamous.exe** from the [Releases page](https://github.com/dombom645/inFAMOUSreborn-tuned/releases) and start it.
   Windows may warn about an unknown publisher, because the program is not signed.
2. Follow the pages: it checks for Python and the C++ build tools (and can install them for you), asks for your own
   copy of the game (a disc image or a game folder) and where to install.
3. It builds the game on your PC, which took about 8 minutes on the test PC and takes longer on slower ones. If something interrupts it, start it again and
   it continues where it stopped.

From then on **inFamous.exe** is the game's launcher: **Play**, **Settings**, **Mods**, **Saves** and **Updates**. An installation made with
the original version's Setup is separate. Install this version into its own folder.

Without the window: download this repository (**Code**, then **Download ZIP**), unpack it where the game should live and run

```bat
installer\bin\infamous-installer.exe install --root . --game "D:\Dumps\inFamous"
```

## Updating

Open **Updates** in the launcher. It compares every file with this repository, downloads only what changed, regenerates
the game code only if needed and recompiles only the affected parts. **Repair** on the same page checks the
game code and builds what is missing or damaged again. `Update inFamous.cmd` in the install folder does the same as **Update now** without the window.

## Requirements

- Your own inFamous disc dump: the European release (`BCES00220`) or the US release (`BCUS98119`).
  US support is new and has only been tested for a short time in the game, with disc versions 1.00 and 2.00. Setup checks the game's program and stops
  with a message if yours is a different one.
- Windows 10 or 11 (64-bit) and a GPU with Direct3D 12 support.
- A CPU with AVX2: Intel Core since 2013 or any AMD Ryzen. Many Pentium and Celeron models do not have it.
  On a CPU without AVX2 the installer builds a slower version by itself (it still needs SSE4.1). **That version is
  experimental.** It has only been run on the test PC, where it reached 70 to 80% of the normal version's frame rate.
  Nobody has tried it on a real older CPU yet, so a report either way helps.
- This version has been tested on one PC, and an earlier build also ran on a second one (Ryzen 7 5700X, RTX 3080 Ti).
  Both have 8-core, 16-thread CPUs.
- [Python 3.10+](https://www.python.org/downloads/) with "Add python.exe to
  PATH" ticked.
- [Visual Studio Build Tools](https://visualstudio.microsoft.com/downloads/), 2022 or 2026,
  with the **Desktop development with C++** workload and the **C++ Clang
  Compiler for Windows** component. The launcher can install them for you.
- [RPCS3](https://rpcs3.net), only if your `PS3_GAME\USRDIR` has `EBOOT.BIN`
  but no decrypted `EBOOT.elf`. Setup uses it to decrypt the executable.
- About 12 GB of free disk space and 16 GB of RAM.

## Fewer CPU cores (simulated)

There was no older PC to test on. Instead, cores of the test PC's CPU were switched off for the game, and everything
else stayed the same:

| Cores / threads left | Average | Slowest 1% |
|---|---|---|
| 8 / 16 (all) | 175 fps | 120 fps |
| 6 / 12 | 158 fps | 119 fps |
| 4 / 8 | 113 fps | 83 fps |
| 4 / 4 | 87 fps | 56 fps |

Please read these as a rough guide, not as a promise:

- The cores that were left are still those of a fast, recent CPU with an unusually large 96 MB cache. **A real older
  CPU has slower cores and much less cache, so it will be slower than this.** How much slower has not been measured.
- It is one place: a loop around the plaza at the start, looking at its middle, 1080p, no frame rate limit. Other places
  can be heavier, and big explosions are.
- Each row is one run of about 45 seconds (two for the first row), measured on December 28, 2026 with nothing else running
  on the PC. The same test can differ by a few percent from run to run.
- The first row is higher than the number at the top of this page. That one was measured from outside the game, the only
  way that also works with the original, and the tool for it takes some speed itself.

With 4 cores and 4 threads the frame rate was uneven, so a frame rate limit may feel better there. With all cores and
a 60 fps limit the game kept fewer than 4 of the 16 threads busy.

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
To save or load in the game, open the pause menu and choose **Saved Data**. Saves deleted there are moved to the folder
`savedata_deleted` next to your saves, so a mistake can be undone by hand.
**Saves** in the launcher shows how far each save is, makes backups, restores them and copies saves from another install of this port.
Saves that are replaced are backed up first. Backups are in `infamous-recomp\gamedata\save-backups`.
`inFamous.exe --play` or `Play inFamous.cmd` starts the game straight away. The first start prepares the shaders,
so it takes a little longer. Controllers work as on the console, and keyboard and mouse are supported.

**F10** opens the in-game trainer: God Mode, Infinite Energy, Refill Health,
Max Health x2/x5/x10, Add XP, Karma +/-, Kill Enemies / Civilians, Super Speed
and Player Model (play as Zeke, Trish, Kessler, Alden or John). Set `TRAINER=0`
to turn it off.

**F12** opens the settings while you play, without the pause menu. **F1** shows the frame rate, a second press shows
details (a graph of the frame times, the slowest 1% and 0.1%, graphics card, graphics memory and CPU use) and a third press
hides it. If the frame rate often drops for a moment, try **Graphics Memory** on Reserved (Settings, Graphics).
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

The game can use NVIDIA DLSS / DLAA or AMD FSR for upscaling. FSR 1.0 is built in. The
others are not part of this port, because their files belong to NVIDIA and AMD, but the launcher can add them:

1. In the launcher, open **Settings**, **Video**, **Upscaling** and pick an option marked
   **(download)**.
2. The launcher shows the license of NVIDIA or AMD, what will be downloaded and what your graphics card needs.
   Nothing is downloaded until you click **I agree, download**.
3. It then gets only the files the game needs from the official GitHub page of NVIDIA (about 60 MB) or AMD (about 55 MB),
   checks them, builds the game again and switches the option on. The build takes some minutes. Updates keep the files.

- **DLSS** needs an NVIDIA RTX graphics card.
- **FSR** works on any modern graphics card (NVIDIA, AMD or Intel). FSR 4 needs a Radeon RX 9000 card;
  other cards get FSR 3.1 automatically.

After that the options are also in the game: pause, then **Settings**, then the **Video** tab. Changes apply right away.

Frame generation is not included. AMD's version is switched off in this port because the picture did not look right.

DLSS and FSR 3.1 were tested for a short time on an RTX 4060 Ti. FSR 4, and AMD and Intel cards, have not been
tested. Please report problems.

<details>
<summary>Adding the files by hand</summary>

Download the **source code** ([NVIDIA/DLSS](https://github.com/NVIDIA/DLSS),
[FidelityFX-SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK); **Code**, then **Download ZIP**), not a demo, and
put it in your inFamous install folder as `dlss-sdk` (`include` and `lib` directly inside) or `fsr-sdk` (`Kits` directly
inside). Then click **Repair** on the launcher's **Updates** page.

</details>

## How it works

| Path | Contents |
|---|---|
| `ps3recomp` | The recompiler toolkit and runtime: PPU and SPU lifters, HLE system libraries, RSX on Direct3D 12, audio and input |
| `infamous-recomp` | The inFamous-specific parts: program entry, game stubs and fixes, asset tools |
| `installer` | The installer: reads the disc, regenerates the code from your game, applies `installer/base-patches`, runs this version's passes, builds |
| `installer/infamous.toml` | Everything about the game and the port: pipeline steps, generated files, build and launch settings |
| `installer/base-patches` | The original port's patches for the lifted code, and the hashes of its files |
| `installer/generated.lock`, `generated-us.lock` | Hashes of the finished generated files, European and US release |
| `infamous-recomp/spu/*/native.h`, `infamous-recomp/main_*.h` | Hand-written replacements for the heaviest parts of the game code |

## Credits

- [whompay and the contributors of inFAMOUSreborn](https://github.com/whompay/inFAMOUSreborn), who made the port this fork is based on.
- [ps3recomp](https://github.com/sp00nznet/ps3recomp) by sp00nznet and
  contributors (see [ps3recomp/CONTRIBUTORS.md](ps3recomp/CONTRIBUTORS.md)).
- [RPCS3](https://rpcs3.net), used to decrypt the game executable.
- [Drakfix](https://github.com/Drakfix), who found that the graphics code reserved far more room than it used at long draw distances, and that
  the game runs out of room for its drawing commands there, and who fixed skipped cutscenes on the US disc, green or wrong
  textures on some starts, and Setup adding missing parts to Visual Studio 2022.
- The controller icons use the font [Libre Franklin](https://github.com/googlefonts/Libre-Franklin) (SIL Open Font License,
  [text](infamous-recomp/tools/fonts/OFL.txt)).
- DLSS is technology of NVIDIA, FSR of AMD. Neither company is connected with this project.
- Sucker Punch Productions, for the game.
- [Lorenzo Aiello](https://github.com/aiellolorenzo23) and [ibrahimpuri](https://github.com/ibrahimpuri), who supported the original project.
