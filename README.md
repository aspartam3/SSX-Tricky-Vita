<h1 align="center">SSX Tricky Vita</h1>

<p align="center">
  <b>SSX Tricky, running natively on the PS Vita.</b><br>
  An unofficial fan port of the original Xbox game, based on <a href="https://github.com/GiZcesi/OpenTricky">OpenTricky</a>.
</p>

<p align="center">
  <a href="#install">Install</a> ·
  <a href="#controls">Controls</a> ·
  <a href="#known-issues">Known issues</a> ·
  <a href="#building-from-source">Building</a> ·
  <a href="#credits">Credits</a>
</p>

> [!IMPORTANT]
> **You need your own game.** No disc image, music, video or other data file from the game is included. You need a disc image of ***SSX Tricky* for the original Xbox, USA release**. Please don't ask for one here.

## What is this?

This is not an emulator. The game's own Xbox code is translated to C with [xboxrecomp](https://github.com/sp00nznet/xboxrecomp) and compiled for the Vita's processor. The parts of the Xbox it talks to are replaced by code written for the Vita: graphics (sceGxm), sound, controls, files and saving. Physics, tricks, opponents and events are the game's own.

It builds on [**OpenTricky**](https://github.com/GiZcesi/OpenTricky), the Windows port by GiZcesi, which continues [**SSX Tricky PC**](https://github.com/MatiasRiveraC/SSX-Tricky-PC) by MatiasRiveraC. This is a separate project: please report Vita problems here, not to them.

## Status

| | |
|---|---|
| Menus, races, sound, videos | Working |
| Saving | Working. Saving replays has not been tested |
| Button prompts | Show the Vita's buttons |
| Picture | 960x544. Races are 16:9, menus are 4:3 |
| Speed | At 500 MHz, races run at 60 FPS when few riders are near you, and mostly between 55 and 60 with a pack of riders close by. Measured on Garibaldi, Elysium Alps and Aloha Ice Jam, and in earlier test builds on Snowdream, Tokyo Megaplex and Mercury City. The other courses have not been measured |
| Tested on | One Vita. Not every course and mode has been played yet, and two-player has not been tested |

## What you need

- A PS Vita with HENkaku or Ensō, and [VitaShell](https://github.com/TheOfficialFloW/VitaShell)
- [CapUnlocker](https://github.com/GrapheneCt/CapUnlocker) (**required**): lets the game use the Vita's fourth processor core
- [PSVshell](https://github.com/Electry/PSVshell) (**required**): set the CPU to **500 MHz** for this game
- A disc image of your own *SSX Tricky* Xbox disc, **USA release**. The PS2, GameCube, PAL and Japanese versions won't work
- About 1.8 GB free on `ux0:` (about 1.1 GB more with the DVD content), and a computer to prepare the game files

## Install

1. Install CapUnlocker and PSVshell by following their own instructions, then restart the Vita.
2. Download the `.vpk` and the setup `.zip` from [Releases](../../releases). Install the `.vpk` with VitaShell.
3. Connect the Vita to your PC by USB: open VitaShell and press Select.
4. Unzip the setup `.zip`, double-click **`Prepare SSX Tricky.bat`** and choose your disc image. It checks that the disc is the right version, unpacks the game, converts the intro and the rider clips, and puts everything on the Vita. It asks whether you want the 18 bonus videos of the "DVD Content" menu too; you can also add them later by starting it again. Without them, choosing one just returns to the menu. It needs Windows 10 or 11, and downloads [FFmpeg](https://ffmpeg.org) once for the videos. Your disc image never leaves your computer.

   You can also have the files put in a folder, and copy them to `ux0:data/SSXTricky/` yourself. On Mac and Linux, use [`vita/prepare_data.py`](vita/prepare_data.py) and [`vita/prepare_movies.py`](vita/prepare_movies.py) with Python 3.
5. Start the game from the home screen and set PSVshell to 500 MHz.

**Updating:** install the new `.vpk` over the old one. The game files stay where they are.

**Saves** are in `ux0:data/SSXTricky/save/`. Copy that folder to back them up, and don't delete it when you update. The game keeps a second copy in its Vita save folder and restores from it if a save is lost or damaged.

## Controls

| Vita | Xbox button |
|---|---|
| Cross / Circle / Square / Triangle | A / B / X / Y |
| L / R | Left / right trigger |
| Rear touch, left half / right half | White / Black |
| Left stick, right stick, D-pad | The same |
| Start / Select | Start / Back |

## Known issues

- The frame rate can drop below 60 for a moment, mostly with many riders close by or in dense forest.
- The scene after the finish line can run clearly slower than the race, seen on Aloha Ice Jam. The race itself is over by then.
- The board can behave strangely on a rail.
- Very rarely, the picture freezes during a race while the sound goes on. This was last seen in an earlier test build. Close the game and start it again.
- Some scenery, probably trees, can flicker in certain spots, seen on Elysium Alps. This is being looked into.
- Very rarely, a piece of the ground flickers black, seen on Garibaldi. The likely cause is fixed, but please report it if you see it.
- The help for replays still says "BACK". That is the Vita's Select button.
- Small gaps in the sound are possible.

Found something else? [Open an issue](../../issues/new/choose) and attach `ux0:data/SSXTricky/boot.log`. Copy it **before** you start the game again.

## Building from source

The translated game code is generated from your own disc and is **never** in this repository, and neither are game data or compiled game shaders.

With [VitaSDK](https://vitasdk.org), one command builds the package from your own disc image:

```bash
python3 vita/build.py "SSX Tricky (USA).iso" --shaders SSX-Tricky-Vita.vpk
```

It takes the compiled shaders from the released package, because they can't be in this repository. [docs/building-vita.md](docs/building-vita.md) has the details. The Vita port is in [`vita/`](vita/); the rest of the repository is OpenTricky.

## Credits

| Who | What |
|---|---|
| **aspartam3** | The PS Vita port |
| [**GiZcesi**](https://github.com/GiZcesi) | [OpenTricky](https://github.com/GiZcesi/OpenTricky), the Windows port this is based on |
| [**MatiasRiveraC**](https://github.com/MatiasRiveraC) | [SSX Tricky PC](https://github.com/MatiasRiveraC/SSX-Tricky-PC), the port OpenTricky continues |
| [**sp00nznet**](https://github.com/sp00nznet) | [xboxrecomp](https://github.com/sp00nznet/xboxrecomp), the static recompiler and Xbox runtime (MIT) |
| [**xemu**](https://xemu.app) | The Xbox graphics and sound emulation that parts of the code are adapted from (LGPL-2.1-or-later) |
| [**xerpi**](https://github.com/xerpi) | [libvita2d](https://github.com/xerpi/libvita2d) (MIT) |
| [**VitaSDK**](https://vitasdk.org) | The toolchain |
| [**GrapheneCt**](https://github.com/GrapheneCt), [**Electry**](https://github.com/Electry) | CapUnlocker and PSVshell |
| [**FFmpeg**](https://ffmpeg.org), [**Gyan Doshi**](https://www.gyan.dev/ffmpeg/builds/) | Video conversion in the setup, and the Windows build it downloads (GPL) |
| [**Jovanny Lemonad**](http://jovanny.ru) | Russo One, the font on the button pictures (SIL Open Font License 1.1) |
| [Capstone](https://www.capstone-engine.org/), [Ghidra](https://ghidra-sre.org/), [Vita3K](https://vita3k.org) | Disassembly, reverse engineering and testing |

**Icon and LiveArea art**, from [SteamGridDB](https://www.steamgriddb.com/game/1638), cropped and combined for the Vita:

| Image | Uploaded by |
|---|---|
| [Riders artwork](https://www.steamgriddb.com/hero/50415) | [SaltyG](https://www.steamgriddb.com/profile/76561198372324734) |
| [Logo](https://www.steamgriddb.com/logo/55991) | [☆](https://www.steamgriddb.com/profile/76561198963120555) |
| [Icon](https://www.steamgriddb.com/icon/32108) | [Haxy](https://www.steamgriddb.com/profile/76561198205566017) |

The original game art and logo belong to Electronic Arts.

Everyone who worked on the code this port builds on is in [CONTRIBUTORS.md](CONTRIBUTORS.md).

## Licence and legal

- The port's code is under the **GNU General Public License v3.0 only** (`GPL-3.0-only`, see [LICENSE](LICENSE)), like OpenTricky, unless a file says otherwise. `xboxrecomp/` keeps its MIT licence, and files adapted from xemu stay under LGPL-2.1-or-later. This is a modified version of OpenTricky; the Vita changes started in December 2026.
- The licence covers none of the game itself: not its code, art, music or names.
- This is an unofficial, non-commercial fan project, not affiliated with or endorsed by Electronic Arts, Microsoft, Sony or OpenTricky. *SSX* and *SSX Tricky* are trademarks of Electronic Arts. Xbox is a trademark of Microsoft, and PS Vita of Sony Interactive Entertainment.
