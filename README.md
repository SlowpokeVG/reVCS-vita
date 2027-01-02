# reVCS-vita

GTA: Vice City Stories on the PlayStation Vita, native, 960 x 544, up to 60 pictures a second. A port of
[Polarrrris/reVCS](https://github.com/Polarrrris/reVCS), the decompilation of the PS2 version.

- **[What it does, how fast it is and how to install it](vita/release/NOTES.md)** ([по-русски](vita/release/NOTES.ru.md))
- [Downloads](https://github.com/SlowpokeVG/reVCS-vita/releases)

You need the files of your own disc, SLUS-21590, and `libshacccg.suprx` on the console. **The build contains no art and no assets of the game**, all of that is read from your disc.

The new art is made with AI: icon, LiveArea and the picture of the start with **ChatGPT**; the sides that make the 4:3 loading
pictures 16:9 are guessed and drawn on with **Claude** and **PhotoCraft**, to look as much like the original as possible.

For those who build or measure:

- [The port, its two builds and the setup of the tools](vita/README.md)
- [The trace build: launcher, HUD, tests and reports](vita/TRACE.md) (Russian)
- [What depended on the frame rate, and the measurements of the PSP](vita/FPS_FIXES.md)
- [Every optimisation and how it was checked](vita/OPTIMIZATION.md)
- [Builds of each push](https://github.com/SlowpokeVG/reVCS-vita/actions/workflows/vita.yml)

The original description of reVCS, its PC build and its credits follow.

## Upstream reVCS

GTA: Vice City Stories, decompiled from the PlayStation 2 version to C++, running natively on Windows and Linux (x86-64, and ARM64 handhelds) with a Vulkan renderer.

This is a decompilation of the original executable, not a modification of reVC. The code was written from the machine code of the American version (SLUS-21590) and compared with it: **7,654 of 8,124 functions compile to the same instructions as the original** (578,865 of 793,834 instructions). The others were written from the same machine code, but still differ in their instructions. Names of functions and variables that the executable doesn't contain follow reVC where the game has the same thing.

- **Vulkan** through [librw](https://github.com/aap/librw), with the Vulkan backend of [librw-vulkan](https://github.com/Polarrrris/librw-vulkan)
- **The game at its original 30 Hz, the picture at the rate of the screen**: camera, people, vehicles and moving parts are interpolated
- **Wide screen**, or the original 4:3
- Two ways of drawing: one that follows the PS2's graphics chip closely, and a short one for handhelds
- Sound, radio and saving as in the PS2 version

No game files, executables or saves are included. You need your own disc of the American PS2 version.

**Looking for the R36S / PortMaster package?** See [reVCS-PortMaster](https://github.com/Polarrrris/reVCS-PortMaster).

## State

- An automatic test starts all 58 story missions and has the player put at each target. All of them can be finished that way. This shows that a mission starts, runs and doesn't crash; it isn't the same as somebody playing it.
- The movies at the start aren't played.
- The code of the multiplayer mode, left over from the PSP version, is there but does nothing.
- Only SLUS-21590 was tested. Other versions will not work: the tables of the game fit this one.

## Download and play

You need a 64-bit PC with a Vulkan driver, and Windows 10 or 11, the Steam Deck, or Linux with glibc 2.38 or newer (Ubuntu 24.04, Debian 13, SteamOS 3.7, or newer ones).

1. Download `reVCS-…-windows-x86_64.zip` or `reVCS-…-linux-x86_64.tar.gz` from the [releases](https://github.com/Polarrrris/reVCS/releases) and unpack it.
2. Copy the image of your disc into the folder, as an `.iso` or `.chd`. Any name will do.
3. Start `play.exe` or `play.sh`. The first start makes the game's files from the image and needs 2.1 GB; then you can delete the image.

On the Steam Deck, unpack it in Desktop Mode, add `play.sh` with "Add a Non-Steam Game", and start it in Game Mode. Windows may warn about a program it doesn't know (it isn't signed): "More info", "Run anyway". GitHub builds the packages after every change ([`package/`](package)); the builds between releases are under [Actions](https://github.com/Polarrrris/reVCS/actions/workflows/build.yml).

## Build on Linux

You need Bash, Git, CMake, Ninja, GCC with its plugin headers (`gcc-14-plugin-dev` on Debian, included on Arch), and development files for SDL2 and zlib. Clang doesn't work, because the build uses a GCC plugin to group floating point products like the original compiler. Running the game needs a Vulkan driver.

```bash
git clone https://github.com/Polarrrris/reVCS.git
cd reVCS
./build.sh
```

This gives `build/reVCS`. `JOBS` sets the number of parallel jobs (default 4). `ARM64=1 ./build.sh` builds `build-arm64/reVCS` for handhelds with a cross compiler in a Docker container. `package/windows/build.sh` builds the Windows package on Linux, also in a container.

## Play your own build

Copy all files of your disc into a folder (the one with `MAIN.SCM` and `SYSTEM.CNF`). The files are only read. Then:

```bash
mkdir -p ~/reVCS/saves
VCS_DATA=~/reVCS/disc VCS_SAVE=~/reVCS/saves RW_VK_CACHE_DIR=~/reVCS/cache build/reVCS
```

Controllers work through SDL2; keyboard and mouse are laid out as in the PC version of Vice City. Alt + Enter switches to full screen.

The pause menu has two pages for the picture, both in Display. GRAPHICS: the shape of the screen, the resolution, the frame rate, the scaling and the shaders. PS2 GRAPHICS: what the picture of the PS2 has; "Like the original PS2" sets this page as it was. Changes work at once and are kept in `settings.txt` beside the saves (1 = on, 0 = off; the variable has priority):

| Entry | Variable | |
|---|---|---|
| `widescreen` | `VCS_WIDE` | the picture fills the window; off: 4:3 |
| `framerate` | `VCS_FRAMERATE` | pictures a second: 30 (as on the PS2), 40, 60, 90, 120, or 0: as many as the screen shows. The Vita build has 30, 40 and 60. `highrate` of older versions is taken over |
| `scale` | `VCS_SCALE` | the size at which the picture is drawn: 0: half, 1: three quarters, 2: all pixels that are shown |
| `ps2graphics` | `VCS_PS2GRAPHICS` | off: none of the five below, and no trails |
| `ps2resolution` | `VCS_PS2RESOLUTION` | drawn with 640 x 448 pixels |
| `glow` | `VCS_GLOW` | bright parts shine; the most expensive effect on handhelds. 1: as on the PS2, 2 to 5: 25, 50, 75 and 150 % of it |
| `litter` | `VCS_LITTER` | sheets of paper and leaves on the streets. 0: none, 1: as on the PS2, 2: as on the PSP, paler and with no light on them |
| `hudsize` | `VCS_HUDSIZE` | the size of radar, weapon, texts: 0 to 6 for 60 to 120 %, 4 is the size of the game |
| `colourfilter` | `VCS_COLOURFILTER` | the colours of the hour over the picture |
| `tvsoftening` | `VCS_TVSOFTENING` | neighbouring lines blended, as the PS2's video output did |
| `colours16bit` | `VCS_COLOURS16BIT` | 16 bit colours with dithering |
| `sharpscaling` | `VCS_SHARPSCALING` | hard pixels when a smaller picture is enlarged |
| `fullscreen` | `VCS_FULLSCREEN` | |
| `newcamera` | `VCS_NEWCAMERA` | the right stick turns the camera: 0: as on the PS2, 1: with the weight of the game's camera, 2: with half of it |
| `subtitles` | `VCS_SUBTITLES` | |
| `layout` | `VCS_LAYOUT` | 1, 2, 3: setups A, B, C for a pad without triggers and stick buttons; 0: the setups of the PS2 |
| `invertlook` | `VCS_INVERTLOOK` | the stick up looks down |
| `panel` | `VCS_PANEL` | PS Vita: 1: drawn with the 960 x 544 pixels of the screen, 0: 640 x 448 as on the PS2, 2: 480 x 272 as on the PSP |
| `fpscounter` | `VCS_FPSCOUNTER` | PS Vita, the build for playing: the number of pictures a second in the corner |
| `simpleshaders` | `VCS_SIMPLE` | the short way of drawing, for handhelds; from the next start |

## Folders

`src/` has the folders of reVC (`core`, `control`, `peds`, `vehicles`, `renderer` ...). In addition:

| | |
|---|---|
| `src/network` | multiplayer |
| `src/leeds`, `src/rsl` | base and render library of the original |
| `src/fakersl`, `src/rw` | stand in for that render library, on librw |
| `src/skel` | window, input, sound, files and memory card for the PC |
| `src/extras` | settings of the PC version |
| `pc/` | small helpers for the build: floating point as on the PS2 |
| `vendor/` | librw and glslang |

`package/` builds the downloads. `cmake/game_files.txt` lists the decompiled files; the others were written for this port. Addresses in comments are those of the original executable. Flags are called `LCS_...` because the port shares its platform layer with one for Liberty City Stories.

## Origin and credits

- Rockstar Leeds and Rockstar North made the game.
- [re3/reVC](https://github.com/halpz/re3) by aap, erorcun, Fire_Head, Nick007J, Serge, shfil and other contributors: names, class members and the structure of the source.
- [librw](https://github.com/aap/librw) by aap and contributors ([license](vendor/librw/LICENSE)), [glslang](https://github.com/KhronosGroup/glslang) ([license](vendor/glslang/LICENSE.txt)), [SDL2](https://www.libsdl.org).
- [Sanny Builder Library](https://library.sannybuilder.com): names of script commands.
- `src/libm`: mathematics of fdlibm, Copyright (C) 1993 by Sun Microsystems, Inc.

Like re3 and reVC, this code has no license:

> We don't feel like we're in a position to give this code a license.\
> The code should only be used for educational, documentation and modding purposes.\
> We do not encourage piracy or commercial use.\
> Please keep derivate work open source and give proper credit.

This project is unofficial, isn't connected to Rockstar Games or Take-Two, and gives no rights to the original game.
