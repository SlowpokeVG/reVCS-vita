Experimental reVCS port for PlayStation Vita, based on the American PS2 release
(SLUS-21590). Requires the user's own extracted game files in
`ux0:data/reVCS/disc/` and an installed `libshacccg.suprx`.

This release includes the Vita startup, disc access and ARM floating-point
fixes, the city geometry buffer fix, and preservation of depth/stencil across
render target switches. FPS is enabled by default (`VCS_FPS=0` disables it).

Install the VPK. Keep the matching ELF when reporting a `.psp2dmp`; include
`ux0:data/reVCS/log.txt`, `errors.txt`, and screenshots for rendering issues.

The build runs host checks and ARM executable regressions before publishing.
These do not emulate GXM or certify full gameplay. Console visual confirmation
of the 0.9 depth fix is still pending. No original game assets are included.
