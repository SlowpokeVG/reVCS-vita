Experimental reVCS port for PlayStation Vita, based on the American PS2
release (SLUS-21590). Requires your own extracted game files in
`ux0:data/reVCS/disc/` and an installed `libshacccg.suprx`.

Version 0.14 keeps the console awake and the display lit while the game is on
screen, including when the controls stay untouched.

Version 0.13 uses the PSP Recomp clock and corrects jump travel with variable
frame times, including the truck ramp at the start. It adjusts the timing of
vehicle handling, AI, streaming, effects, camera changes, music and HUD events.
The jump regression compares six trajectories against PSP Recomp code.
A Vita trace and console playtest confirmed the landing in the opening scene.

The 0.10 build adds direct mesh submission, faster city and collision
processing, background file opening and an optimized SPU2 mixer. It adjusts
the game clock and frame-dependent physics, camera, input, effects and
audio when the frame rate varies. The FPS overlay is on by default.

For comparisons put `VCS_GL_DIRECT=0` or `VCS_FPS_FIX=0` on separate lines
in `ux0:data/reVCS/env.txt` and restart. Use `VCS_FPS=0` to hide the overlay.
Keep the matching ELF when reporting a crash. Include `log.txt`, `errors.txt`
and screenshots for rendering issues.

Host and ARM tests use synthetic data. Console performance and visual
verification are pending. No original game assets are included.
