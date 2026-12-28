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
    loops(machine)
    pedestrians(machine)
