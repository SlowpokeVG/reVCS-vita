#!/bin/bash
# Builds vitaGL (upstream + vitagl-direct.patch) and installs it into the
# VitaSDK used here, with a stamp that quick_rebuild.sh checks.
#
# Since 0.39 the port uses upstream vitaGL a226645 (29 Nov 2026) with the
# default flags. Until 0.38 it was 2bdbe89 (23 Sep 2026) + Burnout's patch.
# That version has a race in the garbage collector: its thread advanced the
# purge-list indices (frame_purge_idx, frame_elem_purge_idx) while the GL
# thread appended to the list (mark_as_dirty), so entries could be lost or
# freed late; upstream fixed it in f9990d6 (26 Nov: the index advances in
# vglSwapBuffers) and 9da8357 (25 Nov: no 1 s sleeps in the out-of-memory
# path). The port used only vglEnableStateCache(GL_FALSE) from the patch,
# which is vanilla behaviour, so the patch is not needed.
#
# Note: the prebuilt toolchain's old libvitaGL.a was built without
# HAVE_PTHREAD (its GC thread is a sceKernelCreateThread thread; with
# HAVE_PTHREAD=1 gxm.c does not even compile with GCC 15: no pthread.h).
# The default flags give the same thread model.
#
# 0.57: built with HAVE_SHADER_CACHE=1 (compiled shaders are kept on the
# memory card by a hash of their source: the port sets the folder with
# vglSetShaderCachePath). The stamp is "a226645+sc" so that a library built
# without the option is not taken for this one.
#
# 27 Dec (GL-4): vitagl-direct.patch adds five functions, vglDirect*: a draw of
# a retained mesh without the per-draw work of glDrawElements (its comment in
# vitaGL.h, docs/TASK_GL_4_VITAGL.md). Nothing of the library's own draws
# changes. Upstream after a226645 has two commits (GameOS support, the upload
# of NPOT mip levels in glTexSubImage2D) and no speed work: nothing to take.
#
# Usage: tools/toolchain/build_vitagl.sh [work dir]   (~10 s on 2 cores)
#   DRY=1: build in the work dir, install nothing (tools/host_run/gxm).
set -euo pipefail
COMMIT=a226645
STAMP=$COMMIT+sc+direct
PATCH="$(cd "$(dirname "$0")" && pwd)/vitagl-direct.patch"
export VITASDK=${VITASDK:-/home/claude/vitasdk}
export PATH="$VITASDK/bin:$PATH"
WORK=${1:-/home/claude/vitagl-$COMMIT}
if [ ! -d "$WORK/.git" ] && [ ! -f "$WORK/.git" ]; then
  git clone --filter=blob:none https://github.com/Rinnegatamante/vitaGL "$WORK"
fi
cd "$WORK"
git fetch -q origin 2>/dev/null || true
git checkout -q "$COMMIT"
git checkout -q -- .
git apply --whitespace=nowarn "$PATCH"
make clean >/dev/null 2>&1 || true
make -j"$(nproc)" HAVE_SHADER_CACHE=1 > build.log 2>&1 || { tail -20 build.log; exit 1; }
if [ -n "${DRY:-}" ]; then echo "vitaGL $STAMP built in $WORK, not installed"; exit 0; fi
LIB="$VITASDK/arm-vita-eabi/lib"
INC="$VITASDK/arm-vita-eabi/include"
if [ ! -f "$LIB/libvitaGL.version" ] && [ ! -f "$LIB/libvitaGL-old.a" ]; then
  cp "$LIB/libvitaGL.a" "$LIB/libvitaGL-old.a"   # whatever was there before
  cp "$INC/vitaGL.h" "$INC/vitaGL-old.h"
fi
cp libvitaGL.a "$LIB/libvitaGL.a"
cp source/vitaGL.h "$INC/vitaGL.h"
echo "$STAMP" > "$LIB/libvitaGL.version"
echo "vitaGL $STAMP installed into $LIB"
