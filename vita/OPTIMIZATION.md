# Vita optimization notes

[0.21](#021) is described last. Everything before it records the 0.10
development build and its measurements. See [0.13 timing and jump
tests](FPS_FIXES.md) for the current clock, PSP reference and additional
fixes. In particular the game clock now carries 33 game ms per PSP tick.

This build uses the PS2 engine with the American disc data. The on-screen
counter measures pictures sent to the display. A picture can be an
interpolation between two simulation updates. Use both numbers in the
`rate` lines of `log.txt` when comparing builds.

## Source review

| Repository and branch | Revision | Role |
| --- | --- | --- |
| LanceVanceDance main and ccr-f5ca0c49-meio73 | `81d0e63` | PSP 0.79 console traces, collision, animation and renderer work |
| LanceVanceDance claude/nice-clarke-l4au6g | `666033b` | Later batch including GL-4/6, RND-12, PRT-7, GE-11/15 |
| LanceVanceDance codex/revcs-vita | `6d241af` | Same PSP source as the previous row, plus the older reVCS port |
| LanceVanceDance prebuilt | `e857064` | SDK, binary and debug archives |
| reVCS-vita main | `340d7c8` | PS2 source baseline |
| reVCS-vita codex/revcs-vita | `163c127` | Starting point with the 0.9 Vita fixes and build workflow |
| reVCS-vita prebuilt/vita-gcc15.2 | `a894f63` | Pinned SDK and recipes |

The main references were the December reports, the individual task notes,
`docs/TASK_3_FRAMERATE.md`, and the actual formulas and call sites in
`tools/fps/`. The 530 entries in the PSP experiment are host-side instruction
patches. A single native loop here can cover many of those sites. No PSP
addresses, patch loader, game data or additional runtime are required.

## What changed

| Area | Native implementation |
| --- | --- |
| GL-4 and GL-6 | Intern mesh layouts at upload. Patch one interleaved vertex stream per compatible GL program. Submit U16 triangles directly, including the alternate city index buffer. Use signed shorts for positions, signed bytes for normals and the original normalization flags. Both GL uniform blocks, sampler, blend and framebuffer state remain active. |
| State changes | Iterate only the uniforms kept by each shader. Track blend, depth and stencil independently. Reset after camera clears. Reuse immediate-mode sequential indices. GXM state is invalidated on scene changes and ordinary GL calls that replace it. Track the current backing allocation and mark both buffers and the texture used for retirement. |
| City and lighting | Skip per-model matrix, box and clipping work for geometry already batched in city pages. Prefetch upcoming index ranges. Keep distinct transform addresses for ordinary meshes. Cull distant light work after processing object visibility flags and retain coronas out to each effect’s own distance. |
| GPU-1 | Reject a zero-alpha screen quad only under known discard or no-write blend conditions. Retain depth, destination-alpha, stencil, non-modulated and render-texture cases that can affect the result. Black RGB alone is insufficient on the PS2 path. |
| RST-1 and collision | Build three ordered zone grids on image load with full-scan fallback. Defer packed vertex conversion past plane rejection, avoid duplicate triangle work and unnecessary normalization, and skip a redundant cache-list move. Preserve overlap priority, surface exclusions and contact order. |
| PED-2 and PED-3 | Two 32-bit masks per event type preserve slot order. Reuse exact neighbour distances within each sort while preserving pivot and tie order. |
| Streaming and input | Binary-search the ordered sector table. The reader owns its eight-file cache including open and close on misses. The completion flag is published with release/acquire ordering. Poll the physical controller and trace HUD touch at most once per display blank and refresh the suspend timer about once a second. |
| Audio | Iterate active SPU2 voices in channel order, avoid inactive sustain work and use packed ARM DSP operations for decoding and interpolation. The IOP still does its own synchronous reads. |

## Time and frame rate

The real-time clock carries fractional milliseconds. One reference tick is
two PS2 vertical blanks, 4,920,098 cycles or about 33.367 ms. Replay measures
display intervals, bounds queue drift, drops an extra interpolation when
already late, and resets its estimates on interruptions. The ordinary display
path checks elapsed blanks before sleeping. The physics and game-clock limit
is now the same 1/15 s. Below that rate the game can still slow down.

Continuous forces use the elapsed fraction of a reference tick, exponential
decay uses a power, and integer changes use carried tick counts or rounded
cumulative differences. Staggered work checks for a crossed phase so that a
two-tick update does not permanently skip one half of a list. Existing
time-scaled forces keep their own time scale. The simulation frame counter
still advances once per update.

* **Vehicles** cover coasting, burst-tyre variance, braking wobble, wheel lift,
  bicycle wheel angles, rest thresholds, suspension shock and horn duration.
  Long updates split springs and damping into two passes with fresh contact
  speeds. Transmission inertia uses the previous step for the change in revs
  and the current step for mean drive. Gear shifts span a full-drive tick
  followed by an inertia tick. Temporary state uses vehicle pool handles
  outside the PS2 object layout.
* **People and world** cover joint rotation, fades, injury and AI timers,
  staggered scans, car generators, garage checks, pickup slices, world
  maintenance, fire damage rounding and the explosion phase crossing.
* **View and effects** cover camera damping, steering and horn history,
  HUD fades, clouds, weather, particles, water jets and wakes.
* **Audio** uses a separate tick counter for station positions, fades,
  releases, ducking, retuning and effect cadence. Alternating channel
  polling remains tied to real mixer updates.

## Limits of the transfer

The native engine already has city batching, GPU skinning, native sea and
vehicle code. PSP address translation, generated MIPS calls, GE command
decoding, PSP texture-memory memoization and guest scheduling have no
corresponding layer here. The PSP lazy skeleton approach would need every
direct reader of frame matrices and dirty flags in reVCS to participate.
The current build keeps the engine’s existing off-screen animation handling.
No blanket changes to random draws, particle duplication, script execution,
AI replay, resolution, graphics quality or CPU affinity are applied. The
PSP high-frequency ped push limiter is neutral at the normal and longer
simulation steps used by Replay. Hardware timing and rendered pixels still
require a console.

## Local checks on the 0.10 ELF

The clean Vita build compiled 535 translation units. Synthetic tests matched
695 zone queries, 2,650 event lookups and 1,000 compressed and expanded
triangle comparisons. The latter included 72 line and 67 sphere contacts.
The direct renderer tests exercised both reVCS mesh submitters, ordinary
GL fallback and return, plus the vitaGL commands up to the GXM boundary.
The timing test covers 600 pictures at each of ten rates from 15 to 60 Hz
and an alternating 60/15 Hz test. At 15 Hz, 150 logic updates account for
10,000 game milliseconds. The old 60 ms cap accounted for 9,000.

The table gives executed Cortex-A9 instructions in Unicorn over mixer ticks
32 through 95, with the limiter enabled. The reference is the same source
compiled with the scalar mixer. PCM and mixer state matched through 384
ticks per case, including a separate 48-voice run without the limiter.

| Active voices | Scalar | Vita |
| ---: | ---: | ---: |
| 0 | 31,744 | 9,536 |
| 2 | 45,365 | 22,798 |
| 10 | 123,340 | 90,857 |
| 48 | 452,468 | 398,359 |

Instruction counts do not measure wall time, GPU performance or console FPS.

## Reproduction

Run `bash vita/build.sh`, activate the test environment as in the
[build instructions](README.md), then run `bash vita/check.sh`. Host tests
exercise real timer, scheduler, HUD, water jet, drivetrain and suspension
code. The ARM tests load the linked ELF into Unicorn and hook external
services. They check mesh submission, uniform blocks, layout fallback,
buffer retirement, depth storage, zones, events, pedestrian ordering,
collision, audio and startup. For an optional instruction count comparison
with the scalar mixer run the following after activating the environment.

```sh
source .vita-deps/env.sh
python3 vita/tests/audio_arm.py "build-vita/reVCS-$(cat vita/VERSION).elf" --count
```

For a console comparison use the same save, settings and route with a warm
shader cache. Compare the opening cutscene, the first motorcycle coast and
hard braking, dense traffic, rain and explosions. Inspect the building
occlusion and lights as well as FPS. Save `log.txt` and `errors.txt` before
each restart. The `work` lines include direct draws per picture, total draws,
game time, drawing time and buffer-swap time.

| Line in `ux0:data/reVCS/env.txt` | Effect after restart |
| --- | --- |
| `VCS_GL_DIRECT=0` | Use standard GL mesh submissions for comparison |
| `VCS_FPS_FIX=0` | Restore the previous timer and pacing, using one reference tick per update for the new time-dependent code |
| `VCS_FPS=0` | Hide the existing overlay only |

Remove the lines to restore the defaults. None of these toggles requires
changing the game data or deleting saves.

## 0.21

The console runs of 0.20 at one place and equal load gave 44 ms per tick for the
best direct run (23 FPS) and 45–47 ms for the recorded ones, with the GPU idle
part of the time and core 1 idle for more than nine tenths of it. The game
thread was the limit. The changes below take work or waiting away from it.

| Change | How it works | Counted on the host |
| --- | --- | --- |
| `memcmp`, `memset` (`platform/fast_mem.cpp`) | newlib compares and clears a word a step in plain C, and the renderer compares constant blocks and clears tables for every draw. NEON versions replace both at link time | 10.6% fewer instructions on the game thread in direct mode, 8.9% when recording |
| Async Swap | The swap is a command in the queue of the vitaGL thread. The game waits only when that thread is more than one picture behind. Results of a swap are read one picture later. When the vitaGL thread is the slower side this adds up to one picture of input delay | Barriers per present 0.13 instead of 7 per picture in the console runs of 0.20 |
| Async Uploads | Textures, models and updates above 24 KiB travel as copies that the vitaGL thread frees, at most 4 MiB on the way. Beyond that the old path waits. Names of buffers and textures are made ahead, 64 of each | No synchronous immediate draw left in Little Haiti |
| Water buffers when unlocked | The five-frame ring also serves recorded ticks: a recorded tick is drawn before the next one is recorded | Same draws |
| City index slots | Six instead of five, since the game may be one swap ahead | Same draws |

Comparing the two builds: the linked ELF runs under qemu-arm on the real game
files with a recording sceGxm in the place of the GPU. It hashes the programs,
every constant the shader text reads, the vertices in the order of the indices,
textures, states and targets of each draw. Little Haiti up to game frame 1130,
0.20 against 0.21:

| Mode | Frames | Draws | Result |
| --- | ---: | ---: | --- |
| 30, everything on the game thread | 1130 | 547,926 | equal |
| 30, three workers, swap and uploads queued | 1129 | 546,971 | equal |
| 30, three workers, swap and uploads waiting | 1130 | 547,926 | equal |
| Unlocked, two pictures a tick, workers, queued | 1129 | 240,724 | equal |
| Unlocked, two pictures a tick, workers, waiting | 1129 | 240,724 | equal |

This proves what is sent to the GPU, not the time it takes and not vitaGL's or
the GPU's own behavior on a console.

### A series of switches in one run

`platform/trace_series.cpp` turns the switches while a test runs. Windows of ten
ticks alternate between the options of the menu and the same options with one
switch turned. The switch point is after the last picture of a tick and before
the first draw of the next. The number of the window travels in the metric
`series`, the names are in the trace header, and `trace_report.py` compares
every turned window with the two around it. From the scatter of 0.20's console
windows the expected error is 0.2–0.3 ms per switch after three minutes. This is
an estimate until the first real series.

Two switches needed work before they could be turned in flight. Lazy Bones
finishes a pose that was put off before it is switched off, and turning Render
on Core 2 off hands the GL context back to the game thread once its queue is
empty. Check: runs to picture 1600 with a series and without, all 23 turns seen,
1.36 million draws in each. All windows are equal except `+cityMerge` (fewer
draws, as intended) and `+unlock` (a recorded picture batches differently).

The trace also records the processor time of the game thread and of the vitaGL
thread per present (`gameCpuUs`, `renderCpuUs`). Waiting does not count, so two
settings that both reach the 30 FPS limit can still be told apart.

### Camera cuts of cutscenes

A cutscene camera has four tracks (field of view, roll, position, target) with
keys of their own. A piece of at most 75 ms is a cut. Two things went wrong:

* **Unlocked** recognised a cut only by the distance the camera moved. A cut to
  a near place was blended, which showed pictures from between the two shots. Now
  the camera code reports the cut (`ReplayCut`) and no picture is made between
  the ticks around it.
* **Both modes:** at eight of the 868 cuts of the 49 cutscenes on the disc one
  track jumps apart from the position, at 106.4 s of JERA1 by 33 ms and at the
  others by 1 ms. A tick that falls between shows one shot from the place of the
  other. `AlignPathCuts` moves the keys of the other tracks to the millisecond at
  which the position jumps, once when a path starts. All eight move. A cut is
  left alone when moving it would change the order or the kind of its pieces.
  The piece of the track before a moved cut gets longer or shorter by the same
  milliseconds, so the camera differs slightly there as well.
