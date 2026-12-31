Diagnostic build 0.28-trace of the reVCS port for PlayStation Vita, based on
the American PS2 release (SLUS-21590). Requires your own extracted game files
in `ux0:data/reVCS/disc/` and an installed `libshacccg.suprx`. It installs
beside the ordinary build as `REVCS0002`.

Rain costs the graphics chip less in 0.28 and looks the same: the wide sheets of the PS2 are drawn into a picture with an
eighth of the pixels, and the filter adds it. The glow of lights takes two passes instead of four, as it was
meant to since 0.25. Where the chip is behind, the game itself keeps its pace better. How much
that brings on a console is not known yet.

New in the launcher are three runs. Cutscene shows one of the 49 cutscenes with the place, the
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

0.26 showed 55 pictures a second on average in a drive of 15 minutes at 960 × 544. On a full
street at night in rain 0.27 showed 35.
0.28 has not run on a console yet, only on a PC, with host and
ARM tests and the whole program under an emulator of the processor. If it is too slow, take
640 × 448 in DISPLAY. No original game assets are included.
