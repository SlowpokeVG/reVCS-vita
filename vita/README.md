# reVCS on the PS Vita (0.57-trace, 1.0.6)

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
| `sce_sys/` | VPK icon, picture of the start and LiveArea resources, generated with ChatGPT |
| `loading/` | The sides of the twelve pictures of loading, guessed and drawn on to 16:9 with Claude and PhotoCraft (`loading_edges.py --sides`). Nothing of the original is in them |
| `toolchain/` | Pinned SDK, vitaGL and zlib setup |
| `build.py` | ARM compilation, PS2 float transformations and VPK packaging |
| `tests/` | Host checks and executable ARM regressions |
| `VERSION`, `APP_VERSION` | Version of the trace build and its package upgrade version |
| `RELEASE_VERSION`, `RELEASE_APP_VERSION` | The same for the build for playing |
| `release/` | Text and pictures of the release |
| `trace_report.py` | Offline analysis and comparisons of trace runs |

## The build for playing and the one for measuring

The same source gives two apps, which can be installed side by side and share `ux0:data/reVCS` (disc, saves, settings):

| | `bash vita/build.sh release` | `bash vita/build.sh` |
|---|---|---|
| Version from | `RELEASE_VERSION`, `RELEASE_APP_VERSION` | `VERSION`, `APP_VERSION`; ends in `-trace` |
| App | reVCS, `REVCS0001` | reVCS TRACE, `REVCS0002` |
| Defined | `REVCS_TRACE` (everything made for speed) and `REVCS_RELEASE` | `REVCS_TRACE` |
| Starts with | the game | the launcher |
| Switches of the launcher | compiled in with the launcher's defaults, `platform/release_vita.cpp` compares the two lists | can be changed |
| Recorder, HUD, tests, counters | not in it | in it |
| Writes | `log.txt` of the last start, `errors.txt` of all of them (up to 256 KB) | a folder for each run in `logs/` |
| Counter of pictures | DISPLAY → FPS COUNTER, off by default | the HUD |

`python3 vita/package.py release` collects the first in `dist/release`, `python3 vita/package.py` the second in `dist/trace`.
The text of the release is [release/NOTES.md](release/NOTES.md).

A new release: raise `RELEASE_VERSION` and `RELEASE_APP_VERSION`, change the text, push to `trace`. The branch `main` has the build for playing alone, without the recorder, the launcher and the tests: `vita/make_main.py FOLDER` makes its tree out of this one, that is committed there. After the green run of `main`, Actions → *Draft release* → *Run workflow* makes the draft of it, and *Publish release* on its page publishes it.

Defaults for an install without a `settings.txt`: 960 x 544, 60 pictures, SETUP C, the camera NEW, FAST, AIMING ORIGINAL, auto save, colours of the PS2,
CUT CONTENT and PSP SOUNDS. An existing `settings.txt` stays as it is, with one exception since 0.52 and 1.0.1: a file without the line `version 2` gets `framerate 60` and
`cutcontent 1` once, because the first versions wrote 30 and 0 into it by themselves.

## Diagnostic build 0.57-trace

New in 0.57 and 1.0.6:

* Beside boats the card had twice the work, and it was 53 to 56 pictures a second there. The pixels inside of a boat, where no water may be, are marked while the boats are drawn, without a copy of the picture (`HullsToStencil` in `gfx.cpp`). The picture is the
  same. Not measured on the console yet.

New in 0.56 and 1.0.5:

* PS2 GRAPHICS in the menu crashed in every build since 0.52 and 1.0.1.
* Taps: the radar opens the map, the weapon changes to the next one (CONTROLS, TOUCH: MAP, WEAPON).
* HUD SIZE on the page DISPLAY, 60 to 120 %. On the page PS2 GRAPHICS: steps for GLOW, 25 to 150 %, and STREET LITTER: PS2, PSP or off. COLOURS moved there.
* The texts of saving, loading and deleting no longer speak of the PlayStation 2 and its memory card.

New in 0.55 and 1.0.4:

* **The first two saves of a card were not to be seen on the Vita**, in the lists for loading, saving and deleting. The game looks for saves from the sixth entry of the directory on, behind `.`, `..` and its three files, and the Vita does not name `.` and `..`. They are added now
  (`sceMcGetDir` in `CardFiles.cpp`), so all saves that are there can be loaded, also those of older versions. Two files in one slot, which could come from that, count as one, the newer.
* The auto save no longer waits until the player is outside. It is made inside of the safehouses too, as with the disk there, and in the buildings of the empire. Not in shops and in places that belong to a mission.

New in 0.54 and 1.0.3:

* A ride is smoother. Every six seconds one picture stood for two refreshes of the screen and the next one made up for it. The game begins a tick as late as it can, so that the pad is fresh, and one tick of thirty to forty is ten milliseconds longer than the
  others: new houses, models, plants. The clock (`sTickClock` in `replayclock.h`) forgot such a tick after a second, now it remembers five. In the recorded ride 73 of 4157 ticks were late by this rule, 17 with the new one. The game reacts to the pad five
  milliseconds later for that while there is something to load; the camera on the stick does not, it is turned for each picture.
* The search for what is empty in a large plant (`CityLeaves`) is done in pieces of about two milliseconds a tick. It was a whole texture and a whole plant at once, 11 to 19 ms.

New in 0.53 and 1.0.2 (not released):

* The sea no longer breaks and flickers as soon as a boat is near, and neither do the people and models in front of it (first mission, the yacht). To draw no water inside of a boat the card marks those pixels, and for that it leaves the large
  picture in the middle and comes back. Its depth has to be written to memory on the way out. At 960 x 544 the picture that also draws the reflection of the cars did not do that (`StoresDepth` in `gfx.cpp`), so the rest was tested against the
  depth of an older picture: every other picture at 60. In the code since 0.26. `vita/tests/depth_scenes.py` goes through 20000 random ticks with a model of the card, and `VCS_LEANDEPTH=1` lets the PC build lose depth as the console does.
* `VCS_FRAMERATE` and `VCS_HIFPS` in `env.txt` are for the trace build. The build for playing has the same folder and began with 30 at every start if such a line was left there; now it says in `log.txt` that it does not use it.

New in 0.52 and 1.0.1:

* FRAME RATE on the page DISPLAY has 30, 40 and 60. 90, 120 and SAME AS SCREEN came from the PC build and did nothing more on a screen with 60. What the launcher calls Unlocked is shown as 60.
* CUT CONTENT is on at first. PSP SOUNDS below it is new: engines, lines of missions and small sounds from the files of the PSP, on at first, dark without the files, from the next start on (`pspsounds`, `VCS_PSPSOUNDS`).
* SCREEN POSITION is gone from the page DISPLAY.
* A small lamp (glare under half a unit) no longer shines through a wall that stands in front of it. The game draws each glare 1.5 units nearer to the camera than its lamp, so the test of depth did not see the wall of the shed in the intro. Now it
  comes only as far as the first wall on that way (`Coronas.cpp`, part of `enginefixes`). Large ones stay as on the PS2: many stand in the shape of their own mast or behind a garden fence.
* Models no longer jump by (3.25, 1.6) pixels against the city while a car with reflections is in view (the palms in the first shot of the intro). At 960 x 544 the small reflection of 128 x 128 is drawn with the draws of the scene while the
  large surface has the size of the small one for a moment (`BeginReflection`). Both short ways of `FindMeshPass` compared the surface and the picture, but not that size, so the scene got the passes of the reflection, and with them its half
  pixel: 2.5 x 1.75 in place of 0.333 x 0.412. `vita/tests/mesh_pass_arm.py` draws both in turn in one picture now.
* Each picture has a record of its camera and of the player in `trace.bin`. The report says how evenly the camera went (`camera:`) and lists the worst jerks, `--camera` prints every step.


The launcher opens on RUN. Playing and measuring need nothing but this page:

| Row | Choices |
|---|---|
| Run | **Play**: a normal start. **Street Test**: Little Haiti at noon, 20 game seconds with one set of switches, about a minute in all. **Street Series**: the same place, every switch measured in one run, about four minutes. **Cutscene**: one of the 49, chosen in the row below. **All Cutscenes**: one after the other, about an hour. **Stress Test**: three places at night in the rain with crowds and explosions, four minutes |
| Frame Rate | **30**: a picture for each tick, since 0.29 drawn on a core of its own too. **Unlocked** records the ticks and shows pictures between them, since 0.23 on a core of their own |
| Intro Movies | The films before the game: the logos and the opening titles. X skips one. Never before a test |
| Settings | **Fastest**: the defaults. **N changed**: something differs on another page, X puts the defaults back |

For a log worth reading choose Run → Street Series, press START, leave the
sticks alone until DONE and send the run's folder. The report then prints what
each switch is worth in ms per tick (see [TRACE.md](TRACE.md)).

New in 0.30, on by default:

* Controls for a pad without triggers and buttons in the sticks. The game's own menu, CONTROLS, has three setups and
  draws a Vita with them; the help texts of the game name the buttons of the setup too.

| | Setup A | Setup B | Setup C |
|---|---|---|---|
| Accelerate / brake | X / Square | R / Square | R / L |
| Handbrake | R | X | X |
| Look to the side, back from the car | L + left stick | L + left stick | right stick, Square looks back |
| Shoot from the car | Circle, to where he looks | Circle, to where he looks | Circle, to where the camera points, otherwise at the nearest enemy |
| Aim / shoot on foot | R / Circle | R / Circle | L / R or Circle |
| Camera behind him | L | L | L |

  The same in all: right stick camera, D-pad left and right weapon, target or radio, up side jobs (taxi, police …), down horn and
  look back, or free aim while he aims. X runs, Square jumps, Triangle gets in and out. Helicopters and planes: X and Square for more and
  less, L and R turn. A and B follow [RemasteredControls](https://github.com/TheOfficialFloW/RemasteredControls) by TheFloW
  for the PSP game: B its first layout, A its second. The four setups of the PS2 are still there with `VCS_LAYOUT=0`.

New in 0.48:

* **COLOURS**, a row on the page PS2 GRAPHICS, with the files of the PSP game: *PS2* or *PSP*. The second one takes the table of the sky, the light and the fog of each hour and weather out of `GAME.DTZ`, lights the city as the PSP
  does and leaves out the glow of the PS2. The same street photographed in both, from the same place at the same minute, differs by a few steps of 255. Models and textures stay those of the PS2 disc: they are the same ones, and
  where they differ the PS2 mostly has the larger one. The wet streets and the mirrors in them stay those of the PS2 too. It costs the same.
* **OPENING TITLES**, a row on the page DISPLAY, with `TITLES.PMF`: the film of the PSP version, as before, or that of the PS2 disc.
* The sun and the eyes of people no longer go through houses. A mistake of the PS2 version that the PSP does not have; `enginefixes 0` brings it back.
* The row *RAIN* is gone with the second rain. What falls is the rain of the PS2.
* Tear gas (*CUT CONTENT*, the third code for weapons) no longer stops the game: a grenade kept 270 puffs in the air, now 58 that are denser.

New in 0.46: sounds from the files of the PSP game, and what was cut (`src/skel/PspFiles.cpp`, `src/extras/CutContent.cpp`).

* **Files of the PSP game are optional.** Who owns the UMD (ULUS-10160) copies its `PSP_GAME` folder to `ux0:data/reVCS/`; a copy in `ux0:data/VCS/` from the other port is found too. Only twelve files of it are read, and they may also lie flat in
  `ux0:data/reVCS/PSP/`: `GAME.DTZ`, `SFX0_PSP.RAW`, the same with 13, 14, 16, 17, 20, 25, 30, 35 and 67, and `TITLES.PMF`. A line `PSP:` in `log.txt` says what was found. With them:
  * the engines of the eight groups that the PS2 disc holds with fewer values a second sound in full;
  * 35 lines of missions are heard to the end. The PS2 cut every line at 6.2 seconds, up to 0.9 seconds too early;
  * sheet metal has six sounds again and not four, and the beach ball is not silent.
  * Not worth a line of code: the two sounds of a small plane, a thrown pizza and three lines of a gun seller are in those files, but nothing in the PSP version asks for them either.
* **CUT CONTENT**, a row on the page AUDIO, off by default until 0.51. What lies on the PS2 disc and is never used:
  * Vic says something when he picks up money or robs somebody, 128 lines by mood and chapter of the story;
  * passengers react to a jump, 132 lines of 48 voices;
  * the FBI Rancher comes at five stars, half of the FBI's cars, with agents in it;
  * the third code for weapons gives tear gas in place of grenades;
  * bicycles have a bell, if the files of the PSP are there.
* Restored without a switch beside *ENGINES, GUNS*: the command of the mission *Caught as an Act* that lets a person talk about the money, which is empty in the code of the PS2.
* The cars of the FBI are black. The game paints them black, but the paint was compared with that of the last car of the model and not put on if they were equal, and "the last one" of a model that has just been loaded counts as black: they
  stayed as white as the materials are in the file. Any other car had the same chance to be white by mistake. The same on the PSP.
* Skaters skate. The game made them on the beach and took them away at once, because it looked for the ground in the wrong place.

New in 0.45: what the PS2 version got wrong, compared with the PSP version (`src/extras/GameFixes.cpp`).

* **Engines and guns.** The PS2 disc holds the sounds of the PSP with new numbers and, for eight groups of engines, with fewer values a second. Its code missed some of that. 23 cars, five bikes, the Hunter, the Skimmer, the chain saw and the remote
  controlled models played 22 to 67 % too fast and too high; 18 cars had the idling engine of the Blista; planes had the engine of a car; the stubby shotgun sounded like the SPAS 12; grenades, rockets and the far thunder like a car that blows up. All of it is
  as on the PSP now. The row *ENGINES, GUNS* on the page AUDIO of the pause menu goes back to the PS2.
* **Traffic.** Cars more than 70 m away vanished when the player looked steeply down, a rule left over from the camera of GTA III that hangs above the street. The counters of the cars, which decide whether new ones come, are compared with the cars that are
  there every four seconds and put right.
* Fog comes and goes within an hour and not at once; the traffic changes evenly between day and night; cars come at the right distance; the list of targets is in the order of their distance; in a pile-up each car gets its own friction. `enginefixes 0` in
  `settings.txt` switches these off.
* **Weather**, a row on the page DISPLAY: *ORIGINAL*, or *LESS RAIN*, about as in the PSP version, which has 2 hours of rain in its list of 256 where the PS2 has 13.

New in 0.44: the game saves by itself after each mission that was passed.

* It waits until the scripts have finished everything that follows a mission (the next contact, the next chapter) and the player has been free for 3 seconds: outside, on his feet, in a car or on a bike, no mission, no cutscene, nobody dead. Then the save is
  made in memory, and a thread of low priority writes it to the card. A floppy disk stands in the lower right corner for 2.5 seconds, longer if the card needs longer.
* It has a slot of its own, the ninth, and the name of the game with a mark, `9 AUTO Soldier`. Each one takes the place of the last. The lists for loading and deleting have a ninth row, the list for saving has not, so the eight slots stay the player's.
* The old file goes when the new one is complete and on the card, so an empty battery in the middle costs neither (`vita/tests/auto_save.cpp` tries each moment, a full card and random saves of the player).
* Loading puts the player where he was, on his feet, with weapons, ammunition, armour and money. Side missions (taxi, races, empire) make no save: they do not move the story.
* The row *AUTO SAVE* stands on the page GAME of the pause menu, below *DELETE GAME*. It is on by default. The code is `src/extras/AutoSave.cpp`.

New in 0.43:

* **Codes are easy to type.** The PS2 and the PSP have the same codes, all 36 of them, with the D-pad, the four buttons, L and R only: no L2, no R2. The game looked at the buttons 30 times a second, so a quick press was lost or two came in the wrong
  order. They are taken from the history of the pad now, each press once and in the order it was made. The list is in `TRACE.md`; they work outside of cutscenes, in every layout.
* **The unlocked frame rate moves more of the picture:** the map of the radar turns with every picture and not with every tick, wide rear wheels keep their size while the car leans, a wheel that changes its model at 20 m does not jump, and the band of the
  sky at the horizon goes with the camera.
* **The source was compared with the finished decompilation** of reVCS, 8772 functions: 8587 are the same to the instruction, the other 185 were read. Three small differences are taken over: bombs are not free any more in a new game after a game where they
  were, a thing with an impossible speed stops, and the moment at which a line of a mission starts to count as spoken.
* A mission fire when all 40 fires burn wrote in front of the list of fires, and a rocket was still moved after it had gone off. Both are mistakes of the original.

New in 0.42:

* **Aiming as in the later games of the series**, as an option: pause menu, CONTROLS, **AIMING**. The camera stands over the shoulder and is the sight, the right stick turns it, the left one walks to all sides meanwhile, also while he shoots.
  *FREE, ASSISTED* brings the sight to whoever the camera looks at when the aiming begins, in a fifth of a second. From then on it goes where the stick wants: it follows him only while it stays on him, turns a little more slowly there, and lets go without
  a pull back. D-pad left and right take the next one on that side. *FREE* does none of that. *ORIGINAL*, the lock of the PS2, stays the default. The ring is white, and over somebody it has the colour of his health.
  Fists, blades, cars, the sniper rifles and the rocket launcher aim as they did.

New in 0.41:

* **The camera NEW, FAST turns evenly.** A picture may turn beyond the camera of its tick only so far, and the quick camera needed more than it got: one picture stood still and the next one jumped by up to 6 degrees, at 60 pictures a second. The
  room is four times as large now, and what does not fit into it comes back over 40 ms. `log.txt` tells every ten seconds how evenly the stick turned the camera (`camera:`).
* `TITLES.PMF` of the PSP game is found anywhere it is likely to be under `ux0:data/reVCS/`: on its own, in `MOVIES/`, `PSP/MOVIES/`, or in the whole `PSP_GAME/` copied there.
* Missions that count time, heat and damage were gone through: the unlocked frame rate does not change them, they count ticks and those stay 30 a second (`FPS_FIXES.md`).

New in 0.40:

* **The films at the start play.** reVCS left them out. The logos and the opening titles come from `MOVIES/` of the PS2 disc, decoded by the program itself on the second core. The titles fill a wide screen without losing anything:
  they are drawings on black, so each of their scenes gets its own 16:9 window around what it shows. Who owns the PSP game as well can put its `TITLES.PMF` beside `INTRO.PSS`, into `ux0:data/reVCS/`, or leave it at
  `ux0:data/VCS/PSP_GAME/USRDIR/RUNDATA/PSP/MOVIES/`: it was drawn for 16:9 and is taken then, with the sound of the PS2. X skips a film, the row Intro Movies leaves both out.
* **Pictures of loading keep their shape.** They are 4:3 and were pulled to the whole width. Now they stand in the middle of a wide screen, and what is beside them can be drawn by anyone: `ux0:data/reVCS/loading/loadsc0.png`
  to `loadsc11.png`, whole 16:9 pictures of any size of which only the sides are taken. Since 0.50 and 1.0 the sides of all twelve are drawn on and lie in the package; a picture on the card goes before them.
* The logo of vitaGL is gone.

New in 0.39:

* Reflections of lights on a wet road and the trails behind lights no longer shine through walls, posts and cars. A reflection has the depth of the road it lies on now, a trail that of its light.
* Cut Palm Leaves (page Leaves), on by default: more than half of a palm's texture is empty, and the graphics chip worked on that as long as on the leaves, twice for each of them. The triangles are cut to what is not empty now.

New in 0.38: it starts. 0.37 died behind the vitaGL logo with a black screen. Its tests of the shaders at the start used up the 48 render targets that a program can have, and none was left for the
first picture of the game. All tests share three now. vitaGL also survives a refusal of the graphics chip: that pass is missing in the picture and `errors.txt` has a line with `vita: the card:`.
`ux0:data/reVCS/errors.txt` collects the errors of all runs, each under the name of its folder. Nothing empties it.

New in 0.37, on by default. 0.36 ran the stress test at 59.8, 57.6 and 59.4 pictures a second, with dips to 36 at a heap of wrecks and to 41 in a bush:

* Room for Two Pictures (page Tick): when the game needs a little more than its 33 ms for a tick, the clock showed one picture of it instead of two and did not get out of that. Now the tick is shown
  one refresh later, and both have their time. Buttons are 3 to 4 ms older while it lasts.
* Leaves Hide Leaves (page Leaves): the graphics chip cannot know that a leaf hides another one, leaves have holes. Their solid middles are drawn first now, like a wall, and what is behind them costs nothing.
* Short Leaf Shaders (page Leaves): leaves and fences with about a third less work for each pixel.
* Smoke goes into the small picture of 0.36 now as well. The console's test at the start had refused the program for it, by a mistake in the test.

New in 0.36, on by default:

* Flames in a Small Picture (page Packets): an explosion near the camera lays up to ten soft layers over the whole screen, made from textures of 32 × 32 and 64 × 64 texels. They go into the small
  picture of the rain now, which has an eighth of the pixels, and so do the drops on the glass. What stands before a fire still covers it; its edges may be off by two to four pixels.

New in 0.35, on by default. 0.34 ran the stress test at 59, 57 and 59 pictures a second, with dips of some seconds, once down to 30:

* Quick Again at Once (page Tick): after a heavy spell the clock that plans the pictures went on with the long times of that spell, for half a second or,
  when it had dropped to one picture for each tick, for longer. Three quick pictures in a row are enough now.
* Trim Sprites (page Graphics): smoke, fire and the lights on a wet road are spots in the middle of textures that are mostly empty. Only the spot is drawn. The smoke of a spinning
  wheel, up to five screens full of it over each other, has less than half of the pixels.

New in 0.33, on by default. 0.31 and 0.32 were slower on the console than they had to be: a test of the shaders at the start left
nine of ten draws on the long way through vitaGL, and with them most of what 0.32 had added.

* The tests at the start leave nothing behind for the game. `trace_report.py` warns when draws go the long way, and a test of the build looks at the source.
* Fire by Its Textures (page Packets): sparks, fire and spots of light only add to the picture, so their order does not matter.
  One draw for each texture, not for each change of it.
* Fading Houses Kept (page Tick): while the houses of a new quarter appear, only their alpha is worked out anew.
* Waiting Core 0 Helps (page Tick): when the game is through with a tick and core 1 still draws the last one, core 0 puts the
  city of its tick together instead of waiting.
* Lean Game Tick also covers collisions now: each triangle has a box, and only those that are in reach are looked at.
* Rain with a Depth Test (page Packets): the GPU itself leaves out what stands in front of a sheet of the old rain. A point of a
  sheet costs 4 instructions instead of 9, and every four seconds up to twenty sheets lie over each other.
* Without a switch: particles, the links between two ticks and views that come back, with less work and the same result.

New in 0.32, on by default. In 0.31 the two cores of the game and of the drawing were late in the last minute of the stress test, not the GPU:

* Packets Once per Tick (page Packets): both pictures of a tick show the same things from another place. The first one keeps its
  commands, the second one sends them again and only works out new matrices and bones.
* Warm Packets (page Packets): the commands for core 2 are written where it has just read some, not into memory that no cache has any more.
* Ground Kept as Well (page Tick): the ground of a quarter was taken apart anew in every tick, piece by piece. Now it is kept like the houses.
* Lean Game Tick (page Tick): cars, people, rays and scripts without repeated work. Rays that pass a model by are
  dropped by its box, parts of a car share what is the same for all of them, the arguments of a script are read in one go.
* Without a switch: square roots by the processor instead of a loop over the bits, waves, far water, half floats, and the lists of the game ask the memory ahead.

New in 0.31, on by default, for the heaviest views:

* The rain is drawn into its small picture again. 0.29 moved the near plane, the test of that program at the start still used
  depths in front of it, saw nothing and refused the program. Since then the GPU drew the sheets over the whole picture, about 6 ms more.
* Last Pass on the Screen (page Pace): filter, trails and HUD go straight into the picture that the display shows next. The copy was
  1.1 ms of the GPU.
* Join the City on Core 1 (page Pace): the game's thread hands over a recorded tick and goes on. What used to be done at its end,
  8 % of that core, is done where it is drawn.
* Vertices to the Card (page Pace): shadows, lights and letters without copies on the way.
* The sound mixer needs a third of the instructions, with the same samples.

New in 0.29, on by default:

* Cutscenes no longer look at a wall. The GPU cut things off much closer to the camera than the game does, so a wall
  just behind the camera came into view: LOUA1, LOUA2, LOUA3, RENIC6, DIAC2, LANB4 and LANC6 at least.
* 30 FPS on Two Cores (page Pace): Frame Rate → 30 takes the same way as Unlocked, with one picture for each tick. It used to
  leave core 1 idle and miss most of what the GPU was spared since 0.24, and the stress test ran at 21 to 24.
* Deep Queue (page Render) has room for most of a picture. The drawing thread used to stand in it for 3 to 5 ms
  of each picture on a full street, unlocked.
* Mirror without Specks (page Screen): what is smaller than 2 pixels (32 since 0.31) is left out of the 128 × 128 picture that cars reflect.
* The sky's short program works. A wrong number had kept it from being used since 0.27.

New in 0.28, on by default:

* Rain in a Small Picture (page Screen): the sheets of rain are drawn with an eighth of the pixels, behind what
  stands in front of them, and the filter adds them to the picture. The rain looks the same.
* The glow really takes two passes of the GPU now. Since 0.25 a mistake in the test at the start had left it at four.
* Where the GPU is behind, the game runs more ticks a second and the pad is seen sooner.

New in 0.28, for measuring:

* Run → Cutscene, All Cutscenes. The game's own script shows them, with the place, the hour and the weather of
  the mission. The report has a line for each.
* Run → Stress Test. The heaviest views of the city, found by a walk through all its streets on the PC.

New in 0.27, on by default:

* Lean Sprites (page Screen): rain, pools of light, lamps in the wet road and the sky with two or three
  instructions a pixel instead of four to nine, the same picture. Tested on the console at every start like
  the other short programs. Sprites that are black and add nothing are left out.
* The lights of a bridge no longer flicker while the camera turns, and the line above the radar is gone.
* An option: a second rain of single drops. It went again in 0.48, the sheets of the PS2 cost no more by now.

New in 0.26, on by default:

* 960 × 544, a pixel for each pixel of the screen. The game's own menu, DISPLAY, has RESOLUTION
  (640 × 448 as before), FRAME RATE and CAMERA. Subtitles are on, the camera is not inverted; these
  belong to `settings.txt` and no longer to the save.
* The new camera follows the right stick in every picture: the stick is read when a picture is begun.
  On the host 18 ms from the stick to the screen instead of 40. CAMERA → NEW, FAST also halves
  the weight that the game itself gives the camera.
* Short World Shaders (page Screen): the city, cars and people with 16-bit numbers where
  they are enough. Tested on the console at every start like the other short programs.
* Mirror Aside (page GPU), above 640 pixels: what cars reflect goes straight into its small
  picture, and the world is one pass of the GPU.
* Depth buffers are only kept where something looks at them again.

New in 0.25, on by default:

* Pictures on Time (page Pace), for Frame Rate → Unlocked: the drawing thread knows
  when the screen refreshes, draws the moment of the game that belongs to a refresh and
  begins only just early enough for it. Steps between pictures are even, also when 60 is
  out of reach. By a model fed with the runs of 0.24 the pad is 18 to 25 ms younger when a
  picture comes up at 60, and as old as before when the console cannot keep up.
* Less work for all three cores on full streets, no long ticks when a district changes,
  sparks and smoke of a crash as one draw, rain at half the instructions.
* Glow in Two Passes (page GPU): 18 reads for a pixel instead of 28. Tested on the
  console at every start like the other short programs.
* Cutscenes: people who are moved at a cut of the camera are not seen on their way, and
  the first picture of a shot has no trail of the one before.
* Rain, drops on the glass, sirens, flying glass, money and paper move between ticks.
* The log goes to the card in the thread of the trace, music files are read ahead: both
  stopped the game for 5 to 20 ms every few seconds.

New in 0.24, for the GPU (page GPU, everything but the last is on):

* Short Filter Shaders: the glow, the colour filter, the trails and the copy to
  the screen with a fraction of the instructions. The port tries them on the
  console at every start and falls back to the old ones if the pixels are wrong.
* Glow in the Filter, Lean Depth and Mirror Once per Tick: 8 to 10 passes for a
  picture instead of 13, and hardly any depth buffers read or written.
* GPU Timers: the trace has the time of the GPU for each pass, the report prints a
  table, a series has a column for it.
* Soften the Skyline is off by default. It cost two passes and a copy of the
  picture to make edges against the sky a pixel wider.

New in 0.23, for Frame Rate → Unlocked only:

* A thread on core 1 shows a tick while the game works out the next one on core 0
  (Threads → Draw on Core 1). Until now both took turns on core 0.
* The price is input delay, about one tick. To keep it small the game reads the pad
  as late as it can, and no more than one finished picture waits for the card.
* The report says how evenly the pictures move on, in blanks of the screen, and how
  old the pad was when a picture came up.

New in 0.22:

* The next part of the city is unpacked by a thread on a free core while it waits
  in its buffer (Sectors in Background). The game no longer builds dozens of
  models and textures in the tick in which the part changes.
* Unlocked: the bones of a person are mixed once per picture instead of once per
  body part. That was nearly the whole replay time of a cutscene picture.
* At 30 FPS, models and textures of parts left behind are dropped again.

New in 0.21:

* Every switch that is meant to save time is on by default, including Render on
  Core 2, Native City Path, GXM Pipeline Cache and both visibility jobs on core 1.
  City merging, resolution, sprite and timer experiments stay off. A
  `launch.txt` from an older version is ignored once.
* The game may run one picture ahead of the vitaGL thread instead of waiting at
  every swap (Async Swap), and uploads above 24 KiB travel in the queue (Async
  Uploads). New buffers and textures take names that were made ahead.
* `memcmp` and `memset` use NEON instead of newlib's plain C.
* Camera cuts of cutscenes: no picture between two shots when unlocked, and the
  tracks of a path jump at the same millisecond in both modes.

[Optimization notes](OPTIMIZATION.md) have the details, counts and proofs.

The other pages hold the single switches. From RUN press L for Tests, twice for
Screen, three times for GPU.

Pipeline: Precompiled Materials and Sector Prewarm move static texture setup
into model loading. Prebuilt Commands reuse opaque city pass settings after the
first draw. Static Uniforms allows Mesh Pass Cache to track fog changes
separately. See [Pipeline](PIPELINE.md) for counters, trade-offs and follow-up work.

Render: the five-frame water buffer ring uses up to 632 KiB. Deep Queue selects
four packet slots when Render on Core 2 is active. The trace report shows
packets, waits for queue space and barriers per present. The city merge
experiment appends indices directly to persistent buffers in the pinned vitaGL build.

Graphics → Merge City Draws enables the direct renderer's experiment for
opaque static buildings and roads. It defaults to off, a series tries it anyway.
The 3/4 Resolution switch logs the actual scene raster dimensions on Vita. The
console and display stay awake during idle gameplay and in the trace launcher.

Caches offers independent switches for far water and static city visibility
on core 1. Threads → Render on Core 2 gives vitaGL an ordered command queue.
The trace records how often the game uses the visibility results and separates
barrier waits from queue capacity waits. Small immediate draws and uniforms
travel in ordered packets.

[0.13 FPS fixes](FPS_FIXES.md) documents jump measurements against PSP
Recomp, the scaled game clock and a console comparison procedure.
[Optimization notes](OPTIMIZATION.md) cover the changes adapted from the PSP
port, the timing model, reproducible tests and console comparison procedure.
See [TRACE.md](TRACE.md) for the launcher, experimental paths, log folders and
report. Saved menu choices take precedence over env.txt for the core options
and the frame rate.
A tap on the radar opens the map, a tap on the weapon takes the next one (CONTROLS, TOUCH: MAP, WEAPON).
The third in the middle of the screen belongs to the trace build: tap the center to cycle seven HUD pages.
Tap the lower center to hide or restore the current page. SELECT + R adds a trace mark and saves an outdoor
position for Tests → Start At → Last Mark. The reporter separates the
diagnostic HUD from sampled game phases. Frame times include its real cost.

On Tests pick a named starting point, camera heading, an optional preset and
the length: 20 game seconds, or a series of three minutes. Rain and Explosion
default to the PSP Little Haiti view. Tests bypass save autoload and mark the
measured stretch after the chosen trigger. Use `python3 vita/trace_report.py RUN_A --test --compare RUN_B`.
Square on the Tests page clears the test without resetting the optimizations.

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
ELF, linker map, dependency/commit manifest and SHA256SUMS into `dist/trace/`.
Always keep the exact ELF that belongs to a reported console crash.
The checks execute host and ARM code using synthetic data; they do not emulate
GPU rasterization or prove full console gameplay.

## GitHub Actions

The [trace workflow](../.github/workflows/vita.yml) builds pushes to `trace`
and accepts manual dispatch. It has read-only repository access and keeps the
VPK, matching ELF, map, reader, guide and checksums as artifacts for 30 days.
Releases belong to the ordinary branch.

## On the console

- `ux0:data/reVCS/disc/`: all files of the American PS2 disc (the folder with `SYSTEM.CNF` and `MAIN.SCM` in it).
- `libshacccg.suprx` has to be installed, as for the PSP port.
- Logs for each run go to `ux0:data/reVCS/logs/<run>/` (`log.txt`, `errors.txt`, `trace.bin`). The first lines of `errors.txt` name the version; `rate:` and `work:` lines come every ten seconds.
- `ux0:data/reVCS/env.txt`: lines `VCS_NAME=value` for any switch of reVCS. `VCS_SCALE=0` / `1` / `2`: the picture at half, three quarters, full size.
- FPS is on by default in the upper left. It counts pictures sent to the screen over the past second, including interpolation. Use Overlay in the startup menu to hide it. The existing rate log is independent.
- SELECT + START for two seconds ends the program.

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
