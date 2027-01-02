# Vita optimization notes

[0.21](#021), [0.22](#022), [0.23](#023), [0.24](#024), [0.25](#025), [0.26](#026), [0.27](#027), [0.28](#028) and [0.29](#029) are described last. Everything before them records the 0.10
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

## 0.22

### Console runs of 0.21

Direct mode in Little Haiti, the same seconds after arrival as in 0.20: 45.6 → 34.7
ms per tick at 1,300 draws. The first twenty seconds hold 30 FPS. The full street
(1,400–1,560 draws, about 30 people and 16 cars) takes 43.1 ms, 41.2 of them
processor time of the game thread. Core 1 is idle for 92% of the time and core 2
for 66%.

The series on that street, 206 windows, ms per tick with the change:

| Change | Tick | Change | Tick |
| --- | ---: | --- | ---: |
| `+unlock` | +27.0 ±1.9 | `-parallelWater` | +1.3 ±0.4 |
| `-all` | +21.5 ±0.5 | `-nativeCity` | +0.9 ±0.3 |
| `-renderWorker` | +8.1 ±0.4 | `-asyncSwap` | +0.8 ±0.2 |
| `+cityMerge` | +5.5 ±0.3 | `-waveNoiseCache` | +0.5 ±0.4 |
| `-meshPassCache` | +2.1 ±0.5 | `-scriptArgs`, `-fastBoxCull` | +0.4 ±0.5 |
| `-boneUploads` | +1.8 ±0.5 | `-prebuiltCommands` | −0.6 ±0.3 |
| `-precompiledMaterials` | +1.7 ±0.5 | the others | within the error |

The `+unlock` windows are ten ticks long, most of which go into filling the caches of
the recorded path, so they say little about a whole run in that mode.

The unlocked run showed two things that a standing test cannot. A picture of a
cutscene took 16–18 ms to replay, nearly all of it for a handful of people. And when
a new part of the city came up while driving, one tick took up to 182 ms.

### Bones once per picture

A person is drawn as many meshes that share one skeleton. The replay mixed the bones
of the two ticks again for every mesh: 8,787 matrices per picture where 7 skeletons
were in sight. `SetBones` now keeps the mixed set of a skeleton for the picture, and
the mixing itself uses NEON. Counted on the host in the first cutscene: `MeshReplay`
1.73 → 0.41 million instructions per picture, the whole game thread 4.49 → 3.16.

With the scalar form of the mixing all constants are equal to 0.21 (2,700 recorded
pictures of the cutscene with 1,053,088 draws, 1,130 of Little Haiti, and both scenes
in direct mode). NEON always rounds to nearest where the port rounds toward zero, so
bones between two ticks differ in the last bit, by at most 2e-6.

### The next sector in the background

The streamed part of the city lies in its buffer for some seconds before the game
changes to it. The game thread used that time only when recording, six objects or 2 ms
per tick. The rest was made in the tick of the change: strips decoded and joined, the
search for strips that lie on others, textures converted.

Now `revcs::background` carries that out: a thread below all others, on core 1 or 2. It
gets a copy of the raw data (`WorldBuild.cpp` holds the pure functions, no game state
and no GPU), and the game thread makes the objects from the results, at most 2 ms per
tick, then puts the models at their places in the city pages. Both sectors that wait
are prepared, the nearer one first. A change waits for a sector that is not ready, for
at most 45 ticks and only while the player is within 130 m of the middle of the old
one. An order whose buffer has been given to another sector in the meantime only
leaves its object in the cache.

* The search for strips on others looks at boxes of eight triangles at a time: a
  quarter of the instructions, the same answer for all 2,091 models of the city and for
  random ones in both rounding modes (`tests/world_layers_arm.py`).
* In direct mode nothing was prepared and nothing dropped: the counter of ticks did not
  run. It does now, so unused models and textures stay below 24 MiB (16 since 0.25).
* A kept model checks its own looks and textures when something was destroyed. Before,
  all of them were worked out again.

Counted on the host for a drive through three districts, instructions of the game
thread per tick: 99% of the ticks below 11.6 million (0.21: 12.9), the heaviest one
13.7 (0.21: 16.7).

Checks, a hash of everything the GPU gets for each picture:

| Run | Pictures | Draws | Result |
| --- | ---: | ---: | --- |
| Drive, recorded, thread against the old functions | 2,100 | 818,171 | equal |
| Jumps between ten places, recorded, the same | 2,100 | 782,266 | equal |
| Drive, direct, the same | 1,300 | 692,369 | equal |
| Drive, direct, switch off against the version before | 1,300 | 692,447 | equal |
| Drive, recorded, switch off against the version before | 2,200 | 912,651 | equal but 2 |

The two pictures: one model lies twice at the same place in the game's data. The old
code dropped the second one whenever it worked everything out again. It is solid, so
the picture on the screen is the same.

In the first three runs both sides throw away what was ordered for a sector that was
given up, because the old functions never make it.

What depends on the timing of threads was run in real time under a debugger, driving
and jumping, in both modes.

## 0.23

Only for the unlocked frame rate. In the console run of 0.21 a tick took 18–19 ms of work
while driving and each picture of it 10–11 ms more, all on core 0, and core 1 did nothing.

### A tick is shown on core 1 while the game works out the next one

`platform/draw_thread.h` has a thread for the pictures. `Replay.cpp` records a tick as
before and hands it over, then the game goes on with the next one. There are three
records instead of two: one that is written, one that is shown, and the one before it,
because a picture lies between two ticks.

* The queue of the vitaGL thread has one writer at a time. While a tick is with the
  drawing thread the game cannot draw. Textures and buffers that it makes meanwhile are
  kept as commands and go to the card before the tick that uses them. Whatever has to
  draw on the game thread (menus, loading screens, a start of a new game) first waits
  until everything is shown and takes the queue back.
* The game may hand over a tick as soon as the last picture of the one before is
  drawn. It does not wait for that picture to come to the screen.
* There are two clocks. The pictures follow the screen and take the moment of the game
  that belongs to them. The game follows the end of the tick that is shown: it begins the
  next one just early enough, from the usual length of its work, and only then looks at
  the pad. A tick that comes late makes the time stand still, and the ticks after it run
  up to a tenth faster until the sound and the clock agree again.
* vitaGL calls back when the card is done with a picture and the one before it is on
  the screen (`vglSetDisplayCallback`; since 0.25 a patch tells the refresh as well). The
  next picture begins when that is so for all but one. Before, up to three finished ones
  could wait, and they only get older there.

With one core the game had to do both, so a tick of 19 ms with two pictures of 10 ms took
39 ms. Now the longer half counts. The price is the age of the input: the tick
is shown while the next one is worked out, not right after it was.

### Checks

The hash of everything the GPU gets, one thread against two, with two pictures a tick:

| Run | Pictures | Draws | Result |
| --- | ---: | ---: | --- |
| Drive through three districts | 1,399 | 467,043 | equal |
| Jumps between ten places | 1,499 | 523,628 | equal |
| Opening cutscenes, not skipped | 2,999 | 1,238,797 | equal |
| Drive, the pause menu opened again and again | 1,699 | 461,212 | equal |
| Drive, direct mode | 1,400 | 786,318 | equal |

A plugin for qemu looked at every access to memory of the drive, the start and the
opening cutscenes, and at the order that the semaphores make: 3.7 billion accesses in
virtual time and 1.7 billion in real time. Apart from the counters of the trace, two
threads touch the same memory without an order in four places, all harmless: three
counts and names for messages, and the measured time between two pictures.

In real time the program runs under qemu on a PC with a model of the card and the screen:
the queue of vitaGL with its three buffers, a card that needs so long for a picture, 59.94
blanks a second. The same 35 seconds of a drive:

| PC slowed down, card | One thread | Two threads |
| --- | --- | --- |
| 1.3 times, 12–13 ms | 31.3 pictures/s, uneven by 6.5 ms, pad to screen 53 ms | 59.9, 0.2 ms, 89 ms |
| 1.8 times, 14–15 ms | 23.5 pictures/s, uneven by 8.5 ms, pad to screen 60 ms | 59.9, 0.3 ms, 106 ms |
| 1.8 times, 24–25 ms | 26.1 pictures/s, uneven by 7.2 ms, pad to screen 70 ms | 40.4, 8.4 ms, 120 ms |

Uneven is the difference between the step of the game and that of the screen from one
picture to the next. When the card cannot keep up with the screen (the last row) the
pictures stay on it for one blank and for two in turn, but each moves the game on by the
same time. That is the next thing to improve.

This shows that the threads and the clocks work together, and roughly what the input delay
costs. It does not say how many pictures a console makes. `trace_report.py` prints
the same numbers for a console run.

## 0.24

For the GPU. In the console run of 0.21 the base showed 40 to 42 pictures a second, and
neither thread had enough to do for that: the card needed about 24 ms for a picture. Then
more pictures cannot come from the CPU, whatever 0.23 does there.

### What a picture was made of

The card of the Vita works on a picture in passes, one for each change of the target. At
the end of a pass it writes all tiles of the target to memory, at the start of the next one
on it reads them again. A picture of a drive had 13 of them, seven of the size of the
screen:

| Pass | Size | What for |
| --- | --- | --- |
| The world, first part | 640x448 | |
| Copy | 640x448 | A copy of the picture, to soften the skyline |
| Softening | 640x448 | Lays that copy over the sky, moved by a part of a pixel |
| Mirror | 128x128 | What cars reflect |
| The world, second part | 640x448 | |
| Shrink and four blurs | 256x256 | The glow |
| Glow | 640x448 | Adds it to the picture |
| Filter | 640x448 | Colours of the hour, trails, then the HUD |
| Screen | 960x544 | |

Six of the seven large ones also read and wrote a depth buffer, though only one of them
needs what another one left there. And the programs of the last passes did the sums of the
PS2 step by step: about 50 instructions for each pixel in the filter, with four reads whose
place was worked out in the program, so that the card could not fetch them ahead.

### What changed

| Switch (page GPU) | What it does |
| --- | --- |
| Short Filter Shaders | `platform/lean_shaders.h`: the layers of the filter and of the blur written as one sum of reads. What is the same for all pixels is worked out by the CPU, the places come from the vertex program, the values have 16 bits. The copy to the screen no longer has a `discard` |
| Glow in the Filter | The filter adds the glow while it reads the picture. One pass and one layer over the whole screen less |
| Lean Depth | A pass that begins with a clear does not read the old depth. Small targets and copies have none in memory |
| Mirror Once per Tick | Unlocked only: the second and third picture of a tick use the mirror of the first one |
| Soften the Skyline | Off by default now. See below |

| | 0.23 | 0.24, first picture of a tick | 0.24, the others |
| --- | ---: | ---: | ---: |
| Passes | 13 | 10 | 8 |
| of them as large as the screen | 7 | 4 | 3 |
| Large depth buffers read or written | 12 | 4 | 2 |

By a count of instructions, reads and pixels the passes behind the world should cost a
quarter of what they did, and a picture at the base about half. That is an estimate. The
timers below measure it.

### The picture

* **The filter and the glow are not the same to the bit.** The PS2 cuts off a fraction
  after every layer. The programs of 0.23 did that in the filter but not in the glow. The
  short ones take off once what it comes to on average. On seven pictures from three scenes,
  against the exact sums of the PS2:

  | Off by, of 255 | Mean | Root mean square | At most |
  | --- | ---: | ---: | ---: |
  | 0.23, filter and glow | +3.5 | 5.8 | 19 |
  | 0.24, filter and glow | +0.1 | 1.2 | 10 |
  | 0.24, filter alone | | 0.7 | 4 |

  So the glow of 0.23 was a little too bright.
* **Softening** moved the edges of what stands before the sky: palms and lamp posts were one
  or two pixels wider. Nothing else is to be seen of it in the scenes that were compared, and
  it cost a copy of the picture and two passes. The switch turns it on again.
* Everything else is drawn as before.

The compiler of these programs runs only on the console. The port therefore tries three
ways to write them, one after the other, draws a small pattern with each program at the
start and does the same sums on the CPU. If no way gives the right pixels the programs of
0.23 stay. `log.txt` says which one it is: `short shaders (Cg, half reads): right`. For every
program it also has the number of instructions for a vertex and for a pixel.

### Timers of the card

`platform/pass_timers.h`. GXM can write a word to memory when the vertices of a pass are done
and another one when its pixels are. The thread that writes the trace looks at them once a
millisecond, so nothing waits for the card. A single time is that inexact, a mean over some
hundred pictures is not. The unit test has a model of the card and gets its times back to
0.03 ms. In a run of the whole game on a PC, with such a model in the place of the card, a
picture was right to 2% and each kind of pass to 0.2 ms. `trace_report.py` prints a table by
kind of pass and a column `card` for a series.

### Checks

With the five switches off, the hash of everything the GPU gets, against 0.23:

| Run | Pictures | Draws | Result |
| --- | ---: | ---: | --- |
| Drive through three districts | 1,399 | 467,043 | equal |
| Jumps between ten places | 1,499 | 523,628 | equal |
| Opening cutscenes, not skipped | 2,999 | 1,238,797 | equal |
| Drive, the pause menu opened again and again | 1,699 | 461,212 | equal |
| Drive, direct mode | 1,400 | 786,318 | equal |

With them on, the draws of two pictures one by one: only the passes above are gone, nothing
else moved. A series over all switches in both modes changes the draws only in the windows
where it should. The race detector saw 359 million accesses of a drive in real time with the
timers running and found nothing. The texts of the short programs were run on a PC, all three
ways: the same pixels. What a console makes of them, and how long it needs, is not known yet.

## 0.25

Two runs of 0.24 on a console: a drive with cutscenes held 59.9 pictures a second while
driving, the fullest street (Little Haiti at noon) 43.6. There the game thread needed 33 ms
for a tick and the drawing thread 41, with 33.4 at hand. The card needed 25 ms for a tick,
12.5 for a picture.

### A picture for the refresh that shows it

Until now a picture was drawn as soon as the queue of the display had room. It was ready
after 12 to 20 ms and seen 50 ms after its beginning. When pictures took longer than a
refresh nobody knew which refresh would show them, and the motion jumped back and forth by
some milliseconds.

* `toolchain/vitagl-refresh.patch`: vitaGL tells which picture went to the screen when. The
  refresh comes every 16.683 ms, so the next ones are known.
* `platform/draw_thread.cpp`: the drawing thread picks the first refresh for which a picture
  can be ready, draws the moment of the game that belongs to it, and begins only so long
  before it as pictures take at the moment, with 10 ms in reserve. What is ready too early
  waits for its refresh.
* The game begins its ticks as late as that allows. Their work starts with a look at the pad.
* A tick ends with a refresh. When the drawing is too slow for the screen, a tick lasts a whole
  number of pictures, so each of them stays for a whole number of refreshes and the game moves
  on by exactly that time.

A model of the threads, the card and the screen, fed with the times of the 0.24 runs:

| | Pictures a second | Step of the game off by | Pad to screen |
| --- | --- | --- | --- |
| Cutscenes, 0.24 / 0.25 | the same | | 74 / 49 ms |
| Driving | the same | | 82 / 64 ms |
| Fullest street | 45.6 / 45.1 | 6.8 / 0.5 ms | 96 / 100 ms |

It has a price: about three more pictures a minute stay for one refresh too long, because
nothing waits in reserve. The program itself in real time under qemu, with a simulated card and
screen: 59.9 pictures a second, each seen for one refresh, 0 on another one than planned.

### Less work

Instructions, counted on the host for the fullest street, thousands for one picture:

| | 0.24 | 0.25 |
| --- | ---: | ---: |
| Game thread | 3,242 | 2,861 |
| Models of the record, drawing thread | 1,915 | 958 |
| World of a storm, drawing thread | 461 | 222 |
| 700 sparks and puffs of a crash, drawing thread | 700 | 323 |

Whole ticks of the game (two pictures) with everything that 0.25 has, against 0.24, millions,
the median and the worst one. The sound is not in it:

| | Game thread, 0.24 | 0.25 | Drawing thread, 0.24 | 0.25 |
| --- | ---: | ---: | ---: | ---: |
| A ride through several districts | 4.30, 8.18 | 3.16, 5.63 | 3.01, 5.52 | 2.01, 3.29 |
| Police cars that ram the player | 3.75, 7.11 | 3.08, 5.16 | 2.40, 4.51 | 1.48, 2.51 |
| Little Haiti, the full street | 4.92, 7.78 | 4.14, 5.86 | 4.29, 4.99 | 2.77, 3.06 |

In the ride 84 of 795 ticks of the game thread took more than 5 million, now 6 of 783.

* **Houses.** One that is what it was in the tick before is found by a single entry. Checked
  against the long way at each of 60,000 hits: 0 wrong.
* **Models of the record** are drawn from pointers into it. The state is worked out once, parts
  of a model share a matrix, the constants go straight into the packet, and a mesh is one
  command to the thread of vitaGL instead of four or five.
* **Particles.** A flush of the sprite buffer is one record and one draw.
* **Rain and smoke** are clipped and cut into triangles without working out each triangle on
  its own. The numbers are the same.
* **The far water.** The box tests of hundreds of tiles share what is the same for all of them.
  600,000 tiles compared, 0 different.
* **Memory** of the next houses, models and draws is asked for ahead. What that saves can only be
  seen on a console.

### No long ticks

* The table of the states that parts of a model share had 64 places. Houses that fade in while
  driving filled it, and then all kept models were forgotten and worked out again in the next
  tick. In the run of 0.24 such ticks took 14 to 38 ms in the city alone.
* A new sector takes over what is known about the same models at the same places.
* What is known about the models of sectors that are gone was thrown away all at once, when there were
  4,096 of them. That took 20 ms, and everything in sight had to be worked out again in the same tick:
  53 ms in the run of 0.24, once in five minutes. Now a few old ones go in each tick.
* What was worked out for a house that fades in was never used, because its state is another one in the next
  tick; the same for the house that comes first after a change of the state. Such a house is tried every
  fourth or eighth tick now: 3,700 houses kept in a ride through the city instead of 9,750, and where new ones
  come into sight 15 in a tick instead of 46.
* A house that comes into a page of the city made vitaGL take new storage for the whole page and copy
  its 1.5 MB, because other parts of it are in use. Its own place is one that nobody has drawn for at
  least eight ticks, so the vertices go there directly: 114 MB of copies in a ride of 28 seconds, 53 now.
  The pages also stay in the memory of the card. New storage that did not fit there any more, after
  some minutes of driving, lay in the main memory. On the host no part was written less than 31 pictures
  after its last draw; vitaGL itself takes five for safe.
* Lines of the log went to the memory card on the game thread, 5 to 20 ms each. The thread of the
  trace writes them now. Music files are read ahead in a thread of their own: 256 KB every seven
  seconds used to be read under the lock of the sound.

**The way that a car looks for along the roads.** Police cars and cars that chase somebody look for their
way over the nodes of the roads: 3,079 for cars, 17,652 links in the city. Each search began by linking a
pool of 4,096 entries anew, with a division for every one, looked through all open nodes for the best one at
every step, and through a tenth of all known nodes for every neighbour. A search without a result goes
through a whole island. One tick of a chase took 4.1 million instructions for that alone, as much as
everything else together. Now the nodes are found by their number and the best one lies on top of a heap:
1.4 million in the same tick, 6.2 instead of 39.2 million in 43 seconds of a chase. The same ways come out,
also where two are equally good and where the pool runs empty. A way of more than 300 nodes (there are some
with 548) was written behind the end of its array; that is gone.

**Cars that ram cars.** In a crash most of the simulation is one question: which spheres and wheels of the
one model touch which triangles of the other. For every pair the plane, three corners and the products for
all three axes were worked out again. Now each triangle that the sphere around the whole car touches is made
ready once, and only those products are worked out that the direction of its plane asks for. Corners and edges
are whole numbers of 1/128, so the vector unit can work on them without rounding. The answers are the same
to the bit. In 35 ticks of a crash that costs 0.68 instead of 1.01 million instructions a tick.

**A car, a person or a thing that is seen for the first time.** Its strips, bounds and textures are worked
out in the tick that needs them. The bounds of its parts took 52 instructions for every corner of a triangle,
a vertex 122, a pixel of a texture 24. Bounds and the least alpha of a texture go through the vector unit now,
vertices are written to their place at once and not one byte after the other, a byte of a 16 colour texture
gives two pixels. In two ticks of a ride with a new model 1.2 and 1.3 instead of 2.1 and 2.4 million
instructions, the same vertices, bounds and pixels (`vita/tests/model_data_arm.py`).

**What is in view.** Every house, every tile of water, every car and person is tested against six planes, and
against six more when one of the first goes through it. For that the planes were brought into the space of the
model, 90 instructions each, four or five of them until one had the house outside. Now the box is brought into
the world and compared with four planes at a time in the vector unit. The sums go another way there, so what
comes closer to a plane than all errors of both ways together, a few hundredths of a unit, is left to the old
test: 184 of 590 thousand boxes and spheres of three scenes. The answers are the same, all of them. 45 instead
of 169 thousand instructions a picture in a ride through the city (`vita/tests/view_planes_arm.py`).

### The glow in two passes

The glow is a small copy of the picture and four rounds of a blur with seven reads: to the sides,
to the corners, and both once more. In any other order that comes to the same. So one pass does both
rounds to the sides and one both to the corners (`platform/lean_shaders.h`), with nine reads each that
lie between two pixels, where the card mixes them for nothing: 18 reads for a pixel instead of 28 and
two passes instead of four. The limit is taken off when the small copy is made.

The finished picture differs from that of 0.24 by 0.02 to 0.25 steps of 255 on average, over 14
pictures of three scenes, and by up to 25 at single pixels beside bright edges. Both are equally near
to the exact sums of the PS2.

### The picture

* **Cuts of the cutscenes.** At some cuts the animators put a person somewhere else, and between the
  two ticks he flew through the picture. In all 49 scenes there are eight such moves; they are not
  mixed any more. The first picture of a new shot had a trail of the old one and was culled with the
  angle of the tick before, so half a room could be missing.
* **Between two ticks** raindrops, drops on the glass of the screen, sirens, flying glass, money,
  paper and the water masks of boats move now, too.
* Everything else is drawn as before.

### Checks

The hash of everything the GPU gets, 0.25 with the short programs switched off against the state after
the changes to the picture:

| Run | Pictures | Draws | Result |
| --- | ---: | ---: | --- |
| Drive through three districts, all threads | 1,699 | 611,338 | equal |
| Cars ramming the player on a bridge, all threads | 1,299 | 257,084 | equal |
| Storm at night, all threads | 1,000 | 207,507 | equal, but for the tests of the new programs in the first one |
| Opening cutscenes, not skipped | 2,999 | 1,238,967 | equal |
| Jumps between ten places | 1,499 | 523,666 | equal |
| Drive, the pause menu opened again and again | 1,699 | 461,240 | equal |
| Drive, direct mode | 1,399 | 785,566 | equal |

The quick search for a way gives what the original search gives: 23,995 pairs of nodes in the real city
(9,395 ways, 13,560 times none, 1,040 times too many nodes) and all 77 searches of a chase, no difference.

Models against models, both ways beside each other: 188,416 calls in a ride, a chase and jumps between places,
with 12,096 contacts of spheres and 266,292 of lines, no difference.

The Linux build draws the same pixels in 84 pictures of two scenes. The race detector looked at 365
million accesses of a ride in real time; apart from the counters that are made for it, no two
threads touch the same memory without an order.

Eight random sessions of 12,000 to 32,000 pictures (districts, weather, chases, explosions, missions,
deaths, the menu), with all threads and with vitaGL's pools as large as on the console. One of them
crashed: a mission that is begun on its own has no title, and its script asked for a text without a
name. A PS2 can read there. Now it gets an empty one. After that all of them ran to their end. The heap
of the game levels off at 15 to 27 MB of 128. The card's 92 MB fill up while driving, and what does not
fit lies in the main memory, which the card reads more slowly. Models and textures that nobody uses at
the moment keep 16 MB now instead of 24: in the session that needs the most memory 141 pieces did not fit
instead of 674, in the next one none instead of 138, for 3% more models made again. `log.txt` says every
1,024 pictures how much is used.

## 0.26

The port draws with the 960×544 pixels of the screen by default now; until 0.25 it drew the 640×448 of the
PS2 and made them larger. That is 1.82 times the pixels, so this version is about the card. And the camera
follows the stick from picture to picture.

### The stick turns the picture, not the tick

The game turns its camera once in a tick, and a picture shows the time between two ticks that are over. From
the stick to the screen that took about 40 ms, plus the wait for the next tick.

* `src/fakersl/latecamera.h`: the filters of the new camera as formulas of the time (a turn that follows the
  stick, a height that follows the turn). The game and every picture use the same ones.
* The game says at the end of a tick what the camera turned around, how fast, and how near walls come within
  the next moment (`FinishLook`). The picture reads the stick when it is begun, turns the camera on from the
  last tick to the moment it will be seen, and tells the game how far that was; the next tick begins there.
  So the two never drift apart.
* The sky, the horizon and the far water turn with it. The tick is culled with 0.06 rad of room on both sides
  while the stick is held and 0.03 while it is not, so nothing is missing at the edges.
* On foot, in cars and in boats, looking ahead. Not while aiming, looking back or to a side, between two
  cameras, in cutscenes, or with the original camera.
* The pad is read by the thread of the window for each tick anew. It used to be the one of the picture before.

Under qemu in real time with a simulated card and screen, from a step of the stick to the first picture that
turns:

| | 0.25 | 0.26 |
| --- | ---: | ---: |
| On foot | 41 / 44 / 38 ms | 19 / 18 / 18 ms |
| In a car | | 18 ms |
| Off the way a perfect camera would turn | 0.44 to 1.0° | 0.03 to 0.08° |

The refresh that the picture waits for adds 8 ms on average. And the camera of the game has its own weight: it
follows the stick with 74 ms on foot and 107 in a car. That is how it is meant to feel, and it hides much of
what is won here. CAMERA → NEW, FAST halves it.

### Where the card's time goes

The console runs of 0.24, ms of the card for one picture of 640×448, the fullest street and the drive.
Vertices run beside the pixels of the pass before, the two columns do not add up:

| Pass | Street: vertices, pixels | Drive: vertices, pixels |
| --- | ---: | ---: |
| World | 5.45, 5.14 | 2.48, 3.02 |
| Glow (four passes then, two since 0.25) | 4.53, 2.69 | 3.22, 2.70 |
| Colour filter, trails, HUD | 0.66, 1.74 | 0.57, 1.57 |
| To the screen, 960×544 even then | 0.75, 1.08 | 0.83, 2.92 |
| What cars reflect | 0.21, 0.54 | |
| Small copy for the glow | 0.46, 0.46 | |
| All of it | 10.58 | 8.33 |

The series of that run says what a switch is worth in a tick (2.35 pictures): the reflection in every picture
+3.8 ms, depth buffers kept for nobody +1.6, the long filter shaders +14.6. A pass that is left and taken up
again costs the card about 2.8 ms, because the whole picture goes to memory and comes back. That grows with
the number of pixels, as do the pixels of the world, the filter and the trails.

### Less for each pixel

* **Mirror Aside.** What cars reflect is the world as far as it is drawn, made small. The game draws half the
  world, copies it into 128×128 pixels and goes on: the card leaves the large picture and comes back, with
  its depth. Now the same draws go straight into the small one first, and then the world is one pass.
  That is a hundred draws more in one picture of a tick, and it is done only above 640 pixels. The reflection
  is drawn sharp instead of made small, so on a car it differs by up to 22 steps of 255, by 0.2 on average.
* **Short World Shaders.** vitaGL makes 32 bit numbers of everything that is written in GLSL. The programs of
  the city, cars and people are made in Cg now, with 16 bits where that is enough, the fog worked out for the
  corners as one factor and one colour (`platform/lean_world.h`).
* **Depth** is written and read back only when something looks at it after the card was elsewhere. The recorded
  tick is looked through for that (`TickNeeds`). A second reflection in one tick is not drawn.
* A light that shines twice at one place no longer takes the entry of another one (`Coronas.cpp`).

Drawn on the PC, the short programs and the long ones differ by at most 1 step of 255: 170 pairs of programs,
44.6 million values. Their depth is equal to the bit. With numbers cut to 16 bits by hand 1,221 values differ by
more, all at the edge where the alpha test decides. The console repeats a short form of this test at every
start (not for people and water, whose pixels have the same programs), and where it fails the long program stays.

What all of this gives cannot be measured here. By the numbers above a picture of the fullest street takes the
card some 16 ms at 960×544 without it, for a refresh of 16.7.

### Settings

* DISPLAY has RESOLUTION (960 × 544 or 640 × 448), FRAME RATE and CAMERA (ORIGINAL, NEW, NEW FAST).
* New at the first start: 960×544, the new camera, subtitles on, looking up and down not inverted. These four belong
  to the console and are kept in `settings.txt`, a loaded game does not change them any more.

### Checks

The hash of everything the GPU gets, 0.26 with the new programs, passes and the new camera switched off,
against 0.25:

| Run | Pictures | Draws | Result |
| --- | ---: | ---: | --- |
| Drive through three districts, all threads | 1,699 | 611,338 | equal |
| Cars ramming the player on a bridge, all threads | 1,299 | 257,084 | equal |
| Opening cutscenes, not skipped | 2,999 | 1,238,967 | equal |
| Jumps between ten places | 1,499 | 523,666 | equal |
| Drive, the pause menu opened again and again | 1,699 | 461,240 | equal |
| Drive, direct mode | 1,399 | 785,566 | equal |

* **The new camera with the stick at rest** draws what it drew in 0.25, but for the room at the edges: with that
  set to nothing all 1,299 pictures are equal.
* **Depth.** A build that marks every depth buffer the card has thrown away saw 0 draws look at one: in two scenes at
  960×544 and in three random sessions of 10,000 pictures. A mistake made on purpose gave 12,919.
* **Threads.** The race detector looked at 435 million accesses of a drive at 960×544 in real time, with a hand on the
  stick. It found one mistake in this version: the pass aside changed the size of a surface for a moment that the
  game's thread reads. That has numbers of its own now, and nothing is left but the counters made for it.
  It was a real one: two runs of the same street, 3,399 pictures each, differed at random places (12 and 25 of the
  first 599 pictures). With it gone runs are equal again, and a series differs from a plain run only in the windows
  whose switch is meant to change something, until the window without the unlock moves the time.
* **Room at the edges.** Pictures of a drive turned by force to the limit, 0.06 rad to the left and to the right: no
  hole at an edge in the ones looked at.
* **Resolution and camera** were changed 69 times in a drive in real time, with all threads. 960×544 takes 8 MB more
  of the card's memory, 72 of 92 MB in that drive.
* **A saved game** with subtitles off and the inverted camera, loaded with the settings the other way round, and the
  reverse: the settings of the console count.
* Six random sessions (districts, weather, chases, explosions, missions) at 960×544 with the new camera, three of
  10,000 pictures and three of 6,000, ran to their end.

## 0.27

What the first console runs of 0.26 showed: a bridge whose lights came and went while the camera turned, a line
above the radar, and the drops of the frame rate. Those were the card at every mark, never a core.

### Rain at night is what the card is late with

ms of the card for one picture of 960×544, from the marks of a drive and from the street series, night, in rain:

| | Dry street | Rain |
| --- | ---: | ---: |
| Pixels of the world | 1.3 to 3.5 | 8 to 16 |
| All of it, budget 16.7 | 9 to 12 | 13.9 to 23.3 |

The models are drawn over each other 1.4 to 2.3 times, and of those layers the card draws only the one that is
seen. Light and rain are added to it, so there every layer counts. Layers on a pixel of the whole picture,
counted on the PC at the places of the marks:

| | Layers |
| --- | ---: |
| Sheets of rain | 2.1 to 2.4 |
| Pools of light on the ground | 0.4 to 0.9 |
| Lamps in the wet road | 0.5 to 0.7 |
| Drops on the glass, 11 steps of 255 bright at most | 0.4 |
| Sprites that are black and add nothing | 0.1 |

* **The sheets** (`CWeather::RenderRainStreaks`) are a haze almost everywhere: nothing of their texture is black, its
  mean is 4 of 255 and its brightest texel 21. Nothing can be cut off them without changing the picture.
  So it is the program that got shorter.
* **Lean Sprites** (`shortVertex`, `shortFragment` in `platform/lean_shaders.h`): the factor of the alpha goes into the
  colour of the corners, and in space the card gets the distance as the w of the corner. It finds the place in
  the texture itself and reads ahead, where the old program divided for every pixel. The colour, which the GS
  mixes along the screen, goes in times w and is multiplied with the 1 / w of the pixel. Two or three
  instructions are left of eight in space and of four on the screen; what the compiler of the console makes
  of it is in `log.txt`, with the program itself for reading at home. Three ways of writing it are tried at every start, each
  is compared with the long program, and the shortest one that is right is taken. The sky has one without
  a texture.
* **Black sprites** that would be added to the picture are left out (`AddsItsColour`, `IsBlack` in
  `platform/sprite_skip.h`): lights at the edge of their distance, clouds at night. They leave an alpha in the picture,
  and nobody reads it: the game never blends or tests with the alpha of the picture and never takes a texture with alpha
  from it. A build that reports every such use saw none in four scenes, and all of the draws of one kind when it
  was told that these are such a use.

On Mesa's card the short programs differ from the long ones by 1 step of 255 at most on the screen. In space
0.01 % of 19 million values are off by 2 to 4, where a texture is made very large, and the depth stays
within two steps of 24 bits (`stand/effects/sprites.cpp` in LanceVanceDance). A mistake made on purpose of
2 % was found.

### New rain, as an option (taken out again in 0.48)

DISPLAY → RAIN → NEW. ORIGINAL stays the default. `src/extras/Rain.cpp`: every streak is a drop in the air of the
street, thin, bright at its head and nothing at the end and at the sides. 950 of them fill a box
around the camera, some 300 are seen, and together they cover a few hundredths of the picture instead of 2.4 layers. They lean with the wind
and the speed of the camera. A grid of squares of two metres knows how high the roof, bridge or ground
is, so it does not rain under them. No random number of the game is taken. Between two ticks every drop moves on.

### The bridge

What stands at the edge of its distance fades, and the distance is measured from the camera less an offset of the
sector. The picture between two ticks was given the offset of the sector before (`SetViewMatrix`), so
a model was in one picture and not in the next one. The lights of the bridge at night are such models. In ten pictures of
a turn the brightness of the bridge jumped by up to 645 units from one to the next, now by 93: the turn itself.

### The line above the radar

336 · 1.2142856 is 407.99996. The edge of the scissor was cut to 407 while the mask of the radar begins at line 408. Edges are
rounded to the nearest pixel now at the top and the left, and outwards at the other two.

### Checks

* Direct mode, everything new switched off, against 0.25: 1,399 pictures, 785,566 draws, equal. Unlocked, in the cutscenes, ten
  places and the pause menu, some pictures differ. With the one line of the bridge put back all 5,198 of them are equal.
* **Threads.** 13.7 million accesses of a street in new rain, all threads: no pair.

## 0.28

The street series at night in the rain, 960×544, unlocked, from the console. Card: ms of all passes of a picture:

| | 0.26 | 0.27, sheets | 0.27, new rain |
| --- | ---: | ---: | ---: |
| Card, all passes | 23.8 | 23.3 | 17.5 |
| of it the pixels of the world | 15.8 | 15.4 | 10.0 |
| Pictures a second | 33.7 | 34.6 | 42.1 |
| Ticks a second | 23.7 | 22.4 | 19.8 |

Three things follow from it.

### Rain in a small picture

The short programs of 0.27 took 0.5 ms off, not more. The console's own listing has four or five instructions a pixel for a
sheet: the program is not what costs, a blended layer of the whole picture is, about 4.4 ns a pixel. The
sheets are 2.4 such layers, 5.4 ms with everything that hangs on them.

They are a haze: soft, wide, 21 of 255 bright at most. So they need not be drawn as fine as the picture. **Rain
in a Small Picture** (`HoldSheets`, `DrawSheets` in `src/rw/gfx.cpp`) keeps them back until the scene is done, draws
them to a picture of half the width and a quarter of the height, an eighth of the pixels, and the programs that
read the scene afterwards add it: `final + glow + rain` for the picture and `picture + rain - limit` for the
glow. No pass and no layer of the full size is left. What stands in front of a sheet hides it as before: the scene
stores its depth, and the program of the sheets reads it at each of its pixels (`sheetsVertex`, `sheetsFragment` in
`platform/lean_shaders.h`).

The sheets are only added, so it makes no difference whether they come before or after lights and particles. Smoke that is
blended over them would hide a part of them, and no longer does.

Against the rain as it was, on Mesa's card with the sheets of a street, a road, a figure, a car and a post in front of them
(`stand/effects/rain.cpp` in LanceVanceDance):

| | Mean | RMS | At most | Off by more than 5 of 255 |
| --- | ---: | ---: | ---: | ---: |
| Picture | 0.04 | 0.50 | 12 | 0.004 % |
| Small copy for the glow | 0.05 | 0.56 | 18 | 0.08 % |

The larger differences are single pixels at the edges of what stands in front. 480×272 is no better than 480×136, 240×136
is worse. On the console the program is tested with a scene and its depth at the start, and if it is wrong the
rain is drawn as in 0.27. By the times above about 2 ms are left of the 5.4: that is an estimate, the
pass `Rain` in the report will tell.

It needs the filter, the glow and the short programs of 0.24 and 0.25. When the picture before had no filter, or something
else reads the scene first, the sheets go into the scene as before.

### The glow has been taking four passes

`picture - limit`, half of the two passes of 0.25, was thrown out on every console: `WRONG` in `log.txt`. Its test was
mistaken, not the program. The test took corners brighter than white, where the long way cuts the picture off at white and then
takes the limit, and the short way takes the limit first. The game never does that. The test now asks for what the
game does, and the glow with brighter corners would go the long way. On the console: 2.9 ms in four passes. Two of
them are expected to take 1 to 1.3 ms less.

### A tick is not longer than it has to be

The new rain saved 6 ms of the card and gave 22 % more pictures, but the game went from 22 to 20 ticks a second. When the
drawing thread is behind, the length of a tick was rounded up to a whole number of pictures. With pictures of
24 ms a game that needs 36 got 48. And the reserve for uneven ticks was 1.5 times their usual spread. Now a tick is rounded up
only if that makes it less than a fifth longer, and the reserve is half the spread (`sTickClock::Next` in
`src/fakersl/replayclock.h`).

A model of the threads, the card and the screen, fed with the times of the runs of 0.27:

| | Ticks a second | Pictures a second | Pad to screen, ms |
| --- | ---: | ---: | ---: |
| Sheets | 25.1 → 27.0 | 39.1 → 38.8 | 106 → 102 |
| New rain | 24.0 → 26.8 | 50.5 → 49.6 | 101 → 94 |
| New rain, all of the run | 18.8 → 25.3 | 37.6 → 35.4 | 137 → 119 |
| Dry street | 30.0 → 30.0 | 59.9 → 59.9 | 50 → 50 |

The steps from picture to picture are up to 1.3 ms less even than before in the rain. Where 60 holds nothing changes.

### Runs for measuring

* **Cutscene, All Cutscenes.** `src/skel/TraceTests.cpp` calls the function of the game's own script that shows a
  cutscene, with the entry of its table: place, area, interior, clothes. Hour and weather are those of the mission.
* **Stress Test.** 220 points in the streets, 150 m apart, then a fine grid around the best, twelve directions each,
  counted on the PC: the heaviest views have 2 to 2.8 times the draws of Little Haiti. The test shows two of them and Little Haiti,
  at night in the rain, with 25 times the usual number of people allowed and a car blown up every four seconds.

### Checks

* 40 tests of `vita/check.sh`. The model of the two threads now also asks for the ticks: at least 80 % of what the game could do alone.
* The whole program under the emulator of the processor, night and rain: with the switch off the draws of a picture are those of
  0.27 but for the text of two programs. With it on there is one more pass, 480×136, and the sheets are gone from the scene. Both frame modes, both
  resolutions, the pause menu in the rain.
* **Threads.** 7.1 million accesses of eight pictures in the rain, all threads: no pair.
* All 49 cutscenes in one run to the end, 123,754 pictures. The stress test to the end, unlocked and with all threads: 20 cars blown up, up to
  34 people and 23 cars; at 30 pictures a second as far as its third place. Two random sessions of 6,000 ticks.
* The old test of `picture - limit`, worked out on the PC with its bright corners, is wrong at 1,651 values, by 60 at most. The console
  had reported 1,647, by 60 at most. With the new corners none is wrong.

## 0.29

### What 0.28 did on the console

Street series, Little Haiti at night in the rain, 960×544, unlocked:

| | 0.27 | 0.28 |
| --- | ---: | ---: |
| Card, ms of all passes of a picture | 23.3 | 17.9 |
| Pictures a second | 34.6 | 46.7 |
| Ticks a second | 22.4 | 28.9 |

Without the small picture for the rain a tick takes 6.1 ms more of the card. The stress test:

| Place | 30 FPS | Unlocked, pictures | Unlocked, ticks |
| --- | ---: | ---: | ---: |
| Little Haiti | 23.8 | 45.1 | 27 |
| Ocean Drive | 21.4 | 38.0 | 27 |
| Vice Beach | 24.4 | 39.3 | 27 |

### 30 pictures a second

This mode still drew as in 0.20: the game's thread did a tick and then its whole picture, 35 ms together, while core 1 had
nothing to do. The reflection of the cars broke the scene into 2.8 passes. With **30 FPS on Two Cores**
(`steadyThirty`, page Pace) a tick is recorded here too and gets one picture, the one of its end: nothing is guessed in between. By the
model of the threads 27 to 30 in the three places.

### The queue

Unlocked, a picture took the drawing thread 18.8 ms, of which it worked 12.9. In most of the rest it waited for a place
in the queue to the GL thread: 4 packets, and a heavy picture has 44. Two pictures need 37 ms then, a tick has 33.3, so half of the
ticks got one. The queue has 32 packets now (**Deep Queue**; off: 4). Model, pictures a second:

| | Little Haiti | Ocean Drive | Vice Beach |
| --- | ---: | ---: | ---: |
| Console, 0.28 | 45.1 | 38.0 | 39.3 |
| Model, 4 packets | 51.5 | 43.0 | 44.0 |
| Model, 32 packets | 57.3 | 53.0 | 51.6 |

The model is about 12 % too fast, so its differences count, not its numbers.

### The near plane

On the PS2 the vector unit throws away what is closer than the near plane of the game. Ours left that to the card, with a depth that
cut at 0.06 of that distance. Cameras of cutscenes stand inside walls: in RENIC6 5 cm behind one, with the near plane at
30 cm, and the wall filled the picture. Now the near plane has the depth at which the card cuts, in all programs of the world.
All 49 cutscenes of the launcher ran on the PC with the old and with the new plane, one picture every two seconds, 2300 pairs. In 42
cutscenes no picture differs in more than 0.2 % of its pixels. In the other seven the old plane showed something in front of the camera:

| Cutscene | What stood in the way | Pictures |
| --- | --- | ---: |
| LOUA1 | a wall, the screen was black | 13 of 65 |
| RENIC6 | the wall behind the mirror | 5 of 33 |
| DIAC2 | a wall | 2 of 41 |
| LANB4 | a head, seen from inside | 1 of 33 |
| LANC6 | the edge of a table | 1 of 55 |
| LOUA2 | a blue triangle | 1 of 50 |
| LOUA3 | a corner of something yellow | 1 of 45 |

A shot shorter than two seconds can have been missed.

### Smaller things

* **Mirror without Specks.** Parts of the city under 2 pixels in the reflection of 128×128: about 100 of 450 draws in Ocean Drive, 30 of
  320 in Little Haiti. The final pictures by day with a car in view differ in 4 pixels at most.
* **The sky's program** (`sprite without texture`): it had been `WRONG` in `log.txt` since 0.27. Without a texture 255 is all of a colour, not 128.
* **Soften the Skyline** is no longer in the series. Its windows came back every 25 s, and trees against the sky seemed to
  change their level of detail.

### Checks

* The tests of `vita/check.sh`, with one for the deep queue and for the 30 mode.
* The whole program under the emulator of the processor: with the new switches off every picture of a ride has the draws of
  before, 759 of 759. The 30 mode on two cores draws what Unlocked draws with one picture a tick, 759 of 759. Both modes in real time without a stop.
* The series that turns switches while it plays, with all threads on, 2600 pictures in each mode, and the stress test at 30 to its end: no error.
* The race detector: 5.6 million shared accesses Unlocked, 15.5 million at 30, no pair without a lock.
* Not measured: anything on the console.

## 0.31

The aim: 60 pictures a second in the stress test, or no less than 55 in the worst of it.

### What 0.30 did on the console

| Place | 30 FPS | Unlocked, pictures | Ticks | Card, ms a picture | in 0.28 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Little Haiti | 27.4 | 35.4 | 26 | 21.2 | 15.0 |
| Ocean Drive | 25.1 | 40.6 | 26 | 19.4 | 13.6 |
| Vice Beach | 24.8 | 38.8 | 26 | 22.5 | 16.9 |

60 pictures leave the card 16.7 ms for each, and a tick 33.3 ms of the game's thread. A tick of the game took 31.5 ms on average, a picture 14 ms of the drawing thread.

### The rain was back at its full size

Our own mistake of 0.29. The short programs are tried at every start, with sheets at depths that are written in the test. 0.29 moved the near
plane, three of those depths were in front of it now, the program drew nothing and was called wrong. The rain went over the whole
picture as before 0.28, and 18 programs of the world were not tested. `log.txt` said it, nobody was told. Now the compiler checks the depths
of the tests (`InView`), `vita/tests/start_tests.py` that all programs have the same near plane, and the report repeats what the console refused.

### Without a copy at the end

The last pass (filter, trails, HUD) drew a picture of its own, and one more pass copied it to the display: 1.1 ms. With **Last Pass on the
Screen** it draws into the next picture of the display. vitaGL got two calls for that
([patch](toolchain/vitagl-display.patch)). When an older picture is shown again, or the size changes, the picture is copied back into its own place first.

### The mirror

The threshold of **Mirror without Specks** is 32 pixels of the 128×128 picture instead of 2: 201 instead of 312 draws a tick in Ocean Drive.

Parts that look the same are one draw, and the specks lay at its end, so that the reflection could leave them out. That moved them in the picture
too, and where two surfaces lie in each other the last one wins: a strip of 20×5 pixels changed at a wall in Vice Beach. The
reflection has indices of its own now where it needs them, and the picture keeps its order.

### The drawing thread and the GL thread

* **Vertices to the Card**: vertices of shadows, lights, letters and sprites were copied two or three times on their way. They are now worked out where the card reads them.
* Numbers for 16-bit parameters of the shaders: four at a time.
* Both together: 3.20 → 2.55 million instructions a picture in Little Haiti.

### The game's thread

* **Join the City on Core 1.** At the end of a tick the game put the parts of the city together by pages and worked out what the pictures will need:
  8 % of that core in the runs of 0.30. The drawing thread does it now, before the first picture of the tick.
* The box around every particle, shadow and drop of rain, the search for triangles under a shadow, and the buildings with lamps that are too far away for any
  of their effects. 2.84 → 2.73 million instructions a picture.
* `vcltq_f32` and its like are a trap: without `-ffast-math` GCC makes four comparisons of one, with a wait for each. `vminq_f32` stays what it is.

### The sound

The mixer went through its 48 voices for each sample. Now it goes through the samples of a voice, a block at a time, with the
same rules for loops, envelopes and the reverb: 1.00 → 0.35 million instructions a picture's time. It shares core 2 with the GL thread, and the
game waits for it when it asks for a sound at the wrong moment.

### Looked at and left

* **What stands behind houses.** Of 249 parts of the city in a view of Little Haiti 173 are hidden, but tests with boxes find 84 to 106 of
  them, of 79 in Ocean Drive 10. The search costs about as much as it saves, and the card throws hidden pixels away by itself.

### Checks

* The stress test under the emulator of the processor, all three places, the draws of the tree before this section's
  work on the game's thread, the sound and the threads against the new ones: the same at every picture.
  Haiti 1600 pictures (493,983 draws), Ocean Drive 1500 (527,273), Vice Beach 1500 (623,445), a ride 1700 (609,899); at 960×544 Haiti 1300 (388,746) and Vice Beach 1300
  (605,573), there with the threshold of the mirror and **Last Pass on the Screen** off, which change what is drawn. With the threshold a tick has 124 draws less
  in Haiti and 287 less in Vice Beach. 0.30 itself against the new tree without **Vertices to the Card**: 1700 pictures, 548,863 draws, the same.
* Pictures of the PC build: Haiti, Ocean Drive and Vice Beach. **Vertices to the Card** changes at most 37 of 286,720 pixels by more
  than 2 steps of 255 (rounding), **Last Pass on the Screen** none. The mirror's threshold: at most 6 pixels in Haiti and 100 in Vice Beach, single points on the paint and the
  chrome of cars, 19 steps at most.
* The rules for the pictures of the display (the right sync object, nothing drawn into the one that is shown) are checked for every scene by the
  model of the card, in both modes, with changes of the size and the pause menu. A wrong index put in on purpose is found.
* The race detector: 597 million shared accesses in Haiti and Vice Beach at 960×544, no pair. Without the lock of the late join 14 pairs.
* The sound of 40 seconds of the stress test, old and new mixer: the same bytes.
* Not measured: anything on the console.

## 0.32

The same aim, for what 0.31 left: the stress test at 60 pictures a second to its end.

### What 0.31 did on the console

One run, unlocked, 960×544. CPU time of the threads themselves, without waiting:

| Place | Pictures | in 0.30 | Ticks | Card, ms a picture | Drawing thread, ms a picture | GL thread, ms a picture | Game thread, ms a tick |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Little Haiti | 55.9 | 35.4 | 30.0 | 11.0 | 12.0 | 8.7 | 21.3 |
| Ocean Drive | 53.8 | 40.6 | 30.0 | 9.9 | 13.3 | 9.0 | 23.1 |
| Vice Beach | 41.0 | 38.8 | 29.6 | 13.4 | 16.8 | 10.9 | 29.6 |
| its worst 18 s | 34.1 | | 29.5 | 14.2 | 20.3 | 12.4 | 31.9 |

60 pictures leave the drawing thread 33.3 ms for the two of a tick. At the end it would have needed 41, so most ticks were shown once, and the card had nothing to do for
12 ms of a picture. The game's thread was close to its limit too. The 7 to 11 % of late pictures in the first two places are the same: they cost
the drawing thread 17 to 19 ms, the others 12 to 13.

### Commands once for each tick

Both pictures of a tick draw the same list. Only the matrices of what moves and the bones of the people differ, by where the
moment of the picture lies between two ticks. So the first picture writes the commands of most models and city parts to a tape, and
they name a matrix by its place in the memory of the picture. The second picture fills that memory anew and sends the same commands again (**Packets Once per
Tick**). Sky, effects, HUD and what depends on what is under it are drawn as before, and end a part of the tape.

The card gets the same draws: every hash of the model of the card is the one of 0.31.

A packet for the GL thread is written where the GL thread has just read one (**Warm Packets**). They were used in turn: some 390 KB a
picture into memory that was no longer in any cache.

Instructions of the drawing thread for a picture, average of both pictures of a tick, new switches off and on: Little Haiti 3.09 → 2.37 million, Vice Beach 2.11 → 1.63
million. The second picture alone went from about 2.65 to 0.9 in Little Haiti.

### The game's thread

Vice Beach in the stress test, per picture's time, with the work that the console gives to other cores (sound, visibility, far water): 2.34 → 1.90 million instructions.

* **Ground Kept as Well.** Models of the city that do not change are kept with everything the card needs, but the first ones of a pass were left out, because the state before them is another
  one: the ground of the quarter, 129 to 143 pieces, was taken apart in every tick. Now it is kept, and only the strips that show the state of others are set anew.
* **Lean Game Tick.** Of 200 tests of a ray with a model in the time of a picture nearly all are misses: the box of the model says so with four floats at once, and leaves 6 cm for rounding.
  Parts of one car or person share matrices, lights and fog. The scripts read some 2400 arguments a tick, now in one loop. A model with a running texture is drawn twice
  by the original (it goes on with the slow way without taking back what it has drawn); the second time comes from the recording.
* Square roots: the library of the game works them out bit by bit. The processor's `vsqrt` rounds in the direction of the current mode, the library always to the nearest, so the
  result is put right with one multiplication. 7 million values in both modes: the same.
* The half floats of the game are not those of the processor (exponents 0 and 31 are ordinary numbers), so they are unpacked with integers instead of a call for each.
* `-ftrivial-auto-var-init=zero` clears every local structure. Where that was a kilobyte in a hot loop, it is switched off for the variable.
* Lists of pedestrians, cars, particles, lights and shadows: the next element is asked for while this one is worked on. The stand cannot measure that, its model of the caches does not know the instruction.

### Checks

* The whole stress test under the emulator of the processor, all three places with crowds, rain and explosions, against 0.31, with **Ground Kept as Well** off: 14,699 pictures, 13,573,690 draws, the same.
  Scripted scenes: Haiti 1298 pictures (315,968 draws), Ocean Drive 1298 (399,262), Vice Beach 1298 (461,716), at 960×544 Haiti 1198 (293,855) and
  Vice Beach 1198 (441,315): the same, also with **Lean Game Tick** off.
* **Ground Kept as Well** changes the order of some draws, so where two surfaces have nearly the same depth another one may win. Pictures of the PC build against 0.31, 22 of each place: Ocean Drive the
  same, in Little Haiti 23 pixels in all differ by more than 2 of 255, in Vice Beach 132, at most 55 in one picture and those on a distant building. Against a
  build that draws in the order of the original, 0.32 differs in fewer pixels than 0.31: 22 instead of 45 in Little Haiti, 1443 instead of 1575 in Vice Beach.
* A drive of 1898 pictures (705,786 draws): the same as 0.31, with **Ground Kept as Well** off.
* Tests: the tape and the warm packets with real threads and 396,000 commands, 1500 rays against 60 models with and without the box, half of them within 20 cm of a side, all 65,536 half
  floats, 26,000 roots in both modes, 768 lists of script arguments. Mistakes put in on purpose are found: seven in the tape, a margin of the box that is wrong by 2 mm.
* The race detector, 100 pictures in Little Haiti and in Vice Beach at 960×544, 86 and 118 million accesses: the only word that two threads touch at the same time is the list
  of free packets, which is an atomic.
* Not measured: anything on the console.

## 0.33

What dropped pictures in the run of 0.32, and a mistake that had been there since 0.31.

### What 0.32 did on the console

One run of the stress test, unlocked, 960×544. CPU time of the threads themselves, without waiting:

| Place | Pictures | in 0.31 | Ticks | Card, ms a picture | Drawing thread, ms a picture | GL thread, ms a picture | Game thread, ms a tick | Draws a picture | of them direct |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Little Haiti | 55.1 | 55.9 | 30.0 | 10.8 | 11.7 | 10.0 | 17.4 | 878 | 106 |
| Ocean Drive | 43.0 | 53.8 | 29.7 | 10.7 | 18.1 | 13.6 | 25.4 | 1294 | 63 |
| Vice Beach | 49.2 | 41.0 | 30.0 | 12.6 | 14.0 | 11.1 | 21.8 | 1032 | 101 |

The crowd is another one in each run, so the places cannot be compared one by one. But the drawing thread was to do about a fourth less in 0.32, and did not.

### Direct draws: a test took the place of the game

A direct draw gives GXM the vertices, the indices and the constants without vitaGL's way through `glDrawElements`. Each program has one layout of its vertices for
that, the first one it is drawn with (`vglDirectLayout`), because GXM patches the program for it. Since 0.31 the vertices that the game makes itself are drawn
like that too, from a layout of their own, and so were the tests of the short programs at the start. They come before everything else. So the programs of
the cars, people and houses had the layout of a test, every draw of the game was refused and went the long way:

| | Draws a picture | of them direct |
| --- | ---: | ---: |
| 0.30 on the console | 1180 | 1091 |
| 0.31 | 983 | 91 |
| 0.32 | 957 | 80 |

(Average of a whole run.) The commands that 0.32 keeps for the second picture of a tick are direct ones, and 16 to 35 a picture were left of them. The emulator did not show it: its card has no pixels
to read back, so the tests stopped there before they had drawn anything. The reports of both runs did show it, in the line with the draws.

* The tests draw the long way now, whatever the program. On the emulator they run to the comparison too, so it starts like the console.
* A program that refuses a layout says so once in `errors.txt`.
* `trace_report.py` warns when less than 70 % of the draws are direct. With the run of 0.32 it does, with the one of 0.30 it does not.
* `tests/start_tests.py` looks at every test that draws. With the source of 0.32 it fails.

### What else is new

* **Fire by Its Textures.** A particle system changes its texture from one sprite to the next, and each change ended the draw. What is added to the picture (source times alpha or a constant, plus
  what was there, no depth written) gives the same in any order, the cut at 255 included: everything is positive. So the sprites of one buffer are drawn by their
  texture, and draws of this kind wait for each other, up to six textures at a time. Smoke and everything else that covers what is behind it stays in its order.
  In the pile of burning cars in Ocean Drive 1503 → 1353 draws a picture.
* **Fading Houses Kept.** For some sixty ticks after a change of the sector each tick has another alpha, and with it another state for every house. What a kept model draws was looked up by that state, so
  nothing was found and the whole quarter was taken apart sixty times. Now the parts, their places and textures stay, only the looks are made for the alpha of the tick. A
  state that was there in the tick before, too, is kept for good.
  One thing is different while they appear. The game leaves out the strips of a house beyond the far plane, kept models only what is beside the view, and so it was for every house that does not fade. So 1 to 7 draws more in a
  picture, two thirds of them beyond the far plane, where everything has the colour of the fog, the others outside the picture.
* **Waiting Core 0 Helps.** Joining the city of a tick goes in steps of a fraction of a millisecond. The game's thread takes as many of them as it can while the drawing thread is busy with the tick
  before, and the drawing thread does the rest. The links between two ticks come from a table with the key of each draw instead of four sorted lists.
* **Collisions** (Lean Game Tick). Two models near each other were tested with all triangles of the one against the spheres and lines of the other. Every triangle has a box of 16-bit numbers now, made
  with its plane, and four boxes are compared at once. The triangles in reach go the way of the game, in its order. Spheres that are more than 6 cm away from the box of
  the other model are ruled out with four at once as well, in between the game's own matrix decides.
* Without a switch: each camera and depth offset is a view of its own only once in a tick (some eighty changes, ten different ones), vertices of the world with a moved texture go to the card like the others, a
  sprite is written once instead of through four corners, and the corners of a fan are converted four at a time.

### The card: the rain comes in waves

With the draws on the short way the card is the next limit. Its time in the run of 0.32, with the last pass, which the report left out of its sum (now it has a line of its own, **all passes**):

| | Middle | One in ten | One in a hundred | Over a refresh of the screen |
| --- | ---: | ---: | ---: | ---: |
| Little Haiti | 13.7 ms | 17.3 | 19.1 | 15 % |
| Ocean Drive | 13.6 | 16.4 | 18.5 | 7 % |
| Vice Beach | 15.6 | 18.1 | 20.2 | 30 % |

Of the passes the world needs most, 5 to 7 ms, and grows with the crowd. What swings is the rain: 1.1 to 6.7 ms, up and down every four seconds. The original has 35 sheets of 18 × 22 metres; each one lives four
seconds and falls from above the camera past a point six metres in front of it. They are not spread over that time. In a scripted scene, pictures 950 to 1450, the sheets that lie over a pixel were 0, 7, 15, 12, 6, 0,
1, 10, 14, 8 and 3 on average, 21 at most. (0.28 counted 2.4 of them, in a single moment.) 1 ms of the pass is there without any sheet, the rest is 4 to 4.6 ns for a pixel of each.

The program of a sheet has 9 instructions a pixel by the console's own listing. Four of them draw it, the others read the depth of the scene, compare and multiply. **Rain with a Depth Test** draws one rectangle first, whose
program writes the depth of the scene to the depth buffer of the small picture (`depthFragment` in `platform/lean_shaders.h`, `VitaTakeDepth`). Then a sheet is a sprite in space like any other: 4 instructions, and what stands in front of it is
left out by the card before any program runs. The depth of the small picture is neither loaded nor stored, as before.

In Mesa's software renderer (`stand/effects/rain.cpp`), eleven moments of that scene against the program that reads the depth: 17 of 255 at most, more than 5 at 0.02 % of the pixels of the small picture, all of them at the edges
of what stands in front. Against the rain of the original both are equally far off. It is tested at the start like the others, and if it is wrong the program of 0.28 stays. What it is worth
on the console is not known yet: if the instructions are the limit, a layer costs about half, and the peaks go from 5.5 to about 3.5 ms.

### Numbers of the emulator

The pile of burning cars in Ocean Drive, pictures 4850 to 4880 of the stress test with the settings of the console (960×544, wide, new camera), million instructions. The left side is 0.32 with
its draws on the long way, as the console ran it:

| | 0.32 on the console | 0.33 |
| --- | ---: | ---: |
| Drawing thread, a picture | 4.37 | 2.70 |
| GL thread, a picture | 2.61 | 1.08 |
| Game thread, a tick | 9.46 | 7.71 |
| of it collisions between models | 3.30 | 2.23 |

### Checks

* The whole stress test under the emulator of the processor with the settings of the console, all three places with crowds, rain and explosions, against 0.32, with what changes draws on purpose
  switched off: 14,698 pictures, 15,347,814 draws, the same. The only other picture is the first one, the tests at the start, which draw more now. Scripted scenes at 960×544 against 0.31: Haiti 1198 pictures (293,855 draws), Vice Beach 1198
  (441,315), a drive of 1898 pictures (705,786): the same.
* One thing had to be put back for that: the depth offsets of the world are worked out by the game at run time now, and the compiler had rounded one of them the other way. In pictures of the PC build with the
  offsets of 0.33, 13 to 181 single pixels on the horizon of Vice Beach differ from 0.32; with the old constant 22 of 22 pictures of Vice Beach and 22 of 22 of Little Haiti are the same.
* **Fire by Its Textures**: the emulated card adds up the triangles of the draws that only add light, each with its vertices, texture, program and state, and does so between every two other draws
  (`VCS_GXM_LIGHT=2`). The pile of burning cars, 4898 pictures with and without the switch: the same sums in all of them, and at most 195 such draws in a picture without it, 143 with it. What the
  light leaves in the alpha of the picture does depend on the order. Only the water asks for it, and the game sets all of it just before. Pictures of the PC build, a
  street at night in the rain with an explosion every quarter of a second: 100 of 100 the same with and without the sorting, and 100 of 100 in another scene when the light leaves another alpha on purpose.
* The moved texture on vertices of the world is the headlights on the road. A drive at night on the PC build, 62 pictures: in most of them no pixel differs from the way through
  the processor by more than 2 of 255, in the worst one 693 do, scattered over the spots, at most by 25. Side by side one cannot tell them apart.
* **Rain with a Depth Test**: see above. The start of the game on the emulated card draws the test, the filling of the depth and the sheets with the short program; nothing else in a picture changes (738 pictures, one draw more in
  each).
* Tests: 96 random models against spheres and lines, the new loop against the single tests of the game one after the other: the 1905 triangles in reach are found (2190 looked at), 488 contacts with spheres and 416 with lines the same to
  the bit, and a model with 1400 triangles in the box of the sphere: the list gets full, those that do not touch go, none that does is missing. All 42 tests of the tree.
* The race detector at 960×544, 60 pictures around a change of the sector and 50 in the pile of cars, 114 and 120 million accesses: the only word that two threads touch at the same time is the list of free
  packets, which is an atomic.
* Not measured: anything on the console.

## 0.34

Why pictures were missing although no core and no graphics chip was full.

### What 0.33 did on the console

One run of the stress test, unlocked, 960×544. CPU time of the threads themselves, without waiting:

| Place | Pictures | in 0.32 | Picture, half / one in 20 / one in 100 longer, ms | Draws a picture | Card, ms a picture | Drawing thread | in 0.32 | Game thread |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Little Haiti | 52.6 | 55.1 | 18.7 / 25.5 / 34.4 | 1053 | 10.8 | 11.4 | 11.7 | 13.8 |
| Ocean Drive | 51.5 | 43.0 | 18.9 / 25.2 / 27.5 | 1316 | 9.8 | 13.0 | 18.1 | 13.5 |
| Vice Beach | 55.3 | 49.2 | 17.9 / 22.6 / 24.4 | 1043 | 11.7 | 10.6 | 14.0 | 12.0 |

(The card without the last pass. The crowd is another one in each run; in Little Haiti there were 878 draws a picture in the run of 0.32.) 94 % of the draws were direct, the rain took 1.8 ms instead of 2.7 to 2.9, the GL
thread 7.7 ms. So the mistake of 0.31 is gone. But 57 to 60 pictures were expected, and 16.7 ms are more than any of these numbers.

### One wait too many

The first picture of a tick costs the drawing thread 15 to 19 ms, it also works out what both need, the second 6 to 9 ms. Together they fit into the two refreshes of a tick, if they follow each other. They did not: after
each picture the thread waited until the card was through with the picture before. After a long first picture there was nothing to wait for. After the short second one it was 12 to 18 ms, and the long
first picture of the next tick began that much too late. From 61 to 73 s of the run, with every stage inside its time, that made 48 to 52 pictures a second.

A model of the pipeline with the measured times of each picture (three cores, the card, the screen with its refreshes, the clock of `replayclock.h` itself) gives 54.2, 53.9 and 56.2 pictures a second for the three places, the console 52.6, 51.5 and 55.3, and has the
dips in the same seconds. With the wait one picture later it gives 59.5, 59.9 and 58.6. It is 1 to 2.5 pictures too optimistic for 0.33.

* **Core 1 Goes on Drawing** (`drawAhead`, page Pace). When a picture begins, the card may still have the two before it. This wait never protected memory: the two sets of targets and the data of a tick are guarded by `awaitSwaps(1)`, the
  indices and streams of the city have six slots, vitaGL keeps what was deleted for four swaps, its pool for vertices of the screen has a part for each of the three screen buffers, and its swap waits while two pictures are queued.
  It was there for the buttons: what is seen should not be older than it has to be. That is the clock's business, which begins a picture no earlier than necessary, and where the card keeps up the buttons are even
  younger now (below). With a card that is over 16.7 ms by itself they can be up to a picture older. In the 30 mode nothing changes.
* The clock may begin a picture four refreshes before it is seen instead of three. With three, a card that needs 19 ms a picture had nothing to do in between: 48.7 pictures a second in the test of the clock instead of 52.2.
* While a tick has only one picture, the clock heard nothing of the second ones any more. When their last times had been long, it could stay at 30 although there was time for 60 again. After eight such
  ticks it moves its guess towards what the first pictures take. In the test, 960 mixtures of load, 30 stayed there before, 3 do now.
* The ring for the command words of the card has 1 MB instead of 512 KB: a picture of 1400 draws may take 200 KB, and three are under way.

### Crowds: 37 to 43 pictures a second at 85 to 94 s

Here the game itself needs 32 to 35 ms for a tick of 33.3. Against 64 to 74 s of the same run the collisions grew from 2.7 to 7.5 ms, the cars from 2.3 to 3.4, everything else stayed. On the stand the worst tick of such a pile
asks 894 pairs of models, 297 of them are near, 97 touch. Only 48 pairs come twice, so there is nothing to remember. Two of three pairs fall out at the first test, and the walk over everybody around takes up to 7000 steps.

* **Lean Game Tick**: the walk steps over everybody with whom nothing would happen (not near, and neither goes through the other at the moment) in a loop of its own. Within 6 cm of the border the game's own question decides, in the same order as
  ever. It is not much: 1.5 to 5 % of the instructions of the collisions, by four-second pieces of the same scene.
* Tried and left out: to rule out a pair by the sphere of the one and the box of the other before the models are looked at. 2 of 370 thousand instructions a tick, the first test was cheap already.

So a pile like that still costs the game a full tick. With the wait gone the model gives 58 pictures a second for these seconds instead of 44.5, the ticks were at 29.3 of 30 all the time.

### Checks

* The code of the port itself under the emulator of the processor, by the clock, the drawing thread and the card loaded with what the run of 0.33 needed (`VCS_PAD_US` in a copy of `Replay.cpp`; `REVCS_GPU_US` of the stand can let
  the card begin when a picture is complete now, like the real one), a ride of 47 s:

| Load: first picture / other / card, ms | old wait | | | without it | | |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| | Pictures | longer than a refresh | pad to screen, ms | Pictures | longer than a refresh | pad to screen, ms |
| as at 61 to 73 s in Little Haiti: 16.8 / 6.8 / 13 | 49.4 | 21 % | 80.6 | 59.9 | none | 78.2 |
| Ocean Drive: 17.7 / 6.6 / 13 | 48.6 | 23 % | 80.5 | 59.8 | none | 79.1 |
| Vice Beach: 14.1 / 6.0 / 14.5 | 50.0 | 20 % | 80.5 | 59.8 | none | 79.6 |

  The middle of each place, each picture up to 2 to 3 ms more or less. What the run has besides, ticks over 33 ms and pictures of the card of 20 ms and more, is not in it.

* The stress test under the emulator with the settings of the console, all three places with crowds, rain and explosions: 10,094 pictures, 8,141,423 draws, with and without the changes, the same.
* The race detector, 50 pictures in the pile of cars in Ocean Drive, 78 million accesses: only the list of free packets, which is an atomic.
* All 42 tests of the tree. The test of the clock knows a card that begins when a picture is complete, and cards of 7 to 27 ms.
* Not measured: anything on the console.

## 0.35

What is left are dips of some seconds. Each one in the log of 0.34 was looked up.

### What 0.34 did on the console

One run of the stress test, unlocked, 960×544:

| Place | Pictures | in 0.33 | Picture, half / one in 20 / one in 100 longer, ms | Longest | Draws a picture |
| --- | ---: | ---: | ---: | ---: | ---: |
| Little Haiti | 59.1 | 52.6 | 17.6 / 24.6 / 26.2 | 33.2 | 963 |
| Ocean Drive | 56.6 | 51.5 | 20.5 / 28.5 / 35.6 | 44.6 | 1257 |
| Vice Beach | 59.1 | 55.3 | 17.6 / 23.2 / 25.0 | 37.8 | 1028 |

(From one swap to the next, the swaps are not as even as what is on the screen:) 97 % of the pictures stayed for one refresh.

| Seconds of the run | Pictures a second | Why |
| --- | ---: | --- |
| 61–66 Little Haiti, 143–151 Ocean Drive | 51–57 | the card: 17.5 to 18.6 ms of pixels a picture, 13.3 in a quiet place. The world with what lies over it takes 9.1 to 9.8 instead of 5.7 |
| 151–154 Ocean Drive | 49 | everything at once: drawing thread 15 to 17 ms a picture, the game 31 to 33 ms a tick, the card at its limit |
| 155–157 Ocean Drive | 30 | nothing was too slow any more, the clock had stuck to one picture for each tick |
| 247.5–248.9, on a motorbike | 45–50 | first the card: smoke of the spinning wheel, 4.4 to 5.3 screens full of it, 17 ms. After 0.6 s that was over, and the clock went on planning with the times from before |

### Quick Again at Once

The clock of the pictures (`replayclock.h`) knows how long the first and the other pictures of a tick usually take from their beginning to the swap, and
chooses the refresh that a picture can reach. Where the card is too slow for a while the pictures wait for each other, and these times grow. The queue is
soon gone when the load is, but the average needed half a second to notice. So pictures went on being planned a refresh too late, and the game and the drawing thread waited for them.

With one picture for each tick it was worse. Nothing was heard of the second pictures any more, their last time was a long one, and a second picture that is
believed to be late is not drawn. The rule of 0.34 for that state (after eight ticks towards the time of the first ones) was too slow, and it aimed too high, because a first picture
costs the drawing thread more.

* (`nimbleClock`, page Tick) The usual time is never more than 2 ms above the longest of the last three pictures of its kind.
* With one picture a tick the guess for the second ones goes by a quarter for each tick to what the first ones take, less what they cost the drawing thread more.

The test of the clock (`tests/timing.cpp`) has both cases now: heavy spells of some hundred ms every few seconds, 48.3 pictures a second before and 51.4 now, and a second picture of which nothing is heard, 46.9 and 57.3. The
price: with a steady load that is too much for 60, the pictures come 0.5 ms uneven on average instead of 0.35.

The code of the port under the emulator of the processor, by the clock, with a card that needs more for a while again and again (`REVCS_GPU_US` of the stand has three more numbers for that). Pictures a second after the end of such a spell:

| Load: first picture / other / card, ms | Spell | Clock | in the spell | 0–0.3 s after it | 0.3–0.6 s | later | all |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| 14 / 7 / 14 | 0.7 s in 4 s, 11 ms more | old | 37.1 | 40.7 | 53.7 | 59.9 | 54.0 |
| | | new | 37.7 | 54.3 | 60.0 | 59.8 | 55.5 |
| 16.5 / 6.8 / 14.5 | 0.5 s in 3 s, 14 ms more | old | 35.9 | 32.0 | 54.4 | 59.9 | 52.4 |
| | | new | 35.9 | 40.7 | 59.5 | 59.8 | 53.8 |

When only the drawing thread is late, and the card is not, both clocks do the same: 56.2 and 56.3.

### Sprites without their empty edges

Smoke, fire and the reflections of lamps on a wet road are quads with a texture that is a spot in the middle and nothing around it. Nothing is alpha 0 for what is mixed by its
alpha, and black for what is added. The card works as long on such a pixel as on any other, 4.4 ns, so a screen full of them are 2.3 ms. Near a fire that were more than two screens.

There was a row for that since the first trace build, *Trim Sprites*, off and hardly ever of use: it cut a box around the alpha, only in textures whose alpha does not count in the picture, and only on the way for single draws. Now
(`platform/trace_sprites.h`), on by default:

* A texture gets its shapes when it is loaded: a box with its four corners cut off, in texels, with what the filter takes from the neighbours. Eight for its alpha and eight for its brightest
  channel, for the texels of at least 1, 2, 3, 4, 6, 8, 12 and 16. A sprite that fades away has a weak alpha at its corners, and a faint texel under it does less than half a step of 255. So the smaller shapes are for the faint sprites.
* A quad becomes this box or octagon, for a fan, a strip and two triangles, with the texture exactly where it was. Only where that saves 512 pixels or more.
* What is mixed writes its alpha into the picture, and smoke leaves a 0 there. Nobody reads that, see Black Sprites in 0.33; until now it kept the smoke of wheels from being cut.
* The launcher keeps the settings of the last start, and there this row was off. Files of older versions are still read, but not for this row.
* In the sky black clouds are left out like other black sprites, 0.2 screens full in all places at night.

Screens full of sprites per picture on the stand, without the sheets of the rain and the sky's colour, old / now:

| Scene | all pictures | the tenth with most of them | the fiftieth |
| --- | ---: | ---: | ---: |
| Little Haiti, stress test | 2.10 / 1.68 | 4.14 / 3.59 | 5.65 / 4.75 |
| Ocean Drive, stress test | 1.01 / 0.69 | 2.82 / 2.15 | 4.20 / 3.29 |
| Vice Beach, stress test | 1.13 / 0.76 | 2.03 / 1.30 | 2.28 / 1.58 |
| A motorbike with a spinning wheel | 2.11 / 1.11 | 4.54 / 2.09 | 5.21 / 2.28 |

With 2.3 ms for a screen full that would be 1 to 2 ms in the heavy places and 5 to 6 on the bike; it is an estimate. What stays in Little Haiti is a big soft cloud whose texture is nowhere empty,
2.3 of the 3.6. Nothing can be cut from it. Like the rain it could go into a small picture, but that would no longer be quite the same picture.

### A mistake in the PC build

The PC build replaces each division by a call of the PS2's, in the finished assembly (`pc/ps2div.sed`). On x86-64 a function that calls nobody may keep its variables below the stack pointer, where that call writes its
return address. 15 of the 786 functions with such a division did, among them `CCollision::ProcessSphereSphere`, `LineSphere`, `LineBox`, `LineTriangle` and `CCarCtrl::TestCollisionBetween2MovingRects`.
It was seen because the new code for the sprites was the sixteenth, and a fire became a wall of flames. `-mno-red-zone` forbids it. The Vita never had it, its rule moves the stack pointer.

### Checks

* The shapes: 400 textures at random against a search through all positions of the filter, every shape; the quads as fan, strip and triangles. Three mistakes made on purpose were found.
* Pictures of the PC build with and without the trimming, 640×448: Little Haiti 34 and Ocean Drive 34, all the same. The bike, 32 pictures: 99.49 % of the pixels are the same, 73 of 9 million are off by more than 2 of 255, the worst by 5. The pile
  of burning cars, 48 pictures: 99.04 %, 466 of 14 million by more than 2, the worst by 5. With a limit of a whole step instead of half a one it was 11: there up to ten flames lie over each other. With a mistake of five texels on one side the bike is off by up to 10 and the fire by 132.
  By day with an explosion, shots, radar and weapon, 58 pictures: 99.95 % the same, one pixel off by 3. Pause menu and map, 27 pictures: 11 pixels off by 1.
* The stress test under the emulator with the settings of the console, Little Haiti and Ocean Drive, against 0.34, trimming and the lean sprites (with the black clouds) off in both: 4396 pictures, 2,691,052 draws, the same.
  With all of it on the whole stress test runs through, 4898 pictures.
* The race detector, 40 pictures of burning cars, 37 million accesses: only the list of free packets, which is an atomic.
* All 42 tests of the tree.
* Not measured: anything on the console.

## 0.36

### What the soft cloud was

0.35 ended with "a big soft cloud whose texture is nowhere empty, 2.3 of the 3.6 screens full in Little Haiti", taken for smoke. It is no smoke. The smoke of the game and the low clouds of its sky have the same
texture, and those were the clouds: most of what was counted lies behind houses and is thrown away by the depth test. Of what can be seen half a screen full was left.

So everything that is mixed or added in the stress test was counted again, sprite by sprite, by its texture, its size and how many texels one pixel sees. What really fills the card:

| | Screens full | When |
| --- | ---: | --- |
| An explosion near the camera: up to seven flames, each as big as the whole screen, and three screens of smoke | up to 11 | a second at a time |
| Drops on the glass of the camera: 60 to 90 very dim spots, 11 of 255 | 0.3 to 0.4 | in every picture of the rain |
| Halos and reflections of lamps | 0.75 | every night |

### Flames, smoke and drops in the small picture

The texture of a flame has 32×32 texels. On the whole screen one of them is 30 pixels wide, and the card works through half a million pixels for it. Since 0.28 the sheets of the old rain go into a picture of 480×136, and the
filter adds that to the scene. Now soft sprites go there too (`softSprites`, page Packets, *Flames in a Small Picture*; `platform/trace_sprites.h`, *softKind* and *softArea*, and *HoldSoft* in `src/rw/gfx.cpp`):

* Only sprites that stand upright to the camera, in one colour, with no more than one texel for a pixel of the small picture, and from 1.5 % of the screen on. Nothing in such a texture is finer than the small picture can show.
  For additive ones that are as dim as the drops (12 of 255) 16 texels are still not to be seen, and a thousandth of the screen is enough.
* Lamps, sparks, the smoke of a wheel near the camera: too fine, they stay in the scene with all pixels.
* The depth of the scene is taken over as for the rain, so a house, a car or a person before the fire still covers it.
* What is mixed covers a part of the scene, and an addition cannot do that. The alpha of the small picture, which nobody used, says how much of the scene is still to be seen: it begins with 1, and each puff of smoke
  multiplies it with what it lets through. Two more programs of the filter and of the copy for the glow multiply the scene with it: about four instructions a pixel, only in pictures in which there is smoke.
* Without rain the small picture is not there, and its depth costs a store of the scene's. So it is made when the last picture had 0.7 screens full of such sprites, and until there are less than 0.35. The first picture of an explosion still has the old price.
* They lie over what the game draws after them: other sparks and halos. Added light does not care.

Screens full that go to the small picture, on the stand and after the trimming of 0.35, so what the card no longer draws at full size:

| Scene | all pictures | the tenth with most of them | the fiftieth | most |
| --- | ---: | ---: | ---: | ---: |
| Little Haiti, stress test | 0.50 | 0.58 | 0.67 | 1.6 |
| Ocean Drive, stress test | 0.64 | 0.85 | 1.75 | 2.6 |
| Vice Beach, stress test | 0.50 | 0.60 | 0.68 | 1.6 |
| Burning cars in the rain | 0.86 | | | 4.2 |

In the PC build's run of Little Haiti a car blew up right before the camera: 11 screens full. With 2.3 ms for a screen and an eighth of the pixels that is about 1 ms less for each picture in the rain, and for the worst
pictures 3 ms instead of 23. It is an estimate. The heavy spells of 61–66 and 143–151 s in the run of 0.34 are mostly the world itself, for them this is only the 1 ms.

### Checks

* The rule: 20,000 parallelograms at random in every form in which the game draws them, the area and the texels against a calculation of their own, and with one corner spoiled none is taken.
* The programs in Mesa's software card, with the texts of the port (`stand/effects/rain.cpp` of the other repository): 24 clouds and flames over each other behind and before a road, a car and a post, the whole way through the copy for the glow and the filter.
  Off by 0.1 of 255 on average, by more than 5 at 0.7 % of the values, all at the edges of things. Four mistakes made on purpose were found, and one that was none: taking over the depth wrote an alpha of 0, and the scene would have been black behind smoke.
* The console tests both programs at the start like the others. If one is wrong, smoke stays in the scene. (On the console 0.36 called this program wrong, and smoke did stay. The test was at fault, see 0.37.)
* The same calculated from pictures of the PC build, 640×448, from what lies behind, what is added and what shows through: the worst explosion in Little Haiti, 11 layers, is off by 2 of 255 at most; five pictures of explosions in Ocean Drive by 0.1
  on average and by 18 at most, by more than 8 at 0.01 % of the pixels. A person right before a wall of fire is worse: by more than 8 at 0.03 to 0.1 % of the pixels, up to 87, all along the outline. With two texels for a pixel it was 0.22 on average and up to 240, so the limit is one.
* Held until the end of the scene against the order of the game, at full size in both: Little Haiti, 70 pictures, 99.9996 % of the pixels are the same, off by 2 at most; Ocean Drive, 64 pictures, 99.989 %, by 10 at most.
* The commands of one picture with flames, smoke, rain and drops, read one by one from the emulator: target, blending, depth test and order are those of the test in Mesa.
* The stress test under the emulator, 2000 pictures in each place, and burning cars in the rain and in dry weather, 1500 each: all run through. With the switch off 101 pictures of the fire, 59,303 draws one by one, are those of 0.35; only the texts of the two filter programs are others.
* The race detector, 20 pictures of burning cars in the rain, 21.8 million accesses: only the list of free packets, which is an atomic.
* All 42 tests of the tree.
* Not measured: anything on the console.

## 0.37

### What the run of 0.36 said

The stress test on a console: 59.8 pictures a second in Little Haiti, 57.6 in Ocean Drive, 59.4 in Vice Beach. Seconds with less than 52 are left in two places, for two reasons that have nothing in common:

| Where | Pictures in the seconds | What was late |
| --- | --- | --- |
| Ocean Drive, 139–141 s and 151–157 s | 44, 45; 44, 54, 49, 43, 36, 51 | A heap of wrecks that still pushes itself: 7.5 ms of collisions in a tick instead of 1 to 2, a tick of about 35 ms. And the clock showed one picture of many ticks, although there was time for two |
| Vice Beach, 306–312 s and 316 s | 55, 41, 44, 50, 50, 48, 58 | The GPU alone: the camera stands in a bush |

And `log.txt` said `picture + smoke - limit: WRONG`.

### The test of the smoke program was wrong, not the program

The test at the start draws with the short program and compares with what it should be, worked out from pictures of the long one. The short one stops at white after it has added the small picture, which is right, and the test had left that out. So 0.36 put flames and light into the small picture, but everything
that mixes, smoke itself, was still drawn at full size. The test has the right formula now, and a test on the PC (`tests/start_pictures.cpp`) calculates what the program does with the numbers of the test at the start, for each
of the programs of that kind. 0.36 would have failed it.

### Room for two pictures

A tick has 33.3 ms and is shown with two pictures. In the heap of wrecks the game needed 35 ms for one, and the drawing thread 22 ms for its first picture and 7 ms for the second: time enough for both.

* But when the first picture is ready just for the end of its tick, nothing is left for a second one to show. So the drawing thread waited for the next tick, which came as late as this one, and so on for seconds: one picture a tick.
  Now two such ticks in a row are enough, and the next one begins as much later as its second picture needs, one refresh at the most (`roomyTicks`, page Tick, *Room for Two Pictures*). That is made up for slowly afterwards.
* The last millisecond of a tick, in which it is handed over, was in no number, so each tick looked quicker than it was. With the row on it is counted.
* In the model with the times of the run: the heavy spells of Ocean Drive 46.3 → 56.8 pictures a second, the worst second 36 → 48–51. Everywhere else the same.
* 500 random mixtures of tick, drawing and GPU times: 456 better, none worse by more than 0.3, at most 12 pictures a second more.
* The price: buttons are 3 to 4 ms older while it lasts.

### Leaves

Near a bush the card works on several layers of leaves for each pixel, and a leaf is the worst case for it. For a wall the chip sorts out what is hidden before it runs a program. A leaf has holes, only its program knows where, and so the program
runs for all of them, also for those behind other leaves. In the bush of the run 3.96 layers, 14 instructions each, 55 for every pixel.

**A shorter program** (`leafTest`, *Short Leaf Shaders*, page Leaves). Of the short world program leaves need the texture, the light, the fog and the test. Three ways to write that are tested at the start with the picture of the long one,
and the shortest that is right is taken: 9 to 10 instructions instead of 14 by the count of the compiler at home, the console's own may differ. `log.txt` says which.

**Leaves hide leaves** (`leafCores`, page Leaves). Most of a leaf is solid. So:

* In each texture of leaves up to 24 rectangles are looked for in which every texel is solid, on all levels of detail that are used near the camera (`src/rw/leafcores.h`).
* The triangles of the plant are cut to those rectangles. What comes out has no holes: it is drawn like a wall, before the plant, with the same colours.
* Now the chip throws away by itself what lies behind it, and the plant as well where the middles already are. Its program is only left with the edges.
* Only for plants whose box covers 4 % of the picture or more. The others are small, there is nothing to win.
* The middles lie 1/2048 of their distance nearer, some millimetres, or both would fight for the same depth.

| Instructions for a pixel, with the 24 rectangles that were found | In the bush |
| --- | ---: |
| 0.36 | 18 to 55 |
| With the middles | 10 to 11 |
| With the middles and the short program | 8.5 to 9.3 |

That is 9 ms of the card for this bush before, and 1.5 to 2 ms after it, by estimate. The model of the clock gives 52.5 → 59.7 pictures a second there when the card needs 30 % less.

Two mistakes of the first version were found on the way. Plants that stand still are part of the shared pages of the city and are drawn together with their neighbours, but only plants that are drawn alone got middles. And on
the Vita most textures of leaves are made by the thread of the game at the moment they are needed, where nobody had looked for rectangles. Now only the alpha of such a texture is kept, 16 KB, and the search runs when a plant with it is large on the screen
for the first time, at most one in a tick: 1.03 million ARM instructions for 128×128, two to four milliseconds, once.

### Checks

* The middles against the plant, 400 textures at random: no texel in them below the limit of the test, and no corner outside of its triangle.
* Pictures of the PC build with and without the middles, 640×448: in the bush, where they cover 73 % of the picture, 8 to 11 thousand of 286,720 points are off by 1 of 255, at most 5 by more than 2, by 26 at most, all at the edges of leaves. The same
  bush drawn alone instead of from a page: at most 14 points by more than 2. Three other places, 56 pictures: at most 24 points by more than 2. Left out on purpose the plants change the whole picture, so the comparison does see them.
* The emulator, one picture in the bush: 748 draws with the switch off, 752 with it. Without the three new switches the draws are those of 0.36, 748 in the bush and 766 in Ocean Drive, only the programs have other texts.
* The stress test under the emulator, 2000 pictures in each of the three places, all switches on: all run through. So do two rides, 3000 and 2600 pictures.
* The race detector, 20 pictures in the bush, 17.0 million accesses: only the list of free packets, which is an atomic.
* All 42 tests of the tree, three of them new or longer: leaves, the pictures of the start, and the pages of the city with their middles.
* Not measured: anything on the console.

## 0.38

0.37 showed the vitaGL logo, then a black screen, and died. Two core dumps of a console say the same, but for the clocks in them:

* The thread that owns vitaGL stops in `sceGxmDrawPrecomputed`, called by `glClear` for a picture of 640 × 448. That is the first one of the game after the tests at the start.
* Its first argument, the GXM context, is `0xBF800000`, which is -1.0: the first corner of a clear. vitaGL asks GXM for room for the uniforms, does not look at the answer, and writes to where the
  pointer shows. GXM had refused, and the pointer still had an old value from the stack: the address of vitaGL's variable with the context.
* GXM refuses that outside of a scene, and no scene begins without a render target.

### Who took the render targets

Each test at the start made a picture of its own to draw into. vitaGL keeps the render target of a deleted one for some swaps, and there is no swap before the tests are over.
A program has room for 48 (vitaGL's own list has 47 and the display's). The short programs for leaves of 0.37 brought more tests with them.

The emulated GXM of the stand never counted render targets, so all of this ran there. It counts them now:

| | Render targets at once at the start |
| --- | --- |
| 0.36, or 0.37 without *Short Leaf Shaders* | 36 to 39 |
| 0.37 | 48, then refused |
| 0.38 | 8 to 11 |

The refusal is seen on the stand, the last step of the crash in the dumps. That the one is the cause of the other is a conclusion, no log of such a start was there to read.

### What is different

* All tests draw into the same three pictures, which are cleared for each of them and gone after the last one. `tests/start_tests.py` refuses a test that makes its own.
* vitaGL has a patch for what GXM refuses ([patch](toolchain/vitagl-safety.patch)), see the [list of the patches](toolchain/README.md). With it even the tests of 0.37 get through the start: one refusal, then the old
  render targets go, and there is room.
* `errors.txt` has the first 16 refusals, as `vita: the card: no render target … (0x805B0002)`.
* `ux0:data/reVCS/errors.txt` is one file for all runs. It has what the `errors.txt` of each run has, and the next run writes behind it. A refusal is on the memory card before the program goes on.

On the stand the game goes on when every fortieth scene fails, those of the display among them, and when there are six render targets for everything. What is missing then is a pass in a picture.

## 0.39

### What the runs of 0.38 said

It starts, nothing was refused by the card, and no program failed its test. The stress test on a console: 57.5 pictures a second in Little Haiti, 59.8 in Ocean Drive, 59.4 in Vice Beach, no picture longer than 43.6 ms.
Two things were left: lights seen through walls, and palms over the whole screen.

### Lights through walls

A light on a wet road has a stretched reflection, a light that moves has a trail behind it. Both are added to the picture, and neither looked at the depth.

| | Why it showed through walls |
| --- | --- |
| Reflections, since 0.36 | Everything soft that is added without a test of the depth went into the small picture, which is added at the very end, over everything |
| Reflections, on the PC as well | The parts of the city are joined by their textures. A wall with a texture that was used before came before the reflections, not behind them |
| Trails | As in the game: it looks every two seconds whether the light can be seen, and the trail stays until then |

The game draws the reflections after the roads and before the walls, so walls cover them. Nothing keeps that order any more, so they have a depth now: each corner of a reflection that of the road below the light, each
piece of a trail that of the light at its moment, half a metre nearer so that it does not end in its own car.

A road is not flat. With the height below the light alone, reflections ended where the road rises towards the camera, at a kerb already. So the road is looked at between the light and the camera as well, every 16 ticks as
below the light, in three to eight places at most six metres apart, each from a metre above the one before: what is higher is a wall. The reflection lies on a slope that no more than a kerb of them
is above, and a quarter of a metre higher.

### Palms

An alley full of palms, at night in the rain: 46 to 55 pictures a second, 20 to 21 ms of the card for each of them. 12.3 ms of pixels and 6.7 ms of vertices in the pass of the world, against 4.9 and 3.3 ms on a street without palms.

* 34 % of a palm's texture is neither solid nor empty, so palms keep the two passes of the game: the solid pixels with depth, then the edges, blended. Bushes and fences have up to 25 % and are drawn once, as in reVCS from its beginning.
* 53 % of the texture is empty, and the card runs its program there as well, in both passes.
* The solid middles of 0.37 are for plants whose leaves hide each other. A palm hardly has any of that: its leaves cover 0.07 to 0.57 of its box, those of a bush 1.2 to 2.2. Here the middles were 7,600 to 11,000 more triangles that hid next to nothing.

**Cut Palm Leaves** (`cutLeaves`, page Leaves):

* In each texture of a plant the fields of a 64 × 64 grid that have something in them are marked, for each of the limits of the tests, on the two levels of detail that are used near the camera.
* Each triangle of a large plant is cut from eight directions to the marked fields it touches. Empty ones are gone. The corners in between have their place, colour and texture where they had them.
* The second pass draws only what is strictly nearer than the first one. Before, it was blended over each solid pixel once more, where it changes nothing.
* What a plant gets is measured once for each of its parts: how often its triangles cover its box. From 1.0 on the middles of 0.37, below that the cut. Flat things with such textures, signs and lines on the road, get neither.
* *Large* is the area of the leaves now and no longer the box: the palms of a whole street are one model of a hundred metres.
* The textures are searched by the background thread, the triangles cut by the thread of the game, one part of a plant in a tick.

Counted on the PC from what the game drew, for the plants alone, 640 × 448, with the instructions of the short programs:

| Place | Instructions for a pixel of the picture | Triangles of the middles |
| --- | --- | --- |
| The alley, three places | 26.8 → 16.5, 20.3 → 16.7, 9.0 → 6.7 | 11,110 → 1,088, 7,658 → 0, 8,700 → 0; the cut plants have about 1,500 |
| In a bush | 10.2 → 10.2, its middles stay | |

To cut the largest plant of the alley, 180 triangles, took 2.4 ms on a PC at first, which would be a jerk of some 40 ms on the console. Now 0.4 to 0.6 ms, once, and never two plants in a tick.

### Checks

* A reflection on a road behind a wall, and headlights of traffic behind a car and a wall: gone where something is before them. On the open road they stay, from flat ground as well as
  from a car that stands on grass beside a higher road: of 286,720 points at most 213 are off by more than 32 of 255 there. At four distances the depth of the road is that of the projection.
* The cut, 400 textures at random with two triangles each, mirrored, turned and repeated: 828,649 points that pass the test, all of them still drawn, with the texture, colour and place of before. Six mistakes put in on purpose are found.
* Pictures with and without the cut in three places of the alley: of 286,720 points 300 to 650 are off by more than 2 of 255 and up to 15 by more than 32, all at edges of leaves. Nearly all of that is there as well when the same triangles are drawn
  uncut: a plant that is drawn alone instead of from a page is off by some hundredths of a pixel.
* The emulator: 1500 pictures of the stress test in Little Haiti, 1000 in Ocean Drive, in Vice Beach, in the alley and in the bush run through, and the card refuses nothing.
* All 42 tests of the tree.
* Not measured: anything on the console.

## 0.40

### The films at the start

reVCS has no films: `PlayMovie` of the game did nothing, its films are MPEG-2 for the decoder chip of the PS2. Here `src/skel/film` plays them, and it is small enough to have no library:

| | |
| --- | --- |
| `Mpeg2.cpp` | The video of the PS2's `.PSS`: main profile, frame pictures, 4:2:0, I, P and B |
| `H264.cpp` | That of the PSP's `.PMF`: CABAC, frame pictures, one slice, no B, intra 4 × 4 and 16 × 16, the filter |
| `Units.cpp` | Cuts a stream into what the two take |
| `Film.cpp` | The streams in the file, the sound, the clock, the place on the screen |

One thread on core 1 decodes up to four pictures ahead and keeps half a second of sound; the thread of the sound device takes that; the thread of the game shows the picture whose time has come. The clock is that of the sound, followed slowly
(1/256 of the difference with each piece): the device takes pieces of 1024 samples in uneven steps, and with its steps as they come 5 of the 321 pictures of the logos were late.

**What of the titles on a wide screen.** The film of the PS2 is 512 × 448 for a 4:3 screen, that of the PSP 480 × 272 for a wide one. The one of the PS2 is not the worse of the two: no blocks, slightly more points, the same cut.
Its background is black, and its scenes change through black, so each of the scenes has its own 16:9 window, found once from what is drawn in it (`gScenes`). Nothing that is drawn is cut off but the edges of a white flash in four
pictures. The one of the PSP needs no such help, so it is taken when it is there. Its picture n is n × 1001 / 30000 s + 20 ms of the PS2's sound: the cuts of both films lie on each other then.

### The pictures of loading

They are 4:3. 117 of 960 points are free on either side now, for edges that anyone may draw (`src/fakersl/LoadingEdges.cpp`). Since 0.50 all twelve are drawn and packed: 117 points each, up to the border of the picture, which is drawn over their one pixel more for the filter. The bar stays where it was in the picture.

### Checks

* Each of the disc's two films and that of the PSP against the pictures of ffmpeg: H.264 to the last bit, 2521 pictures; MPEG-2 within the rounding of its transform, 2848. The same on ARM.
* Both played to the end in real time on a PC: 0 pictures left out, at most 55 ms between two, the sound never missing. What was recorded of it is that of the disc, sample for sample.
* Films that are empty, cut short, missing or full of errors end early or not at all start, and the game goes on. 364 damaged streams with the sanitizers of GCC: one endless loop and one read beyond the data, both mended.
  `vita/tests/film.py` does that with two small clips of ffmpeg's test picture.
* The program for the Vita under the emulator plays both films.
* The game behind them: in two scenes the state and all pictures are those of 0.39.
* Not measured: what a picture costs on the console. From the instructions about 15 to 20 of the 33 ms on core 1. The line `film` in `errors.txt` of the run says it.

## 0.41

### The quick camera

Found by eye on the console: NEW, FAST feels like lost frames while the overlay stays at 60. It was right. A picture reads the stick itself and turns beyond the camera of its tick (0.26), but not without limit: the game has left out what its own
camera does not see, and only a margin of that angle is there. The margin was 0.03 rad at rest and 0.06 while the camera turns, enough for NEW. NEW, FAST has filters of twice the rate, and when the stick goes to the other side a picture wants up to
0.1. Then it stood still at the limit, and when its next tick came, it was at the right place again, in one step. Turns of pictures one after the other in such a place, in degrees: 0.86, 0.00, 5.89, 2.25.

* **More room**: 0.12 rad at rest and 0.24 while it turns. What the margin costs, in draws of a picture on the stand:

  | Margin | 0.03 | 0.06 | 0.09 | 0.12 | 0.20 |
  | --- | --- | --- | --- | --- | --- |
  | Ocean Drive, stress test | 422.2 | 422.7 | 424.5 | 424.5 | 424.6 |
  | Little Haiti | 104.3 | 104.3 | 104.3 | 104.3 | |

* **No step back**: what a picture could not show is kept and goes away over 40 ms (`sLookLag`), instead of at once with the next tick.
* The distance to a wall behind the player is looked for at 0.06 rad to either side and goes on from there the way a wall is met by a turning line, but not below half of the way: a post there is no wall.

On the stand in real time with a hand on the stick, 64 s each, before and after. *Uneven* is the difference between a step and the mean of its two neighbours, in degrees.

| | most in a refresh | uneven, mean | uneven, 1 of 20 | uneven, most | held back at the limit |
| --- | --- | --- | --- | --- | --- |
| NEW, FAST on foot | 5.89 → 5.28 | 0.067 → 0.055 | 0.25 → 0.22 | 4.77 → 3.33 | 0.7% → 0.4% |
| NEW, FAST running | 5.70 → 4.53 | 0.069 → 0.050 | 0.26 → 0.20 | 2.91 → 2.84 | 0.5% → 0.2% |
| NEW, FAST in a car | 4.40 → 6.90 | 0.060 → 0.055 | 0.17 → 0.19 | 1.67 → 4.35 | 0.1% → 0.2% |
| NEW on foot | 5.19 → 4.72 | 0.053 → 0.032 | 0.23 → 0.10 | 3.31 → 2.36 | 0.2% → 0 |

The limit makes none of the worst steps any more. They are pictures that reached the screen one refresh late (4 to 8% on the stand, which shares its cores with its own model of the console): half a step, then a double one. The 6.90 of the car is one of them.

`log.txt` has a line `camera:` for that now, every ten seconds in which the stick turned the camera.

### Checks

* `late_camera`: the quick and the normal camera, on foot and in a car, pictures 39, 62 and 85 ms after their tick, a stick torn from one side to the other at any moment: no step is more than 1.1 of the steady ones, and what is shown, plus what is kept, is what the game will do.
* Little Haiti by the virtual clock against 0.40: with the original camera all pictures and states are the same. With NEW all pictures are the same, and the state differs in one model that was asked for a second earlier.
* Missions, fire and damage in 30 and unlocked: `FPS_FIXES.md`.
* Not seen on a console yet.

## 0.42

### Aiming over the shoulder

An option (SETTING_AIMING, `VCS_AIMING`, pause menu: CONTROLS, AIMING), off by default: with 0 nothing of it runs and the game is the same, pictures and states. `src/extras/ModernAim.cpp` has the sight and the way he walks, `aimassist.h` the help, `AimPose.cpp` the body.

* **The view is the sight.** Beta and alpha belong to the aiming, the camera of the PS2 for its free sight (`Process_AimWeapon`) only follows them, and the point he aims at is where the line through the middle of the picture ends, 60 m away at most.
  Bullets, pellets and the flame go to that point, as they go to the lock otherwise. The pictures between two ticks turn the view themselves, like the new camera (0.26): `ReplayLook`. The stick rests in 24 of 127 and not in 42 meanwhile, and its
  speed is that of the camera behind him times the angle of view.
* **The help** follows what the later games of the series do, and what has been written about such helps: the sight is brought to him with a time constant of 60 ms, 0.4 s at most; on him it takes over his whole motion; near him the stick has 55% of its speed;
  after he was reached a stick that is still pushed towards him has a tenth of it for 0.16 s, so that nobody runs past him. It lets go as soon as the stick has left him, and there is nothing that pulls back. Whoever is seen first is the one the lock of
  the PS2 would rank first among those within reach of the view, an attacker before others, and only if no wall is between them.
* **The legs.** With a gun in two hands the animations for shooting are for the whole body, and his feet stand still, which is why he cannot walk while he aims on the PS2. The bones below the chest (the root, the hips and the spine, on which the legs hang, too) now take
  the walk, the chest and the arms the shot. What the hips turn is taken off the chest again, so the gun does not sway. To the side and backwards he walks with animations the game has for him, for the rocket launcher; between the four directions the legs
  turn by up to 70 degrees against the chest. Where one walk takes the place of another, the difference of the two poses goes away within 0.2 s instead of at once. Only his body goes this way, and only while he aims.

## 0.43

### Codes, the radar, and the finished decompilation

* **Codes** (`src/extras/CheatPresses.cpp`, `cheatpresses.h`). `CPad::DoCheats` looks at the buttons once per tick, 33 ms. Two presses within a tick were one or came in the order of the table of buttons. `sceCtrlPeekBufferPositive` keeps the last 64 states, one
  per 1/60 s: each press is taken from there once, by its time stamp. Without time stamps (30 calls in which they stand still) the way of the game comes back.
* **Between two ticks**: the map of the radar and its blips are turned to the camera of the picture (`ReplayRadar`, `ReplayRadarTile`); a wheel that is stretched along its axle and tilted is taken apart into stretch and rotation before it is mixed; a thing drawn with another model than
  in the last tick goes on from where that one was; the band at the horizon takes the camera of the picture.
* **The comparison.** Our base and the finished source were built with one compiler, and the machine code of 8772 functions compared: 8537 are the same byte for byte, 50 up to registers and order, 185 were read by hand. Nearly all of those say the same thing
  in other words. Taken over: `CGarages::Init` (bombs), `CPhysical::ApplyMoveSpeed` (a speed that is not a number), `ProcessMissionAudioSlot` (one tick).

### Checks

* `cheat_presses`: 2000 random codes, typed as quickly as the pad can tell them apart: 0 wrong. Looking once per tick gets 1922 of them wrong. In the game on the PC all codes work in the layouts A, B and C.
* The radar while the camera turns, change per picture: 9.3 and 1.7 in turn before, 6.1 and 6.0 now.
* With one picture per tick all pictures are those of 0.42, and the states of the game are the same.
* Not seen on a console yet.

## 0.44

### A save after each mission that was passed

* **When.** One function of the main script executes `REGISTER_MISSION_PASSED`, and the 59 missions of the story call it. A save holds no running script, only the variables that the script marks, so what counts is that these are settled: after a mission the
  script `STORYSC` takes some seconds to go on to the next contact or chapter. `AutoSave.cpp` waits until that script stands at one of its two waits where it has nothing to do, no mission runs, and the player has been free and outside for 90 ticks.
* **What.** The variables that the script fills in a safehouse (weapons, ammunition, armour, money, place, heading) are filled for the place where he stands, `GenericSave` writes into memory instead of a file, and the variables get their old values back.
  The buttons are not read anew afterwards, as the menu for saving does: a press would be lost.
* **Where.** A ninth slot (`MAX_SLOTS`), which two of the three lists of the menu show (`AddAutoSaveSlot` in `MenuRows.cpp`). A thread below all others looks at the directory, writes `NAME.new`, and then the names change as for a save of the player. Meanwhile a
  floppy disk of nine rectangles stands in the corner of the HUD.
* **Checks.** `vita/tests/auto_save.cpp`: 400 random sets of saves, a full card, each moment at which the power can go. In the game on the PC: two missions passed, on foot and on a bike, saved and loaded: place, weapon, 99 rounds, money and the next
  contact are right; eight saves of the player stay as they were, the ninth is loaded and deleted in the menu; on a card that never had a save the directory is made; nothing is saved while the next mission runs. With the switch off the states of the game are those of 0.43.
* Not seen on a console yet. `log.txt` says how long the save took (`auto save: made in ... ms`; 0.1 on the PC).

## 0.45

### What the PS2 version got wrong

Both versions were laid side by side: the tables of the resource image of both discs (vehicles, weapons, people, traffic, weather), the samples, and the code of the PSP's sound functions against the source here. The code is `src/extras/GameFixes.cpp`.

* **Same.** Handling, bikes, boats, planes and their damage, weapons with their ranges, damage and rates, statistics of people, lists of the traffic, sounds of horns and sirens. That planes blow up more easily on the PS2 is not in the numbers and not in
  `CAirplane::VehicleDamage`, which has the same limits on both.
* **Sample rates.** 21 samples in the banks 13, 14, 16, 17, 20, 25, 30 and 35 last as long as on the PSP but have fewer values a second (18000 and not 22050, 16000 and not 22050, 22050 and not 31988 ...). The code gives every channel its speed in values a
  second, and those numbers were not changed: the chain saw is played at 27000, exactly the rate of its sample on the PSP, while that of the PS2 has 22050. `FixedRate` corrects it in `cSampleManager::SetChannelFrequency`.
* **Sample numbers.** The PS2 dropped 56 samples and counted anew. Five places got the neighbour of the right one: the idling engine of bank 14 (55, 78: those of the Blista; 56, 79), the plane of the player (81, a car; 77), the stubby shotgun (263, the
  SPAS 12; 256), grenades and rockets (137, a car that blows up; 138), thunder far away (the same two). The right samples are on the disc.
* **Not on the disc**, so silent here: planes that fly over the city, the horn of the bicycle, some machines at fixed places.

| Started in the same test | PS2 | Corrected |
|---|---|---|
| Taxi, its loud sample | 28367 | 23156 |
| Angel | 28133 | 22965 |
| Hunter | 19501 | 13442 |
| Perennial, idling | sample 55 | sample 56 |

### Mistakes of the game itself (`enginefixes`)

* `CCarCtrl`: the camera's forward vector below -0.9 stood for the camera above the street of GTA III. Who looked down lost all cars beyond 70 m, and new ones came at the rim. Only the two modes of that camera count now.
* `CheckTraffic`: every four seconds the counters of cars against the cars in the pool. `log.txt` says when they differ, and once a minute how many cars of each kind there are and how much memory the game has left: below 100 KB neither cars nor people are made.
* `CWeather::Update`: the fog asked the old weather twice. `CTheZones`: the number of cars went the wrong way between day and night. `CPathFind::GenerateCarCreationCoors`: a distance stayed a root for the next link. `CPlayerTargets`: the farthest target came one
  place too early. `CPhysical::ApplyCollision`: the friction of B was given to A.
* Left as they are: police that never takes roads closed for traffic, and the models of the empire's sites that are not asked for in order. The first would change how hard a chase is, the second does nothing here.

### Checks

* With the three new settings off the states of the game are those of 0.44, byte for byte, over 1500 pictures.
* Looking straight down in the same test: of five cars beyond 70 m the PS2's rule takes two away within half a second, now all five stay until they are as far as any other car that goes.
* *LESS RAIN* turns 13 hours of rain and 23 of clouds into 2 and 9, the numbers of the list of the PSP. The list itself stays the one of the disc.
* Four runs with all corrections, two fights in a street and two rides, 2500 to 4300 pictures each: no difference between the counters and the cars, 21 MB of the game's memory free all the time.
* Not heard on a console yet.

## 0.46

No change of speed meant: content that was cut, and the sounds of the PSP version if its files are there.

* The chip of the PS2 has 2 MB for samples and the sound library fills them. With the files of the PSP the memory of our chip is 512 KB larger and holds the larger engine bank, the longer lines of the missions and four small sounds. Without them it is
  2 MB as before and no file is opened.
* `GAME.DTZ` is unpacked once at the start, in pieces of a few KB, only to find the table of 7779 samples in it: it begins with the entries of the first bank of the PS2's list. Nothing of it stays but 91 KB.
* Of 1752 lines of missions 35 are longer on the PSP, by 0.56 s on average and 0.89 s at most. All of them end at 6.2 s on the PS2, two thirds of a slot of its memory.
* Samples with numbers of 8000 and more are ours. The sound manager threw them away in two places because they lie behind its table; that was found only by playing them in the game.
* Looked for and not found in either version: models of weapons, vehicles or people that only the PSP has. The disc of the PS2 has all 110 vehicles. Model 268 is a finished car without anybody who makes it, 260 (news helicopter), 279 and 242 are in the
  same place; 242 has no collision data and cannot be driven.
* Not heard on a console yet.

## 0.47

One fix and no change of speed: `CVehicleModelInfo::SetVehicleColour` puts the paint on once after each load of a model, also if the colour is the one it had last. Found with a picture of FBI Ranchers that were white although all of them had the colour
0 0 0 in the pool: the materials still had the 255 255 255 of the file.

## 0.48

No change of speed meant, except for tear gas.

* **The look of the PSP version** (`src/extras/PspLook.cpp`), compared with the PSP game itself from the same fixed camera at the same hour and weather (`eye` in `src/skel/TestScript.cpp`):
  * The table of sky, light and fog (0x2B00 bytes of `GAME.DTZ`, without the glow tables of the PS2) and the colour of two particle systems. The other 73 systems are equal in both versions.
  * The final picture is multiplied by the colour of the hour and not added to; no glow, no softening. The passes of the glow are still issued, with a limit that leaves nothing, because the rain and the soft smoke go to their small picture with them. So the cost is that of the PS2's look.
  * The second colour of the city's vertices counts twice as much as on the PS2, and **red and blue of the first one are exchanged**: a mistake of the PSP version that is in its command list (colour `EFEAA3` for an ambient light of 239, 235, 164). Without both the ground was off by 20 to 55 steps of 255; with them most surfaces are within 10.
  * The sun's corona is 25 and not 20 units large.
  * Not done: the wet streets of the PSP.
* Models and textures were compared and not taken: 437 of 439 city models have the same parts, people and cars the same numbers of vertices within a few percent; of 2915 textures 27 differ to the eye, 227 are larger on the PS2 and 7 on the PSP.
* **A line through a house** (`CCollision::TestLineOfSight`): of a model whose triangles come in several runs only the first run whose box the line meets was looked at. The glare of the sun came through walls, and so did the eyes of people. The PSP version goes on with the other runs. Part of `enginefixes`.
* **Tear gas**: three puffs a tick, 270 at a time, are one in every other tick now, 58 at a time and denser.
* The second rain of 0.27 is gone.

## 0.53

A fault of the work on passes of 0.26, no change of speed meant.

* `LeanDepth` lets the card write the depth of a picture only if it comes back to it and looks at it. With `OwnMirror` the reflection of the cars is drawn before everything else, so the large picture is not left for it. But `gReflected` was true from the
  start then, and the rule took that for "the card is back from the reflection already, nothing follows". With a boat in view something does follow: `MarkAlpha` copies the picture and makes a stencil of its alpha before the water is drawn. What came after
  that found the depth of an older picture. Only in the first of the two pictures of a tick, so at 60 it was there and gone 30 times a second.
* The reflection itself is kept in the same way now when the card leaves it in the middle (128 x 128, only then).
* Found with the PC build: it exchanges the depth buffers of a surface when the console would not write one (`ConsoleDepth`). With the old rule 299 scenes of a run beside a boat read a depth that nobody had kept, with the new one none, and the pictures are
  those of a card that loses nothing: equal, or 50 pixels of 286720 by one step of 255. None in Haiti, on a ride and at the pier at night either.
* The cost: the first picture of a tick writes its depth like the second when a boat is near, and only then.

## 0.54

The camera in a ride, from run 0024 (0.52, 76 to 256 s, 59.8 FPS): 31 pictures of 10747 stood for two refreshes, one in six seconds, and two refreshes later the game made up for it with a step twice as long. Nothing else was uneven: between the others the
way of the camera changes by 0.03 percent in the median.

* Each time the thread that draws had waited for the tick, 18 to 28 ms and not 10, and the game had slept 20 ms before it began that tick. `BeginLate` leaves room for the longest tick lately, but that room went away by 0.4 ms a tick. Now it is the longest of the
  last 128 to 160 ticks, still at most 12 ms more than usual. Replayed over the recorded ticks: 73 late before (31 by more than 4 ms), 17 now (3), begun 5 ms earlier on average. In `timing.cpp` a ride has a test of its own.
* Some of the long ticks were `CityLeaves`: 11.3, 11.4, 14, 14, 18 and 19.2 ms. Both halves of it, `FindLeafFields` and `CutToLeaves`, go on in the next tick now after 96 lines or 48 triangles, and only one of them in a tick. The result is the same to the bit
  (`leaf_cores.cpp`), up to 0.4 s later for a large plant.
* On the PC, three places: 17 plants cut in pieces and at once by the old way, all 17 the same, two of them worth a mesh. The console has not run any of this yet.

## 0.55

Saves. The card of the player held `1 Soldier` and `9 AUTO Soldier`, both whole, and the list for loading was empty.

* `PopulateSlotInfo` looks at the entries 5 to 14 of the directory. On the PS2 the first five are `.`, `..`, the file with the name of the game, `icon.sys` and the icon. `readdir` of the Vita has no `.` and `..`, so the saves began with the entry 3 and the first two were never looked at.
  The time of `icon.sys` shows the same: the game makes it anew when no other slot is in use, and it did so at the second save.
* That was worse than an empty list: saving again into a slot that is not seen leaves the old file beside the new one, and deleting the only slot that is seen deletes the whole directory. `sceMcGetDir` gives `.` and `..` by itself now, shows the newer one of two files in one slot, and both go when the slot is
  written or deleted.
* The start of the game loads the newest save, as on the PS2. With one or two saves that did not happen here either.
* Auto save: variable 171 is the safehouse in which the player is, 172 the building of his empire, and the script finds the way back into both after loading. So they are allowed when the area fits; before, both had to be -1, which is outside.
* **Checks.** `auto_save.cpp`: all 512 sets of slots, with and without the two names; two files in one slot. On the PC with the card of the player: both saves in the list; saved in the barracks, loaded from the slot 9: place, weapon, 99 rounds, money, the next contact, and out of the door. Not tried: a building
  of the empire, and the console.

## 0.56

* **Crash at PS2 GRAPHICS.** From the dump: `cMenu::Draw` with `m_nPage` -1. `MakeOwnPage` copies its title line from the row SCREEN POSITION, which is not in the page any more since 0.52, so it made no page, and `OpenPage` of the game forgets the old page before it has found the new one. The line comes from the row that leads to the page now, and a page that does not exist leaves the old one open.
* **Taps** (`TouchTaps.cpp`). The platform hands over the state of the glass once for each refresh; a tap is one finger for at most 20 refreshes that moves less than 3 % of the width. It counts for one tick. The places follow HUD SIZE. Not while the menu is open, in cutscenes, or without the HUD.
* **HUD SIZE.** One factor in `FitLayout`: every group grows from the corner it belongs to, subtitles and help keep clear of the radar. Sights, the pictures of the scripts and the marks in the world are as they were.
* **GLOW.** The strength is the factor of the last blending, so every step costs the same as 100 %; rain and smoke go through the same pass, so no step but OFF goes down to zero.
* **Litter.** Both versions have the same 32 sheets, 4 draws and 128 triangle corners at most. On the PS2 the ambient light colours them and they cover 78 %; on the PSP (0x08A9100C) they are white and cover 39 %. OFF also skips the search for the ground, one line down in every tick.
* **Texts.** 22 entries of the GXT files name the PlayStation 2, MEMORY CARD slot 1 or the controller while the game saves, loads, deletes or looks. They come from `VitaTexts.cpp` in five languages. None of them is a picture.
* **Checks.** On the PC with the rows of the Vita: all pages of ours opened one after the other; the HUD at 60, 80, 100 and 120 %; taps on the weapon, on the middle and on the radar; the glow from off to 150 % at noon (mean of the picture 108, 111, 113, 115, 117, 120); the litter in its three ways by day and by night. `power_arm.py` runs the code of the Vita, in both builds: a short tap and one of 20 refreshes arrive at the right place, a thumb that lies there, a swipe and two fingers do not. The glass itself has not been tried on the console yet.

## 0.57

* **55 pictures beside boats.** Run of 0.52, 285 to 325 s, at two piers: 52.7 to 55.9 a second, the card 17.1 ms a picture (p50) where it had 7.2 to 8.9 a little farther away. World was 1.9 scenes instead of 1.0, 15 to 16 ms in place of about 7, and there
  were 1.3 to 1.4 copies, 3.7 to 4.1 ms. The game keeps the water out of a boat with the alpha of the picture: it sets all of it, draws the inside of each boat with alpha 0 and nothing else, then the water only where the alpha is set. The card cannot test
  the alpha of the picture, so `MarkAlpha` copied the picture and made a stencil of the copy. For that the card has to leave the large picture in the middle, with its depth, and to come back.
* Now the insides go **straight into the stencil** (`HullsToStencil` in `gfx.cpp`). They are draws that change the alpha alone and take it away all over, and the alpha before them is known: the same everywhere, or what the stencil has already. So the stencil is
  cleared, and where such a draw is not hidden it gets a 1, which means "no water" (`stencilNone`). No copy, no second scene, and the alpha itself is never written. Everything else that asks for the alpha of the picture goes the old way.
* `TickNeeds` knows it (`follows`): a boat is no reason any more to expect a copy, and water behind a boat needs the stencil, which is a part of the depth, when the card comes back to the picture.
* **Checks.** On the PC, each against the old way: in a boat (280 copies before, none now), the police boat from above, the yacht of the first mission, the evening at the pier; with the vertices on the card and with the scenes of the Vita (`VCS_LEANDEPTH=1`).
  No pixel differs. With the insides made three times as wide there is a hole in the water around the boat, the same one both ways, and none when the stencil is left alone. `depth_scenes.py` plays 20,000 ticks both ways. `VCS_HULLS=0`: the old way on the PC; on the
  Vita it belongs to the switch LEAN DEPTH.
* Not measured on the console yet. By the times of the passes the card should need 10 to 11 ms there.
* **The camera in the runs of 0.52 and 0.55.** In the ride of 0.52 (76 to 256 s) 32 pictures stood for two refreshes, one in 5.6 s; that is what 0.54 is about. The run of 0.55 has no ride: between 25 and 300 s four pictures, two of them where a cutscene begins, and one of 63 ms at 232 s, 49 of them in a call of the sound; the sampler stood still for 26 ms there too, the cause is not known.
  From the pad to the screen 54 ms in both, 84 to 89 beside the boats. What is left is the game's own way with walls: when something comes between the camera and the player the camera is before it one tick later, and as quickly back. In the ride four times, by 1.8 to 4.5 m.
