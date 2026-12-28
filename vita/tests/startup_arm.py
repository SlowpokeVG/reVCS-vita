#!/usr/bin/env python3
"""Run the ARM chunk loader, renderer init and zone lookups from a Vita ELF.

Optional dependencies are unicorn 2.1 and pyelftools. The test stubs the
heap allocator and log output. No game files or Vita libraries are needed.
"""
import struct
import sys

from elftools.elf.elffile import ELFFile
from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE
from unicorn.arm_const import (UC_CPU_ARM_CORTEX_A9, UC_ARM_REG_LR, UC_ARM_REG_PC,
                               UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP,
                               UC_ARM_REG_FPEXC)


def check(path):
    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
    cpu.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
    with open(path, 'rb') as f:
        elf = ELFFile(f)
        symbols = {s.name: s['st_value'] for s in elf.get_section_by_name('.symtab').iter_symbols()}
        for segment in elf.iter_segments('PT_LOAD'):
            addr = segment['p_vaddr']
            cpu.mem_map(addr, (segment['p_memsz'] + 4095) & ~4095)
            cpu.mem_write(addr, segment.data())

    def write(addr, *words):
        cpu.mem_write(addr, struct.pack(f'<{len(words)}I', *words))

    def read(addr, count=1):
        return struct.unpack(f'<{count}I', cpu.mem_read(addr, 4 * count))

    # Local memory for the test image, model table, heap and stack.
    base = 0x10000000
    end = base + 0x200000
    cpu.mem_map(base, end - base)
    heap = base + 0x180000

    def allocate(uc, address, size, data):
        nonlocal heap
        length = uc.reg_read(UC_ARM_REG_R0)
        uc.reg_write(UC_ARM_REG_R0, heap)
        heap += (length + 15) & ~15
        assert heap < end - 0x10000
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    new_array = symbols['Game_new_array'] & ~1
    cpu.hook_add(UC_HOOK_CODE, allocate, begin=new_array, end=new_array)

    def call(name):
        cpu.reg_write(UC_ARM_REG_SP, end - 16)
        cpu.reg_write(UC_ARM_REG_LR, (end - 4) | 1)
        try:
            cpu.emu_start(symbols[name], end - 4, count=10000000)
        except UcError as exc:
            pc = cpu.reg_read(UC_ARM_REG_PC)
            raise RuntimeError(f'{name} failed at ELF address {pc:#x}: {exc}') from exc
        assert cpu.reg_read(UC_ARM_REG_PC) == end - 4, 'instruction limit reached'
        return cpu.reg_read(UC_ARM_REG_R0)

    # Same pool size as the 0.2 dump. File offsets come from DiscLayouts.cpp.
    count, stride = 6858, 0x60
    pool, flags = base + 0x20, base + 0x100
    entries, classes = base + 0x2000, base + 0xc0000
    info, instance = base + 0xd0000, base + 0xd0010
    write(symbols['_ZN4base13gChunkClassesE'], info)
    write(info, 123, instance, 0x5c)
    write(instance, 0x12345678)
    write(base + 0x10, 0, 0, classes - base, count)
    write(pool, entries, flags, count, 0)
    write(symbols['_ZN6CPools16ms_pBuildingPoolE'], pool)
    # Leave unused slots. Only model 1 has effects. Poison the bytes after
    # the pool so a too-large stride cannot silently read a valid model.
    cpu.mem_write(entries + stride * count, b'\x7f' * (8 * count))
    expected = []
    for i in range(count):
        record = entries + i * stride
        free = i % 11 == 0
        model = i % 3
        cpu.mem_write(flags + i, bytes([0x80 if free else 0]))
        cpu.mem_write(record + 0x56, struct.pack('<H', model))
        write(record + 0x5c, 123)
        write(classes + i * 4, record + 0x5c)
        if not free and model == 1:
            expected.append(record)

    cpu.reg_write(UC_ARM_REG_R0, base + 0xd0100)
    cpu.reg_write(UC_ARM_REG_R1, base)
    call('_ZN4base17cRelocatableChunk5FixupEPv')
    assert read(entries)[0] == 0x12345678
    assert cpu.mem_read(entries + stride + 0x5a, 2) == b'\x01\x00'

    models = base + 0xe0000
    write(symbols['_ZN10CModelInfo16ms_modelInfoPtrsE'], models)
    write(symbols['_ZN10CModelInfo16ms_numModelInfosE'], 3)
    write(models, models + 0x100, models + 0x200, models + 0x300)
    cpu.mem_write(models + 0x200 + 0x15, b'\x01')
    call('_ZN9CRenderer4InitEv')
    assert read(symbols['gNumBuildingsWithEffects'])[0] == len(expected)
    output = read(symbols['gBuildingsWithEffects'])[0]
    assert read(output, len(expected)) == tuple(reversed(expected))
    print(f'ARM Fixup + CRenderer::Init OK: {count} slots, {len(expected)} matching buildings')


    player, zones, records = (base + n for n in (0x110000, 0x120000, 0x130000))
    # A map with a default zone and a smaller zone of level 1. Reuse the
    # records for the navigation and information lookups too.
    write(symbols['_ZN6CWorld7PlayersE'], player)
    write(symbols['_ZN5CGame9currLevelE'], 1)
    write(zones + 0x0c, records, records)
    write(zones + 0x18, 2 | (2 << 16))
    write(zones + 0x20, records)
    write(zones + 0x6c, 2)
    for index, radius in enumerate((1000., 10.)):
        record = records + index * 0x38
        cpu.mem_write(record + 8, struct.pack('<6f', *([-radius] * 3 + [radius] * 3)))
        write(record + 0x24, index)

    messages = []
    def log(uc, address, size, data):
        template = uc.mem_read(uc.reg_read(UC_ARM_REG_R0), 64).split(b'\0')[0]
        messages.append(template)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    logger = symbols['_Z11PlatformLogPKcz'] & ~1
    cpu.hook_add(UC_HOOK_CODE, log, begin=logger, end=logger)

    # These are the position fields used by FindPlayerCoors after chunk
    # relocation. Check normal, underground and the float values in the dump.
    for bits, level, zone in (
        ((0, 0, 0), 1, records + 0x38),
        ((0, 0, 0xc3480000), 3, records),
        ((0x7f7fffff, 0x7f7fffff, 0), 0, records),
        ((0xff7fffff, 0x7f7fffff, 0), 0, records),
    ):
        pos = player + 0x34
        write(pos, *bits)
        cpu.reg_write(UC_ARM_REG_R0, zones)
        call('_ZN9CTheZones6UpdateEv')
        assert read(zones)[0] == level
        for name in ('29FindNavigationZoneForPosition', '30FindInformationZoneForPosition'):
            cpu.reg_write(UC_ARM_REG_R0, zones)
            cpu.reg_write(UC_ARM_REG_R1, pos)
            assert call(f'_ZN9CTheZones{name}EPK7CVector') == zone
        assert read(pos, 3) == bits
    assert messages == [b'zones: player outside map bounds at (%g, %g, %g)\n']
    print('ARM zone lookups OK for normal, underground and extreme coordinates')


if __name__ == '__main__':
    check(sys.argv[1])
