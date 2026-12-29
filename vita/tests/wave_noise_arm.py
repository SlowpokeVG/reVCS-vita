#!/usr/bin/env python3
"""Compare complete water tiles and RNG consumption in the shipped ARM code."""
from pathlib import Path
import random
import re
import struct
import sys

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_FPSCR, UC_ARM_REG_S0
from game_cpu_arm import Machine

SURFACE, NOISE, BLOCK = 0x10014000, 0x10021000, 0x10025000
STREAMS = (0x10060000, 0x10070000, 0x10080000)
marks = (Path(__file__).resolve().parents[1] / 'platform/trace_marks.h').read_text()
names = re.findall(r'X\((\w+),', marks.split('#define REVCS_EXPERIMENTS(X)')[1].split('\n\n')[0])
OPTION = names.index('WaveNoiseCache')


def run(elf, cached):
    m = Machine(elf)
    sym, cpu = m.symbols, m.cpu
    rng = random.Random(93)
    calls = []
    random_fn = 0x100c0000
    cpu.mem_write(random_fn, b'\x70\x47')  # bx lr, after the hook supplies the float return
    def random_float(*_):
        calls.append(rng.randint(-65536, 65536))
        m.cpu.reg_write(UC_ARM_REG_S0, struct.unpack('<I', struct.pack('<f', calls[-1] / 65536))[0])
    cpu.hook_add(UC_HOOK_CODE, random_float, begin=random_fn, end=random_fn)
    m.put(sym['gpWaterNoise'], 'I', NOISE)
    m.put(sym['_ZN11CWaterLevel16msWavyWaterModelE'], 'I', BLOCK)
    m.put(BLOCK, 'B', 1)
    m.put(BLOCK + 4, '6I', STREAMS[0], 0, STREAMS[1], 0, STREAMS[2], 0)
    m.put(BLOCK + 0x38, '2I', 0x10035000, 0x10037000)
    m.put(BLOCK + 0x78, '2I', 17, 17)
    m.put(NOISE, '6I4f3I', 3, 3, 0x10026000, 0x10026100, 0, 1, 0, .8, .8, 0, 7, 7, random_fn | 1)
    for field in range(2):
        for x in range(9):
            m.put(0x10026000 + 256 * field + 4 * x, 'I', 0x10027000 + (x % 8) * 256 + field * 0x1000)
    m.call('_ZN6CNoise8GenerateEv', NOISE)
    if cached:
        m.put(sym['_ZN5revcs5trace11experimentsE'] + OPTION, 'B', 1)
    snapshots = []
    # Warm hit, field exchange, refresh of both fields, period change and a
    # change to the floating-point control register without any regeneration.
    for tick, (step, period, fpscr) in enumerate([
            (1, .8, 0x01c00000), (1, .8, 0x01c00000), (40, .8, 0x01c00000),
            (100, .8, 0x01c00000), (1, .6, 0x01c00000), (1, .6, 0), (1, .6, 0x01c00000)]):
        cpu.reg_write(UC_ARM_REG_FPSCR, fpscr)
        m.put(sym['_ZN6CTimer12ms_fTimeStepE'], 'f', step)
        m.put(sym['fNoisePersistence'], 'f', period)
        m.put(sym['_ZN6CTimer22m_snTimeInMillisecondsE'], 'I', 1733 + tick * 33)
        m.put(SURFACE, 'B', tick % 2)
        cpu.reg_write(UC_ARM_REG_S0, 0x3f000000)
        m.call('_ZN13CWaterSurface9CalcWavesEf', SURFACE)
        # Includes seam vertices, both surface buffers, gameplay heights,
        # and all 574 expanded strip positions, normals and UVs for the PS2 effects.
        snapshots.append((bytes(cpu.mem_read(SURFACE, 0x45e0)),
                          *(bytes(cpu.mem_read(p, 574 * 16)) for p in STREAMS),
                          len(calls), bytes(cpu.mem_read(NOISE + 0x10, 24))))
    if cached:
        assert m.read(sym['_ZN5revcs5trace4hitsE'] + OPTION * 4) == len(snapshots)
    return snapshots


if __name__ == '__main__':
    elf = sys.argv[1]
    reference = run(sys.argv[2] if len(sys.argv) > 2 else elf, False)
    optimized = run(elf, True)
    for tick, (old, new) in enumerate(zip(reference, optimized)):
        for field, a, b in zip(('surface', 'positions', 'UVs', 'normals', 'RNG count', 'noise clock'), old, new):
            assert a == b, (tick, field)
    assert reference[1][-2] == reference[0][-2]
    assert reference[2][-2] - reference[1][-2] == 8 * 8 * 4
    assert reference[3][-2] - reference[2][-2] == 2 * 8 * 8 * 4
    print('Wave-noise cache: identical ARM tiles, PS2 streams, field rollover, RNG and FP modes')
