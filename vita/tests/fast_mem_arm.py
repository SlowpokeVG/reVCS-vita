#!/usr/bin/env python3
"""Compare the shipped memcmp and memset with plain byte loops, including the bytes around the ranges."""
import random
import sys

from unicorn import UC_HOOK_CODE

from game_cpu_arm import Machine


def check(path):
    m = Machine(path)
    cpu, rng = m.cpu, random.Random(21)
    a, b, margin = 0x10020000, 0x10024000, 64
    lengths = list(range(0, 140)) * 3 + [rng.randrange(140, 3000) for _ in range(180)]
    sign = lambda n: (n > 0) - (n < 0)

    for length in lengths:
        x, y = a + rng.randrange(33), b + rng.randrange(33)
        data = bytearray(rng.randbytes(length))
        # Bytes past the end differ: a read of them must not change the result.
        cpu.mem_write(x, bytes(data) + b'\x01' * margin)
        cpu.mem_write(y, bytes(data) + b'\xfe' * margin)
        assert m.call('memcmp', x, y, length) == 0, length
        for _ in range(3 if length else 0):
            other = bytearray(data)
            for i in rng.sample(range(length), min(length, rng.choice((1, 1, 2, 5)))):
                other[i] = rng.randrange(256)
            cpu.mem_write(y, bytes(other))
            result = m.call('memcmp', x, y, length)
            result -= (result >> 31) << 32
            assert sign(result) == sign((bytes(data) > bytes(other)) - (bytes(data) < bytes(other))), length

        before = rng.randbytes(length + 2 * margin)
        value = rng.randrange(-300, 600)
        cpu.mem_write(x, before)
        assert m.call('memset', x + margin, value & 0xffffffff, length) == x + margin
        after = bytes(cpu.mem_read(x, len(before)))
        assert after == before[:margin] + bytes([value & 255]) * length + before[margin + length:], length

    # The linker must have taken these instead of the C library's.
    count = [0]
    cpu.hook_add(UC_HOOK_CODE, lambda *args: count.__setitem__(0, count[0] + 1))
    cpu.mem_write(a, bytes(1024))
    cpu.mem_write(b, bytes(1024))
    cpu.ctl_flush_tb()
    m.call('memcmp', a, b, 1024)
    compare, count[0] = count[0], 0
    m.call('memset', a, 0, 1024)
    assert 100 < compare < 500 and 50 < count[0] < 200, (compare, count[0])
    print('fast memory: %d lengths of memcmp and memset, sign, bounds and %d + %d instructions per KB OK'
          % (len(lengths), compare, count[0]))


if __name__ == '__main__':
    check(sys.argv[1])
