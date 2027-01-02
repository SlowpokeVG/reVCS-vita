Diagnostic build 0.57-trace of the reVCS port for PlayStation Vita, based on
the American PS2 release (SLUS-21590). Requires your own extracted game files
in `ux0:data/reVCS/disc/` and an installed `libshacccg.suprx`. It installs
beside the ordinary build as `REVCS0002`.

New in this build:

* Beside boats the frame rate fell to 53 to 56: the card drew the picture in two goes and copied it in between. Now in one go, without the copy. Not measured on the console yet.

From 0.56:

* PS2 GRAPHICS in the menu no longer crashes (since 0.52). Each page of ours was opened on the PC with the rows of the Vita.
* Taps: the radar opens the map, the weapon changes to the next one. The middle third of the screen stays with the HUD of the trace.
* HUD SIZE, steps for GLOW, STREET LITTER (PS2, PSP, off). COLOURS moved to the page PS2 GRAPHICS.
* Texts of saving, loading and deleting without the PlayStation 2 and its memory card.

From 0.55:

* Saves: the first two files of a card did not show in the lists on the Vita, among them the auto save. All of them show now, also those made with older versions.
* The auto save is made inside of a safehouse too, about three seconds after the mission and its messages.

From 0.54:

* Driving is smoother: one picture in every six seconds stood for two refreshes while houses and plants were loaded. By the recorded ride that happens about a quarter as often now; not measured on the console yet.

From 0.53:

* The sea near the camera no longer falls apart and flickers when a boat is close, and people and models in front of it do not either. It hit the first mission, at 960 x 544 with cars in view.

From 0.52:

* *FRAME RATE* on the page DISPLAY: 30, 40 or 60, and 60 at first. A `settings.txt` of an older version gets 60 and *CUT CONTENT* once.
* *CUT CONTENT* is on at first. *PSP SOUNDS* is a row of its own, for what the files of the PSP version give. From the next start on.
* *SCREEN POSITION* is gone.
* Palms, cars and other models no longer jump by 3 pixels to the side and back while a car with reflections is in view (960 x 544 only).
* The lamp in the shed no longer shines through the wall in the intro.
* The recording has the camera of every picture, to find out why it feels uneven: see `vita/TRACE.md`.

From 0.51:

* The twelve pictures of loading fill the wide screen: what the 4:3 pictures of the disc leave free at the sides is guessed and drawn on with Claude and PhotoCraft. Only the sides are in the package, 1.7 MB, the middle still comes from your disc.
* New icon, LiveArea and picture of the start, generated with ChatGPT, the same in reVCS 1.0.
* From 0.50: the sides end where the picture of the disc begins. Nothing of the game's art is in the package, and the border is as clean as before.

From 0.49:

* *RESOLUTION* on the page DISPLAY has the 480 x 272 of the PSP as well.
* Defaults for a new install: SETUP C and the camera *NEW, FAST*. An existing `settings.txt` is never changed.
* The same source gives the build for playing, reVCS 1.0 (`vita/release/NOTES.md`): no launcher and no recorder, and a plain counter of pictures on the page DISPLAY for those who want it.

From 0.48:

* *COLOURS* on the page DISPLAY: *PS2* or *PSP*. Sky, light and fog of every hour as in the PSP version, without the glow of the PS2. Needs the files of the PSP game, costs the same.
* *OPENING TITLES* on the same page: the film of the PSP or of the PS2, if both are there.
* The glare of the sun no longer shines through houses, and people no longer see through them.
* The second rain of 0.27 and its row *RAIN* are gone.
* Tear gas no longer stops the game.

From 0.47:

* Files of the PSP game are used if they are there: copy its `PSP_GAME` folder to `ux0:data/reVCS/` (or leave it in `ux0:data/VCS/`). Engines sound in full, 35 lines of missions are heard to the end, and a few small sounds are back. Without
  them nothing changes. The list of the files is in `vita/README.md`.
* *CUT CONTENT* on the page AUDIO, off by default: Vic talks about money he finds, passengers about jumps, the FBI comes in its Rancher, the third weapons code gives tear gas, and bicycles have a bell (with the files of the PSP).
* The cars of the FBI are black. They were white by mistake, as in the original.
* Skaters skate on the beach. The original made them and took them away at once.

From 0.45:

* Engines, guns and explosions sound as on the PSP. The PS2 version played the engines of some thirty vehicles 22 to 67 % too fast, gave 18 cars the idling engine of another one and planes that of a car, and mixed up the sounds of the stubby shotgun,
  grenades and thunder. The row *ENGINES, GUNS* on the page AUDIO goes back.
* Cars no longer vanish when you look steeply down, and the counters that decide whether new traffic comes are checked every four seconds.
* *WEATHER* on the page DISPLAY: *ORIGINAL* or *LESS RAIN*, about as often as on the PSP.
* Small mistakes of the original: fog comes and goes slowly, traffic changes evenly between day and night.

From 0.44:

* The game saves by itself after each mission that was passed, a few seconds later, when the story has moved on and nothing is going on; a floppy disk shows up in the lower right corner. The save is called like `9 AUTO Soldier` and has a slot of its own, the ninth:
  each one takes the place of the last, and the eight slots for saving are all yours. It is loaded at the next start like any other if it is the newest, with Vic where he stood, his weapons, armour and money. It stands in the lists for loading and deleting.
  The switch is the row *AUTO SAVE* on the page GAME of the pause menu.

From 0.43:

* Codes are easy to type: each press counts once and in its order, however quick. They are the codes of the PSP (the PS2 has the same ones): D-pad, the four buttons, L and R, no L2 or R2. Weapons: left, right, X, up, down, square, left, right. The
  whole list is in `vita/TRACE.md`.
* With the unlocked frame rate the map of the radar turns as smoothly as the camera, wide rear wheels keep their size, wheels do not jump at 20 m, and the band of the sky goes with the camera.
* The source was compared with the finished decompilation of reVCS function by function; what differed is corrected. Two places of the original that wrote where they must not (more than 40 fires, a rocket that had gone off) are safe.

From 0.42:

* Aiming as in GTA IV and V, as an option in the pause menu: CONTROLS, AIMING. *FREE, ASSISTED*: the camera goes over the shoulder, the sight is brought to whoever it looks at, and then it is yours: turn it with the right stick, walk with the left one,
  shoot wherever you like. D-pad left and right take the next target. *FREE*: the same without any help. *ORIGINAL* is the lock of the PS2 and the default.

From 0.41:

* The camera *NEW, FAST* turns evenly. It used to stand still for one picture and jump in the next when the stick changed its mind, which looked like lost frames at 60 pictures a second.
* `TITLES.PMF` of the PSP game may lie in `ux0:data/reVCS/` itself, in `MOVIES/` or `PSP/MOVIES/` there, or in a whole `PSP_GAME/` copied there.
* Missions on a timer, fires and damage were checked against the frame rate: 30 and unlocked play the same.

From 0.40:

* The films at the start play: the logos and the opening titles of the PS2 disc, the titles over the whole wide screen with nothing cut off. With `TITLES.PMF` of the PSP game in `ux0:data/reVCS/` (or the whole game in
  `ux0:data/VCS/PSP_GAME`) that version is taken, it was drawn for 16:9. X skips a film. The row *Intro Movies* on the page RUN leaves them out.
* Pictures of loading are no longer pulled wide. They stand in the middle, and `ux0:data/reVCS/loading/loadsc0.png` to `loadsc11.png`, 16:9 pictures of any size, give the sides. Without them the sides are black.
* The logo of vitaGL is gone.

From 0.39, after a run of 0.38 with 57.5, 59.8 and 59.4 pictures a second in the three places of the stress test:

* Reflections of lights on a wet road and the trails behind lights were seen through walls, posts and cars. They have a depth now: a reflection that of the road it lies on, a trail that of its light.
* Palms that fill the screen: 46 to 55 pictures a second in an alley at night in the rain. More than half of their texture is empty, and the graphics chip worked on that as well, twice. Their triangles are cut
  to what is not empty now. The row is *Cut Palm Leaves* on the page Leaves.

From 0.38: it starts. 0.37 ended behind the vitaGL logo with a black screen, because its tests of the shaders at the start left no render target for the game. They share
theirs now, and when the graphics chip refuses something, that pass is missing in one picture instead of the program ending. Otherwise it is 0.37.
`ux0:data/reVCS/errors.txt` collects the errors of all runs and is never emptied: after some hours of play it is the one file to send.

New in 0.37, after a run of 0.36 with 59.8, 57.6 and 59.4 pictures a second in the three places of the stress test and dips to 36 and 41:

* A heap of crashed cars: when the game needs a little more than its 33 ms for a tick, the pictures fell back to one for each tick and stayed there. Now the tick is shown one refresh later with both of its pictures.
* A bush right before the camera: leaves have holes, so the graphics chip worked on all of them, also behind each other. Their solid middles are drawn first now, and what they hide costs nothing. Leaves and fences
  also have a shorter shader. Both rows are on the new page *Leaves*.
* Smoke goes into the small picture that 0.36 brought. A mistake in the test at the start had kept it out.

From 0.36: big soft flames, smoke and the drops on the glass are drawn into a picture with an eighth of the pixels, like the sheets of the rain since 0.28, and laid over the
scene afterwards. An explosion near the camera puts up to ten such layers over the whole screen, more than the graphics chip can do in the time of a picture. What stands before a fire still covers it, only its
edge may be off by two to four pixels. The row is *Flames in a Small Picture* on the page Packets.

From 0.35. 0.34 showed 59 pictures a second in Little Haiti, 57 in Ocean Drive and 59 in Vice Beach in the stress test. What was left are dips of some seconds, and
two reasons for them are gone:

* After a heavy spell the pictures were still planned with the long times of that spell. Mostly for half a second, but once it stayed at 30 pictures a second for two seconds, although there was time for 60.
* Smoke, fire and the lights on a wet road are small spots in textures that are mostly empty, and the graphics chip worked on the empty part
  as long as on the rest. Only the spot is drawn now. Behind a spinning wheel that is less than half of the pixels. The picture stays the same, within rounding.

From 0.34: the core that draws no longer waits for the graphics chip after every second picture. That alone were 4 to 7 pictures a second.

From 0.33: a mistake in 0.31 had left nine of ten draws on the long way through vitaGL.

* Draws go the short way again, and the second picture of a tick really sends the commands of the first.
* Sparks, fire and spots of light are one draw for each texture. A pile of burning cars had more than a hundred.
* Rain: its sheets fall past the camera in waves, every four seconds up to twenty of them lie over each other. A point of a sheet takes
  4 instructions of the graphics chip now instead of 9.
* While the houses of a new quarter appear, only their alpha is worked out anew. Collisions look only at the triangles in reach. And
  when the game is ahead, its core puts the city of the next picture together instead of waiting.

From 0.32: both pictures of a tick show the same things from another place, so the second one sends the commands of the first again and only
works out what has moved. The ground of a quarter is kept like its houses, rays that pass a model by are dropped by its box, and cars, people, waves and scripts have less to do twice.

From 0.31: the rain is drawn into its small picture again, which 0.29 had stopped by mistake, the last pass of a picture is drawn where the screen
shows it, and the sound mixer needs a third of the instructions.

From 0.30: new controls. The setups of the PS2 need L2, R2 and buttons in the sticks, which the Vita does not have. CONTROLS in the pause menu has
three others now, and a drawing of a Vita that shows them. Setup A accelerates with X as the PSP game does, setup B with R. Setup C
drives with R and L like newer games, aims with L and shoots with R on foot, and shoots from the car to where the camera points.
Setup A is the default. The help texts in the game name the right buttons.

From 0.29: cutscenes in rooms no longer show a wall in front of the scene. The graphics chip cut things off far closer to the camera
than the game does, so a wall just behind the camera was in view: in LOUA1 for about 26 seconds, in LOUA2, LOUA3, RENIC6, DIAC2, LANB4 and LANC6.

30 frames a second now uses all three cores, as Unlocked does. In the heaviest views it ran at 21 to 24 in
0.28, slower than Unlocked. Unlocked itself waits less between its threads: 38 to 45 pictures a second in the same views
so far, 6 to 10 more are expected.

From 0.28: rain costs the graphics chip less and looks the same. The wide sheets of the PS2 are drawn into a picture with an
eighth of the pixels, and the filter adds it. With the rest of 0.28 Little Haiti at night in the rain went from 35 to 47 pictures a second.

The launcher has three runs for the cutscenes and for heavy views. Cutscene shows one of the 49 cutscenes with the place, the
hour and the weather it has in the game. All Cutscenes shows them one after the other, about an hour. Stress
Test takes four minutes: the heaviest views of the city at night in the rain, with crowds and
a car blown up every four seconds.

From 0.27: rain at night was what the graphics chip was late with in the first runs at 960 × 544: up to
four pictures of rain and light lie over the picture, and every layer counts. These layers got
a program with two or three instructions a pixel instead of four to eight, and those that are
black are left out. The picture stays the same.

There is a second rain now, as an option: DISPLAY → RAIN → NEW in the pause menu. Thin drops
in the air of the street instead of the wide sheets of the PS2. ORIGINAL is the default.

The lights of a bridge no longer come and go while the camera turns, and the line above the
radar at 960 × 544 is gone.

The first start compiles new shaders and takes longer, 10 to 15 seconds by estimate.

The launcher has one page for everyday use: Play, Street Test (a minute) or
Street Series (four minutes), the frame rate, and one row that says whether the
settings are the fastest known set.

Keep the matching ELF when reporting a crash. Include the whole folder of the
run from `ux0:data/reVCS/logs/` and screenshots for rendering issues.

0.26 showed 55 pictures a second on average in a drive of 15 minutes at 960 × 544.
0.34 ran the stress test on a console with the numbers above. 0.36 ran it at 59.8, 57.6 and 59.4. 0.38 ran it at 57.5, 59.8 and 59.4. 0.39 to 0.44 have not run on one yet, only on a PC, with host and
ARM tests and the whole program under an emulator of the processor. If it is too slow, take
640 × 448 in DISPLAY. No original game assets are included.
