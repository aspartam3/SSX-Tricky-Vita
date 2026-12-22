# Building SSX Tricky Vita

One command makes the installable package from your own disc image:

```bash
python3 vita/build.py "SSX Tricky (USA).iso" --shaders SSX-Tricky-Vita.vpk
```

The result is `build/vita/SSX-Tricky-Vita.vpk`. The first time takes a while: it translates the game, packs 3 GB of game files and compiles. After that only what changed is made again, and `python3 vita/build.py` is enough.

> [!CAUTION]
> Keep the `build/`, `game_files/` and `port/src/recomp/gen/` folders to yourself. They are made from your disc.

## What you need

- Linux, or WSL on Windows
- [VitaSDK](https://vitasdk.org), with the `VITASDK` variable set. The release was built with GCC 15.2
- Python 3.10 or newer with `capstone` (tested with 5.0.6), `pillow` and `numpy`
- `git`. libvita2d is downloaded the first time, at a fixed version
- A disc image of your own *SSX Tricky* Xbox disc, USA release
- The released `.vpk` of the same version, for the shaders (see below)
- About 5 GB of free space

## What it does

1. **Translates the game.** `port/tools/fork_regen.sh` turns the game's Xbox program into C. This is OpenTricky's translation step, described in [building.md](building.md).
2. **Fills the shader tables** in `vita/shaders/`.
3. **Packs the game files** with `vita/prepare_data.py`, and draws the Vita's button pictures over the Xbox ones (`vita/buttons/`).
4. **Runs the passes** in `vita/passes/` over the translated C, in a fixed order. They change how the code does things, not what it does: registers in local variables, addresses by a mask, SSE as NEON, calls through registers, a native version of the Direct3D library. The top of each file says what it is for. Most stop with an error if the text is not what they expect.
5. **Compiles and links** that code with the port's own:

| Folder | What |
|---|---|
| `vita/console/` | Start, threads, files, saving, controls, frame timing, and the hand-written versions of some of the game's functions |
| `vita/renderer/` | The game's graphics on sceGxm |
| `vita/sound/` | The Xbox sound chip and the sound output |
| `vita/movies/` | Videos through the Vita's own decoder |

`vita/profile/` holds how often each part of the game code ran in a recorded race: numbers only. The compiler uses them to make the busy parts faster. `--no-profile` leaves them out.

## Why it needs the released package

The game's shaders had to be translated and compiled for the Vita's graphics chip. They come from the game, so they are not in this repository, and neither is the Sony compiler they need. `vita/shaders/*.h.in` list each one by size and SHA-256, and the build copies those exact programs out of the released package.

The scripts that made these shaders are not here yet. They depend on recordings of the running game and still need cleaning up.

## Compared with the release

This build gives the same program as the released one, except for file names in messages and the order in which the linker places its jump code. The button pictures can differ by a shade, because drawing text rounds differently from one computer to the next. The home screen pictures are not included: put your own in `vita/livearea/sce_sys/` (`icon0.png`, `pic0.png` and `livearea/contents/`), or the Vita shows its standard ones.

## Preparing the game files without Windows

`vita/prepare_data.py ISO --make` writes the packed game files to `build/SSXTricky/`, and `vita/prepare_movies.py` converts the videos with FFmpeg (`--help` shows how). Copy the results to `ux0:data/SSXTricky/`.
