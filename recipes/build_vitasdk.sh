#!/bin/bash
# Builds a VitaSDK-equivalent toolchain from sources reachable in this sandbox:
#   binutils 2.42 (Ubuntu binutils-source) + vitasdk patches
#   GCC 15.2.0 (gcc-mirror git tag) + vitasdk patches
#   vitasdk/newlib, vitasdk/pthread-embedded, vitasdk/vita-headers, vitasdk/vita-toolchain
# Configure flags follow vitasdk/buildscripts (cmake/recipes/*).
# Usage: build_vitasdk.sh [step...]   steps: binutils toolchain headers gcc1 newlib pthread gcc2
set -euo pipefail
SRC=/home/claude/vitasdk-src
BLD=/home/claude/vitasdk-build
export VITASDK=/home/claude/vitasdk
TARGET=arm-vita-eabi
J=2
mkdir -p "$BLD" "$VITASDK"
export PATH="$VITASDK/bin:$PATH"
LOG=$BLD/steps.log
say() { echo "[$(date +%H:%M:%S)] $*" | tee -a "$LOG"; }

GCC_COMMON=(
  --enable-languages=c,c++ --disable-decimal-float --disable-libcc1 --disable-libffi
  --disable-libmudflap --disable-libquadmath --disable-libssp --disable-libstdcxx-pch
  --disable-nls --disable-shared --disable-tls --with-gnu-as --with-gnu-ld --with-newlib
  --without-zstd --disable-multilib --with-arch=armv7-a --with-tune=cortex-a9 --with-fpu=neon
  --with-float=hard --with-mode=thumb --with-pkgversion=vcs-vita-local
  "--with-host-libstdcxx=-static-libgcc -static-libstdc++ -lm"
)

step_binutils() {
  say "binutils: patch"
  local s=$SRC/binutils-src/binutils-2.42
  cd "$s"
  if [ ! -f .vita_patched ]; then
    # 0001 does not apply as-is to 2.42: same two lines, inserted after the
    # CREATE_PIE data address line of elf.sc.
    python3 - <<'EOF'
p='ld/scripttempl/elf.sc'
s=open(p).read()
anchor='  ${CREATE_PIE+. = ${SHLIB_DATA_ADDR-${DATA_SEGMENT_ALIGN}};}\n'
assert s.count(anchor)==1
s=s.replace(anchor, anchor+'\n  /* Vita load segments require 64 KiB alignment and optional headroom for SCE metadata */\n  . += DEFINED(__sce_headroom) ? __sce_headroom : 0;\n  . = ALIGN(0x10000);\n')
open(p,'w').write(s)
EOF
    for p in 0002 0003 0004 0005; do patch -p1 < $SRC/buildscripts/patches/binutils/${p}-*.patch; done
    cp $SRC/buildscripts/config.guess $SRC/buildscripts/config.sub .
    touch .vita_patched
  fi
  rm -rf "$BLD/binutils" && mkdir -p "$BLD/binutils" && cd "$BLD/binutils"
  say "binutils: configure"
  CFLAGS="-std=gnu11 -O2" "$s/configure" --target=$TARGET --prefix=$VITASDK \
    --with-sysroot=$VITASDK/$TARGET --disable-nls --disable-werror --disable-separate-code \
    --enable-interwork --enable-plugins --without-zstd --disable-gdb --disable-gdbserver \
    --disable-sim --disable-gprofng --with-pkgversion=vcs-vita-local > configure.log 2>&1
  say "binutils: build"
  make -j$J MAKEINFO=true INFO_DEPS= > build.log 2>&1
  make install MAKEINFO=true INFO_DEPS= > install.log 2>&1
  say "binutils: done ($($TARGET-ld --version | head -1))"
}

step_toolchain() {
  export PKG_CONFIG_PATH=/home/claude/vitasdk-deps/lib/pkgconfig:${PKG_CONFIG_PATH:-}
  say "vita-toolchain: build"
  rm -rf "$BLD/vita-toolchain" && mkdir -p "$BLD/vita-toolchain" && cd "$BLD/vita-toolchain"
  cmake -G Ninja $SRC/vita-toolchain -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$VITASDK \
    -DUSE_BUNDLED_ENDIAN_H=ON -DCMAKE_C_FLAGS=-I/home/claude/vitasdk-deps/include -DCMAKE_CXX_FLAGS=-I/home/claude/vitasdk-deps/include > configure.log 2>&1
  ninja -j$J > build.log 2>&1
  ninja install > install.log 2>&1
  say "vita-toolchain: done ($(ls $VITASDK/bin | grep -c vita-) tools)"
}

step_headers() {
  say "vita-headers: stubs"
  rm -rf "$BLD/vita-headers" && mkdir -p "$BLD/vita-headers" && cd "$BLD/vita-headers"
  vita-libs-gen-2 -yml=$SRC/vita-headers/db -output=. > gen.log 2>&1
  make ARCH=$VITASDK/bin/$TARGET -j$J > build.log 2>&1
  mkdir -p $VITASDK/$TARGET/lib $VITASDK/$TARGET/include $VITASDK/share/vita-headers
  cp *.a $VITASDK/$TARGET/lib/
  cp -r $SRC/vita-headers/include/. $VITASDK/$TARGET/include/
  cp $SRC/vita-headers/vita.header_warn.cmake $VITASDK/$TARGET/ 2>/dev/null || true
  cp -r $SRC/vita-headers/db $VITASDK/share/vita-headers/
  say "vita-headers: done ($(ls $VITASDK/$TARGET/lib/*.a | wc -l) stub libs)"
}

patch_gcc() {
  cd $SRC/gcc
  if [ ! -f .vita_patched ]; then
    for p in $SRC/buildscripts/patches/gcc/*.patch; do patch -p1 < "$p"; done
    touch .vita_patched
  fi
}

step_gcc1() {
  patch_gcc
  say "gcc stage1: configure"
  rm -rf "$BLD/gcc1" && mkdir -p "$BLD/gcc1" && cd "$BLD/gcc1"
  $SRC/gcc/configure --target=$TARGET --prefix=$VITASDK --with-sysroot=$VITASDK/$TARGET \
    "${GCC_COMMON[@]/--enable-languages=c,c++/--enable-languages=c}" \
    --without-headers --disable-threads --disable-libgomp --disable-libstdcxx \
    > configure.log 2>&1
  say "gcc stage1: build"
  make -j$J all-gcc all-target-libgcc MAKEINFO=true > build.log 2>&1
  make install-gcc install-target-libgcc MAKEINFO=true > install.log 2>&1
  say "gcc stage1: done"
}

step_newlib() {
  say "newlib: configure"
  rm -rf "$BLD/newlib" && mkdir -p "$BLD/newlib" && cd "$BLD/newlib"
  $SRC/newlib/configure "CFLAGS_FOR_TARGET=-g -O2 -ffunction-sections -fdata-sections" \
    --target=$TARGET --prefix=$VITASDK \
    --enable-newlib-io-long-long --enable-newlib-register-fini --disable-newlib-supplied-syscalls \
    --enable-newlib-long-time_t --disable-nls --enable-newlib-iconv --enable-newlib-mb --enable-newlib-io-c99-formats \
    > configure.log 2>&1
  say "newlib: build"
  make -j$J MAKEINFO=true > build.log 2>&1
  make install MAKEINFO=true > install.log 2>&1
  say "newlib: done"
}

step_pthread() {
  say "pthread-embedded: build"
  cd $SRC/pthread-embedded/platform/vita
  make clean > /dev/null 2>&1 || true
  make PREFIX=$VITASDK > $BLD/pthread_build.log 2>&1
  make PREFIX=$VITASDK/$TARGET install > $BLD/pthread_install.log 2>&1
  say "pthread-embedded: done"
}

step_gcc2() {
  patch_gcc
  say "gcc final: configure"
  rm -rf "$BLD/gcc2" && mkdir -p "$BLD/gcc2" && cd "$BLD/gcc2"
  $SRC/gcc/configure --target=$TARGET --prefix=$VITASDK --libdir=$VITASDK/lib \
    --libexecdir=$VITASDK/lib --with-sysroot=$VITASDK/$TARGET \
    "${GCC_COMMON[@]}" --with-headers=yes --enable-threads=posix --disable-libgomp \
    > configure.log 2>&1
  say "gcc final: build"
  make -j$J MAKEINFO=true > build.log 2>&1
  make install MAKEINFO=true > install.log 2>&1
  say "gcc final: done ($($TARGET-g++ --version | head -1))"
}

steps=("$@")
[ ${#steps[@]} -eq 0 ] && steps=(binutils toolchain headers gcc1 newlib pthread gcc2)
current=""
trap 'say "FAILED at $current (line $LINENO)"' ERR
for s in "${steps[@]}"; do
  current=$s
  "step_$s"
done
say "ALL DONE"
