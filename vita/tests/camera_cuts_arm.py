#!/usr/bin/env python3
"""Cuts of the cutscene cameras: the four tracks jump in the same millisecond, and the replay is told about every jump, but not about two keys with one value.

    camera_cuts_arm.py <elf> [folder with the files of the disc]
"""
import os
import struct
import sys

from game_cpu_arm import Machine

SIZES, NAMES = (4, 4, 10, 10), ('field of view', 'roll', 'position', 'target')
PATH, DATA, BEFORE, NOW = 0x10020000, 0x10040000, 0x10021000, 0x10021100
ALIGN = '_Z13AlignPathCutsP15CCamPathSplines'
PASSED = '_Z13PassedPathCutPK15CCamPathSplinesPKjS3_'
NEXT = '_Z11NextPathCutPK15CCamPathSplinesPj'
single = lambda x: struct.unpack('<f', struct.pack('<f', x))[0]


def first_ms(times, key):   # as the game compares: (key - first key) * 1000 <= time, in floats
    ms = single(single(times[key] - times[0]) * 1000.0)
    return max(0, int(ms) + (int(ms) < ms))


def short(times, key):      # the piece that ends there
    return int(max(0.0, single(single(times[key] - times[key - 1]) * 1000.0))) <= 75


def cuts(times):
    return [first_ms(times, k - 1) for k in range(1, len(times)) if short(times, k) and (k == 1 or not short(times, k - 1))]


def jumps(keys):            # milliseconds of the cuts at which the value changes; some tracks have cuts that nobody can see
    times, found, k = [key[0] for key in keys], [], 1
    while k < len(keys):
        first = k - 1
        while k < len(keys) and short(times, k):
            k += 1
        if k - 1 > first and any(abs(a - b) > 0.001 for a, b in zip(keys[first][1:4], keys[k - 1][1:4])):
            found.append(first_ms(times, first))
        k += 1
    return found


class Paths:
    def __init__(self, path):
        self.m, self.log = Machine(path), []
        # PlatformLog is a stub here: only the keys count.
        self.m.cpu.mem_write(self.m.symbols['_Z11PlatformLogPKcz'] & ~1, b'\x70\x47')

    def load(self, tracks):
        self.at, a = [], DATA
        for size, keys in zip(SIZES, tracks):
            values = [single(v) for key in keys for v in (tuple(key) + (0.0,) * size)[:size]]
            self.m.put(a, 'f%df' % len(values), float(len(keys)), *values)
            self.at.append(a)
            a += 4 * len(values) + 64
        self.m.put(PATH, '4I', *self.at)

    def times(self, i):
        n = int(self.m.read(self.at[i], 'f'))
        return [self.m.read(self.at[i] + 4 + 4 * SIZES[i] * k, 'f') for k in range(n)]

    def align(self):
        before = [self.times(i) for i in range(4)]
        self.m.call(ALIGN, PATH)
        return before, [self.times(i) for i in range(4)]

    def passed(self, before, now):  # numbers of the keys the markers stand at, None: marker 0
        for address, keys in ((BEFORE, before), (NOW, now)):
            self.m.put(address, '4I', *(0 if k is None else 1 + s * k for k, s in zip(keys, SIZES)))
        return bool(self.m.call(PASSED, PATH, BEFORE, NOW) & 255)

    def position_cuts(self):    # as CutsceneMoves.cpp asks for them
        self.m.put(BEFORE, 'I', 0)
        found = []
        while cut := self.m.call(NEXT, PATH, BEFORE):
            found.append(cut)
        return found


def shots(starts, step=0.033, start=2.5, jump=1.0):     # keys: a piece of the length step at every cut, the value is another one in each shot
    keys = [(start, 0.0)]
    for n, t in enumerate(starts):
        keys += [(start + t, n * jump), (start + t + step, (n + 1) * jump)]
    return keys + [(keys[-1][0] + 9.0, keys[-1][1])]


def check(path, disc=None):
    p = Paths(path)
    # Cuts of the position at 4, 8, 12, 16 and 20 s. The target: 33 ms early, in place, 37 ms late, 38 ms late (another moment), 1 ms early.
    target = shots((4 - .033, 8, 12 + .037, 16 + .038, 20 - .001), start=0.0)
    fov = shots((4, 8.012, 16), step=0.075)
    # The roll has a piece of 80 ms before a cut 20 ms late: moving it would make that piece a cut too.
    roll = [(0.0, 0.0), (3.94, 0.0), (4.02, 0.0), (4.05, 0.5), (30.0, 0.5)]
    p.load((fov, roll, shots((4, 8, 12, 16, 20)), target))
    before, after = p.align()
    want = cuts(before[2])
    assert want == [4000, 8000, 12000, 16000, 20000] and after[2] == before[2], want
    assert cuts(before[3]) == [3967, 8000, 12037, 16038, 19999]
    assert cuts(after[3]) == [4000, 8000, 12000, 16038, 20000], cuts(after[3])
    assert cuts(after[0]) == [4000, 8000, 16000] and before[1] == after[1]
    assert len(p.times(3)) == len(target)
    assert p.align()[0] == p.align()[1], 'a second pass must find nothing'

    # Markers: key 1 is the end of the first shot, key 2 the end of the short piece, key 3 the end of the second shot.
    assert not p.passed((1, 1, 1, 1), (1, 1, 1, 1)) and p.passed((1, 1, 1, 1), (1, 1, 3, 1)) and p.passed((1, 1, 1, 1), (3, 1, 1, 1))
    assert not p.passed((None,) * 4, (3, 1, 3, 3)) and not p.passed((1, 1, 1, 1), (1, 2, 1, 1)) and p.passed((1, 1, 1, 1), (1, 4, 1, 1))
    assert p.position_cuts() == want
    # Two keys at one moment with one value: many rolls have them where nothing is cut.
    p.load((shots((4, 8), jump=0.0), [key[:1] for key in roll], shots((4, 8)), shots((4, 8), start=0.0)))
    assert not p.passed((1, 1, 1, 1), (3, 4, 1, 1)) and p.passed((1, 1, 1, 1), (1, 1, 1, 3))
    print('camera cuts: tracks 33 ms early to 37 ms late moved, further apart or without room left alone, jumps told, equal keys not OK')
    if disc:
        check_disc(p, disc)


def check_disc(p, disc):
    name = next(os.path.join(r, f) for r, _, fs in os.walk(disc) for f in fs if f.upper() == 'MOCAPPS2.DIR')
    entries = open(name, 'rb').read()
    image = open(name[:-3] + ('IMG' if name.endswith('DIR') else 'img'), 'rb')
    scenes = moved = apart = total = 0
    for i in range(0, len(entries), 32):
        offset, size, scene = struct.unpack_from('<II24s', entries, i)
        scene = scene.split(b'\0')[0].decode('latin1').upper()
        if not scene.endswith('.CAM'):
            continue
        image.seek(offset * 2048)
        data = image.read(size * 2048)
        tracks = []
        for size, at in zip(SIZES, struct.unpack_from('<4I', data, 0x20)):
            count = int(struct.unpack_from('<f', data, at)[0])
            tracks.append([struct.unpack_from('<%df' % size, data, at + 4 + 4 * size * k) for k in range(count)])
        p.load(tracks)
        before, after = p.align()
        scenes += 1
        want = cuts(after[2])
        total += len(want)
        assert before[2] == after[2] and p.position_cuts() == [t for t in want if t], scene
        for k in (0, 1, 3):
            old, new, seen = cuts(before[k]), cuts(after[k]), jumps(tracks[k])
            assert len(old) == len(new), scene
            for a, b in zip(old, new):
                near = min(want, key=lambda t: abs(t - a)) if want else -10 ** 6
                assert b == near or b == a
                if a not in seen:
                    continue
                if a != b:
                    moved += 1
                    print('  %-12s %8.3f s: the %s jumped %+d ms from the position' % (scene, near / 1000, NAMES[k], a - near))
                elif 0 < abs(a - near) <= 200:
                    apart += 1
                    print('  %-12s %8.3f s: the %s jumps %+d ms from the position, left' % (scene, near / 1000, NAMES[k], a - near))
    print('disc: %d cutscenes, %d cuts of the position, %d jumps of other tracks moved, %d left apart' % (scenes, total, moved, apart))


if __name__ == '__main__':
    check(*sys.argv[1:3])
