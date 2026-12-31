#!/usr/bin/env python3
"""What LEAN GAME TICK and the short forms beside it leave out changes nothing: rays against models, the square root, the half floats."""
import math
import random
import re
import struct
import sys
from pathlib import Path

from unicorn.arm_const import UC_ARM_REG_FPSCR, UC_ARM_REG_S0

from game_cpu_arm import Machine

MARKS = (Path(__file__).resolve().parents[1] / 'platform/trace_marks.h').read_text()
EXPERIMENTS = re.findall(r'X\(\w+, (\w+)\)', re.search(r'#define REVCS_EXPERIMENTS\(X\)((?:.*\\\n)*.*\n)', MARKS).group(1))
MODES = {'nearest': 0, 'the game': 0x01C00000}  # window.h: FLOATS_PS2, toward zero and without the smallest numbers


def f32(x):
    return struct.unpack('<f', struct.pack('<f', x))[0]


def bits(x):
    return struct.unpack('<I', struct.pack('<f', x))[0]


def rotation(rng):
    a, b, c = (rng.uniform(-math.pi, math.pi) for _ in range(3))
    if rng.random() < 0.5:      # what stands on the ground is only turned
        b = c = 0.0
    ca, sa, cb, sb, cc, sc = math.cos(a), math.sin(a), math.cos(b), math.sin(b), math.cos(c), math.sin(c)
    return [[ca * cb, sa * cb, -sb], [ca * sb * sc - sa * cc, sa * sb * sc + ca * cc, cb * sc], [ca * sb * cc + sa * sc, sa * sb * cc - ca * sc, cb * cc]]


def rays(m, lean):
    """Whole models with a sphere, a box and triangles; rays through them, past them and along the sides of their boxes."""
    line, matrix, model, spheres, boxes, verts, tris, planes, point, near, poly = [0x10010000 + i * 0x1000 for i in range(11)]
    test = '_ZN10CCollision15TestLineOfSightERK8CColLineRK7CMatrixR9CColModelbb'
    find = '_ZN10CCollision18ProcessLineOfSightERK8CColLineRK7CMatrixR9CColModelR9CColPointRfbb'
    down = '_ZN10CCollision19ProcessVerticalLineERK8CColLineRK7CMatrixR9CColModelR9CColPointRfbbP15CStoredCollPoly'
    rng, hits, close, steps = random.Random(32), 0, 0, [0, 0]
    m.cpu.reg_write(UC_ARM_REG_FPSCR, MODES['the game'])
    for case in range(1500):
        if case % 25 == 0:
            size = [rng.choice((0.3, 2, 8, 40)) * rng.uniform(0.5, 1.5) for _ in range(3)]
            middle = [rng.uniform(-s, s) * 0.5 for s in size]
            low, high = [[round((c + k * s) * 128) / 128 for c, s in zip(middle, size)] for k in (-1, 1)]
            inside = lambda: [rng.uniform(a, b) for a, b in zip(low, high)]
            radius = min(size) * 0.4
            m.put(spheres, '4f2B', *middle, radius, 5, 0)
            a, b = inside(), inside()
            m.put(boxes, '4f4f2B', *map(min, a, b), 0, *map(max, a, b), 0, 6, 0)
            count = 12
            for i in range(count):
                corners = [[max(-32767, min(32767, round(x * 128))) for x in inside()] for _ in range(3)]
                if case % 50:   # a house: two triangles for each side of the box
                    axis, ends = i // 4, [low, high]
                    u, v = [k for k in range(3) if k != axis]
                    corners = [[0] * 3 for _ in range(3)]
                    for c, (x, y) in zip(corners, ((0, 0), (0, 1), (1, 0)) if i & 1 else ((1, 1), (1, 0), (0, 1))):
                        c[axis], c[u], c[v] = [round(z * 128) for z in (ends[i >> 1 & 1][axis], ends[x][u], ends[y][v])]
                p, q = [[y - x for x, y in zip(corners[0], c)] for c in corners[1:]]
                n = [q[1]*p[2] - q[2]*p[1], q[2]*p[0] - q[0]*p[2], q[0]*p[1] - q[1]*p[0]]
                length = math.sqrt(sum(x * x for x in n)) or 1.0
                n = [x / length for x in n]
                m.put(verts + 18 * i, '9h', *corners[0], *corners[1], *corners[2])
                m.put(tris + 8 * i, '3HB', 18 * i, 18 * i + 6, 18 * i + 12, i % 40)
                m.put(planes + 10 * i, '4h', *(round(x * 4096) for x in n), max(-32768, min(32767, round(sum(x * y for x, y in zip(n, corners[0]))))))
            m.put(model, '4f', *middle, math.sqrt(sum(s * s for s in size)))
            m.put(model + 0x10, '8f', *low, 0, *high, 0)
            m.put(model + 0x30, '2H4B7I', 1, count, 1, 0, 0, 0, spheres, 0, boxes, 0, verts, tris, planes)
            axes, place = rotation(rng), [rng.uniform(-2000, 2000), rng.uniform(-2000, 2000), rng.uniform(-50, 50)]
            m.put(matrix, '16f', *axes[0], 0, *axes[1], 0, *axes[2], 0, *place, 1)
        to_world = lambda v: [sum(axes[k][i] * v[k] for k in range(3)) + place[i] for i in range(3)]
        kind = rng.randrange(5)
        if kind == 0:       # anywhere around it
            ends = [[rng.uniform(-3, 3) * s + c for s, c in zip(size, middle)] for _ in range(2)]
        elif kind == 1:     # along a side of the box, some tenths of a millimetre up to 20 cm inside or outside
            axis, side = rng.randrange(3), rng.randrange(2)
            ends = [[rng.uniform(-1.5, 1.5) * s + c for s, c in zip(size, middle)] for _ in range(2)]
            for e in ends:
                e[axis] = (low, high)[side][axis] + rng.choice((-1, 1)) * 10 ** rng.uniform(-4, -0.7)
            close += 1
        elif kind == 2:     # it ends before the box, or just in it
            axis = rng.randrange(3)
            ends = [inside(), inside()]
            ends[0][axis], ends[1][axis] = high[axis] + 5, high[axis] + rng.choice((-1, 1)) * 10 ** rng.uniform(-4, -0.7)
            close += 1
        else:               # through two points of it
            a, b = inside(), inside()
            ends = [[2 * x - y for x, y in zip(a, b)], [2 * y - x for x, y in zip(a, b)]]
        ends = [to_world(e) for e in ends]
        if kind != 1 and rng.random() < 0.3:
            ends[1][0], ends[1][1] = ends[0][0], ends[0][1]
        m.put(line, '8f', *ends[0], 0, *ends[1], 0)
        got = []
        for on in (0, 1):
            m.put(lean, 'B', on)
            results = [m.call(test, line, matrix, model, 0, 0) & 1]
            for call, more in ((find, ()), (down, (poly,))):
                m.cpu.mem_write(point, b'\xcd' * 64)
                m.cpu.mem_write(poly, b'\xcd' * 64)
                m.put(near, 'f', 1)
                results += [m.call(call, line, matrix, model, point, near, 0, 0, *more) & 1, bytes(m.cpu.mem_read(point, 64)), m.read(near), bytes(m.cpu.mem_read(poly, 64))]
            got.append(results)
        assert got[0] == got[1], (case, kind, got)
        hits += got[0][0]
    m.put(lean, 'B', 0)
    assert 200 < hits < 1200 and close > 400, (hits, close)
    print('rays: 1500 against 60 models give the same with and without the look at the box, %d of them hit something and %d pass within 20 cm of a side' % (hits, close))


def roots(m):
    root, rng = '__ieee754_sqrtf', random.Random(1986)
    values = [0x00800000, 0x7F7FFFFF, bits(1.0), bits(1.0) - 1, bits(1.0) + 1, bits(4.0), bits(4.0) - 1, bits(2.0)]
    values += [rng.randrange(0x00800000, 0x7F800000) for _ in range(12000)] + [bits(f32(rng.randrange(1, 4096)) ** 2) for _ in range(2000)]
    # The root lies nearly in the middle between two floats: squares of such middles and what is beside them
    for _ in range(4000):
        a = 2 * rng.randrange(1 << 23, 1 << 24) + 1     # 25 bits, the last one is the half
        square = bits(f32(a * a * 2.0 ** (2 * rng.randrange(-30, 20) - 48)))
        values += [square, square - 1, square + 1]
    for mode in MODES.values():
        m.cpu.reg_write(UC_ARM_REG_FPSCR, mode)
        for v in values:
            m.cpu.reg_write(UC_ARM_REG_S0, v)
            m.call(root)
            number, power = (v & 0x7FFFFF | 0x800000) << 40, (v >> 23) - 150 - 40
            if power & 1:
                number, power = number * 2, power - 1
            whole = math.isqrt(number)      # 32 or 33 bits: round to 24
            drop = whole.bit_length() - 24
            kept, rest = whole >> drop, whole & (1 << drop) - 1
            kept += rest > 1 << drop - 1 or rest == 1 << drop - 1 and (whole * whole != number or kept & 1)
            want = bits(kept * 2.0 ** (drop + power // 2))
            assert m.cpu.reg_read(UC_ARM_REG_S0) == want, (hex(v), hex(mode))
    print('roots: %d numbers rounded to the nearest one in both modes of the processor' % len(values))


def halves(m):
    """The game's own function against the inline one, as src/math/halffloat.h writes it down, for all numbers."""
    for half in range(65536):
        m.cpu.reg_write(UC_ARM_REG_FPSCR, MODES['the game'])
        m.call('_Z11HalfToFloatt', half)
        number = half & 0x7FFF
        want = ((number << 13) + (0x70 << 23) if number else 0) | (half & 0x8000) << 16
        assert m.cpu.reg_read(UC_ARM_REG_S0) == want, hex(half)
    print('half floats: all 65536')


if __name__ == '__main__':
    machine = Machine(sys.argv[1])
    switch = machine.symbols['_ZN5revcs5trace11experimentsE'] + EXPERIMENTS.index('leanTick')
    rays(machine, switch)
    roots(machine)
    halves(machine)
