#!/usr/bin/env python3
"""Exercise the matrix setters and queued GS registers through the linked FillConstants."""
from pathlib import Path
import re
import struct
import sys

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_FPSCR, UC_ARM_REG_S0
from render_direct_arm import Machine, hooks


def trial(elf, index, enabled):
    m = Machine(elf)
    cpu, sym = m.cpu, m.symbols
    m.put(sym['_ZN5revcs5trace11experimentsE'] + index, 'B', enabled)
    hit = sym['_ZN5revcs5trace4hitsE'] + index * 4
    if 'sceClibMemcpy' in sym:
        hooks(m)('sceClibMemcpy', 3, lambda d, s, n: cpu.mem_write(d, bytes(cpu.mem_read(s, n))) or d)
    ops = [0]
    def step(*_):
        ops[0] += 1
    cpu.hook_add(UC_HOOK_CODE, step)

    rect, world, offset, axes, position, stages, material, box, result, uv = (
        0x10010000 + i*0x1000 for i in range(10))
    identity = [1., 0., 0., 0., 0., 1., 0., 0., 0., 0., 1., 0., 0., 0., 0., 1.]
    m.put(sym['_ZL9gIdentity'], '16f', *identity)
    m.put(rect, '4f', 9, 4, 442, 300)
    m.put(world, '16f', *identity[:12], -8, 6, 19, 1)
    m.put(offset, '4f', 1, -3, 5, 0)
    m.put(axes, '12f', *identity[:12])
    m.put(position, '4f', 2, -6, 12, 1)
    m.put(stages, 'II', 1, material)  # COLOUR stage
    m.put(material, '24f', *range(24))
    m.put(box, '8f', -1, -1, -1, 1, 2, 3, 4, 1)
    m.put(uv, '12f', 2, 1, 0, 0, -1, 3, 0, 0, 0.25, -0.5, 0, 0)

    def floats(name, values, *args):
        for i, value in enumerate(values):
            cpu.reg_write(UC_ARM_REG_S0+i, struct.unpack('<I', struct.pack('<f', value))[0])
        m.call(name, *args)

    snapshots = {}
    def capture(label, warm=False):
        before = m.read(hit)
        ops[0] = 0
        m.call('_Z13FillConstantsPN3gfx9ConstantsERK13sShaderStages', result, stages)
        assert m.read(hit) - before == int(enabled and warm), label
        assert m.read(sym['gNumGSRegisters']) == 0, label
        snapshots[label] = bytes(cpu.mem_read(result, 456))  # all native draw constants
        return ops[0]

    floats('_Z13SetProjectionffff', (1.5, 1.125, 1.5, 900))
    floats('_Z11SetViewportPK12sDisplayRectiff', (1576., 1543.), rect, 24)
    m.call('_Z13SetViewMatrixPK9CVuVectorS1_RK7CVector', axes, position, offset)
    m.call('_Z14SetWorldMatrixPKN2rw6MatrixE', world)
    capture('initial')
    warm_ops = capture('warm', True)

    # Two systems consume matrix changes independently. Visibility reads them first.
    m.put(world+48, '3f', -15, 7, 31)
    m.call('_Z15SetWorldMatrix2R7CMatrix', world)
    m.call('_Z9TestBoundPK5RslV4i', box, 1)
    capture('world by value')
    m.call('_Z13SetClipMatrixPK7CMatrixPK7CVector', world, offset)
    capture('clip')
    m.call('_Z18SetSkinWorldMatrixv')
    capture('skin identity')
    m.call('_Z14SetWorldMatrixPKN2rw6MatrixE', world)
    capture('world by pointer')
    m.put(world+48, '3f', 21, 3, -6)
    m.call('_Z14SetWorldMatrixPKN2rw6MatrixE', world)
    capture('same pointer', True)  # The existing setter ignores a second write from that pointer.
    m.put(position, '4f', 5, -4, -10, 1)
    m.call('_Z13SetViewMatrixPK9CVuVectorS1_RK7CVector', axes, position, offset)
    capture('view')
    floats('_Z13SetProjectionffff', (2, 1.2, 0.5, 1100))
    capture('projection')
    m.put(rect, '4f', 0, 0, 480, 270)
    floats('_Z11SetViewportPK12sDisplayRectiff', (1500., 1520.), rect, 24)
    capture('viewport')
    m.call('_Z17EnableDepthOffsetb', 1)
    floats('_Z13SetDepthRangeff', (0.033, 0.98))
    capture('depth range')
    m.call('_Z17EnableDepthOffsetb', 0)
    capture('depth offset off')

    # PictureEffects writes GS_XYOFFSET_1 directly; it has no matrix setter.
    m.put(sym['gaGSRegisters'], 'QQ', (1864 << 32) | 1392, 0x18)
    m.put(sym['gNumGSRegisters'], 'I', 1)
    capture('queued XY offset')
    m.call('_Z22Draw3DSetTextureMatrixPK14cTextureMatrix', uv)
    m.call('_Z17SetMaterialColourj', 0x27C66191)
    floats('_Z16SetPositionRangefff', (2.25, 3, 0.75))
    capture('other uniforms', True)

    changed = ['initial', 'world by value', 'clip', 'skin identity', 'world by pointer',
               'view', 'projection', 'viewport', 'depth range', 'depth offset off', 'queued XY offset']
    assert all(snapshots[a][:64] != snapshots[b][:64] for a, b in zip(changed, changed[1:]))
    assert snapshots['warm'] == snapshots['initial']
    assert snapshots['same pointer'] == snapshots['world by pointer']
    assert snapshots['other uniforms'][:64] == snapshots['queued XY offset'][:64]
    assert snapshots['other uniforms'][64:] != snapshots['queued XY offset'][64:]
    return snapshots, warm_ops


def mipmaps(elf, index):
    m = Machine(elf)
    cpu, sym = m.cpu, m.symbols
    if 'sceClibMemset' in sym:
        hooks(m)('sceClibMemset', 3, lambda dst, val, n: cpu.mem_write(dst, bytes([val & 255]) * n) or dst)
    calls = []
    log = sym['_Z4Log2f'] & ~1
    cpu.hook_add(UC_HOOK_CODE, lambda *_: calls.append(log), begin=log, end=log)

    def draw(cached):
        m.put(sym['_ZN5revcs5trace11experimentsE'] + index, 'B', cached)
        states = []
        calls.clear()
        for mode in (0x01c00000, 0):
            cpu.reg_write(UC_ARM_REG_FPSCR, mode)
            for i, factor in enumerate([0.001, 0.001, 0.003, 0.003, 0.001]):
                m.call('_ZN9cGSDevice5FlushEv', sym['gGSDevice'])
                m.put(sym['gMipmapBias'], 'f', factor)
                m.call('_ZN9cGSDevice27SetShaderConstantArrayVec4FEi', sym['gGSDevice'], i * 7)
                states.append((m.read(sym['gGSDevice'] + 0x18, 'i'), m.read(sym['_ZL5gTex1'], 'Q')))
        return states, len(calls)

    plain, baseline = draw(False)
    fast, cached = draw(True)
    assert plain == fast and (baseline, cached) == (10, 6)
    print('Mipmap bias: GS flush, TEX1, scale and rounding changes matched, 10 -> 6 logarithms')


def check(elf):
    counters = re.search(rb'lazyBones,animCache,[A-Za-z0-9,]+\x00', Path(elf).read_bytes())
    index = counters.group(0)[:-1].split(b',').index(b'uniformMatrixCache')
    baseline, old_ops = trial(elf, index, False)
    cached, new_ops = trial(elf, index, True)
    assert baseline == cached, [key for key in baseline if baseline[key] != cached[key]]
    assert new_ops < old_ops, (old_ops, new_ops)
    print(f'Uniform matrix cache: all {len(cached)} ARM snapshots identical, warm FillConstants {old_ops} -> {new_ops} instructions')
    mipmaps(elf, counters.group(0)[:-1].split(b',').index(b'meshPassCache'))


if __name__ == '__main__':
    check(sys.argv[1])
