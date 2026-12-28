#!/usr/bin/env python3
"""Run the renderer's buffer updates and linked vitaGL code from a Vita ELF.

Synthetic city pages exercise updates after a GPU draw. Only allocation and
memory-copy services are stubbed; the buffer lifetime/copy logic is executed
from the real ELF. Requires unicorn 2.1 and pyelftools, but no game data.
"""
import struct
import sys

from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE
from unicorn.arm_const import (UC_CPU_ARM_CORTEX_A9, UC_ARM_REG_FPEXC,
                               UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP,
                               UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2,
                               UC_ARM_REG_R3)


def check(path):
    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
    cpu.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
    with open(path, 'rb') as stream:
        elf = ELFFile(stream)
        symbols = {s.name: s['st_value'] for s in elf.get_section_by_name('.symtab').iter_symbols()}
        for segment in elf.iter_segments('PT_LOAD'):
            cpu.mem_map(segment['p_vaddr'], (segment['p_memsz'] + 4095) & ~4095)
            cpu.mem_write(segment['p_vaddr'], segment.data())

    base, end = 0x10000000, 0x11000000
    cpu.mem_map(base, end - base)
    allocator = base + 0x100
    header, buffer = base + 0x200, base + 0x300
    original, patch = base + 0x2000, base + 0x200000
    heap = base + 0x300000

    def write(address, *words):
        cpu.mem_write(address, struct.pack('<%dI' % len(words), *words))

    def read(address):
        return struct.unpack('<I', cpu.mem_read(address, 4))[0]

    def allocate(uc, address, size, data):
        nonlocal heap
        length = uc.reg_read(UC_ARM_REG_R0)
        assert heap + length < end - 0x10000
        # New GPU storage has unspecified contents. Poison it so discarded
        # neighbours cannot accidentally pass as intact geometry.
        uc.mem_write(heap, b'\xcd' * length)
        uc.reg_write(UC_ARM_REG_R0, heap)
        heap += (length + 63) & ~63
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    def copy(uc, address, size, dma):
        to, source, length = (uc.reg_read(r) for r in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2))
        uc.mem_write(to, bytes(uc.mem_read(source, length)))
        uc.reg_write(UC_ARM_REG_R0, 0 if dma else to)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    cpu.hook_add(UC_HOOK_CODE, allocate, begin=allocator, end=allocator)
    for name in ('memcpy', 'sceClibMemcpy', 'sceDmacMemcpy'):
        address = symbols[name] & ~1
        cpu.hook_add(UC_HOOK_CODE, copy, user_data=name == 'sceDmacMemcpy', begin=address, end=address)

    def update(name, offset, content):
        cpu.mem_write(patch, content)
        for register, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3),
                                   (header, offset, len(content), patch)):
            cpu.reg_write(register, value)
        cpu.reg_write(UC_ARM_REG_SP, end - 0x100)
        cpu.reg_write(UC_ARM_REG_LR, (end - 4) | 1)
        cpu.emu_start(symbols[name] | 1, end - 4, count=100000)
        assert cpu.reg_read(UC_ARM_REG_PC) == end - 4, 'update did not return'
        assert read(symbols['vgl_error']) == 0, 'GL error during update'

    # rw::gl3::InstanceDataHeader on the Vita: ibo at 40, vbo at 44.
    # The vbo object layout below is that of the linked vitaGL a226645 build.
    write(header + 40, buffer, buffer)
    write(symbols['frame_purge_idx'], 0)
    write(symbols['frame_elem_purge_idx'], 0)
    vertices = '_ZN2rw3gl322updateInstanceVerticesEPNS0_18InstanceDataHeaderEjjPKv'
    indices = '_ZN2rw3gl321updateInstanceIndicesEPNS0_18InstanceDataHeaderEjjPKt'
    vertex = struct.pack('<5f4B', -1600.0, -130.0, 15.0, 0.25, 0.75, 128, 96, 64, 128)
    page = vertex * 65535
    for label, function, initial, offset, content, last_frame in (
        ('new city page', vertices, page, 200 * 24, b'\x42' * (60 * 24), 0xffffffff),
        ('city page used in this frame', vertices, page, 200 * 24, b'\x42' * (60 * 24), 100),
        ('city page used four frames ago', vertices, page, 0, b'\x41' * (20 * 24), 96),
        ('city page past retirement window', vertices, page, len(page) - 24, b'\x43' * 24, 95),
        ('index buffer used in this frame', indices, bytes(range(256)) * 256, 128, b'\x17' * 256, 100),
    ):
        write(buffer, original, len(initial), allocator | 1, last_frame, 0)
        write(symbols['vgl_framecount'], 100)
        write(symbols['vgl_error'], 0)
        cpu.mem_write(original, initial)
        expected = initial[:offset] + content + initial[offset + len(content):]
        update(function, offset, content)
        current = read(buffer)
        actual = bytes(cpu.mem_read(current, len(initial)))
        if actual != expected:
            first = next(i for i, (a, b) in enumerate(zip(actual, expected)) if a != b)
            where = 'inside' if offset <= first < offset + len(content) else 'outside'
            raise AssertionError('%s: byte %d changed from %#x to %#x %s the requested update [%d, %d); allocation changed: %s'
                                 % (label, first, expected[first], actual[first], where, offset, offset + len(content), current != original))
        pending = last_frame != 0xffffffff and 100 - last_frame <= 4
        assert (current != original) == pending, 'unexpected buffer retirement behaviour'
        if current != original:
            assert bytes(cpu.mem_read(original, len(initial))) == initial, 'data still used by the GPU was overwritten'
        print('%s: updated range and %d surrounding bytes verified' % (label, len(initial) - len(content)))


if __name__ == '__main__':
    check(sys.argv[1])
