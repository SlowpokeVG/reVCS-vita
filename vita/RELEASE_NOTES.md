Diagnostic build 0.26-trace of the reVCS port for PlayStation Vita, based on
the American PS2 release (SLUS-21590). Requires your own extracted game files
in `ux0:data/reVCS/disc/` and an installed `libshacccg.suprx`. It installs
beside the ordinary build as `REVCS0002`.

The game is drawn with the 960 × 544 pixels of the screen now, one for one. Until
0.25 it was 640 × 448, enlarged. In the pause menu DISPLAY has three rows for the
port: RESOLUTION (960 × 544 or 640 × 448), FRAME RATE and CAMERA (ORIGINAL,
NEW, or NEW, FAST). Changes work at once. Subtitles and the new camera are on and
the camera is not inverted; a loaded game does not change that any more.

The right stick turns every picture, not every second or third one: the stick is
read when a picture is begun. In the simulation that is 18 ms from the stick to
the screen instead of 40. It works on foot, in cars and in boats with the frame
rate unlocked.

The graphics chip has 1.8 times the pixels to draw, so it got less to do for
each of them: short programs for the city, cars and people, what cars reflect
drawn aside, and depth buffers kept only where they are needed.

The first start compiles new shaders and takes longer, 10 to 15 seconds by estimate.

The launcher has one page for everyday use: Play, Street Test (a minute) or
Street Series (four minutes), the frame rate, and one row that says whether the
settings are the fastest known set.

Keep the matching ELF when reporting a crash. Include the whole folder of the
run from `ux0:data/reVCS/logs/` and screenshots for rendering issues.

0.24 held 60 pictures a second on a console almost everywhere at 640 × 448. How fast
960 × 544 is on a console is not known yet: 0.26 has only run on a PC, with host and
ARM tests and the whole program under an emulator of the processor. If it is too
slow in full streets or in rain, take 640 × 448 in DISPLAY. No original game assets
are included.
