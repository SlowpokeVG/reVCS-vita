# Vita build toolchain, GCC 15.2

Linux x86-64 VitaSDK archive used for reVCS Vita 0.9. Requires glibc 2.38 or newer. This branch keeps large build dependencies out of the source branch.

The two parts reconstruct the unchanged SDK archive verified by SHA256SUMS:

```sh
cat vitasdk-linux-x64.tar.xz.part-00 vitasdk-linux-x64.tar.xz.part-01 > vitasdk-linux-x64.tar.xz
sha256sum -c SHA256SUMS
tar -xJf vitasdk-linux-x64.tar.xz
```

The port bootstrap performs these steps automatically using an exact commit of this branch. It supplies libzip.so.4 separately and rebuilds the pinned vitaGL variant instead of using the SDK archive's older vitaGL library.

Compiler/toolchain: GCC 15.2.0, binutils 2.42, VitaSDK headers and import libraries, pthread-embedded, math-neon, vitaShaRK and SceShaccCgExt. No game data or console firmware is included. Runtime libshacccg.suprx must already be installed on the console.

Provenance: the SDK archive from SlowpokeVG/LanceVanceDance prebuilt commit e857064bcf8d01740cefb903370ee5597bb2ce11, copied without modification. Upstream SDK projects and source recipes are under https://github.com/vitasdk and https://github.com/vitasdk/buildscripts. The original local build recipes are retained in recipes/ for reference; the source branch's vita/toolchain/bootstrap.sh is the supported installer.
