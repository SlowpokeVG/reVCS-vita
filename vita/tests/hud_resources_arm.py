#!/usr/bin/env python3
"""Exercise the linked trace HUD resource sampler and vitaGL's actual pool queries."""
import struct
import sys

from render_direct_arm import Machine, hooks


def check(path):
    m = Machine(path)
    hook, sym = hooks(m), m.symbols
    output, pool, stream, request, main = [0x10010000 + 4096 * i for i in range(5)]
    unknown = 0xffffffff
    clocks, memory, world = 1, 2, 4
    calls = []
    m.put(output, '32I', *([unknown] * 32))

    def sample(mask):
        calls.clear()
        m.call('_ZN5revcs5trace13readResourcesERNS0_9ResourcesEj', output, mask)
        return struct.unpack('<32I', m.cpu.mem_read(output, 128))

    for unit, mhz in [('Arm', 444), ('Gpu', 222), ('Bus', 0), ('GpuXbar', -1)]:
        hook('scePowerGet' + unit + 'ClockFrequency', 0,
             lambda unit=unit, mhz=mhz: calls.append(unit) or mhz)

    def kernel(out):
        calls.append('kernel')
        assert m.read(out) == 16
        m.put(out + 4, '3i', 1025, 0, -1)
        return kernel_result

    def stats(handle, out):
        assert handle in (1, 2)  # a requested but unallocated pool has no mspace
        calls.append(handle)
        m.put(out, 'I8xI', 4096 * handle, 1024 * handle)

    kernel_result = 0
    hook('sceKernelGetFreeMemorySize', 1, kernel)
    hook('mallinfo', 0, lambda: calls.append('unexpected heap scan'))
    hook('sceClibMspaceMallocStats', 2, stats)
    hook('_ZN18cMainMemoryManager8InstanceEv', 0, lambda: calls.append('main') or main)
    m.put(sym['mempool_size'], '3I', 4096, 8192, 16384)  # VRAM, RAM, phycont
    m.put(sym['mempool_mspace'], '3I', 1, 2, 0)
    assert sample(0) == (unknown,) * 32 and not calls
    assert sample(world) == (unknown,) * 32 and not calls
    assert sample(clocks) == (444, 222, unknown, unknown) + (unknown,) * 28
    assert sorted(calls) == ['Arm', 'Bus', 'Gpu', 'GpuXbar']
    # These three fields are supplied by the writer thread.
    m.put(output + 13 * 4, '3I', 7, 1, 8)
    snapshot = sample(memory)
    assert snapshot[:4] == (444, 222, unknown, unknown)
    assert snapshot[4:13] == (1, 0, unknown, 6, 8, 3, 4, unknown, unknown)
    assert snapshot[13:17] == (7, 1, 8, m.read(sym['_newlib_heap_size_user']) // 1024)
    assert snapshot[17:] == (unknown,) * 15 and calls == ['kernel', 2, 1]
    calls.clear()
    assert m.call('vglMemFree', 2) == 0 and not calls

    # The same flags and heap layouts as the game's CPools and cMemoryManager.
    m.put(sym['_ZN6CPools11ms_pPedPoolE'], 'I', pool)
    m.put(pool + 4, 'II4x4B', pool + 16, 4, 0, 128, 5, 255)
    m.put(main, 'I8xIII', 8192, 0x10030000, 0x10031800, 4096)
    script = sym['_ZN11CTheScripts12ScriptsArrayE']
    m.put(sym['_ZN11CTheScripts11ScriptSpaceE'], 'I', script)
    m.put(sym['_ZN11CTheScripts14pActiveScriptsE'], 'I', script)
    m.put(sym['_ZN10CStreaming7mspInstE'], 'I', stream)
    ring = stream + 0xd8
    m.put(stream + 4, 'I', 2049)
    m.put(ring + 4, 'I', request)
    m.put(request + 4, 'I', ring)
    game = sample(world)
    assert not calls and game[:23] == snapshot[:23]
    assert game[23:] == (2, 4, unknown, unknown, unknown, unknown, 1, 2, 1)

    # Prevent stale samples after kernel errors or broken lists.
    kernel_result = -1
    m.put(script, 'I', script)
    m.put(request + 4, 'I', request)
    bad = sample(memory | world)
    assert bad[4:7] == (unknown,) * 3 and bad[17:19] == (2, 6)
    assert bad[29:] == (unknown, 2, unknown)
    print('HUD resources: page isolation, clocks, pools, unavailable stats and bounded lists OK')


if __name__ == '__main__':
    check(sys.argv[1])
