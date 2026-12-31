#!/usr/bin/env python3
"""Run the direct-city IBO arena and pinned vitaGL mapping on the shipped ARM ELF."""
import sys

from game_cpu_arm import Machine
from render_direct_arm import hooks, record_queue


def check(path):
    m = Machine(path)
    cpu, sym, hook = m.cpu, m.symbols, hooks(m)
    capacity = 192 * 1024  # U16 indices per present
    region, source = 0x11000000, 0x10030000
    cpu.mem_map(region, 2 * 1024 * 1024)
    headers, stores, swaps, finishes = [], [], [], []
    out_of_memory = False

    def new_header(size):
        address = 0x10010000 + 256 * len(headers)
        assert size <= 256
        headers.append(address)
        return address

    def new_store(alignment, size):
        assert size == capacity * 2
        if out_of_memory:
            return 0
        address = region + size * len(stores)
        assert len(stores) < 6
        stores.append(address)
        return address

    def copy(dst, src, size):
        cpu.mem_write(dst, bytes(cpu.mem_read(src, size)))
        return dst

    hook('vglMalloc', 1, new_header)
    hook('gpu_alloc_mapped_aligned_for_gpu', 2, new_store)
    hook('vgl_free', 1, lambda ptr: None)
    hook('memcpy', 3, copy)
    hook('sceClibMemcpy', 3, copy)
    hook('vglSwapBuffers', 1, lambda _: swaps.append(1))
    hook('vglWaitVblankStart', 1, lambda _: None)
    hook('glFinish', 0, lambda: finishes.append(1))
    hook('sceKernelGetProcessTimeWide', 0, lambda: 1000000 + len(swaps))
    hook('sceDisplayGetVcount', 0, lambda: len(swaps))
    hook('_ZN5revcs5trace9presentedEyjjjj', 5, lambda *args: None)
    hook('sceGxmDisplayQueueFinish', 0, lambda: 0)
    hook('vglSetDisplayCallback', 1, lambda _: None)

    # Use the public gfx entry point so the page draw binding and first-index
    # offset are verified as well as the mapped bytes and GPU store lifetime.
    reserve = '_ZN3gfx25ReserveDirectWorldIndicesEj'
    rebase = '_Z17RebaseCityIndicesPtPKtjj'
    bound_mesh = sym['_ZN3gfxL13gWorldIndicesE']
    first_index = sym['_ZN3gfxL16gWorldFirstIndexE']
    show = '_ZN2rw3gl3L10ShowRasterEPNS_6RasterEj'
    device = '_ZN2rw3gl3L10DeviceCallENS_9DeviceReqEPvi'
    counters = sym['_ZN2rw3gl35gVitaE']
    # Pictures and the swaps whose results were read; skip the first-present diagnostic.
    m.put(counters + 12, 'I', 100)
    m.put(sym['_ZZN2rw3gl3L10ShowRasterEPNS_6RasterEjE5shown'], 'I', 100)

    # Mesh runs and their destinations may both start at odd U16 indices.
    # Exercise all SIMD tails and the full legal range of a rebased index.
    for count in range(1, 34):
        src, dest = source + 2, source + 514
        offset = 0x5100
        indices = [(i * 1777) % 0xaf00 for i in range(count)]
        indices[-1] = 0xffff - offset
        m.put(src, 'H' * count, *indices)
        cpu.mem_write(dest - 2, b'\xa5' * (2 * count + 4))
        assert m.call(rebase, dest, src, count, offset) == dest + 2 * count
        assert [m.read(dest + 2 * i, 'H') for i in range(count)] == [i + offset for i in indices]
        assert m.read(dest - 2, 'H') == m.read(dest + 2 * count, 'H') == 0xa5a5

    def write(count, value, expected_first):
        cpu.mem_write(source, bytes([value - 1]) * (2 * count))
        dest = m.call(reserve, count)
        assert dest and m.call(rebase, dest, source, count, 0x101) == dest + 2 * count
        assert m.read(first_index) == expected_first
        ibo = m.read(m.read(bound_mesh) + 40)  # rw::gl3::InstanceDataHeader::ibo
        backing = m.read(ibo)
        assert bytes(cpu.mem_read(backing + 2 * expected_first, 2 * count)) == bytes([value]) * (2 * count)
        # Model the direct draw's last-use stamp, as the real GPU test does.
        m.put(ibo + 12, 'I', len(swaps))
        m.put(sym['vgl_framecount'], 'I', len(swaps))
        return backing

    assert not m.call(reserve, 0)
    assert not m.call(reserve, 0xffffffff)
    assert not headers
    base = write(3, 0x11, 0)
    # The game can append eight batches without posting GL work or waiting
    # for the render worker. The previous range is still in GPU use.
    play = record_queue(m, hook)
    assert write(6, 0x22, 3) == base
    assert bytes(cpu.mem_read(base, 6)) == b'\x11' * 6
    assert not m.call(reserve, capacity - 8)
    for i in range(7):
        assert write(3, 0x30 + i, 9 + i * 3) == base
    assert play() == 0
    m.put(sym['_ZN5revcs3gpu7runningE'], 'B', 0)
    assert write(capacity - 30, 0x40, 30) == base
    assert not m.call(reserve, 1)
    original = bytes(cpu.mem_read(base, 2 * capacity))
    assert stores == [base]

    # The legacy Replay upload must switch both the IBO and its origin back.
    mesh = 0x10019000
    hook('_ZN2rw3gl318createInstanceDataENS_13PrimitiveTypeEPNS0_10AttribDescEiPKviPKti',
         7, lambda *args: mesh)
    hook('_ZN2rw3gl321updateInstanceIndicesEPNS0_18InstanceDataHeaderEjjPKt',
         4, lambda *args: None)
    assert m.call('_ZN3gfx16MakeWorldIndicesEPKtj', source, 3) == mesh
    m.call('_ZN3gfx15SetWorldIndicesEPN2rw3gl318InstanceDataHeaderE', mesh)
    assert m.read(bound_mesh) == mesh and m.read(first_index) == 0
    # Four presents of vitaGL, and the game may be one ahead of the GL owner.
    for frame in range(1, 7):
        m.call(show, 0, 0)
        assert len(swaps) == frame
        backing = write(3, 0x70 + frame, 0)
        assert (backing == base) == (frame == 6)
        if frame < 6:
            assert bytes(cpu.mem_read(base, len(original))) == original
    assert len(stores) == 6 and m.read(counters + 32) == capacity * 2 * 6
    m.call(device, 3, 0, 0)  # DEVICECLOSE
    assert finishes == [1] and not m.read(counters + 32)

    out_of_memory = True
    assert not m.call(reserve, 3)
    assert not m.call(reserve, 3)
    assert len(stores) == 6 and len(headers) == 7
    print('City index arena: barrier-free appends, direct rebasing, full slot fallback, Replay binding, six presents and allocation failure verified')


if __name__ == '__main__':
    check(sys.argv[1])
