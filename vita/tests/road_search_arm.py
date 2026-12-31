#!/usr/bin/env python3
"""The quick search for a way (src/skel/RoadSearch.cpp) against the classes of the original, both from the linked program, over made-up cities."""
import random
import struct
import sys

from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP

from game_cpu_arm import Machine

SEARCHING, FOUND, NO_WAY, POOL_FULL = range(4)
MAX_NODES = 300
paths, nodes_at, links_at, request, way = 0x10010000, 0x10020000, 0x10040000, 0x10080000, 0x10081000
m = Machine(sys.argv[1])
m.put(m.symbols['gpThePaths'], 'I', paths)


def search(name, start, end, disabled):
    cpu, stop = m.cpu, 0x101ffffc
    m.put(request, 'HHiIhHf', start, end, 77, way, MAX_NODES, 0, -1)
    cpu.mem_write(way, b'\xee' * 0x4000)
    cpu.reg_write(UC_ARM_REG_R0, request)
    cpu.reg_write(UC_ARM_REG_R1, disabled)
    cpu.reg_write(UC_ARM_REG_SP, 0x101ff000)
    cpu.reg_write(UC_ARM_REG_LR, stop | 1)
    cpu.emu_start(m.symbols[name] | 1, stop, count=0)
    assert cpu.reg_read(UC_ARM_REG_PC) == stop
    status, _, _, num, dist = struct.unpack('<iIhHI', bytes(cpu.mem_read(request + 4, 16)))
    if status != FOUND:
        return status, 0, 0, b''
    return status, min(num, MAX_NODES), dist, bytes(cpu.mem_read(way, 2 * min(num, MAX_NODES)))


def city(rng, columns, rows, cars, spread, off, extra, to_itself=False, roads=0.8):
    """columns x rows nodes, one of `off` is switched off; spread 0: all pieces have the same length, so many ways are equally good"""
    count = columns * rows
    order = list(range(count))
    rng.shuffle(order)      # the numbers of the nodes, not in the order of their places
    links = [[] for _ in range(count)]

    def link(a, b):
        if len(links[a]) < 14 and len(links[b]) < 14:
            links[a].append(b)
            links[b].append(a)
    for y in range(rows):
        for x in range(columns):
            for dx, dy in ((1, 0), (0, 1)):
                if x + dx < columns and y + dy < rows and rng.random() < roads:
                    link(order[y * columns + x], order[(y + dy) * columns + x + dx])
    for _ in range(extra):
        link(rng.randrange(count), rng.randrange(count))
    if to_itself:
        links[order[0]].append(order[0])
        link(order[0], order[1])
    first, table, data = 0, [], bytearray(10 * count)
    for place, node in enumerate(order):
        x, y = place % columns * 80 + rng.randint(-spread, spread), place // columns * 80 + rng.randint(-spread, spread)
        struct.pack_into('<hhbB', data, 10 * node, x - 2000, y - 2000, rng.randint(-spread // 4, spread // 4), 0)
    for node in range(count):
        rng.shuffle(links[node])
        flags = len(links[node]) | (0x20 if off and rng.randrange(off) == 0 else 0)
        struct.pack_into('<hH', data, 10 * node + 6, first, flags)
        table += [n | rng.choice((0, 0x4000, 0x8000)) for n in links[node]]
        first += len(links[node])
    assert first < 0x8000 and len(data) <= links_at - nodes_at
    m.cpu.mem_write(nodes_at, bytes(data))
    m.cpu.mem_write(links_at, struct.pack('<%dH' % first, *table))
    m.put(paths, 'III', nodes_at, 0, 0)
    m.put(paths + 0xC, 'iii', count, cars, count - cars)
    m.put(paths + 0x7BA0, 'I', links_at)
    return count, [n for n in range(count) if data[10 * n + 8] & 0x20]


rng, seen, longest = random.Random(2006), [0] * 4, 0
cities = [(12, 12, 80, 20, 0, 10, 60), (20, 20, 400, 0, 9, 0, 60), (30, 16, 300, 0, 0, 30, 50), (24, 24, 576, 30, 6, 60, 60),
          (400, 2, 800, 8, 0, 0, 24, False, 1), (9, 9, 81, 20, 0, 6, 30, True), (70, 70, 4900, 25, 100, 0, 4, False, 1)]
for columns, rows, cars, spread, off, extra, searches, *itself in cities:
    count, closed = city(rng, columns, rows, cars, spread, off, extra, *itself)
    for i in range(searches):
        kind = rng.random() < 0.5 and cars < count
        low, high = (cars, count) if kind else (0, cars)
        start, end = rng.randrange(low, high), rng.randrange(low, high)
        if count > 4096:    # there is no way to a node that is switched off, all others are looked at until the pool is empty
            start, end, i = rng.choice(list(set(range(count)) - set(closed))), rng.choice(closed), 0
        if start == end:
            continue
        slow = search('_Z17SearchRoadsSlowlyP12tPathRequestb', start, end, i & 1)
        quick = search('_Z11SearchRoadsP12tPathRequestb', start, end, i & 1)
        assert slow == quick, (columns, rows, i, start, end, slow, quick)
        seen[slow[0]] += 1
        longest = max(longest, slow[1])
assert seen[FOUND] > 100 and seen[NO_WAY] > 20 and seen[POOL_FULL] > 0 and longest == MAX_NODES, (seen, longest)
print('Road search: %d ways, %d times none, %d times too many nodes: the quick search gives what the original gives; up to %d nodes' % (seen[FOUND], seen[NO_WAY], seen[POOL_FULL], longest))
