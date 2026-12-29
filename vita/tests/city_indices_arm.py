#!/usr/bin/env python3
"""Run the direct-city IBO arena and pinned vitaGL mapping on the shipped ARM ELF."""
import sys

from game_cpu_arm import Machine
from render_direct_arm import hooks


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
        assert len(stores) < 5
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
    hook('_ZN5revcs5trace9presentedEyjj', 4, lambda *args: None)

    # Use the public gfx entry point so the page draw binding and first-index
    # offset are verified as well as the mapped bytes and GPU store lifetime.
    upload = '_ZN3gfx21SetDirectWorldIndicesEPKtj'
    bound_mesh = sym['_ZN3gfxL13gWorldIndicesE']
    first_index = sym['_ZN3gfxL16gWorldFirstIndexE']
    show = '_ZN2rw3gl3L10ShowRasterEPNS_6RasterEj'
    device = '_ZN2rw3gl3L10DeviceCallENS_9DeviceReqEPvi'
    counters = sym['_ZN2rw3gl35gVitaE']
    m.put(counters + 12, 'I', 100)  # pictures; skip the first-present diagnostic

    def write(count, value, expected_first):
        cpu.mem_write(source, bytes([value]) * (2 * count))
        assert m.call(upload, source, count) == 1
        assert m.read(first_index) == expected_first
        ibo = m.read(m.read(bound_mesh) + 40)  # rw::gl3::InstanceDataHeader::ibo
        backing = m.read(ibo)
        assert bytes(cpu.mem_read(backing + 2 * expected_first, 2 * count)) == bytes([value]) * (2 * count)
        # Model the direct draw's last-use stamp, as the real GPU test does.
        m.put(ibo + 12, 'I', len(swaps))
        m.put(sym['vgl_framecount'], 'I', len(swaps))
        return backing

    assert not m.call(upload, source, 0)
    assert not m.call(upload, source, 0xffffffff)
    assert not m.call(upload, 0, 3)
    assert not headers
    base = write(3, 0x11, 0)
    assert write(6, 0x22, 3) == base
    assert bytes(cpu.mem_read(base, 6)) == b'\x11' * 6
    assert not m.call(upload, source, capacity - 8)
    assert write(capacity - 9, 0x33, 9) == base
    assert not m.call(upload, source, 1)
    original = bytes(cpu.mem_read(base, 2 * capacity))
    assert stores == [base]

    # The legacy Replay upload must switch both the IBO and its origin back.
    mesh = 0x10019000
    hook('_ZN2rw3gl318createInstanceDataENS_13PrimitiveTypeEPNS0_10AttribDescEiPKviPKti',
         7, lambda *args: mesh)
    hook('_ZN2rw3gl321updateInstanceIndicesEPNS0_18InstanceDataHeaderEjjPKt',
         4, lambda *args: None)
    m.call('_ZN3gfx15SetWorldIndicesEPKtj', source, 3)
    assert m.read(bound_mesh) == mesh and m.read(first_index) == 0
    for frame in range(1, 6):
        m.call(show, 0, 0)
        assert len(swaps) == frame
        backing = write(3, 0x70 + frame, 0)
        assert (backing == base) == (frame == 5)
        if frame < 5:
            assert bytes(cpu.mem_read(base, len(original))) == original
    assert len(stores) == 5 and m.read(counters + 32) == capacity * 2 * 5
    m.call(device, 3, 0, 0)  # DEVICECLOSE
    assert finishes == [1] and not m.read(counters + 32)

    out_of_memory = True
    assert not m.call(upload, source, 3)
    assert not m.call(upload, source, 3)
    assert len(stores) == 5 and len(headers) == 6
    print('City index arena: append, full slot fallback, Replay binding, five presents, fixed GPU memory and allocation failure verified')


if __name__ == '__main__':
    check(sys.argv[1])
