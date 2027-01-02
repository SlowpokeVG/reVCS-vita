#!/usr/bin/env python3
"""What is in view: the quick test of boxes and spheres in the linked ARM program against the plain one with all twelve planes."""
import math
import random
import struct
import sys

from unicorn.arm_const import UC_ARM_REG_FPSCR

from game_cpu_arm import Machine

PLANES, VIEW, WORLD, THING, RESULT = (0x10001000 + i * 256 for i in range(5))
SET_VIEW, SET_WORLD = 0x1D3, 0x1D7


def rotation(rng):
    q = [rng.gauss(0, 1) for _ in range(4)]
    s = math.sqrt(sum(x * x for x in q))
    w, x, y, z = (v / s for v in q)
    return [[1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)], [2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)], [2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)]]


def matrix(rows, place, last=1.0):
    return [v for row in rows for v in (*row, 0.0)] + [*place, last]


def times(m, v):
    return [sum(m[4 * k + i] * v[k] for k in range(4)) for i in range(4)]


def frustum(rng):
    """As UpdateCulling makes them: near and far with a wider and with the exact pair of sides."""
    near, far, width, height = 0.1 * rng.randint(1, 20), rng.choice((60.0, 300.0, 1200.0, 4000.0)), rng.uniform(0.2, 1.6), rng.uniform(0.2, 1.2)
    rows = []
    for wide in (0.4, 1.0):
        sides = []
        for size, axis in ((height / wide, 1), (width / wide, 0)):
            s = math.hypot(1, size)
            for sign in (-1, 1):
                p = [0.0, 0.0, -size / s, 0.0]
                p[axis] = sign / s
                sides.append(p)
        depth = [[0.0, 0.0, -1.0, near], [0.0, 0.0, 1.0, -far]]
        rows += depth + sides
    return rows


def main(elf):
    m = Machine(elf)
    cpu, sym, rng = m.cpu, m.symbols, random.Random(6)
    missing = sym['_ZL11gVu0Missing']
    kinds, close = {}, 0
    for case in range(260):
        # The game rounds towards zero, without denormals; the vector unit never does as it is told.
        cpu.reg_write(UC_ARM_REG_FPSCR, 0x03C00000 if case % 4 else 0)
        rows = frustum(rng)
        m.cpu.mem_write(PLANES, struct.pack('<48f', *(rows[4 * g + r][c] for g in range(3) for c in range(4) for r in range(4))))
        m.call('_Z11VuSetPlanesjPK9cVuMatrix', 0x1C6, PLANES)
        view = matrix(rotation(rng), [rng.uniform(-1, 1) * rng.choice((1, 100, 2500)) for _ in range(3)])
        m.put(VIEW, '16f', *view)
        m.call('_Z11VuSetMatrixjPK9cVuMatrix', SET_VIEW, VIEW)
        world_planes = [[struct.unpack('<f', cpu.mem_read(sym['_ZL10gVu0Planes'] + 192 + 64 * (i // 4) + 16 * c + 4 * (i % 4), 4))[0] for c in range(4)] for i in range(12)]
        scale = rng.choice((1, 1, 0.01, 30))
        world = matrix([[v * scale for v in row] for row in rotation(rng)], [rng.uniform(-1, 1) * rng.choice((1, 60, 1500)) for _ in range(3)])
        for k in range(36):
            size = rng.choice((0.0, 0.5, 8, 60, 900)) / scale
            low = [rng.uniform(-1, 1) * rng.choice((1, 40)) / scale for _ in range(3)]
            sides = [rng.uniform(0, size) for _ in range(3)]
            ball = k % 3 == 2
            if k % 2:
                # Move it until the nearest or the farthest corner lies on a plane, or next to it.
                plane = rng.choice(world_planes)
                n = [sum(plane[i] * world[4 * a + i] for i in range(3)) for a in range(3)]
                if ball:
                    d, far = sum(a * b for a, b in zip(n, low)), rng.choice((-1, 1)) * size
                else:
                    d, far = sum(a * b for a, b in zip(n, low)), sum((min if rng.random() < 0.5 else max)(a * b, 0) for a, b in zip(n, sides))
                move = -(d + far + plane[3] + sum(p * v for p, v in zip(plane, world[12:15]))) + rng.choice((0, 0, 1e-6, -1e-6, 1e-4, -1e-4, 0.01, -0.01, 1, -1))
                length = sum(p * p for p in plane[:3])
                for i in range(3):
                    world[12 + i] += move * plane[i] / length
            m.put(WORLD, '16f', *world)
            m.call('_Z11VuSetMatrixjPK9cVuMatrix', SET_WORLD, WORLD)
            for own in (True, False):   # with the matrix of the model, and as if it had none
                if ball:
                    m.put(THING, '4f', *low, size)
                    names, programs = ('_Z16VuClassifySpherejPK9CVuVector', '_Z12VuTestSpherejPK9CVuVectorPiS2_'), (0x182, 0x180)
                else:
                    m.put(THING, '8f', *low, rng.random(), *(a + b for a, b in zip(low, sides)), rng.random())
                    names, programs = ('_Z13VuClassifyBoxjPK9CVuVector', '_Z9VuTestBoxjPK9CVuVectorPiS2_'), (0x19F, 0x19D)
                m.put(missing, 'I', 0xFFF)
                got = m.call(names[0], programs[not own], THING)
                close += own and m.read(missing) != 0xFFF
                m.call(names[1], programs[not own], THING, RESULT, RESULT + 4)
                outside, inside = m.read(RESULT), m.read(RESULT + 4)
                if inside & 0x3F == 0x3F:
                    want = 1
                elif outside & 0x3F if ball else outside & 0x3F != 0x3F:
                    want = 0
                else:
                    want = 1 if inside & 0xFC0 == 0xFC0 else 2
                assert got == want, (case, k, ball, own, got, want)
                kinds[ball, want] = kinds.get((ball, want), 0) + 1
    assert all(kinds.get((b, w), 0) > 50 for b in (False, True) for w in (0, 1, 2)), kinds
    print('in view: %d boxes and %d spheres as with the plain tests, %d of them too close to a plane for the quick one' % (sum(kinds[False, w] for w in range(3)), sum(kinds[True, w] for w in range(3)), close))


if __name__ == '__main__':
    main(sys.argv[1])
