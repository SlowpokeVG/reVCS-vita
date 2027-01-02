#!/usr/bin/env python3
"""The build for playing: nothing of the recorder is in it, and the counter of pictures is one draw when it is wanted and nothing when it is not."""
import struct
import sys
from pathlib import Path
from render_direct_arm import Machine, hooks
from unicorn.arm_const import UC_ARM_REG_R1

gl, trace = '_ZN2rw3gl3', '_ZN5revcs5trace'


def letters(m, at, count):
    """What the quads of a batch show, by the place of each in the atlas (fps_overlay.h)"""
    text = ''
    for i in range(count):
        v = struct.unpack('<16f', m.cpu.mem_read(at + 64 * i, 64))
        column, row = round(v[2] * 256 / 6), round(v[3] * 128 / 9)
        text += chr(32 + column + 32 * (row % 2))
    return text


def check(path):
    data = Path(path).read_bytes()
    for word in (b'trace.bin', b'STREET SERIES', b'FRAME LOG', b'launch.txt', b'reVCS TRACE', b'REVCS_TRACE 1'):
        assert word not in data, word
    m = Machine(path)
    sym, cpu, hook = m.symbols, m.cpu, hooks(m)
    gone = [s for s in sym if s.startswith((trace + '4hits', trace + '11experiments', trace + '7current', trace + '11processTest', trace + '4mark'))]
    assert not gone, gone
    shader, atlas = 0x10080000, 0x10090000
    values = shader + 128
    m.put(shader + 16, 'I', values)
    m.put(values + 64 * 24 + 8, 'i4xI', -1, 1)
    m.put(sym[gl + '13currentShaderE'], 'I', shader)
    m.put(sym[gl + 'L9gFPSAtlasE'], 'I', atlas)
    wanted, now, draws = [0], [5_000_000], []

    def clock():
        cpu.reg_write(UC_ARM_REG_R1, now[0] >> 32)
        return now[0] & 0xffffffff

    hook('__getreent', 0, lambda: sym['_impure_data'])
    hook('sceClibMemset', 3, lambda d, v, n: cpu.mem_write(d, bytes([v & 255]) * n) or d)
    for name in ('sceClibMemcpy', 'sceClibMemmove'):
        hook(name, 3, lambda d, s, n: cpu.mem_write(d, bytes(cpu.mem_read(s, n))) or d)
    hook('sceKernelGetProcessTimeWide', 0, clock)
    hook('_Z10GetSetting8eSetting', 1, lambda _: wanted[0])
    hook('_ZN2rw17GetRenderStatePtrEi', 0, lambda: 0x555)
    hook('_ZN2rw14GetRenderStateEi', 0, lambda: 3)
    for name in ('_ZN2rw17SetRenderStatePtrEiPv', '_ZN2rw14SetRenderStateEij', 'glBindBuffer', 'glEnable', 'glDisable', 'glDepthMask',
                 'glDepthFunc', 'glVertexAttribPointer', 'glEnableVertexAttribArray', 'glDisableVertexAttribArray'):
        hook(name, 0, lambda: 0)
    hook('glDrawElements', 4, lambda mode, n, kind, indices: draws.append(n) and 0 or 0)
    batch = next(sym[s] for s in sym if s.startswith('_ZZ' + trace[2:] + '7overlay') and s.endswith('batch'))

    def second(period):
        before = len(draws)
        for _ in range(round(1_500_000 / period)):
            m.call(gl + '11VitaDrawFPSEPNS0_6ShaderE', shader)
            m.call(trace + '9presentedEyjjjj', now[0] & 0xffffffff, now[0] >> 32, 0, 0)
            now[0] += period
        return len(draws) - before

    assert second(16683) == 0
    wanted[0] = 1
    for period, shown in ((16683, ('59', '60')), (33366, ('29', '30')), (25000, ('40',))):
        drawn = second(period)
        assert abs(drawn - round(1_500_000 / period)) <= 1, drawn  # one for each picture
        assert draws[-1] == 12, draws[-1]
        text = letters(m, batch, 2)
        assert text in shown, (period, text)
    wanted[0] = 0
    second(16683)
    assert second(16683) == 0
    print('Release: no recorder, no launcher; the counter is one draw of two letters, 60 / 30 / 40 read right, nothing when it is off')


if __name__ == '__main__':
    check(sys.argv[1])
