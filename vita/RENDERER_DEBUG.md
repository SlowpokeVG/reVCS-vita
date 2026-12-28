# Renderer investigations

## Static world corruption in 0.6 and 0.7

The console screenshots show coherent characters, vehicles and HUD, but missing
ground and stretched, multicoloured city geometry. The 0.6 log reaches 1800
pictures with valid player coordinates. The user reports that 0.7 renders the
same picture.

### Data path and failure

`CityPages.cpp::WorkOut` transforms static models into `gfx::WorldVertex` records.
A city page holds up to 65535 records of 24 bytes each, or 1572840 bytes. Models
are inserted into different ranges of that shared page over multiple frames.

The update path is:

```
CityPages.cpp::WorkOut
  -> gfx::SetWorldVertices(page, first, vertices, count)
  -> rw::gl3::updateInstanceVertices(header, byteOffset, byteCount, data)
  -> glMapNamedBuffer(buffer, GL_WRITE_ONLY)
  -> memcpy(mapped + byteOffset, data, byteCount)
```

The vitaGL archive actually linked into the VPK was inspected, including the
disassembly of `glMapNamedBuffer`, `glUnmapNamedBuffer` and
`glNamedBufferSubData`. Its behaviour matches the relevant code in
[vitaGL a226645 buffers.c](https://github.com/Rinnegatamante/vitaGL/blob/a226645/source/buffers.c).

When a buffer was used within the last four frames, `glMapNamedBuffer` allocates
new storage and retires the old allocation. It does **not** copy the old data.
In this implementation the discard condition tests an invalidate bit against
the `access` argument; `GL_WRITE_ONLY` is 0x88B9 and contains that bit.

The renderer then fills just one model's range in the replacement allocation.
All other city models refer to uninitialized vertices and colours. The fact
that the range being written is unused does not make this safe: the driver
replaces the whole page, including ranges that are still needed.

`glUnmapNamedBuffer` only updates `last_frame` and `mapped`; it cannot restore
the discarded data. This is why the 0.7 change did not address the failure.

The earlier uniform-location explanation was not supported either. In this
vitaGL build, `glGetUniformLocation` returns an encoded pointer rather than a
small integer slot. The correct absence test is `location == -1`; signed
comparisons are inappropriate for these handles.

### Correction and executable reproduction

The shared update function now calls `glNamedBufferSubData`. If storage must be
replaced, vitaGL copies the prefix, writes the requested range, and copies the
suffix. The previous allocation stays available for already queued GPU draws.
Vertex attributes retain the VBO object, so they resolve its current storage.

`tests/render_buffers_arm.py` loads the actual linked ELF into Unicorn's
Cortex-A9 emulation. It invokes `updateInstanceVertices` and
`updateInstanceIndices`, including the real vitaGL buffer routines. Only the
allocator and memory-copy services are replaced with deterministic test hooks.
Fresh allocations are filled with 0xCD to reveal reads of unwritten data.

The test updates 1440 bytes at offset 4800 in a 1572840-byte page after a draw.

| ELF | Result |
|---|---|
| 0.7 | Fails: byte 0 changes from 0x00 to 0xCD, outside the requested update; the allocation changed |
| 0.8 | Passes: the update and all 1571400 surrounding bytes match the expected page |

The fixed ELF also passes updates before first use, at the start and end of a
page, on both sides of the four-frame retirement boundary, and in an index
buffer. When the driver replaces an allocation, the test checks that its old
contents remain intact for pending draws.

### Limits and cost

This reproduces and verifies a specific corruption in the shipped ARM code. It
does not emulate GXM or render the full game, so it cannot establish that every
visual issue is resolved. The later 0.8 console screenshots show coherent city
geometry, with a separate visibility problem described below.

Preserving a recently used page costs a copy of its unchanged data. Additional
writes before its next draw reuse the replacement allocation. This is a
correctness fix; any later reduction in copying must preserve other models and
respect pending GPU reads.

## Lights and details visible through walls in 0.8

The next console log identifies version 0.8, reaches 6300 pictures and contains
no shader compilation failure or crash. Its `work:` entries report 10–13 target
switches per picture. Screenshots show lights and fence-like details over solid
walls, including interior cutscenes.

### Lost depth at scene boundaries

`gfx::CopyOf` leaves the current surface, clears and draws a separate copy,
then returns to the original. `MarkAlpha` also uses this path. Later draws on
the original surface must test against the depth of the previously drawn city.

The linked vitaGL has `STORE_DEPTH_STENCIL` disabled. Inspection of its ARM
`scene_reset` and `vglSetFramebufferStoreLoadMode` agrees with
[vitaGL a226645 gxm.c](https://github.com/Rinnegatamante/vitaGL/blob/a226645/source/gxm.c)
and [framebuffers.c](https://github.com/Rinnegatamante/vitaGL/blob/a226645/source/framebuffers.c):

- `glGenFramebuffers` initializes the depth flags without store/load.
- Attaching `GL_DEPTH24_STENCIL8` requests stencil storage, but does not enable
  preservation. The renderbuffer is a flag; each FBO owns hidden depth storage.
- On a target switch, `scene_reset` ends the GXM scene and starts another.
- Depth allocation copies the FBO's store/load flags into its GXM descriptor.
  With both flags clear, GXM is not instructed to store the tile depth at the
  scene end or load it when the target resumes. A correct `GL_LEQUAL` comparison
  alone cannot retain the wall's depth across that boundary.

0.9 calls `vglSetFramebufferStoreLoadMode(fbo, GL_TRUE, GL_TRUE)` once when
creating each camera-texture FBO. This sets both its persistent flags and its
descriptor, so it also works before lazy depth allocation. There is no extra
state change or scene reset on each draw. Explicit game depth clears remain.

### Executable verification

`tests/render_depth_arm.py` executes reVCS `rasterCreate` and `SetTarget`, and
the linked vitaGL framebuffer and `scene_reset` routines on Cortex-A9. It sets
up a 960×544 main target and a 480×272 auxiliary target, then executes
main → auxiliary → main → auxiliary → main. Hooks capture the actual descriptor
passed to `sceGxmBeginScene`. Colour texture setup, allocators, viewport/scissor
GPU commands and GXM services are replaced; the depth setup is the real ARM code.

| ELF | Five GXM scene submissions | Result |
|---|---|---|
| 0.8 | `store=false, load=false` | Fails preservation assertion |
| 0.9 | `store=true, load=true` | Passes preservation assertion |

The test also verifies that depth and stencil backing storage exist, differ
between targets, and stay attached when returning to the main target. The 0.9
ELF passes the existing city-buffer and startup regressions.

### Limits and cost

This proves the missing preservation flags in the shipped 0.8 code and the
corrected scene descriptors in 0.9. It does not render the screenshots or prove
that every visible artifact has the same cause. Full gameplay could not be run
in Cloud: there is no Vita/GXM emulator or local game data, and the supplied
Drive folder was inaccessible from this environment. Console visual verification
of 0.9 remains necessary.

Store/load adds GPU memory traffic at scene boundaries. Depth/stencil storage
was already allocated in 0.8. Any future optimization that discards depth for
temporary targets must distinguish those from surfaces that resume depth tests.
