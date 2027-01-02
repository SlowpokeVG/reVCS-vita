# reVCS on the PS Vita

The Vita half of the port. What it does and how to install it: [release/NOTES.md](release/NOTES.md).

| Path | Purpose |
|---|---|
| `platform/` | Screen, shaders, input, sound, files and threads of the Vita |
| `sce_sys/` | Icon, picture of the start and LiveArea, generated with ChatGPT |
| `loading/` | The sides of the twelve pictures of loading, guessed and drawn on to 16:9 with Claude and PhotoCraft. Nothing of the original is in them |
| `toolchain/` | Pinned SDK, vitaGL and zlib |
| `tests/` | Checks of the finished program under an ARM emulator |
| `RELEASE_VERSION`, `RELEASE_APP_VERSION` | Version, and the one the console compares |

To build it on Linux (x86-64), which also fetches the tools:

```bash
bash vita/build.sh
```

The package is `build-release/reVCS-vita-VERSION.vpk`. `bash vita/check.sh` runs the checks, they need `vita/tests/requirements.txt`.

This branch is made out of the branch [`trace`](https://github.com/SlowpokeVG/reVCS-vita/tree/trace), where the work is done. The diagnostic build
with its launcher, recorder, tests and reports is only there, and so are the notes on
[every optimisation](https://github.com/SlowpokeVG/reVCS-vita/blob/trace/vita/OPTIMIZATION.md) and on
[what depended on the frame rate](https://github.com/SlowpokeVG/reVCS-vita/blob/trace/vita/FPS_FIXES.md).
