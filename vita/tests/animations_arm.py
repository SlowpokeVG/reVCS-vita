#!/usr/bin/env python3
"""Exercise the linked Vita hierarchy cache and skinned animation walks."""
import random
import sys

from unicorn.arm_const import UC_ARM_REG_S0

from game_cpu_arm import Machine
from render_direct_arm import hooks


def skeleton(m):
    update = '_Z26RslTAnimTreeUpdateMatricesPN2rw14HAnimHierarchyE'
    read = '_Z26RslTAnimTreeGetMatrixArrayPN2rw14HAnimHierarchyE'
    destroy = '_ZN2rw14HAnimHierarchy7destroyEv'
    enabled = m.symbols['_ZN5revcs5trace11experimentsE']
    hits = m.symbols['_ZN5revcs5trace4hitsE']
    tree, info, interp, matrix, other, node, parent = (0x10001000 + i * 4096 for i in range(7))
    # Run the real hierarchy destructor, retaining the backing storage for reuse.
    m.put(m.symbols['_ZN2rw6Engine8memfuncsE'] + 8, 'I', 0x10000101)
    m.put(0x10000100, 'H', 0x4770)  # bx lr
    rng = random.Random(102)
    frames = interp + 44
    mem = m.cpu
    for i in range(256):
        n = rng.choice((1, 9, 25, 32))
        size = 64 * n
        m.put(tree, '8I', 0, n, matrix, matrix, info, node, tree, interp)
        m.put(interp + 12, '4I', 36, 36, 0, n)
        m.put(node + 4, 'I', parent)
        m.put(parent + 160, 'I', parent)
        m.put(parent + 3, 'B', i & 1)  # clean LTM or dirty modelling matrix
        for offset in (24, 88):
            m.put(parent + offset, '16f', *(rng.uniform(-1, 1) for _ in range(16)))
        depth = 0
        for k in range(n):
            op = 1 if k == n - 1 else rng.choice((0, 2, 3, 1 if depth else 0))
            depth += (op == 2) - (op == 1)
            m.put(info + 16 * k, '4I', k, k, op, 0)
            m.put(frames + 36 * k + 8, '7f', *(rng.uniform(-1, 1) for _ in range(7)))
        m.put(enabled, 'B', 0)
        mem.mem_write(matrix, bytes(size))
        m.call(update, tree)
        expected = bytes(mem.mem_read(matrix, size))
        m.put(enabled, 'B', 1)
        m.call(update, tree)  # new hierarchy, eager
        assert mem.mem_read(matrix, size) == expected
        mem.mem_write(matrix, bytes(size))
        m.call(update, tree)
        assert not any(mem.mem_read(matrix, size))
        before = m.read(hits)
        m.call(update, tree)  # superseded without a read
        assert m.read(hits) == before + 1
        mem.mem_write(frames, bytes(n * 36))
        mem.mem_write(info, bytes(n * 16))
        mem.mem_write(parent + 24, bytes(128))
        assert m.call(read, tree) == matrix
        assert mem.mem_read(matrix, size) == expected
        m.put(matrix, 'I', 123)  # changes by IK or cheats must survive repeated reads
        m.call(read, tree)
        assert m.read(matrix) == 123
        m.call(destroy, tree)

    # No parent means an identity root, producing a detectable nonzero result.
    m.put(tree + 20, 'I', 0)
    m.call(update, tree)
    assert m.read(matrix, 'f') == 1.0
    m.call(update, tree)
    m.put(tree + 8, 'I', other)
    assert m.call(read, tree) == other and not any(mem.mem_read(other, size))
    m.put(tree + 8, 'I', matrix)
    m.call(update, tree)
    m.call(update, tree)
    before = m.read(hits)
    m.call(destroy, tree)
    assert m.read(hits) == before + 1
    mem.mem_write(matrix, bytes(size))
    m.call(read, tree)
    assert not any(mem.mem_read(matrix, size)), 'slot survived destruction'
    m.put(info + 12, 'I', parent)
    m.put(parent + 3, 'B', 4)
    m.call(update, tree)
    m.put(parent + 3, 'B', 4)
    m.call(update, tree)
    assert not m.read(parent + 3, 'B') & 4, 'attached frame must update eagerly'
    m.call(destroy, tree)
    m.put(info + 12, 'I', 0)
    # Five hierarchies in one 4-way set. No pending entry can be evicted.
    for i in range(5):
        t, out = 0x10030000 + i * 0x10000, 0x10038000 + i * 0x10000
        m.put(t, '8I', 0, n, out, out, info, 0, t, interp)
        m.call(update, t)
        mem.mem_write(out, bytes(size))
        m.call(update, t)
        assert bool(m.read(out)) == (i == 4)
    for i in range(5):
        t, out = 0x10030000 + i * 0x10000, 0x10038000 + i * 0x10000
        assert m.call(read, t) == out and m.read(out, 'f') == 1.0
        m.call(destroy, t)
    print('skeleton: 256 poses matched, changed inputs, repeated reads, reuse, attached frames and capacity OK')


def animations(m):
    run = '_Z40RslAnimBlendElementGroupUpdateAnimationsPN2rw5ClumpEfb'
    enabled = m.symbols['_ZN5revcs5trace11experimentsE'] + 1
    hits = m.symbols['_ZN5revcs5trace4hitsE'] + 4
    hooks(m)('_Z21IsElementGroupSkinnedPN2rw5ClumpE', 1, lambda _: 1)
    base = 0x10010000
    group, data, assoc, tree, nodes, tracks, seq, keys, frames, root, velocity = (
        base + i * 4096 for i in range(11))
    m.put(m.symbols['gElementGroupPluginOffset'], 'I', 64)
    n = 25
    for flags in (0x20, 0x8010):
        for visible in (0, 1):
            def pose(on):
                m.put(enabled, 'B', on)
                m.cpu.mem_write(base, bytes(11 * 4096))
                m.put(group + 4, 'I', root)
                m.put(root + 160, 'I', root)
                m.put(group + 72, 'I', data)
                m.put(data, '5I', assoc, 0, n, velocity, nodes)
                m.put(assoc + 8, 'I2f4I', flags | 0xc0, 0.0, 0.5, 0, n, tracks, tree)
                m.put(assoc + 44, 'f', 1.0)
                m.put(tree, 'I', seq)
                for k in range(n):
                    m.put(nodes + k * 24, 'I3fII', 8 if not k else 0, 1, 2, k, frames + 36*k, k)
                    m.put(seq + k * 12, 'HHII', 3, 1, keys + k*16, 6)
                    m.put(keys + k * 16, '8e', 0, 0, 0, 1, 0, 1, 2, k)
                    record = seq + k * 12 if k % 3 != 1 else 0
                    mirrored = seq + (n - 1 - k) * 12 if k % 3 != 2 else 0
                    m.put(tracks + k * 32 + 20, 'III', record, assoc, mirrored)
                m.cpu.reg_write(UC_ARM_REG_S0, 0)
                m.call(run, group, visible)
                return bytes(m.cpu.mem_read(base, 11 * 4096))
            before = m.read(hits)
            ref = pose(0)
            assert pose(1) == ref and m.read(hits) == before + 1
            assert any(m.cpu.mem_read(frames, n * 36))
    print('animation walks: visible, offscreen, partial, mirrored and missing tracks matched')


if __name__ == '__main__':
    machine = Machine(sys.argv[1])
    skeleton(machine)
    animations(machine)
