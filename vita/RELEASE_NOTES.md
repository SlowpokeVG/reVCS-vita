Diagnostic build 0.21-trace of the reVCS port for PlayStation Vita, based on
the American PS2 release (SLUS-21590). Requires your own extracted game files
in `ux0:data/reVCS/disc/` and an installed `libshacccg.suprx`. It installs
beside the ordinary build as `REVCS0002`.

The launcher has one page for everyday use: Play, Street Test (a minute) or
Street Series (four minutes), the frame rate, and one row that says whether the
settings are the fastest known set. A series turns every switch off in turn
within one run, so one log answers what each of them is worth.

The game may run one picture ahead of the graphics thread instead of waiting at
every swap, large uploads no longer stop it, `memcmp` and `memset` use NEON, and
the switches that save time are on by default. Cutscenes no longer show a
picture between two shots.

Keep the matching ELF when reporting a crash. Include the whole folder of the
run from `ux0:data/reVCS/logs/` and screenshots for rendering issues.

Host and ARM tests use synthetic data. Console performance and visual
verification of 0.21 are pending. No original game assets are included.
