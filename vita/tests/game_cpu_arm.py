#!/usr/bin/env python3
"""Exercise the Vita zone grids and collision paths on Cortex-A9 without game data."""
import random
import struct
import sys

from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_MEM_READ
from unicorn.arm_const import (UC_CPU_ARM_CORTEX_A9, UC_ARM_REG_FPEXC, UC_ARM_REG_LR,
                               UC_ARM_REG_PC, UC_ARM_REG_SP, UC_ARM_REG_R0,
                               UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
                               UC_ARM_REG_S0, UC_ARM_REG_S1)


class Machine:
    def __init__(self, path):
        cpu = self.cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
        cpu.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
        with open(path, 'rb') as stream:
            elf = ELFFile(stream)
            self.symbols = {s.name: s['st_value'] for s in elf.get_section_by_name('.symtab').iter_symbols()}
            for seg in elf.iter_segments('PT_LOAD'):
                cpu.mem_map(seg['p_vaddr'], (seg['p_memsz'] + 4095) & ~4095)
                cpu.mem_write(seg['p_vaddr'], seg.data())
        cpu.mem_map(0x10000000, 0x200000)

    def put(self, address, fmt, *values):
        self.cpu.mem_write(address, struct.pack('<' + fmt, *values))

    def read(self, address, fmt='I'):
        return struct.unpack('<' + fmt, self.cpu.mem_read(address, struct.calcsize('<' + fmt)))[0]

    def call(self, name, *args):
        cpu, sp, end = self.cpu, 0x101ff000, 0x101ffffc
        for reg, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), args):
            cpu.reg_write(reg, value)
        self.put(sp, 'I' * len(args[4:]), *args[4:])
        cpu.reg_write(UC_ARM_REG_SP, sp)
        cpu.reg_write(UC_ARM_REG_LR, end | 1)
        cpu.emu_start(self.symbols[name] | 1, end, count=8000000)
        assert cpu.reg_read(UC_ARM_REG_PC) == end, name
        return cpu.reg_read(UC_ARM_REG_R0)


def zones(m):
    table, pos, base = 0x10020000, 0x10020100, 0x10030000
    methods = ('FindNavigationZoneForPosition', 'FindInformationZoneForPosition',
               'GetLevelFromPosition', 'GetCollisionLevelFromPosition')
    build = '_ZN9CTheZones14BuildZoneGridsEv'
    rng = random.Random(42)

    def load(boxes):
        for offset, count in ((12, 24), (16, 26), (32, 108)):
            m.put(table + offset, 'I', base)
            m.put(table + count, 'H', len(boxes))
        for i, box in enumerate(boxes):
            m.put(base + 56 * i + 8, '6f4xI', *box)

    def lookup(xyz, level):
        m.put(pos, '3f', *xyz)
        m.put(m.symbols['_ZN5CGame9currLevelE'], 'I', level)
        m.put(table + 8, 'I', 999)
        hits = tuple(m.call('_ZN9CTheZones%d%sEPK7CVector' % (len(f), f), table, pos) for f in methods)
        return hits + (m.read(table + 8),)  # also compare the map-zone side effect

    boxes = [(-512, -512, -200, 512, 512, 200, 0),
             (0, 0, -100, 32, 32, 0, 4), (0, 0, 0, 64, 32, 5, 5),
             (0, 0, -10, 32, 32, 10, 2), (0, 0, -10, 32, 32, 10, 1)]
    for i in range(90):
        x, y = rng.randint(-550, 550), rng.randint(-550, 550)
        boxes.append((x, y, -25, x + 65, y + 45, 25, i % 6))
    load(boxes)
    points = [(0, 0, 0), (32, 32, 0), (32, 33, 0), (0, 1, -100), (0, 1, 11)]
    points += [b[:3] for b in boxes] + [b[3:6] for b in boxes]
    points += [(rng.uniform(-600, 600), rng.uniform(-600, 600), 0) for _ in range(500)]
    # Before the first build every call takes the complete ordered scan.
    expected = [lookup(p, i % 3) for i, p in enumerate(points)]
    m.call(build, table)
    assert [lookup(p, i % 3) for i, p in enumerate(points)] == expected
    reads = set()
    handle = m.cpu.hook_add(UC_HOOK_MEM_READ, lambda uc, access, a, *args: reads.add((a - base) // 56),
                            begin=base, end=base + 56 * len(boxes) - 1)
    m.cpu.ctl_flush_tb()
    lookup((0, 0, 0), 0)
    m.cpu.hook_del(handle)
    assert 0 < len(reads) < len(boxes) // 4, 'expected a local subset of candidates'

    # Reload at the same address, then exercise both capacity fallbacks.
    boxes[1] = (700, 700, 0, 800, 800, 1, 2)
    load(boxes)
    m.call(build, table)
    assert lookup((750, 750, 0), 0) == (base + 56, base + 56, 2, 2, 1)
    for count in (20, 257):
        load([boxes[0]] * (count - 1) + [boxes[1]])
        m.call(build, table)
        assert lookup((750, 750, 0), 0)[4] == count - 1
    print('zones: %d ordered lookups matched, %d/%d candidates at origin, reload and fallback OK'
          % (len(points), len(reads), len(boxes) - 1))


def collision(m):
    verts, tri, plane, p0, p1, v, n = [0x10040000 + i * 256 for i in range(7)]
    result = m.symbols['gVu0Result']
    rng = random.Random(43)
    scale = struct.unpack('<f', struct.pack('<f', 0.00024414))[0]
    funcs = [
        ('_Z17Vu0LineToTriangleRK9CVuVectorS1_S1_S1_S1_S1_',
         '_Z22Vu0LineToModelTriangleRK9CVuVectorS1_PK16CompressedVectorRK12CColTriangleRK17CColTrianglePlaneb'),
        ('_Z19Vu0SphereToTriangleRK9CVuVectorS1_S1_S1_S1_',
         '_Z24Vu0SphereToModelTriangleRK9CVuVectorPK16CompressedVectorRK12CColTriangleRK17CColTrianglePlaneb')]
    hits = [0, 0]
    for i in range(500):
        # Known horizontal faces mixed with arbitrary data, including degenerate edges.
        face = [(0, 0, 0), (0, 512, 0), (512, 0, 0)]
        coeff = [0, 0, 4096, 0]
        if i % 2:
            face = [[rng.randint(-512, 512) for _ in range(3)] for _ in range(3)]
            coeff = [rng.randint(-4096, 4096) for _ in range(3)] + [rng.randint(-256, 256)]
        if i % 13 == 0:
            face[2] = face[1]
        for j, vertex in enumerate(face):
            m.put(verts + 6 * j, '3h', *vertex)
            m.put(v + 16 * j, '3f', *(x / 128 for x in vertex))
        m.put(tri, '3H', 0, 6, 12)
        m.put(plane, '4h', *coeff)
        m.put(n, '4f', *(x * scale for x in coeff[:3]), coeff[3] / 128)
        x, y, z = [rng.randint(-16, 32) / 8 for _ in range(3)]
        m.put(p0, '4f', x, y, z, rng.randint(0, 20) / 8)
        m.put(p1, '4f', x, y, -z, 0)
        for kind, (full, packed) in enumerate(funcs):
            args = (p0,) if kind else (p0, p1)
            m.call(full, *args, v, v + 16, v + 32, n)
            hit = m.read(result)
            contact = m.cpu.mem_read(result + 16, 36)
            for want in (0, 1):
                assert m.call(packed, *args, verts, tri, plane, want) == hit, (kind, i, want)
                if want and hit:
                    assert m.cpu.mem_read(result + 16, 36) == contact, (kind, i)
            hits[kind] += hit
    assert min(hits) > 10
    print('collision: 1000 packed/unpacked tests matched, including %d line and %d sphere contacts' % tuple(hits))


def many(m):
    """Models against models: the prepared triangles give what one test after the other gives, to the bit."""
    verts, tris, planes, around, sphere, coloured, line, contact, near, boxes = [0x10040000 + i * 0x8000 for i in range(10)]
    result, rng = m.symbols['gVu0Result'], random.Random(1986)
    single = '_Z24Vu0SphereToModelTriangleRK9CVuVectorPK16CompressedVectorRK12CColTriangleRK17CColTrianglePlaneb'
    crossing = '_Z22Vu0LineToModelTriangleRK9CVuVectorS1_PK16CompressedVectorRK12CColTriangleRK17CColTrianglePlaneb'
    find = '_Z18FindReadyTrianglesRK9CVuVectorPK16CompressedVectorPK12CColTrianglePK17CColTrianglePlanePK15CColTriangleBoxii'
    make_boxes = '_Z17MakeTriangleBoxesP15CColTriangleBoxPK16CompressedVectorPK12CColTrianglePK17CColTrianglePlanei'
    f32 = lambda x: struct.unpack('<f', struct.pack('<f', x))[0]
    point = lambda s: [rng.uniform(-s, s) for _ in range(3)]

    def ask(want, scale, model, times):  # questions to the list, and to the triangles of it one after the other
        contacts = crossings = 0
        for _ in range(times):
            radius = f32(rng.uniform(0.05, 0.6) * scale)
            m.put(sphere, '4f', *point(scale), radius)
            m.put(coloured, '4f2B', 9, 9, 9, radius, 17, 3)
            depth, best = -1.0, None
            for i in want:
                if m.call(single, sphere, verts, tris + 8 * i, planes + 10 * i, 1):
                    d = f32(radius - m.read(result + 48, 'f'))
                    if d > depth:
                        depth, best = d, (i, bytes(m.cpu.mem_read(result + 16, 12)), bytes(m.cpu.mem_read(result + 32, 12)))
            m.put(contact, '4ff', 0, 0, 0, 0, -1)
            assert m.call('_Z22SphereToReadyTrianglesRK9CVuVectorRK10CColSphereR9CColPoint', sphere, coloured, contact) == (best is not None), model
            if best:
                got = m.read(contact + 50, 'B'), bytes(m.cpu.mem_read(contact, 12)), bytes(m.cpu.mem_read(contact + 32, 12))
                assert got == (best[0] % 40, best[1], best[2]) and m.read(contact + 16, 'f') == depth and m.read(contact + 48, 'H') == 17 + 3 * 256, (model, got, best)
                contacts += 1
            m.put(line, '8f', *point(scale), 0, *point(scale), 0)
            m.put(near, 'f', 1)
            nearest, best = 1.0, None
            for i in want:
                if m.call(crossing, line, line + 16, verts, tris + 8 * i, planes + 10 * i, 1) and m.read(result + 48, 'f') < nearest:
                    nearest, best = m.read(result + 48, 'f'), (i % 40, bytes(m.cpu.mem_read(result + 16, 12)), bytes(m.cpu.mem_read(result + 32, 12)))
            assert m.call('_Z20LineToReadyTrianglesRK9CVuVectorS1_R9CColPointRf', line, line + 16, contact, near) == (best is not None), model
            assert m.read(near, 'f') == nearest
            if best:
                assert (m.read(contact + 50, 'B'), bytes(m.cpu.mem_read(contact, 12)), bytes(m.cpu.mem_read(contact + 32, 12))) == best, model
                crossings += 1
        return contacts, crossings


    listed = given = contacts = crossings = 0
    for model in range(96):
        num, size = rng.choice((6, 25, 60)), rng.choice((100, 600, 6000))
        for i in range(num):
            corners = [[rng.randint(-size, size) for _ in range(3)] for _ in range(3)]
            kind = rng.random()
            if kind < 0.4:      # lies along two axes, as most of a city does
                axis = rng.randrange(3)
                for c in corners[1:]:
                    c[axis] = corners[0][axis]
            elif kind < 0.5:    # no area
                corners[2] = corners[rng.randrange(2)][:]
            (ax, ay, az), b, c = corners[0], [q - p for p, q in zip(corners[0], corners[1])], [q - p for p, q in zip(corners[0], corners[2])]
            n = [c[1]*b[2] - c[2]*b[1], c[2]*b[0] - c[0]*b[2], c[0]*b[1] - c[1]*b[0]]
            length = sum(x * x for x in n) ** 0.5
            n = [x / length for x in n] if length else [rng.choice((0, 1)), -1, 0]
            m.put(verts + 18 * i, '9h', *corners[0], *corners[1], *corners[2])
            m.put(tris + 8 * i, '3HB', 18 * i, 18 * i + 6, 18 * i + 12, i % 40)
            m.put(planes + 10 * i, '4h', *(round(x * 4096) for x in n), max(-32768, min(32767, round(n[0] * ax + n[1] * ay + n[2] * az))))
        scale = size / 128
        m.put(around, '4f', *point(scale / 2), rng.uniform(0.3, 1.2) * scale)
        want = [i for i in range(num) if m.call(single, around, verts, tris + 8 * i, planes + 10 * i, 0)]
        half = num // 2
        m.call(make_boxes, boxes, verts, tris, planes, num)
        with_boxes = model % 2      # then the list holds all that may touch, and the questions sort them out
        m.call('_Z20ForgetReadyTrianglesv')
        m.call(find, around, verts, tris, planes, boxes * with_boxes, 0, half)
        found = m.call(find, around, verts, tris, planes, boxes * with_boxes, half, num)
        assert found >= len(want) if with_boxes else found == len(want), model
        listed += len(want)
        given += found
        more = ask(want, scale, model, 8)
        contacts += more[0]
        crossings += more[1]
    assert contacts > 200 and crossings > 100, (listed, contacts, crossings)
    # More of them than there is room for: the list ends where it is full, also when it is asked again, and nothing behind it changes.
    room = 1024
    for i in range(1100):
        m.put(verts + 18 * i, '9h', i % 50, 0, 0, i % 50 + 9, 0, 0, i % 50, 9, 0)
        m.put(tris + 8 * i, '3HB', 18 * i, 18 * i + 6, 18 * i + 12, 1)
        m.put(planes + 10 * i, '4h', 0, 0, 4096, 0)
    m.call(make_boxes, boxes, verts, tris, planes, 1100)
    m.put(around, '4f', 0, 0, 0, 5)
    behind = [m.symbols[name] + size * room + more for name, size, more in (
        ('_ZL12gReadyPlanes', 16, 0), ('_ZL15gReadyTriangles', 112, 0), ('_ZL11gReadyBoxes', 16, 48), ('_ZL13gReadyIndices', 2, 0), ('_ZL12gReadyStates', 1, 0))]
    own = [m.symbols[name] for name in ('_ZL12gReadyPlanes', '_ZL15gReadyTriangles', '_ZL11gReadyBoxes', '_ZL13gReadyIndices', '_ZL12gReadyStates', '_ZL9gNumReady', '_ZL10gReadyFrom', 'gVu0Result')]
    behind = [a for a in behind if not any(a <= other < a + 16 for other in own)]  # the lists may lie one behind the other: then their beginnings show it
    for with_boxes in (0, 1):
        m.call('_Z20ForgetReadyTrianglesv')
        assert m.call(find, around, verts, tris, planes, boxes * with_boxes, 0, 550) == 550
        before = [bytes(m.cpu.mem_read(a, 16)) for a in behind]
        for part in ((550, 1100), (0, 10)):
            found = m.call(find, around, verts, tris, planes, boxes * with_boxes, *part)
            assert room - 3 * with_boxes <= found <= room, (with_boxes, part, found)
        assert [bytes(m.cpu.mem_read(a, 16)) for a in behind] == before
        assert m.read(m.symbols['_ZL13gReadyIndices'] + 14, 'H') == 7 and max(m.cpu.mem_read(m.symbols['_ZL12gReadyStates'], 16)) < 4
        assert m.read(m.symbols['_ZL12gReadyPlanes'] + 8, 'f') == f32(4096 * f32(0.00024414)) and m.read(m.symbols['_ZL15gReadyTriangles'] + 16, 'f') == 9 / 128
    # Of 1400 boxes that the sphere reaches every third triangle touches it, the others are slopes that pass it: when the list is full these go, and no triangle is missing.
    for i in range(1400):
        if i % 3:
            corners = (3000, 0, 0, 0, 3000, 0, 0, 0, 3000)
            m.put(planes + 10 * i, '4h', 2365, 2365, 2365, 1732)
        else:
            x, y, z = [rng.randint(-500, 500) for _ in range(3)]
            corners = (x, y, z, x + rng.randint(50, 200), y, z, x, y + rng.randint(50, 200), z)
            m.put(planes + 10 * i, '4h', 0, 0, 4096, z)
        m.put(verts + 18 * i, '9h', *corners)
        m.put(tris + 8 * i, '3HB', 18 * i, 18 * i + 6, 18 * i + 12, i % 40)
    m.call(make_boxes, boxes, verts, tris, planes, 1400)
    m.put(around, '4f', 0, 0, 0, 5)
    want = [i for i in range(1400) if m.call(single, around, verts, tris + 8 * i, planes + 10 * i, 0)]
    m.call('_Z20ForgetReadyTrianglesv')
    from render_direct_arm import hooks
    hooks(m)('sceClibMemcpy', 3, lambda dst, src, size: m.cpu.mem_write(dst, bytes(m.cpu.mem_read(src, size))) or dst)
    counts = [m.call(find, around, verts, tris, planes, boxes, *part) for part in ((0, 700), (700, 1399), (1399, 1400))]
    assert 350 < len(want) < 470 and counts[0] > 600 and len(want) <= counts[2] < 1000, (len(want), counts)
    more = ask(want, 4, 'full', 40)
    assert min(more) > 10, more
    contacts += more[0]
    crossings += more[1]
    # Every value a normal can have falls on the same side of the two limits.
    scale = f32(0.00024414)
    assert all((f32(n * scale) > f32(limit)) == (n >= least) for n in range(32768) for limit, least in ((0.1, 410), (0.5, 2049)))
    print('models: %d triangles touched (%d listed), %d contacts of spheres and %d of lines as from the single tests' % (listed, given, contacts, crossings))


def loops(m):
    model, verts, tris, planes, line, point, dist, poly, indices, count, scratch = [
        0x10050000 + i * 256 for i in range(11)]
    m.put(model + 0x48, 'III', verts, tris, planes)
    for i, (height, surface) in enumerate(((2, 7), (1, 8), (0, 3))):
        z = height * 128
        m.put(verts + 18*i, '9h', 0, 0, z, 0, 512, z, 512, 0, z)
        m.put(tris + 8*i, '3HB', 18*i, 18*i + 6, 18*i + 12, surface)
        m.put(planes + 10*i, '4h', 0, 0, 4096, z)
    m.put(line, '8f', 1, 1, 3, 0, 1, 1, -1, 0)
    process = '_ZN10CCollision20ProcessLineTrianglesER9CColModeliibbRK7CVuLineR9CColPointRf'
    test = '_ZN10CCollision17TestLineTrianglesER9CColModeliibbRK7CVuLine'
    vertical = '_ZN10CCollision28ProcessVerticalLineTrianglesER9CColModelRK7CVuLineR9CColPointRfR15CStoredCollPolyii'
    for see, shoot, expected in ((0, 0, 7), (0, 1, 7), (1, 0, 3), (1, 1, 3)):
        m.put(dist, 'f', 1)
        m.call(process, model, 0, 3, see, shoot, line, point, dist)
        assert m.read(point + 50, 'B') == expected
        assert m.call(test, model, 0, 2, see, shoot, line) == (not see)
    m.put(dist, 'f', 1)
    m.call(vertical, model, line, point, dist, poly, 1, 3)
    assert m.read(poly + 48, 'B') and m.read(poly + 8, 'f') == 1 and m.read(point + 50, 'B') == 8
    m.put(line, '4f', 1, 1, 0.5, 1)
    m.put(count, 'I', 0)
    m.call('_ZN10CCollision19FindSphereTrianglesEPK12CColTrianglePK16CompressedVectorR9CColModelRK9CVuVectoriiPiRiR10VuTriangle',
           tris, verts, model, line, 0, 3, indices, count, scratch)
    assert m.read(count) == 2 and m.read(indices) == 1 and m.read(indices + 4) == 2
    print('collision loops: surface filters, nearest contact, stored polygon and candidate order OK')


def pedestrians(m):
    table, ped = 0x10060000, 0x10061000
    for i in range(70):
        addr = ped + 128 * (i + 1)
        m.put(table + 4*i, 'I', addr)
        m.put(addr + 52, '3f', (i*7 + 3) % 11 - 4, (i*3 + 2) % 5 - 2, i % 2)
    m.call('_ZN4CPed8SortPedsEPP9CPhysicalii', ped, table, 0, 69)
    # Captured from 0.9's CPed::SortPeds on the same synthetic positions.
    # Several distances tie. Only the first ten survive BuildPedLists.
    order = [(m.read(table + 4*i) - ped) // 128 - 1 for i in range(70)]
    assert order[:10] == [30, 52, 8, 0, 60, 22, 38, 55, 63, 5]
    assert sorted(order) == list(range(70))

    limb, limits = 0x10070000, 0x10070100
    m.put(limits, '6f', 1, -1, 0.125, 1, -1, 0.0625)
    for scale, steps in ((0.5, 4), (1, 2), (2, 1)):
        m.put(m.symbols['_ZN6CTimer13ms_fTickScaleE'], 'f', scale)
        m.put(limb, '2f', 0, 0)
        for _ in range(steps):
            m.cpu.reg_write(UC_ARM_REG_S0, 0x3f800000)  # target yaw +1
            m.cpu.reg_write(UC_ARM_REG_S1, 0xbf800000)  # target pitch -1
            m.call('_ZN6CPedIK8MoveLimbER15LimbOrientationffR16LimbMovementInfo', ped, limb, limits)
        assert (m.read(limb, 'f'), m.read(limb + 4, 'f')) == (0.25, -0.125)
    print('pedestrians: near-list tie order and 60/30/15 Hz IK rates OK')


if __name__ == '__main__':
    machine = Machine(sys.argv[1])
    zones(machine)
    collision(machine)
    many(machine)
    loops(machine)
    pedestrians(machine)
