#!/usr/bin/env python3
"""Compare the two water draw paths and the rolling GPU slots on the linked ARM game."""
import sys

from unicorn import UC_HOOK_CODE

from parallel_visibility_arm import hits, option
from render_direct_arm import Machine, hooks


def check(elf):
    m = Machine(elf)
    cpu, sym, hook = m.cpu, m.symbols, hooks(m)
    picture = sym['_ZN2rw3gl35gVitaE'] + 12
    part, matrix = 0x10020000, 0x10020040
    positions, normals, uv = 0x10030000, 0x10040000, 0x10050000
    heap = 0x10080000
    vertices, indices, draws, retired = {}, {}, [], []

    def allocate(size):
        nonlocal heap
        start = heap
        heap += (size + 15) & ~15
        assert heap < 0x101e0000
        return start

    def create(primitive, attrs, num_attrs, data, count, elements, num_elements):
        mesh = allocate(256)
        assert num_attrs == 3
        # Vita InstanceDataHeader: ibo, vbo, vk, inst. Leave space to resize inst.
        m.put(mesh + 40, '4I', mesh + 4, mesh, 0, mesh + 64)
        indices[mesh] = bytes(cpu.mem_read(elements, num_elements * 2))
        if data:
            vertices[mesh] = bytes(cpu.mem_read(data, count * 32))
        return mesh

    def update(mesh, offset, size, data):
        assert offset == 0 and 0 < size <= 24 * 1024
        vertices[mesh] = bytes(cpu.mem_read(data, size))

    def draw(mesh, index):
        assert index == 0
        inst = m.read(mesh + 52)
        assert m.read(inst + 8) * 32 == len(vertices[mesh])
        draws.append((mesh, vertices[mesh], indices[mesh][:2 * m.read(inst)]))

    for name in ('memcpy', 'memmove', 'sceClibMemcpy'):
        hook(name, 3, lambda d, s, n: cpu.mem_write(d, bytes(cpu.mem_read(s, n))) or d)
    hook('sceClibMemset', 3, lambda d, v, n: cpu.mem_write(d, bytes([v & 255]) * n) or d)
    hook('_Znwj', 1, allocate)
    hook('_ZdlPv', 1, lambda _: None)
    m.put(sym['_ZN2rw6Engine8memfuncsE'] + 16, 'I', sym['_ZN2rw13mustrealloc_hEPvjj'] | 1)
    hook('_ZN2rw13mustrealloc_hEPvjj', 3, lambda p, size, hint: p)
    hook('_ZN2rw3gl318createInstanceDataENS_13PrimitiveTypeEPNS0_10AttribDescEiPKviPKti', 7, create)
    hook('glNamedBufferSubData', 4, update)
    hook('_Z12DrawMeshPartPN2rw3gl318InstanceDataHeaderEj', 2, draw)
    hook('_Z16LaterDestroyMeshPN2rw3gl318InstanceDataHeaderE', 1, retired.append)
    m.put(sym['_ZN3gfxL7gSimpleE'], 'B', 1)
    for i in range(574):
        m.put(positions + i * 16, '4f', i % 17, i // 17, i * 0.01, 1)
        m.put(normals + i * 16, '4f', 1, -0.125, 0.5, 0)
        m.put(uv + i * 16, '4f', i / 1024, i / 2048, 0, 0)

    def render(waves, tiles, cached, recording=False):
        option(m, 'WaterMeshes', cached)
        m.put(sym['_ZL10gRecording'], 'B', recording)
        m.put(part, '4I', positions, normals if waves else 0, uv, 574 if waves else 4)
        draws.clear()
        m.call('_Z7SetPartPv', part)
        for tile in range(tiles):
            m.put(matrix + 12, '16f', 1, 0, 0, 0, 0, 1, 0, 0,
                  0, 0, 1, 0, 32 * tile, -128, 0, 1)
            m.call('_Z8DrawPartP12cMatrixState', matrix)
        m.call('_Z8EndPartsv')
        return [(v, i) for _, v, i in draws]

    assert not render(True, 0, True) and not indices
    flat = render(False, 7, False)
    waves = render(True, 2, False)
    assert len(flat) == 1 and len(waves) == 2
    assert len(retired) == 2 and not hits(m, 'WaterMeshes')
    # A recorded tick is drawn before the next is recorded: the same slots.
    m.put(picture, 'I', 7)
    assert waves == render(True, 2, True, True)
    assert len(retired) == 2 and hits(m, 'WaterMeshes') == 1

    # The same quad prefix is valid for smaller blocks. Each frame has four
    # flat uploads and one animated strip, reused only after five presents.
    slots = []
    for frame in range(6):
        m.put(picture, 'I', frame)
        for _ in range(4):
            assert render(False, 7, True) == flat
            slots.append(draws[0][0])
        assert render(True, 2, True) == waves
        slots.append(draws[0][0])
    assert len(set(slots[:25])) == 25 and slots[25:] == slots[:5]
    assert hits(m, 'WaterMeshes') == 31 and len(retired) == 2
    assert render(True, 2, True) == waves and render(False, 7, True) == flat
    assert len(retired) == 4 and hits(m, 'WaterMeshes') == 31

    m.put(picture, 'I', 6)
    for tiles in (1, 192, 193):
        expected = render(False, tiles, False)
        assert expected == render(False, tiles, True)
    assert hits(m, 'WaterMeshes') == 33
    # Count only the CPU strip preparation and mesh setup. GPU entry points
    # above are intercepted so their cost is excluded from both measurements.
    ops = 0

    def step(*_):
        nonlocal ops
        ops += 1

    counter = cpu.hook_add(UC_HOOK_CODE, step)
    cpu.ctl_flush_tb()
    m.put(picture, 'I', 7)
    assert render(True, 2, False) == waves
    uncached = ops
    ops = 0
    assert render(True, 2, True) == waves
    assert 0 < ops < uncached
    cpu.hook_del(counter)

    # The largest accepted flat block fits in one copied packet. Overwrite
    # its CPU scratch before the GL owner gets to execute the upload.
    packet = 0x10060000
    commands = []

    def reserve(execute, size):
        assert 24 * 1024 < size < 25 * 1024
        commands.append(execute)
        return packet

    hook('_ZN5revcs3gpu7reserveEPFvPKvEj', 2, reserve)
    m.put(sym['_ZN5revcs3gpu7runningE'], 'B', 1)
    m.put(picture, 'I', 8)
    source = bytes(range(256)) * 96
    cpu.mem_write(positions, source)
    mesh = m.call('_ZN3gfx14TryStreamWaterEPKNS_11WaterVertexEjj', positions, 768, 4)
    assert len(commands) == 1 and vertices[mesh] != source
    cpu.mem_write(positions, bytes(len(source)))
    sym['water upload'] = commands[0]
    m.call('water upload', packet)
    assert vertices[mesh] == source
    print('Water ARM: matching flat and wavy bytes, hidden grid, Replay, rotation and bounds OK, '
          f'24 KiB queued copy, warm wave setup {uncached} -> {ops} instructions')


if __name__ == '__main__':
    check(sys.argv[1])
