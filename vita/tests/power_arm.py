#!/usr/bin/env python3
"""Check foreground keep-awake and trace-only touch in the linked Vita input path. The build for playing has no touch at all."""
import sys
from render_direct_arm import Machine, hooks


def check(path):
    m = Machine(path)
    hook = hooks(m)
    ticks = []
    hook('sceDisplayGetVcount', 0, lambda: vblank)
    hook('sceCtrlPeekBufferPositive', 3, lambda port, pad, count: 0)
    if 'sceTouchPeek' in m.symbols:
        hook('sceTouchPeek', 3, lambda port, data, count: 0)
    hook('sceKernelPowerTick', 1, lambda kind: ticks.append((vblank, kind)))
    hook('sceClibMemset', 3, lambda dst, val, n: m.cpu.mem_write(dst, bytes([val & 255]) * n) or dst)
    for vblank in (0xfffffff0, 0xfffffff0, 0x2b, 0x2c, 0x67, 0x68):
        m.call('_Z13WindowPicturev')
    # DEFAULT (0) resets the display and standby timers. Calls remain one
    # second apart, including when pictures share or skip vblanks.
    assert ticks == [(0xfffffff0, 0), (0x2c, 0), (0x68, 0)], ticks
    print('Vita keep-awake: full power tick with idle pad at 60-vblank intervals OK')


def input_path(path):
    m = Machine(path)
    hook = hooks(m)
    actions = []
    hook('sceCtrlSetSamplingMode', 1, lambda mode: 0)
    traced = '_ZN5revcs5trace3tapEv' in m.symbols
    hook('sceTouchSetSamplingState', 2, lambda port, state: 0)
    hook('sceKernelPowerTick', 1, lambda kind: 0)
    hook('sceClibMemset', 3, lambda dst, val, n: m.cpu.mem_write(dst, bytes([val & 255]) * n) or dst)
    hook('sceDisplayGetVcount', 0, lambda: vblank)
    if traced:
        hook('_ZN5revcs5trace3tapEv', 0, lambda: actions.append('next'))
        hook('_ZN5revcs5trace9toggleHudEv', 0, lambda: actions.append('hide'))

    def controller(port, dest, count):
        m.put(dest + 8, 'I4B', buttons, 140, 132, 128, 127)
        return 1

    def screen(port, dest, count):
        m.put(dest + 12, 'IBBhh', contacts, 1, 0, x, y)
        return 1

    hook('sceCtrlPeekBufferPositive', 3, controller)
    hook('sceTouchPeek', 3, screen)
    m.call('_Z10WindowInitv')
    samples = [(1, 1450, 250), (1, 900, 250), (0, 0, 0), (1, 900, 250),
               (1, 1450, 900), (0, 0, 0), (1, 900, 900), (0, 0, 0), (1, 200, 900)]
    for vblank, (contacts, x, y) in enumerate(samples, 60):
        buttons = 0x4000 if vblank % 2 else 0x200  # physical X and R
        m.call('_Z13WindowPicturev')
        assert m.call('_Z17WindowControllersv') == (0x40 if buttons == 0x4000 else 8)
    assert actions == (['next', 'hide'] if traced else []), actions

    # taps for the game (TouchTaps.cpp): what the platform reads from the glass until the finger is away again
    tapped = m.symbols['_ZL7gTapped']
    def tap(*path):
        nonlocal vblank, contacts, x, y
        m.put(tapped, 'I', 0)
        for contacts, x, y in path + ((0, 0, 0),):
            vblank += 1
            m.call('_Z13WindowPicturev')
        got = m.read(tapped)
        return got and ((got - 1 & 0xFFFF), got - 1 >> 16)
    tap()  # the last finger of the samples
    assert tap((1, 1740, 130)) == (906, 119)  # the weapon
    assert tap(*[(1, 205, 910)] * 20) == (106, 836)  # the radar, a slow one
    assert not tap(*[(1, 205, 910)] * 21)  # a thumb that lies there
    assert not tap((1, 205, 910), (1, 280, 910))  # a swipe
    assert not tap((1, 205, 910), (2, 205, 910))  # two fingers
    assert len(actions) == (2 if traced else 0), actions
    print('Vita input:', 'the middle changes the debug HUD,' if traced else '', 'taps and physical buttons reach the game OK')


if __name__ == '__main__':
    check(sys.argv[1])
    input_path(sys.argv[1])
