#!/usr/bin/env python3
"""Compare linked ARM visibility snapshots to the ordered serial renderer."""
from pathlib import Path
import random
import re
import struct
import sys

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_FPSCR, UC_ARM_REG_S0, UC_ARM_REG_S1, UC_ARM_REG_S2

from render_direct_arm import Machine, hooks

IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)
EXPERIMENTS = re.findall(
    r'X\((\w+),', (Path(__file__).resolve().parents[1] / 'platform/trace_marks.h').read_text()
    .split('#define REVCS_EXPERIMENTS(X)')[1].split('\n\n')[0])
SREGS = UC_ARM_REG_S0, UC_ARM_REG_S1, UC_ARM_REG_S2


def symbol(m, fragment):
    names = [name for name in m.symbols if fragment in name]
    assert len(names) == 1, (fragment, names)
    return names[0]


def data(m, name):
    return m.symbols[symbol(m, name)]


def floats(m, *values):
    for reg, val in zip(SREGS, values):
        m.cpu.reg_write(reg, struct.unpack('<I', struct.pack('<f', val))[0])


def option(m, name, value):
    m.put(m.symbols['_ZN5revcs5trace11experimentsE'] + EXPERIMENTS.index(name), 'B', value)


def hits(m, name):
    return m.read(m.symbols['_ZN5revcs5trace4hitsE'] + 4 * EXPERIMENTS.index(name))


def boxes(path):
    m = Machine(path)
    rng = random.Random(149)
    cpu, box = m.cpu, 0x10010000
    planes = data(m, 'gVu0Planes')
    m.put(data(m, 'gCullingDirty'), 'I', 0)
    option_name = 'FastBoxCull'
    checked = 0
    seen = set()

    def classify(fast, model):
        option(m, option_name, fast)
        result = m.call('_Z9TestBoundPK5RslV4i', box, model)
        assert m.call('_Z20GetCurrentVisibilityv') == result
        return result

    for mode in (0x01c00000, 0):
        cpu.reg_write(UC_ARM_REG_FPSCR, mode)
        for model in (0, 1):
            # Use separate world and model planes. Rotate the ambiguous
            # distance through every bit of the frustum and guard band.
            base = planes + (model + 1) * 192
            for i in range(200):
                if i < 48:
                    m.put(box, '8f', -1, -1, -1, 1, 1, 1, 1, 1)
                    for group in range(3):
                        m.put(base + 64*group, '16f', *IDENTITY[:12], -3, -3, -3, -3)
                    m.put(base + 176, 'f', 0)  # intersect one frustum plane
                    group, row = divmod(i // 4, 4)
                    m.put(base + 64*group + 48 + 4*row, 'f',
                          (-1.00000012, -1, 0, 1)[i%4])
                else:
                    m.put(base, '48f', *(rng.uniform(-3, 3) for _ in range(48)))
                    low = [rng.uniform(-2, 0) for _ in range(3)]
                    high = [x + rng.uniform(0, 3) for x in low]
                    m.put(box, '8f', *low, 1, *high, 1)
                expected = classify(False, model)
                assert classify(True, model) == expected, (mode, model, i)
                seen.add(expected)
                checked += 1
    assert seen == {0, 1, 2} and hits(m, option_name) == checked

    instructions = []
    handle = cpu.hook_add(UC_HOOK_CODE, lambda uc, addr, *_: instructions.append(addr))
    cpu.ctl_flush_tb()
    for group in range(3):
        m.put(base + 64*group, '16f', *IDENTITY[:12], -3, -3, -3, -3)
    m.put(box, '8f', -1, -1, -1, 1, 1, 1, 1, 1)
    assert classify(False, 1) == 1
    old = len(instructions)
    instructions.clear()
    assert classify(True, 1) == 1
    cpu.hook_del(handle)
    assert len(instructions) < old
    print(f'ARM box culling: {checked} class and visibility results equal, inside {old} -> {len(instructions)} instructions')


def fixture(path):
    m = Machine(path)
    cpu, hook = m.cpu, hooks(m)
    hook('sceClibMemcpy', 3, lambda d, s, n: cpu.mem_write(d, bytes(cpu.mem_read(s, n))) or d)
    hook('sceClibMemset', 3, lambda d, v, n: cpu.mem_write(d, bytes([v & 255]) * n) or d)
    pending, finished, late = {}, set(), []

    def submit(kind, fn):
        pending[kind] = fn
        finished.discard(kind)

    hook(symbol(m, 'render8reusable'), 1, lambda job: job not in pending)
    hook(symbol(m, 'render7prepare'), 2, submit)
    hook(symbol(m, 'render5ready'), 1, lambda job: job in finished)
    hook(symbol(m, 'render4late'), 1, late.append)

    def execute(job):
        m.symbols['prepared visibility entry'] = pending.pop(job)
        m.call('prepared visibility entry')
        finished.add(job)

    return m, pending, late, execute


def water(path):
    m, pending, late, execute = fixture(path)
    cpu = m.cpu
    hooks(m)(symbol(m, 'CanSeeWaterFromCurrArea'), 0, lambda: 1)
    block, inside, clipped, rgba = 0x10010000, 0x10011000, 0x10012000, 0x10013000
    m.put(data(m, 'msWaterModelE') + 12, 'I', block)
    m.put(block + 0x40, '8f', 0, 0, -0.5, 1, 256, 256, 0.5, 1)
    m.put(block + 0x68, '3I', 50, inside, clipped)
    display = m.symbols['gDisplayList']
    camera = m.symbols['TheCamera']
    pos = data(m, 'gCurrentViewOffs')
    # Include both capped and uncapped inside/clipped lists at different views
    # and a smaller distance to exercise the exact distance gate.
    seen = set()
    for case, (x, y, z, far, offset, radius) in enumerate([
            (-782, -22, 10, 3200, (0, 0, 0), 1200),
            (1020, 1600, 45, 6500, (250, -360, 24), 2400),
            (0, -350, 60, 10000, (-63, -127, -7), 4000),
            (0, 0, 8, 1100, (0, 0, 0), 16)]):
        cpu.reg_write(UC_ARM_REG_FPSCR, 0x01c00000 if case & 1 else 0)
        m.put(camera + 48, '4f', x, y, z, 1)
        m.put(pos, '4f', *offset, 0)
        # Fix both ends of the height-dependent radius so the preparer
        # and renderer receive the same exact range in this fixture.
        m.put(m.symbols['fWaterDrawDistLow'], 'f', radius)
        m.put(m.symbols['fWaterDrawDistHigh'], 'f', radius)
        m.put(data(m, 'gFrustum'), '4f', 1, 1.6, 1, far)
        m.put(data(m, 'gGuardBand'), '2f', 0.8, 0.9)
        m.put(data(m, 'gViewMatrix'), '16f',
              1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, -x, -z, -y, 1)

        def draw(cached):
            option(m, 'ParallelWater', cached)
            m.put(display + 0x14, '3I', 0, display + 0x20, display + 0x20 + 0xe6670)
            m.put(block + 0x60, '2I', 0, 0)
            m.put(data(m, 'gCullingDirty'), 'I', 7)
            floats(m, x, y, radius * radius)
            m.call(symbol(m, 'CWaterLevel14RenderFarWater'), rgba)
            chunks = []
            for i, address in enumerate((inside, clipped)):
                count = m.read(block + 0x60 + 4*i)
                assert count <= 50
                chunks.append(tuple(bytes(cpu.mem_read(m.read(address+4*j), 64)) for j in range(count)))
            seen.add(tuple(map(len, chunks)))
            world = bytes(cpu.mem_read(data(m, 'gWorldMatrix'), 64))
            return tuple(chunks), world, m.call('_Z20GetCurrentVisibilityv')

        baseline = draw(False)
        option(m, 'ParallelWater', True)
        before = hits(m, 'ParallelWater')
        prepare = symbol(m, 'CWaterLevel20PrepareFarVisibility')
        m.call(prepare, 0)
        assert 0 not in pending
        m.call(prepare, 1)
        assert 0 in pending
        assert draw(True) == baseline and hits(m, 'ParallelWater') == before and late[-1] == 0
        execute(0)
        assert draw(True) == baseline and hits(m, 'ParallelWater') == before + 1
        # Offsets have changed since this job. The stale results must never be consumed.
        m.put(pos, '4f', offset[0] + 32, offset[1], offset[2], 0)
        moved = draw(False)
        assert draw(True) == moved and hits(m, 'ParallelWater') == before + 1
    assert any(a and b for a, b in seen) and any(a == 50 or b == 50 for a, b in seen), seen
    print('Far water ARM: ordered/capped tile lists, world state, late/stale fallback and both FP modes OK')


def city(path):
    m, pending, _, execute = fixture(path)
    cpu, camera = m.cpu, m.symbols['TheCamera']
    view = camera + 0xa00
    point, stream, current, sector, instances = (0x10030000 + i*4096 for i in range(5))
    m.put(stream + 0x248, 'I', current)
    m.put(current + 8, 'I', 1)
    m.put(current + 0x20, 'I', sector)
    m.put(data(m, 'ms_fNearClipZ'), 'f', 2)
    m.put(data(m, 'ms_fFarClipZ'), 'f', 130)
    m.put(camera + 0xab0, '16f', 1, -1, 0, 0, -1, -1, 0, 0,
          0, -1, 1, 0, 0, -1, -1, 0)
    option(m, 'ParallelCity', True)
    rng = random.Random(910)
    spheres = [(0, 2, 0, 0.0), (0, 130, 0, -0.0), (0, -1, 0, 0), (0, 10, 0, 2),
               (12, 10, 0, 2), (0, 0, 0, 1)]
    spheres.extend((rng.uniform(-170, 170), rng.uniform(1, 140), rng.uniform(-120, 120),
                    rng.uniform(0, 10)) for _ in range(400))
    stride = 80
    m.put(sector + 8, '7I', instances, instances + 4*stride, instances + 5*stride,
          instances + 29*stride, instances + 106*stride, instances + 200*stride,
          instances + len(spheres)*stride)
    for i, sphere in enumerate(spheres):
        # Animated, hidden and externally transformed examples must be left alone.
        m.put(instances + i*stride, 'I4eI',
              (5 if i == 0 else 60) | (0x8000 if i == 1 else 0), *sphere, point if i == 2 else 0)

    prepare = symbol(m, 'PrepareCityVisibility')
    results = data(m, 'cityVisibilityE')
    for mode in (0x01c00000, 0):
        cpu.reg_write(UC_ARM_REG_FPSCR, mode)
        m.put(view, '16f', *IDENTITY)
        m.call(prepare, stream)
        assert 1 in pending
        execute(1)
        seen = set()
        for i in range(len(spheres)):
            actual = m.read(results + 10*i + 8, 'B')
            if i < 3:
                assert actual == 0
                continue
            stored = struct.unpack('<4e', cpu.mem_read(instances + i*stride + 4, 8))
            m.put(point, '3f', *stored[:3])
            floats(m, stored[3])
            visible = m.call(symbol(m, 'CCamera15IsSphereVisible'), camera, point, view)
            assert actual == (2 if visible else 1), (mode, i, stored, actual)
            seen.add(actual)
        assert seen == {1, 2}
        snapshot = results + 8192*10
        assert m.call(symbol(m, 'MatchesSphereView'), camera, snapshot)
        m.put(view + 48, 'f', 8)
        assert not m.call(symbol(m, 'MatchesSphereView'), camera, snapshot)
    # A sector transition must leave the worker alone.
    m.put(stream + 0x250, 'I', current)
    m.put(stream + 0x264, 'I', 120)
    m.call(prepare, stream)
    assert 1 not in pending
    print('City ARM: prepared visibility compared for 812 spheres, viewport and sector-change guards OK')


if __name__ == '__main__':
    boxes(sys.argv[1])
    water(sys.argv[1])
    city(sys.argv[1])
