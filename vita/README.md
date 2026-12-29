# reVCS on the PS Vita (development build 0.14)

Vita port of [Polarrrris/reVCS](https://github.com/Polarrrris/reVCS), based on the
American PS2 release SLUS-21590. The Vita changes are applied directly to this
repository. No original game assets are included.

The port, tests, FPS font and LiveArea resources were transferred from
[SlowpokeVG/LanceVanceDance, codex/revcs-vita at efff00f](https://github.com/SlowpokeVG/LanceVanceDance/tree/efff00fdc0e09a5f6b410f99737e29a0e74417e3/revcs-vita).
The upstream source baseline is `340d7c81fa69066284ce5577b682002911e3c201`.
Original author credits and licensing notices remain in the [root README](../README.md).

| Path | Purpose |
|---|---|
| `platform/` | Vita backend, shaders, input, audio, disc cache and FPS overlay |
| `sce_sys/` | VPK icon and LiveArea resources |
| `toolchain/` | Pinned SDK, vitaGL and zlib setup |
| `build.py` | ARM compilation, PS2 float transformations and VPK packaging |
| `tests/` | Host checks and executable ARM regressions |
| `VERSION`, `APP_VERSION` | Release version and Vita package upgrade version |
| `RELEASE_NOTES.md` | Notes used by GitHub Releases |

## Development build 0.14

The Vita keeps its display lit and game running during idle scenes and menus.
The power button still puts the console to sleep.

[0.13 FPS fixes](FPS_FIXES.md) documents jump measurements against PSP
Recomp, the scaled game clock and a console comparison procedure.
[Optimization notes](OPTIMIZATION.md) cover the changes adapted from the PSP
port, the timing model, reproducible tests and console comparison procedure.
Direct mesh submission and frame timing corrections default to on. Use
`VCS_GL_DIRECT=0` or `VCS_FPS_FIX=0` in `ux0:data/reVCS/env.txt` to isolate
them. The FPS overlay has a separate switch.

## Build and check

Use Linux x86-64 with glibc 2.38 or newer; CI uses Ubuntu 24.04. From the repository root:

```sh
sudo apt-get update
sudo apt-get install -y build-essential curl git xz-utils xxd python3-venv libyaml-0-2
python3 -m venv .vita-tests
.vita-tests/bin/pip install -r vita/tests/requirements.txt
bash vita/build.sh
source .vita-tests/bin/activate
bash vita/check.sh
python3 vita/package.py
```

`build.sh` downloads checksum-verified tools into `.vita-deps/`, rebuilds the
pinned vitaGL variant and compiles the repository sources. It does not need a
LanceVanceDance checkout. Its SDK archive is fetched from a pinned, public
revision of this repository's `prebuilt/vita-gcc15.2` branch; see
[toolchain/README.md](toolchain/README.md).
`JOBS=4` is the default compilation parallelism. Set `VITA_DEPS_DIR` to relocate
the dependency cache.

The VPK and matching ELF are in `build-vita/`; `package.py` collects the VPK,
ELF, linker map, dependency/commit manifest and SHA256SUMS into `dist/`.
Always keep the exact ELF that belongs to a reported console crash.
The checks execute host and ARM code using synthetic data; they do not emulate
GPU rasterization or prove full console gameplay.

## GitHub Actions and releases

[The Vita VPK workflow](../.github/workflows/vita.yml) builds branch pushes and
pull requests. It also accepts a manual build via **Actions → Vita VPK → Run
workflow** once the workflow is present on the repository's default branch.
Build artifacts are retained for 30 days. Only a version tag publishes a release:

1. Update `vita/VERSION` and `vita/RELEASE_NOTES.md`. Increment `vita/APP_VERSION`
   (Vita format `NN.NN`) so an installed package can be upgraded.
2. Commit and push the changes. When ready to publish, create and push a
   new tag matching `v` followed by the contents of `vita/VERSION`. Keep
   existing release tags unchanged.
3. The workflow requires the tag to match `vita/VERSION`, builds from scratch,
   runs the host/ARM regressions, and publishes a prerelease containing VPK,
   ELF, map, build manifest and checksums.

The build has read-only repository access. The separate release job gets
`contents: write` and uses GitHub's built-in token; no PAT or signing secret is
needed. On a newly created fork, GitHub may require its owner to enable Actions
before the first run. Publishing stops if a release with the same tag already
exists, to avoid replacing previously downloaded binaries.
The inherited Linux/Windows workflow is available manually and does not publish
releases, so desktop packaging cannot compete with the Vita release for a tag.

## On the console

- `ux0:data/reVCS/disc/`: all files of the American PS2 disc (the folder with `SYSTEM.CNF` and `MAIN.SCM` in it).
- `libshacccg.suprx` has to be installed, as for the PSP port.
- Logs: `ux0:data/reVCS/log.txt` and `errors.txt`. The first lines of `errors.txt` name the version; `rate:` and `work:` lines come every ten seconds.
- `ux0:data/reVCS/env.txt`: lines `VCS_NAME=value` for any switch of reVCS. `VCS_SCALE=0` / `1` / `2`: the picture at half, three quarters, full size.
- FPS is on by default in the upper left. It counts pictures sent to the screen over the past second, including interpolation. Set `VCS_FPS=0` in `env.txt` to hide it. The existing rate log is independent.
- L2 / R2: the upper left / right third of the screen; L3 / R3: the lower ones. SELECT + START for two seconds ends the program.

## State

The 0.1 console dump showed 64 file handles for the process. Startup aborted opening `SPLASH/LOADSC8.XTX` after a successful directory scan. The old log omitted errno. Linux reproduced `EMFILE` at a limit of 64 during audio initialization.

In 0.2 the 112 music and 136 bank file requests use disc indices as handles. Only actual reads open files, with separate caches for audio (4), immediate reads (2) and streaming (8). On Linux with the same limit and synthetic disc, the process used 7 descriptors after audio initialization and 17 after streaming. The pending splash read survived cache eviction in the other readers.

The 0.2 console reached the first buffer swap. It crashed in `CRenderer::Init` at module offset `0x4341e` when slot 6855 returned model index 16255 for a table of 7941. The loader moves the vtable pointer to the start of each 96-byte record. ARM aligned the matrix to 8, giving a 104-byte stride and placing the model index at 0x5E instead of 0x5A.

In 0.3 the matrix flags use 32-bit alignment and enums occupy four bytes to match the zone and weapon layouts. The ARM test reproduces the 0.2 fault at the same instruction. In 0.3 it verifies the count and order of all 2078 matching buildings in 6858 synthetic slots.

The 0.3 console log reached `load: Starting Game`. The next crash was a data abort in `CTheZones::Update` at module offset `0x185de2`. The dump's stack contains `x = 340282346638528859811704183484516925440.000 y = 340282346638528859811704183484516925440.000 z= 0.000`, a 106-byte string written through `sprintf` into a 100-byte buffer. The return address was overwritten.

In 0.4, three zone lookup methods no longer format unused coordinates into stack buffers. The ARM test calls the compiled zone methods with normal, underground and extreme coordinates. Startup logs include the player spawn and the first position outside map bounds to help identify the source of the extreme values.

The 0.4 console log shows a valid player spawn at (-1709.47, -306.718, 15.8654), followed by an extreme position at the first game tick. The core stopped in CWaterLevel::RenderWater at module offset 0x1e1d4e while reading aWaterBlockList through an index derived from the camera. The source of the extreme position is still under investigation.

In 0.5 water rendering checks that camera coordinates lie within the finite map before converting them into sector indices. Out-of-range camera coordinates are logged once. The game can still be affected elsewhere by the bad position. The 0.5 console dump stopped at the same water read with the same registers as 0.4, so the camera check did not address that failure.

In 0.6 the build's PS2 float instruction replacements save and restore the ARM VFP registers they use as scratch, including s26. The compiler held the water sector loop counter in s26 across calls, while those replacements could overwrite it. This also offers a possible explanation for the extreme player position, though that remains unverified.

The 0.6 console reached gameplay for at least 1800 pictures without a crash. Its logs show a valid player position, normal streaming and 33–45 FPS on the screenshots. The screenshots also show badly drawn world geometry and a dark ground plane.

The 0.7 console picture was unchanged. Adding unmap did not repair the lost geometry: in the linked vitaGL it only changes bookkeeping. Uniform locations in this build are encoded pointers, so the earlier explanation about missing slot zero was also incorrect.

In 0.8 partial buffer updates use glNamedBufferSubData. The previous GL_WRITE_ONLY mapping could replace a recently drawn city page with uninitialized storage, then write only the new model into it. The surrounding models were lost. The new path preserves the rest of the page and keeps old storage alive for queued draws. Uniform handles are checked against -1, as in the main Vita backend, so their sign does not reject a valid handle.

The new ARM regression test executes the renderer and vitaGL routines from the actual linked ELF. A 1440-byte update in a 1572840-byte city page corrupts surrounding bytes in 0.7. The 0.8 ELF preserves them, including at both ends of a page and for an index buffer; old storage also remains intact for the GPU. The subsequent console screenshots show coherent city geometry, but lights and some details still show through walls.

In 0.9 camera-texture framebuffers explicitly preserve depth/stencil across GXM scenes. The linked vitaGL does not enable this by default. CopyOf, MarkAlpha and effects switch targets and return to existing scenes; without store/load the previous depth is lost. The new ARM test executes raster creation and vitaGL scene setup from the linked ELF, capturing the depth descriptors at sceGxmBeginScene. It fails on 0.8 (store/load both false) and passes on 0.9 (both true, independent storage for each target). The buffer and startup regressions also pass. See [RENDERER_DEBUG.md](RENDERER_DEBUG.md) for the evidence and limits; visual verification of 0.9 on a console is pending.

Known limits: textures are 32-bit without palettes (memory), movies are skipped as in reVCS, the look that needs a copy of the picture for exact blending is replaced by the card's own subtraction.
