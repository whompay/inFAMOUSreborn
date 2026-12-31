# inFamous PC

> **Official repo: [github.com/whompay/inFAMOUSreborn](https://github.com/whompay/inFAMOUSreborn).**
> Only download inFamous.exe from the [Releases page](https://github.com/whompay/inFAMOUSreborn/releases) here.
> Forks are not supported, and bugs from forks won't be fixed.

An unofficial native Windows port of **inFamous** (PlayStation 3, 2009, European
releases `BCES00220`, `BCES00591` and `BCES00609`, or US release `BCUS98119`). The game's PowerPC (PPU) and SPU code is statically
recompiled to x86-64 C/C++ with [ps3recomp](https://github.com/sp00nznet/ps3recomp),
so it runs as a normal Windows program rather than under an emulator.

**You need your own copy of the game.** You build the game yourself, on your own PC, from that copy. The game and
its data files are not included here; the patches quote parts of its translated code, and the
subtitles for the TV broadcasts are the words spoken in them.

## What's new

The performance work and most of the fixes below were made by **[dombom645](https://github.com/dombom645)** in
[inFAMOUSreborn-tuned](https://github.com/dombom645/inFAMOUSreborn-tuned), which is now part of this project.

This includes everything up to his test version 5.5. "Before" and "the original port" below mean this project's 1.1 release.

**Speed**
- **Much higher frame rates.** On the test PC (8-core CPU, RTX 4060 Ti, 1080p) the busy plaza at the start went from 38.5 fps
  in the original to about 140 fps, measured the same way in both. Test version 5.5 added about 10% there (without a frame rate
  limit). Other places gain less; a heavy street showed no clear difference. Other PCs will see other numbers.
- **Less CPU work.** With a frame rate limit that means a less busy CPU. [How it runs with fewer
  cores](#fewer-cpu-cores-simulated) is below.
- **4K:** about 130 fps with DLSS Quality and about 100 fps with DLAA at the same plaza.
- **Fewer stutters** while the city loads and on fast rides along the train tracks. Shaders are prepared before you need them.
- **Even frame pacing** with a frame rate limit, up to 240 fps.

**New settings**
- **Detailed City Blocks:** the original keeps the 8 nearest blocks in full detail and shows blurry stand-ins behind them. Up to
  16 are possible now. It costs frame rate, most of all from high up.

  ![Before and after: 8 detailed city blocks as in the original, and 16](docs/city-blocks.webp)

  Full size: [8 blocks](docs/city-blocks-8.jpg), [16 blocks](docs/city-blocks-16.jpg)
- **Skip Covered Scenery** (on by default): scenery that stands fully behind buildings is not drawn, which raises the frame rate
  when the CPU is the limit. It still needs more testing, so switch it off if you have problems.
- **Parkour Grab Search:** how often the game looks for something to grab while Cole is in the air. Fewer searches save CPU time in
  jumps. The default is every frame, as in the original port. If something feels off, try 30 or 60.
- **Low Latency:** the picture follows the controller sooner, with NVIDIA Reflex as an extra choice on cards that have it.
- **DLSS / DLAA and newer FSR** can be added from the launcher ([see below](#dlss-and-fsr-optional)), and moving things look
  better with DLSS / DLAA than in the original. FSR 1.0 is built in.
- Shadow quality and distance, distance blur, detail distances, buffering, graphics memory, controller dead zones and camera
  acceleration, skip intro. Graphics settings apply while you play, so you can see the change right away.

**Also new**
- **TV broadcasts in the corner**, inspired by inFamous 2: when the news or the TV Jacker come on a TV near you, the broadcast is
  also shown in the top right corner, so you can keep walking. Its sound is centered then, instead of coming from a point in the
  game world. Ads and cartoons stay on the TVs. The setting **TV Broadcasts** switches back to the original way.

  With the game in English there are subtitles for these broadcasts too, which the original does not have; the game's own
  **Subtitles** option turns them on and off. They were transcribed with a speech recognition program and reviewed by hand, so
  there may still be wrong words or problems with the timing. The text is in `infamous-recomp\tv_subs\en.txt`.

  ![The TV Jacker in the top right corner, with a subtitle](docs/tv-corner.jpg)
- **Sharper HUD, menus and maps:** they are drawn at the full output resolution, with DLSS and FSR too, and the map symbols have been
  redrawn in the original look. If you would like the old icons back, turn off **Map Icons** in the Graphics settings.
- **Saving and loading inside the game's own menu** instead of a Windows box. Stay on a save for a second to see its details.
  Starting a New Game from the pause menu still shows a box over the game to confirm the save.
- **Button icons for your controller:** DualShock 3 and 4, DualSense, Xbox 360, One and Series, and Switch Pro. The game picks
  the set by itself, or you choose one under **Settings**, **Controls**. Button mods are prioritized. They are not official
  icons: we drew them ourselves and tried to stay close to the style of the original game.
- **Picture mods** made for the PS3 game, with a switch for each ([see below](#picture-mods-optional)).
- **One launcher** that also installs the game, with pages for settings, mods, saves with backups, and updates.
- **The US disc** works too, not only the European one.

**Fixed in test version 5.5**
- The game could freeze in the middle of the Warren with more than 8 detailed city blocks. The game's own traffic code has room
  for 16 traffic areas, and up to 18 come together there.
- The big map moved too fast at high frame rates.
- Frame rate drops when a part of the city behind you is unloaded.
- Flickering dirt and posters on walls and floors.
- With DLSS or DLAA, some cutscenes that lay a colour over the picture had no anti-aliasing.
- The launcher's "Open folder" button could open the Documents folder instead.
- By [Drakfix](https://github.com/Drakfix): scenes that were much too bright, the pink line around movies, crackling in loud
  scenes, music that stayed silent at high frame rates, controllers, keyboard and mouse not working right after the start on some
  PCs, a thread left over by every save that is loaded, and Setup with older versions of Visual Studio 2022.

**Fixed before that:** missing map markers and mission icons, a crash when buying upgrades, "device lost" crashes, chirps and
crackling in the sound, Cole being thrown high into the air from the edge of a pillar or wall, flickering building shadows and
the picture standing still at long draw distances, Continue loading an older autosave, a crash while saving destroying the save,
wrong textures on some starts, and a controller being ignored when Windows lists another one first.

**The whole game has not been tested with these changes yet.** So far the story up to the second island has been
completed, with all of the side missions on the first island done, on an Evil playthrough. Later missions may have unknown
problems. A Good playthrough has not been verified yet and may reveal issues. If you find a problem, please report it
[here](https://github.com/whompay/inFAMOUSreborn/issues) and say which mission you were in.

**Known problems:** the game froze once in a long session, and once the graphics card stopped responding while the pause menu was
open. Neither cause has been found or reproduced.

## Install

**Already have the game installed?** You don't need the file again. Update the install you have (see [Updating](#updating)). Your
saves and settings stay.

1. Download **inFamous.exe** from the [Releases page](https://github.com/whompay/inFAMOUSreborn/releases) and start it.
   Windows may warn about an unknown publisher, because the program is not signed.
2. Follow the pages: it checks for Python and the C++ build tools (and can install them for you), asks for your own
   copy of the game (a disc image or a game folder) and where to install.
3. It builds the game on your PC, which took about 8 minutes on the test PC and takes longer on slower ones. If
   something interrupts it, start it again and it continues where it stopped.

From then on **inFamous.exe** is the game's launcher: **Play**, **Settings**, **Mods**, **Saves** and **Updates**. An installation made with
an older Setup can be updated in place (see [Updating](#updating)).

Without the window: download this repository (**Code**, then **Download ZIP**), unpack it where the game should live and run

```bat
installer\bin\infamous-installer.exe install --root . --game "D:\Dumps\inFamous"
```

## Updating

Open **Updates** in the launcher. It downloads only what changed and builds only the affected parts again. Your saves, settings and
mods stay. **Repair** on the same page builds what is missing or damaged again. `Update inFamous.cmd` in the install folder updates
without the window.
An install from an older Setup updates the same way; the first time, it regenerates the game code and compiles everything again.

## Requirements

- Your own inFamous disc dump: the European release (`BCES00220`, `BCES00591` or `BCES00609`) or the US release (`BCUS98119`, disc
  versions 1.00 and 2.00). The US release has been tested less.
- Windows 10 or 11 (64-bit) and a GPU with Direct3D 12 support.
- A CPU with AVX2: Intel Core since 2013 or any AMD Ryzen. Many Pentium and Celeron models do not have it. Without AVX2 (SSE4.1 is
  still needed) the installer builds a slower, **experimental** version by itself. On the test PC it reached 70 to 80% of the
  normal frame rate. Nobody has tried it on a real older CPU yet, so a report either way helps.
- About 12 GB of free disk space and 16 GB of RAM.
- [Python 3.10+](https://www.python.org/downloads/) and the [Visual Studio Build
  Tools](https://visualstudio.microsoft.com/downloads/) 2022 or 2026, with **Desktop development with C++** and **C++ Clang
  Compiler for Windows**. The launcher can install both for you.
- [RPCS3](https://rpcs3.net), only if your `PS3_GAME\USRDIR` has `EBOOT.BIN` but no decrypted `EBOOT.elf`.

## Fewer CPU cores (simulated)

There was no older PC to test on. Instead, cores of the test PC's CPU were switched off for the game:

| Cores / threads left | Average | Slowest 1% |
|---|---|---|
| 8 / 16 (all) | 175 fps | 120 fps |
| 6 / 12 | 158 fps | 119 fps |
| 4 / 8 | 113 fps | 83 fps |
| 4 / 4 | 87 fps | 56 fps |

This is a rough guide, not a promise. The cores that were left are still those of a fast, recent CPU with an unusually large
96 MB cache. **A real older CPU will be slower than this.** The numbers are from one place, the plaza at the start, at 1080p
without a frame rate limit; other places can be heavier. They were measured before test version 5.5. They are higher than the
number at the top of this page because that one was measured from outside the game, with a tool that takes some speed itself.

With all cores and a 60 fps limit the game kept fewer than 4 of the 16 threads busy.

## Building the installer

```bat
cd installer
cargo build --release
```

This makes `infamous-launch.exe` (the launcher, published as `inFamous.exe`) and `infamous-installer.exe` (the command-line
tool behind it). See [installer/README.md](installer/README.md) for every step and the maintainer commands.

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
hides it. If the frame rate often drops for a moment, try **Graphics Memory** on Reserved (Settings, Video).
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

The game finds the picture a mod replaces by comparing the two. That works well for recoloured and partly redrawn pictures; one that
looks nothing like the original can be missed or land in the wrong place. The game's Mods tab shows how many were found.

<details>
<summary>If a picture lands in the wrong place</summary>

A text file `mods\places.txt` can correct it, one line per picture: the pack, the place in the mod's file name and the right place in
this version, for example `core.xpp 04ebb080 04f261a0`. `shadercache\picmods.txt` in `infamous-recomp` lists what was found.

</details>

Good to know:

- With other button prompts, the lines on the game's Controls page keep their places from the PlayStation 3 controller, so a
  few of them point at the wrong part.
- Mods that replace whole `.xpp` files (new models, for example) do not work.

## DLSS and FSR (optional)

FSR 1.0 is built in. DLSS / DLAA and newer FSR are not part of this port, because their files belong to NVIDIA and AMD, but the
launcher can add them:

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

Frame generation is not included. DLSS and FSR 3.1 were tested for a short time on an RTX 4060 Ti; FSR 4, and AMD and Intel cards,
have not been tested. Please report problems.

## How it works

| Path | Contents |
|---|---|
| `ps3recomp` | The recompiler toolkit and runtime: PPU and SPU lifters, HLE system libraries, RSX on Direct3D 12, audio and input |
| `infamous-recomp` | The inFamous-specific parts: program entry, game stubs and fixes, asset tools |
| `installer` | The installer: reads the disc, regenerates the code from your game, applies `installer/base-patches`, runs the performance passes, builds |
| `installer/infamous.toml` | Everything about the game and the port: pipeline steps, generated files, build and launch settings |
| `installer/base-patches` | The port's base patches for the lifted code, and the hashes of its files |
| `installer/generated.lock`, `generated-us.lock` | Hashes of the finished generated files, European and US release |
| `infamous-recomp/spu/*/native.h`, `infamous-recomp/main_*.h` | Hand-written replacements for the heaviest parts of the game code |

## Contributors

- [dombom645](https://github.com/dombom645), who made the performance rewrite, the new launcher, picture mods and many fixes
  ([inFAMOUSreborn-tuned](https://github.com/dombom645/inFAMOUSreborn-tuned)).
- [Drakfix](https://github.com/Drakfix), who fixed:
  - scenes that were much too bright, and the pink line around movies
  - crackling in loud scenes, and music that stayed silent at high frame rates
  - controllers, keyboard and mouse not working right after the start on some PCs
  - skipped cutscenes on the US disc, and green or wrong textures on some starts
  - a thread left over by every save that is loaded
  - Setup with older versions of Visual Studio 2022, and when it adds missing parts to it

  Drakfix also found that the graphics code reserved far more room than it used at long draw distances, and that the game runs out
  of room for its drawing commands there.

## Credits

- [alicezuberg930](https://github.com/alicezuberg930), for finding and fixing the cause of a "device lost" black screen (#100).
- [ps3recomp](https://github.com/sp00nznet/ps3recomp) by sp00nznet and
  contributors (see [ps3recomp/CONTRIBUTORS.md](ps3recomp/CONTRIBUTORS.md)).
- [RPCS3](https://rpcs3.net), used to decrypt the game executable.
- The subtitles were made with [Whisper](https://github.com/openai/whisper) by OpenAI, then corrected by hand.
- The controller icons use the font [Libre Franklin](https://github.com/googlefonts/Libre-Franklin) (SIL Open Font License,
  [text](infamous-recomp/tools/fonts/OFL.txt)).
- DLSS is technology of NVIDIA, FSR of AMD. Neither company is connected with this project.
- Sucker Punch Productions, for the game.
- [Lorenzo Aiello](https://github.com/aiellolorenzo23) and [ibrahimpuri](https://github.com/ibrahimpuri), for their support.
