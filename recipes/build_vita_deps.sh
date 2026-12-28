#!/bin/bash
# Builds the Vita libraries the port links: math-neon, vitaShaRK, SceShaccCgExt,
# taiHEN stubs and vitaGL (upstream a226645 since 0.39; until 0.38 Burnout-Vita's
# commit 2bdbe89 with its patch: GXM state cache, framebuffer valid region).
set -euo pipefail
export VITASDK=/home/claude/vitasdk
export PATH="$VITASDK/bin:$PATH"
SRC=/home/claude/vitasdk-src
LOG=/home/claude/vitasdk-build/deps.log
say() { echo "[$(date +%H:%M:%S)] $*" | tee -a "$LOG"; }
J=2

say "math-neon"
cd $SRC/math-neon
make clean >/dev/null 2>&1 || true
make -j$J > $SRC/../vitasdk-build/mathneon.log 2>&1
make install >> $SRC/../vitasdk-build/mathneon.log 2>&1

# taiHEN stubs: made from the export list with vita-toolchain NIDs (see taihen-stubs/)
say "SceShaccCgExt"
rm -rf /home/claude/vitasdk-build/shacccgext && mkdir -p /home/claude/vitasdk-build/shacccgext && cd /home/claude/vitasdk-build/shacccgext
cmake $SRC/SceShaccCgExt -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake -DCMAKE_BUILD_TYPE=Release "-DCMAKE_C_FLAGS=-std=gnu11 -Wno-error=int-conversion -Wno-error=incompatible-pointer-types" > cfg.log 2>&1
make -j$J > build.log 2>&1
make install > install.log 2>&1

say "vitaShaRK"
cd $SRC/vitaShaRK
make clean >/dev/null 2>&1 || true
make -j$J > /home/claude/vitasdk-build/vitashark.log 2>&1
make install >> /home/claude/vitasdk-build/vitashark.log 2>&1

say "vitaGL"
# Until 0.38: 2bdbe89 + Burnout's patch (tools/toolchain/burnout-vitagl.patch).
# Since 0.39: upstream a226645, default flags (see build_vitagl.sh).
"$(dirname "$0")"/build_vitagl.sh $SRC/vitaGL >> /home/claude/vitasdk-build/vitagl.log 2>&1
say "deps done"
