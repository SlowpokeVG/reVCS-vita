#!/usr/bin/env python3
"""Check foreground keep-awake calls with a stationary pad across vblank wrap."""
import sys
from render_direct_arm import Machine, hooks


def check(path):
    m = Machine(path)
    hook = hooks(m)
    ticks = []
    hook('sceDisplayGetVcount', 0, lambda: vblank)
    hook('sceCtrlPeekBufferPositive', 3, lambda port, pad, count: 0)
    hook('sceKernelPowerTick', 1, lambda kind: ticks.append((vblank, kind)))
    hook('sceClibMemset', 3, lambda dst, val, n: m.cpu.mem_write(dst, bytes([val & 255]) * n) or dst)
    for vblank in (0xfffffff0, 0xfffffff0, 0x2b, 0x2c, 0x67, 0x68):
        m.call('_Z13WindowPicturev')
    # DEFAULT (0) resets the display and standby timers. Calls remain one
    # second apart, including when pictures share or skip vblanks.
    assert ticks == [(0xfffffff0, 0), (0x2c, 0), (0x68, 0)], ticks
    print('Vita keep-awake: full power tick with idle pad at 60-vblank intervals OK')


if __name__ == '__main__':
    check(sys.argv[1])
