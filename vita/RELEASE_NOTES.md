Diagnostic build 0.25-trace of the reVCS port for PlayStation Vita, based on
the American PS2 release (SLUS-21590). Requires your own extracted game files
in `ux0:data/reVCS/disc/` and an installed `libshacccg.suprx`. It installs
beside the ordinary build as `REVCS0002`.

This one is about even motion with the frame rate unlocked. A picture is now
drawn for the refresh of the screen that will show it, and as late as it can be:
the game moves on by the same time from one refresh to the next, and the pad is
younger when a picture comes up. Screen → Pictures on Time turns that off.

Full streets, districts that change, cars and people seen for the first time,
crashes, chases by the police and rain cost the processor less, and new houses no
longer make the driver copy a whole page of the city. The glow takes two passes of
the GPU instead of four (GPU → Glow in Two Passes). In cutscenes people no longer
fly through the picture at a cut, and nothing of the old shot stays in the first
picture of the new one. Raindrops, drops on the glass, sirens, flying glass and
money move in every picture now, not in every second one.

The first start compiles new shaders and takes a few seconds longer.

The launcher has one page for everyday use: Play, Street Test (a minute) or
Street Series (four minutes), the frame rate, and one row that says whether the
settings are the fastest known set.

Keep the matching ELF when reporting a crash. Include the whole folder of the
run from `ux0:data/reVCS/logs/` and screenshots for rendering issues.

0.24 held 60 pictures a second on a console almost everywhere, 44 on the fullest
street. 0.25 has only run on a PC so far: host and ARM tests with synthetic data,
and the whole program under an emulator of the processor. No original game assets
are included.
