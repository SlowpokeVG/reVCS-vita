Diagnostic build 0.24-trace of the reVCS port for PlayStation Vita, based on
the American PS2 release (SLUS-21590). Requires your own extracted game files
in `ux0:data/reVCS/disc/` and an installed `libshacccg.suprx`. It installs
beside the ordinary build as `REVCS0002`.

This one is for the GPU, which limited the base and other simple places to about
40 pictures a second. The glow, the colour filter and the trails have shorter
shaders, a picture needs 8 to 10 passes instead of 13, and depth buffers are only
read and written where something needs them. Every part has a switch on the new
page GPU, and the trace now says how long the GPU works on each pass.

The glow is a little less bright than in 0.23 and closer to the PS2. Palms and
lamp posts before the sky are no longer one pixel wider (GPU → Soften the
Skyline brings that back).

Since 0.23 the game and the drawing work on two cores at the same time when the
frame rate is unlocked, at the price of a little more input delay. Threads →
Draw on Core 1 turns it off for a comparison. Since 0.22 the next part of the
city is unpacked by a thread on a free core.

The first start compiles new shaders and takes a few seconds longer.

The launcher has one page for everyday use: Play, Street Test (a minute) or
Street Series (four minutes), the frame rate, and one row that says whether the
settings are the fastest known set.

Keep the matching ELF when reporting a crash. Include the whole folder of the
run from `ux0:data/reVCS/logs/` and screenshots for rendering issues.

Host and ARM tests use synthetic data. Console performance and visual
verification of 0.22, 0.23 and 0.24 are pending. No original game assets are included.
