Experimental reVCS port for PlayStation Vita, based on the American PS2
release (SLUS-21590). Requires your own extracted game files in
`ux0:data/reVCS/disc/` and an installed `libshacccg.suprx`.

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
