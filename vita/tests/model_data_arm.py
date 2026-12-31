#!/usr/bin/env python3
"""The loops that every new model and texture goes through, in the linked ARM program: strips, bounds, palettes, alpha."""
import random
import struct
import sys

from game_cpu_arm import Machine
from render_direct_arm import hooks

LIST, DATA, OUT, EXTRA, HEAP = 0x10010000, 0x10020000, 0x10040000, 0x10060000, 0x10080000


def signed(x):
    return x - 256 if x > 127 else x


def strips(m, rng):
    decode = '_ZN3gfx11DecodeStripEPKvjPNS_8MeshDataE'
    out, total = 0x10001000, 0

    def unpack(kind, num, data):
        return struct.pack('<I', 0x60000000 | kind << 24 | (num & 255) << 16) + data + bytes(-len(data) % 4)

    for case in range(60):
        skin = case % 5 == 4
        code, vertices, indices, sizes = struct.pack('<I', 0x01000404), [], [], []
        for _ in range(rng.randint(1, 6)):
            num = rng.choice((1, 2, 3, 4, 17, 68, 256))
            positions = [[rng.randint(-32768, 32767) for _ in range(3)] for _ in range(num)]
            uvs, normals = [bytes(rng.randrange(256) for _ in range(num * k)) for k in (2, 3)]
            colours = [rng.randrange(65536) for _ in range(num)]
            weights = [[rng.getrandbits(32) for _ in range(4)] for _ in range(num)]
            there = [rng.random() < 0.8 for _ in range(3)]
            code += unpack(0xC, 1, struct.pack('<4I', rng.getrandbits(32), rng.getrandbits(32), num | 0x8000, 0))
            code += unpack(0x9, num, b''.join(struct.pack('<3h', *p) for p in positions))
            code += unpack(0x6, num, uvs) if there[0] else b''
            code += unpack(0xA, num, normals) if there[1] else b''
            code += unpack(0xF, num, struct.pack('<%dH' % num, *colours)) if there[2] else b''
            code += unpack(0xC, num, b''.join(struct.pack('<4I', *w) for w in weights)) if skin else b''
            code += struct.pack('<2I', 0x14000006, 0)
            if num < 3:
                continue
            first = len(vertices)
            sizes.append((num, there))
            for i in range(num):
                c = colours[i] if there[2] else 0
                v = struct.pack('<4h', *positions[i], 0) + (uvs[2 * i:2 * i + 2] if there[0] else bytes(2)) + bytes(2)
                v += bytes((c & 31) << 3 if k < 3 else c << 7 for k, c in enumerate((c, c >> 5, c >> 10, c >> 15)))
                v += (normals[3 * i:3 * i + 3] if there[1] else bytes(3)) + bytes(1)
                if skin:
                    v += struct.pack('<4I', *weights[i]) + bytes((w & 255) >> 2 for w in weights[i])
                vertices.append(v)
                if i >= 2:
                    a, b = first + i - 2, first + i - 1
                    indices += [b, a, first + i] if i & 1 else [a, b, first + i]
        code += bytes(-len(code) % 16)
        m.cpu.mem_write(DATA, code)
        m.put(out, '13I', *[0] * 13)
        m.heap = HEAP
        assert m.call(decode, DATA, len(code), out) == 1, case
        vector = lambda n: bytes(m.cpu.mem_read(m.read(out + 12 * n), m.read(out + 12 * n + 4) - m.read(out + 12 * n))) if m.read(out + 12 * n) else b''
        assert vector(1 if skin else 0) == b''.join(vertices) and vector(0 if skin else 1) == b'', case
        assert vector(2) == struct.pack('<%dH' % len(indices), *indices), case
        assert vector(3) == struct.pack('<%dI' % len(sizes), *(n for n, _ in sizes)), case
        assert (m.read(out + 48, 'B'), m.read(out + 49, 'B')) == (any(t[1] for _, t in sizes), any(t[2] for _, t in sizes))
        total += len(vertices)
        # Data that ends in the middle, and a code that nobody knows.
        assert m.call(decode, DATA, 4 + 4 + 8, out) == 0
        m.put(DATA + 4, 'I', 0x50000000)
        assert m.call(decode, DATA, len(code), out) == 0
    return total


def bounds(m, rng):
    find = '_ZN3gfx10FindBoundsEPNS_10PartBoundsEPKNS_11PlainVertexEPKtPKNS_4PartEj'
    num, indices = 300, []
    for case in range(40):
        size = rng.choice((3, 300, 32767))
        vertices = [([rng.randint(-size - 1, size) for _ in range(3)], rng.choice((255, 128, rng.randrange(256)))) for _ in range(num)]
        m.cpu.mem_write(DATA, b''.join(struct.pack('<4h4B4B4B2f', *p, rng.randint(-9, 9), 1, 2, 3, 4, 5, 6, 7, a, 8, 9, 10, 11, 1, 2) for p, a in vertices))
        parts, indices = [], []
        for _ in range(6):
            parts.append((len(indices), rng.choice((0, 3, 30, 333))))
            indices += [rng.randrange(num) for _ in range(parts[-1][1])]
        m.cpu.mem_write(EXTRA, struct.pack('<%dH' % len(indices), *indices))
        m.cpu.mem_write(LIST, b''.join(struct.pack('<4I', *p, 0, 0) for p in parts))
        m.call(find, OUT, DATA, EXTRA, LIST, len(parts))
        for i, (first, n) in enumerate(parts):
            used = [vertices[k] for k in indices[first:first + n]]
            want = [min([255] + [a for _, a in used])] + [min([32767] + [p[k] for p, _ in used]) for k in range(3)] + [max([-32768] + [p[k] for p, _ in used]) for k in range(3)]
            assert list(struct.unpack('<I6h', m.cpu.mem_read(OUT + 16 * i, 16))) == want, (case, i)
    return 40 * 6


def textures(m, rng):
    decode = '_ZN3gfx13DecodeTextureERKNS_11TextureDataEjPj'
    measure = next(n for n in m.symbols if n.startswith('_ZN3gfxL14MeasureTextureE'))
    levels, pixels = 0x10002000, 0
    for case in range(48):
        w, h, depth = rng.randint(0, 6), rng.randint(0, 6), rng.choice((4, 8))
        num = rng.randint(1, min(7, max(w, h) + 1))
        palette = [(rng.getrandbits(24), rng.choice((0, 7, 8, 64, 0x77, 0x78, 0x80, 255) if case % 3 else (0x80, 255))) for _ in range(256)]
        data = bytes(rng.randrange(256) for _ in range((2 << (w + h)) + 64))
        m.cpu.mem_write(DATA, data)
        m.cpu.mem_write(EXTRA, b''.join(struct.pack('<I', c | a << 24) for c, a in palette))
        m.put(LIST, '7I', DATA, EXTRA, w, h, depth, num, 0)
        at, size, lw, lh, place, made = 0, (depth << (w + h)) >> 3, w, h, OUT, []
        for level in range(num):
            m.call(decode, LIST, level, place)
            want = []
            for n in range(1 << (lw + lh)):
                i = data[at + n] if depth == 8 else data[at + (n >> 1)] >> (n & 1) * 4 & 15
                if depth == 8:
                    i = (i & 0xE7) | (i & 8) << 1 | (i & 16) >> 1   # the palette lies in 16 x 16 colours
                want.append(palette[i][0] | palette[i][1] << 24)
            assert bytes(m.cpu.mem_read(place, 4 * len(want))) == struct.pack('<%dI' % len(want), *want), (case, level)
            m.put(levels + 4 * level, 'I', place)
            made.append([c >> 24 for c in want])
            place += 4 * len(want)
            pixels += len(want)
            at, size, lw, lh = at + size, size >> 2, max(lw - 1, 0), max(lh - 1, 0)
        full = rng.randint(1, 7)
        m.call(measure, 0x10003000, 1 << w, 1 << h, num, full, levels)
        least = min(min(a) for a in made[:max(1, min(full, num))])
        soft = sum(8 <= a < 0x78 for a in made[0]) * 100 // len(made[0])
        got = bytes(m.cpu.mem_read(0x10003000, 8))
        assert (got[0], got[1], got[3], got[6], got[7]) == (w, h, num, least, soft), (case, got, least, soft)
    # More pixels than the counters of the vector unit hold in one go.
    m.cpu.mem_write(OUT, struct.pack('<I', 0x40FFFFFF) * (256 * 128) )
    m.put(levels, 'I', OUT)
    m.call(measure, 0x10003000, 256, 128, 1, 1, levels)
    assert m.read(0x10003000 + 6, 'B') == 0x40 and m.read(0x10003000 + 7, 'B') == 100
    return pixels


def main(elf):
    m = Machine(elf)
    hook, m.heap = hooks(m), HEAP

    def new(size):
        start = m.heap
        m.heap += (size + 15) & ~15
        assert m.heap < 0x101e0000
        return start
    hook('_Znwj', 1, new)
    for name in ('_ZdlPv', '_ZdlPvj'):
        if name in m.symbols:
            hook(name, 1, lambda _: None)
    for name in ('memcpy', 'memmove'):
        hook(name, 3, lambda d, s, n: m.cpu.mem_write(d, bytes(m.cpu.mem_read(s, n))) or d)
    rng = random.Random(25)
    print('model data: %d vertices of strips, bounds of %d parts, %d pixels of textures as in the plain loops' % (strips(m, rng), bounds(m, rng), textures(m, rng)))


if __name__ == '__main__':
    main(sys.argv[1])
