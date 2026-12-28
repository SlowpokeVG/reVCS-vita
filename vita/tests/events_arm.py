#!/usr/bin/env python3
"""Compare the Vita event index with ordered scans of the live 64-slot table."""
import math
import random
import struct
import sys

from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0

sys.dont_write_bytecode = True
from game_cpu_arm import Machine


def events(m):
    rng = random.Random(3152)
    table = m.symbols['gaEvent']
    time = m.symbols['_ZN6CTimer22m_snTimeInMillisecondsE']
    pos, out, ped = 0x10001000, 0x10001010, 0x10002000
    init = '_ZN10CEventList10InitialiseEv'
    update = '_ZN10CEventList6UpdateEv'
    clear = '_ZN10CEventList10ClearEventEi'
    get = '_ZN10CEventList8GetEventE10eEventTypePi'
    closest = '_ZN10CEventList16FindClosestEventE10eEventType7CVectorPi'
    register = '_ZN10CEventList13RegisterEventE10eEventType7CVectori'
    register_entity = '_ZN10CEventList13RegisterEventE10eEventType12eEventEntityP7CEntityP4CPedi'
    missing = 999

    def insert(kind, point, timeout):
        m.put(pos, '3f', *point)
        m.call(register, kind, pos, timeout)

    def compare(point):
        slots = m.cpu.mem_read(table, 64*48)
        m.put(pos, '3f', *point)
        for kind in range(25):  # includes free slots and an unindexed type
            first = nearest = missing
            best = 60
            for i, (t, x, y, z) in enumerate(struct.iter_unpack('<I12x3f20x', slots)):
                if t != kind:
                    continue
                if first == missing:
                    first = i
                distance = math.dist(point, (x, y, z))
                if distance < best:
                    nearest, best = i, distance
            m.put(out, 'I', missing)
            assert m.call(get, kind, out) == (first != missing) and m.read(out) == first
            m.put(out, 'I', missing)
            assert m.call(closest, kind, pos, out) == (nearest != missing) and m.read(out) == nearest

    m.call(init)
    m.put(time, 'I', 0)
    reads = []
    handle = m.cpu.hook_add(UC_HOOK_MEM_READ, lambda uc, access, addr, *a: reads.append(addr),
                            begin=table, end=table + 64*48 - 1)
    assert not m.call(closest, 13, pos, out) and not reads
    m.cpu.hook_del(handle)

    # Stub the two pool queries. The real entity registration should refresh
    # the timeout without changing the position or consuming a second slot.
    def pool_query(cpu, addr, size, data):
        cpu.reg_write(UC_ARM_REG_R0, 123)
        cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

    for name in ('_ZN6CPools9GetPedRefEP4CPed', '_Z13FindPlayerPedv'):
        addr = m.symbols[name] & ~1
        m.cpu.hook_add(UC_HOOK_CODE, pool_query, begin=addr, end=addr)
    for x in (5, 10):
        m.put(ped + 52, '3f', x, 0, 0)
        m.call(register_entity, 6, 1, ped, 0, x)
    assert m.read(table + 16, 'f') == 5 and m.read(table + 32) == 10 and not m.read(table + 48)
    insert(13, (60, 0, 0), 50)
    insert(7, (1, 0, 0), 1)
    insert(7, (1, 0, 0), 80)
    assert m.read(table + 2*48 + 32) == 80 and not m.read(table + 3*48)
    insert(4, (1, 0, 0), 500)
    for i in range(4, 63):
        insert(2, (i, 0, 0), 100)
    insert(7, (-1, 0, 0), 90)  # tie with slot 2 across the word boundary
    insert(12, (0, 0, 0), 90)  # full
    compare((0, 0, 0))
    m.call(clear, 2)
    m.call(update)
    compare((0, 0, 0))
    assert m.read(table + 2*48) == 7 and m.read(table + 3*48) == 4
    m.call(update)
    assert not m.read(table + 2*48) and not m.read(table + 3*48)
    compare((0, 0, 0))
    m.call(init)
    for now in range(0, 250, 5):
        m.put(time, 'I', now)
        m.call(update)
        for _ in range(16):
            point = tuple(rng.randrange(-50, 51) for _ in range(3))
            insert(rng.randrange(1, 25), point, rng.randrange(20))
        for _ in range(4):
            m.call(clear, rng.randrange(64))
        compare(tuple(rng.randrange(-30, 31) for _ in range(3)))
    print('events: 2650 ordered lookups, duplicates, clear, expiry, slot reuse and empty fast path OK')


if __name__ == '__main__':
    events(Machine(sys.argv[1]))
