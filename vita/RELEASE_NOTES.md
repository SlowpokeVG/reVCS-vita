Diagnostic build 0.23-trace of the reVCS port for PlayStation Vita, based on
the American PS2 release (SLUS-21590). Requires your own extracted game files
in `ux0:data/reVCS/disc/` and an installed `libshacccg.suprx`. It installs
beside the ordinary build as `REVCS0002`.

With the frame rate unlocked the game and the drawing now work on two cores at
the same time. That should give more pictures and keep them even, at the price
of a little more input delay. Threads → Draw on Core 1 turns it off for a
comparison. Frame Rate → 30 is unchanged.

Since 0.22 the next part of the city is unpacked by a thread on a free core
while it waits, and cutscenes replay the bones of a person once per picture
instead of once per body part.

The launcher has one page for everyday use: Play, Street Test (a minute) or
Street Series (four minutes), the frame rate, and one row that says whether the
settings are the fastest known set.

Keep the matching ELF when reporting a crash. Include the whole folder of the
run from `ux0:data/reVCS/logs/` and screenshots for rendering issues.

Host and ARM tests use synthetic data. Console performance and visual
verification of 0.22 and 0.23 are pending. No original game assets are included.
