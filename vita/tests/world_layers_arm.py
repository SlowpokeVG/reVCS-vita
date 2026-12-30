#!/usr/bin/env python3
"""Compare the shipped search for parts of a city model that lie on others with its definition."""
import math
import random
import struct
import sys

from unicorn.arm_const import UC_ARM_REG_FPSCR

from game_cpu_arm import Machine
from render_direct_arm import hooks

LAYERS, PARTS, SPACE, VERTICES, INDICES = 0x10010000, 0x10011000, 0x10012000, 0x10020000, 0x10060000
HEAP, HEAP_SIZE = 0x11000000, 0x400000


class Unclear(Exception):
    """A value so near to its limit that the rounding decides."""


def above(value, limit, scale):
    if abs(value - limit) <= 1e-3 * max(abs(limit), scale, 1.0):
        raise Unclear
    return value > limit


def on_triangle(a, b):
    """b in the plane of a (3 units), and no edge of either one has all of the other outside (2 units)."""
    e, f = ([a[k][i] - a[0][i] for i in range(3)] for k in (1, 2))
    n = [e[(i + 1) % 3] * f[(i + 2) % 3] - e[(i + 2) % 3] * f[(i + 1) % 3] for i in range(3)]
    length = math.sqrt(sum(x * x for x in n))
    if length == 0:
        return False
    for p in b:
        if above(abs(sum(n[i] * (p[i] - a[0][i]) for i in range(3))), 3 * length, 0):
            return False
    size = sorted(map(abs, n))
    if size[2] - size[1] < 1e-3 * size[2]:
        raise Unclear  # which axis is left out
    drop = max(range(3), key=lambda i: abs(n[i]))
    x, y = (drop + 1) % 3, (drop + 2) % 3
    for p, q in ((a, b), (b, a)):
        for k in range(3):
            start, end, third = p[k], p[(k + 1) % 3], p[(k + 2) % 3]
            dx, dy = end[x] - start[x], end[y] - start[y]
            limit = 2 * math.hypot(dx, dy)
            side = lambda at: dx * (at[y] - start[y]) - dy * (at[x] - start[x])
            inside = -1 if side(third) < 0 else 1
            if not any([above(side(at) * inside, limit, 0) for at in q]):
                return False
    return True


def reference(parts):
    """parts: (group, triangles). A part is a layer when one of its triangles lies on one of an earlier part."""
    def boxes(triangles):
        return [[(min(p[i] for p in t), max(p[i] for p in t)) for i in range(3)] for t in triangles]
    box = [boxes(t) for _, t in parts]
    out = [0] * len(parts)
    for j in range(1, len(parts)):
        for i in range(j):
            if parts[j][0] and parts[i][0] == parts[j][0]:
                continue
            for u, upper in enumerate(parts[j][1]):
                for d, lower in enumerate(parts[i][1]):
                    if all(p[0] <= q[1] + 1 and q[0] <= p[1] + 1 for p, q in zip(box[i][d], box[j][u])):
                        out[j] |= on_triangle(lower, upper)
    return out


def model(rng):
    """Floors and walls, some with a sheet on them, beside them, a little above them or through them."""
    size = rng.choice((60, 400, 3000, 30000))
    parts = []

    def sheet(axis, at, u, v, step, columns, count, tilt):
        triangles = []
        for k in range(count):
            a, b = u + k // 2 % columns * step, v + k // 2 // columns * step
            corners = [(a, b), (a + step, b), (a, b + step)] if k % 2 == 0 else [(a + step, b + step), (a, b + step), (a + step, b)]
            triangle = []
            for s, t in corners:
                p = [0, 0, 0]
                p[axis], p[(axis + 1) % 3], p[(axis + 2) % 3] = at + (s - u) * tilt, s, t
                triangle.append(tuple(max(-32768, min(32767, int(c))) for c in p))
            triangles.append(triangle)
        return triangles

    for _ in range(rng.randint(1, 3)):
        axis, at, tilt = rng.randrange(3), rng.randint(-size, size), rng.choice((0, 0, 1, -2))
        u, v = rng.randint(-size, 0), rng.randint(-size, 0)
        step, columns = max(8, size // rng.randint(2, 6)), rng.randint(1, 5)
        count = rng.choice((1, 2, 7, 8, 9, 15, 16, 17, 33))
        parts.append((rng.randint(0, 3), sheet(axis, at, u, v, step, columns, count, tilt)))
        for _ in range(rng.randint(0, 2)):
            kind = rng.choice(('on', 'on', 'beside', 'above', 'through'))
            small = max(6, step // rng.randint(1, 4))
            shift = rng.randint(0, step)
            if kind == 'beside':
                shift = -small * 2  # up to the first edge, not over it
            parts.append((rng.randint(0, 5), sheet(axis if kind != 'through' else (axis + 1) % 3,
                                                   at + (40 if kind == 'above' else 0) + (shift * tilt if kind == 'on' else 0),
                                                   u + shift, v + shift, small, 2, rng.randint(1, 20), tilt)))
        if rng.random() < 0.3:
            parts.insert(rng.randrange(len(parts) + 1), (rng.randint(0, 3), []))
    rng.shuffle(parts)
    return parts


def check(path):
    m = Machine(path)
    cpu, hook = m.cpu, hooks(m)
    cpu.mem_map(HEAP, HEAP_SIZE)
    top = [HEAP]

    def new(size):
        address = top[0]
        top[0] += (size + 15) & ~15
        assert top[0] < HEAP + HEAP_SIZE
        cpu.mem_write(address, b'\xcd' * size)  # nobody may count on zeros
        return address

    def move(to, source, size):
        cpu.mem_write(to, bytes(cpu.mem_read(source, size)))
        return to

    hook('_Znwj', 1, new)
    for name in ('sceClibMemmove', 'sceClibMemcpy'):  # of the system
        if name in m.symbols:
            hook(name, 3, move)
    for name in ('_ZdlPv', '_ZdlPvj'):
        if name in m.symbols:
            hook(name, 1, lambda pointer: None)
    find = next(name for name in m.symbols if name.startswith('_Z10FindLayers'))
    rng = random.Random(2024)
    tested = unclear = layers = empty = 0
    while tested < 400:
        parts = model(rng)
        try:
            expected = reference(parts)
        except Unclear:
            unclear += 1
            continue
        cpu.mem_write(LAYERS, bytes(12))
        if tested % 50 == 0:
            top[0] = HEAP
            cpu.mem_write(SPACE, bytes(256))  # it keeps its memory from model to model
        first, points = 0, []
        for k, (group, triangles) in enumerate(parts):
            m.put(PARTS + 16 * k, '4I', first, 3 * len(triangles), 0, group)
            first += 3 * len(triangles)
            points += [p for t in triangles for p in t]
        order = list(range(len(points)))
        rng.shuffle(order)
        for at, k in enumerate(order):
            cpu.mem_write(VERTICES + 28 * k, struct.pack('<4h', *points[at], rng.randint(-9, 9)) + b'\x5a' * 20)
        m.put(INDICES, '%dH' % len(order), *order)
        cpu.reg_write(UC_ARM_REG_FPSCR, 0x01c00000 if tested % 2 else 0)
        found = m.call(find, LAYERS, PARTS, len(parts), VERTICES, INDICES, len(points), SPACE) & 0xff
        begin, end = m.read(LAYERS), m.read(LAYERS + 4)
        assert end - begin == len(parts) and list(cpu.mem_read(begin, len(parts))) == expected, (tested, expected)
        assert found == any(expected)
        tested += 1
        layers += sum(expected)
        empty += not any(expected)
    assert layers > 100 and empty > 50
    print('City layers: %d models of up to %d parts, %d parts on others, %d models without one, both rounding modes OK (%d unclear ones left out)'
          % (tested, 12, layers, empty, unclear))


if __name__ == '__main__':
    check(sys.argv[1])
