# Pinned Vita toolchain

`bootstrap.sh` prepares private dependencies under `.vita-deps/`. It verifies
download checksums and checks out exact source commits from `lock.json`.
Set `VITA_DEPS_DIR` to put that cache elsewhere. The generated `env.sh` activates
it without replacing another SDK or changing system libraries.

The SDK archive is the GCC 15.2 / binutils 2.42 toolchain already used for the
0.9 console package. Its SHA256 is
`ad4aa344381b0ed1ab6fd93e02e11b6f41b6e67a74ee601cc221a516800458dc`.
It is stored as two Git-sized parts in this repository's public
[prebuilt/vita-gcc15.2 branch](https://github.com/SlowpokeVG/reVCS-vita/tree/a894f63ebba38abb596c0f149030b1c0fc4755a6).
Bootstrap downloads that exact commit and verifies the reconstructed archive
before extracting it. No LanceVanceDance checkout or access token is required.
The unchanged archive originally came from LanceVanceDance prebuilt revision
`e857064bcf8d01740cefb903370ee5597bb2ce11`. Its original local build recipes are
preserved in [recipes](https://github.com/SlowpokeVG/reVCS-vita/tree/a894f63ebba38abb596c0f149030b1c0fc4755a6/recipes).
The archive includes VitaSDK headers, public import libraries, pthread,
math-neon, vitaShaRK, and SceShaccCgExt needed by the port. It contains no game
data. Runtime `libshacccg.suprx` must already be installed on the user's console.

vitaGL is rebuilt from `a226645aa83088ec6824b3e2c695c9bdf5b51217` with
`HAVE_SHADER_CACHE=1`, `HAVE_SHARK_LOG=1` (messages of the shader compiler go
to the log) and six patches, one on top of the other:

* `vitagl-direct.patch`, the reVCS variant: packed signed attributes, U16 mesh
  indices, GL-managed uniforms in both stages, and a call back when a picture is
  on the screen.
* `vitagl-scenes.patch`, since 0.24: a scene that begins with a clear need not
  read the depth of the one before (`vglInvalidateFramebufferDepth`), a profiler
  is told when a GXM scene begins and ends and can have the card write when it is
  done with it (`vglSetSceneCallbacks`), and the compiled program of a shader can
  be looked at (`vglGetShaderGxp`). Without these calls vitaGL behaves as before.
* `vitagl-refresh.patch`, since 0.25: a number travels with each swap
  (`vglSetSwapTag`), and `vglSetSwapCallback` tells when the card is done with that
  picture and when it is on the screen. The first of the two calls may wait: that
  is how a picture goes on the screen with the refresh that it was drawn for.
* `vitagl-halves.patch`, since 0.31: numbers for the 16-bit parameters of a shader are
  converted four at a time by the processor instead of one at a time by the library. Same bits.
* `vitagl-display.patch`, since 0.31: a frame buffer object can stand for one of the pictures
  of the display (`vglFramebufferDisplay`), with the depth buffer and the sync object that vitaGL's own
  scene for it has, and `vglGetBackBufferIndex` says which picture is the next one. Without these calls
  vitaGL behaves as before.
* `vitagl-safety.patch`, since 0.38: what happens when the graphics chip refuses something. Without a render target those of
  deleted frame buffer objects are destroyed at once, not some swaps later, and it is tried again. A scene that cannot begin stays empty:
  uniforms for it go to a place of their own instead of through an address that nobody has written, and its fence is
  still set, so that nobody waits for it for ever. `vglSetRefusedCallback` tells the program. Without an error it
  does what it did before.

The build ignores the older library in the SDK. zlib is built from its pinned 1.3.1 source.
The ARM tests depend on this vitaGL layout, so update and rerun them if changing
the library revision or build flags.

Linux x86-64 with glibc 2.38 or newer is required. CI uses Ubuntu 24.04. The
SDK packer's `libzip.so.4` is extracted from a checksum-verified Debian package
into the dependency directory; no system library is replaced.
