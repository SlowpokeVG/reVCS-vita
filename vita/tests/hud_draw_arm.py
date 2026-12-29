#!/usr/bin/env python3
"""Execute the linked HUD pass and intercept the GL driver, not the renderer."""
import sys
from render_direct_arm import Machine, hooks
from unicorn.arm_const import UC_ARM_REG_R1

gl = '_ZN2rw3gl3'
trace = '_ZN5revcs5trace'


def check(path):
    m = Machine(path)
    hook = hooks(m)
    sym, cpu = m.symbols, m.cpu
    commands, reads, clocks, states = [], [], [], []
    phase = sym[trace + '7currentE']
    counters = sym[gl + '5gVitaE']
    shader, atlas = 0x10080000, 0x10090000
    data = shader + 128
    m.put(shader + 16, 'I', data)
    m.put(data + 64 * 24 + 8, 'i4xI', -1, 1)  # no flip uniform, position attribute
    m.put(sym[gl + '13currentShaderE'], 'I', shader)
    m.put(sym[gl + 'L9gFPSAtlasE'], 'I', atlas)
    m.put(phase, 'I', 25)  # Present
    m.put(counters, 'II', 512, 98210)
    before = cpu.mem_read(counters, 56)
    now = 100000

    def clock():
        clocks.append(now)
        cpu.reg_write(UC_ARM_REG_R1, 0)
        return now

    def draw(mode, n, typ, indices):
        assert mode == 4 and typ == 0x1403 and indices
        assert m.read(phase) == 78  # TraceHUD, not Submit or the in-game Hud
        assert 0 < n < 6 * 512 and n % 6 == 0
        commands.append(n)

    hook('__getreent', 0, lambda: sym['_impure_data'])
    hook('sceClibMemset', 3, lambda d, v, n: cpu.mem_write(d, bytes([v & 255]) * n) or d)
    for name in ('sceClibMemcpy', 'sceClibMemmove'):
        hook(name, 3, lambda d, s, n: cpu.mem_write(d, bytes(cpu.mem_read(s, n))) or d)
    hook('sceKernelGetProcessTimeWide', 0, clock)
    hook(trace + '13readResourcesERNS0_9ResourcesEj', 2, lambda _, section: reads.append(section))
    hook('_ZN2rw17GetRenderStatePtrEi', 0, lambda: 0x555)
    hook('_ZN2rw14GetRenderStateEi', 0, lambda: 3)
    for name in ('_ZN2rw17SetRenderStatePtrEiPv', '_ZN2rw14SetRenderStateEij'):
        hook(name, 2, lambda _, value: states.append(value))
    for name in ('glBindBuffer', 'glEnable', 'glDisable', 'glDepthMask', 'glDepthFunc',
                 'glVertexAttribPointer', 'glEnableVertexAttribArray', 'glDisableVertexAttribArray'):
        hook(name, 0, lambda: 0)
    hook('glDrawElements', 4, draw)

    def frame(visible):
        n, t, s, r = map(len, (commands, clocks, states, reads))
        m.call(gl+'11VitaDrawFPSEPNS0_6ShaderE', shader)
        assert m.read(phase) == 25 and cpu.mem_read(counters, 56) == before
        assert len(commands) == n + visible and len(clocks) == t + 2 * visible
        if visible:
            assert states[s:] == [atlas, 1, 0x555, 3], states[s:]
        else:
            assert len(states) == s and len(reads) == r

    frame(False)
    for page in range(1, 8):
        m.call(trace+'3tapEv')
        frame(True)
        now += 20000
        frame(True)
        assert commands[-2] == commands[-1]
        if page == 5:
            assert reads == [1, 2], reads  # CPU and GPU share a clock refresh
            m.call(trace+'9toggleHudEv')
            now += 1200000
            frame(False)
            m.call(trace+'9toggleHudEv')
            frame(True)
            assert reads == [1, 2, 2]  # restored Memory
    assert reads == [1, 2, 2, 4]
    m.call(trace+'3tapEv')
    frame(False)
    print('ARM HUD: one draw per visible page, state/phase and game counters preserved, '
          'rate-limited queries, hidden pass skips clocks, resources and GL')


if __name__ == '__main__':
    check(sys.argv[1])
