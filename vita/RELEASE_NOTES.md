Diagnostic build 0.34-trace of the reVCS port for PlayStation Vita, based on
the American PS2 release (SLUS-21590). Requires your own extracted game files
in `ux0:data/reVCS/disc/` and an installed `libshacccg.suprx`. It installs
beside the ordinary build as `REVCS0002`.

0.33 showed 53 pictures a second in Little Haiti, 52 in Ocean Drive and 55 in Vice Beach in the stress test, although each core and the graphics chip had
time left on average. The core that draws waited for the graphics chip after every second picture, 12 to 18 ms, and was then late with the next
one, which takes it longest. Now it goes on. Only where the graphics chip itself is too slow for 60 can the buttons be a picture older than before. In
crowds the collisions also step over everybody who cannot be touched in a shorter loop.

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
0.33 ran the stress test on a console with the numbers above. 0.34 has not run on one yet, only on a PC, with host and
ARM tests and the whole program under an emulator of the processor. If it is too slow, take
640 × 448 in DISPLAY. No original game assets are included.
