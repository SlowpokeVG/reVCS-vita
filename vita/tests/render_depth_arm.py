#!/usr/bin/env python3
"""Check the depth/stencil scene contract in a linked Vita ELF.

Runs reVCS raster creation/target selection and vitaGL framebuffer/scene code
on Cortex-A9. Colour textures, allocation and GXM services are test hooks;
depth allocation, descriptor setup and store/load selection are real ARM code.
This checks the descriptors submitted to GXM, not GPU rasterization.
Requires unicorn 2.1 and pyelftools; no game data is used.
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

    base, end = 0x10000000, 0x12000000
    cpu.mem_map(base, end - base)
    heap = base + 0x10000
    textures = {}
    bound_texture = 0
    submissions = []
    regs = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)

    def write(address, *words):
        cpu.mem_write(address, struct.pack('<%dI' % len(words), *words))

    def read(address):
        return struct.unpack('<I', cpu.mem_read(address, 4))[0]

    def allocate(size):
        nonlocal heap
        address = heap
        heap += (size + 63) & ~63
        assert heap < end - 0x10000, 'test heap exhausted'
        return address

    def hook(name, function):
        def invoke(uc, address, size, data):
            result = function(*(uc.reg_read(r) for r in regs))
            uc.reg_write(UC_ARM_REG_R0, result or 0)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
        address = symbols[name] & ~1
        cpu.hook_add(UC_HOOK_CODE, invoke, begin=address, end=address)

    def gen_textures(count, pointer, *unused):
        for i in range(count):
            tex = len(textures) + 1
            textures[tex] = allocate(64)
            write(pointer + i * 4, tex)

    def bind_texture(target, tex, *unused):
        nonlocal bound_texture
        bound_texture = tex

    def texture_image(target, level, format_, width):
        height = read(cpu.reg_read(UC_ARM_REG_SP))
        tex = textures[bound_texture]
        write(tex + 28, allocate(width * height * 4))
        write(tex + 48, width, height)

    def attach_colour(target, attachment, textarget, texid):
        fb = read(symbols['active_write_fb'])
        tex = textures[texid]
        write(fb + 80, read(tex + 48), read(tex + 52))
        write(fb + 96, tex)

    def begin_scene(*unused):
        # AAPCS arguments 6/7 are the colour and depth/stencil descriptors.
        sp = cpu.reg_read(UC_ARM_REG_SP)
        surface = read(sp + 12)
        control, depth, stencil, background, mask = struct.unpack('<5I', cpu.mem_read(surface, 20))
        submissions.append((read(symbols['active_write_fb']), control, depth, stencil))

    def memset(to, value, length, unused):
        cpu.mem_write(to, bytes([value & 255]) * length)
        return to

    hook('glGenTextures', gen_textures)
    hook('glBindTexture', bind_texture)
    hook('glTexImage2D', texture_image)
    hook('glFramebufferTexture2D', attach_colour)
    hook('gpu_alloc_mapped_aligned_for_gpu', lambda alignment, size, *unused: allocate(size))
    hook('sceGxmCreateRenderTarget', lambda params, out, *unused: write(out, allocate(64)))
    hook('sceGxmColorSurfaceGetData', lambda colour, *unused: read(read(colour - 8 + 96) + 28))
    hook('sceGxmBeginScene', begin_scene)
    hook('sceClibMemset', memset)
    # Viewport/scissor updates draw their own mask geometry but do not select
    # depth storage. Texture uploads and those GPU commands are outside this test.
    for name in ('glActiveTexture', 'glTexParameteri', 'glViewport',
                 'sceGxmSetViewport', 'sceGxmEndScene', 'update_scissor_test',
                 'change_cull_mode'):
        if name in symbols:
            hook(name, lambda *unused: 0)

    def call(name, *args):
        for reg, value in zip(regs, args):
            cpu.reg_write(reg, value)
        cpu.reg_write(UC_ARM_REG_SP, end - 0x100)
        cpu.reg_write(UC_ARM_REG_LR, (end - 4) | 1)
        cpu.emu_start(symbols[name] | 1, end - 4, count=100000)
        assert cpu.reg_read(UC_ARM_REG_PC) == end - 4, name + ' did not return'
        assert read(symbols['vgl_error']) == 0, 'GL error in ' + name

    # Raster offsets from the Vita ABI; extension starts after its 64-byte body.
    write(symbols['_ZN2rw3gl318nativeRasterOffsetE'], 64)
    write(symbols['legacy_pool_size'], 0)
    cpu.mem_write(symbols['is_splashscreen_active'], b'\0')
    rasters = [base, base + 256]
    for raster, width, height in ((rasters[0], 960, 544), (rasters[1], 480, 272)):
        write(raster + 4, 5)  # Raster::CAMERATEXTURE
        write(raster + 20, width, height, 32)
        call('_ZN2rw3gl312rasterCreateEPNS_6RasterE', raster)
        assert read(symbols['_ZN2rw3gl3L14gActiveTextureE']) == 0

    # Main scene -> copy/blur -> original scene, repeatedly, as in CopyOf.
    # Execute real SetTarget and scene_reset, including lazy depth allocation.
    for raster in (rasters[0], rasters[1], rasters[0], rasters[1], rasters[0]):
        call('_ZN2rw3gl3L9SetTargetEPNS_6RasterE', raster)
        call('scene_reset')

    first, second, returned = submissions[:3]
    assert first[0] == returned[0] and first[2:] == returned[2:], 'return changed depth storage'
    assert first[2] != second[2] and first[3] != second[3], 'independent targets share depth/stencil'
    for index, (fb, control, depth, stencil) in enumerate(submissions):
        store, load = bool(control & 4), bool(control & 2)
        print('scene %d: framebuffer %#x depth %#x stencil %#x store=%s load=%s'
              % (index + 1, fb, depth, stencil, store, load))
        assert depth and stencil, 'missing backing storage'
    assert all(control & 6 == 6 for fb, control, depth, stencil in submissions), \
        'GXM can discard previous depth/stencil: forced store/load absent'
    print('depth/stencil preservation verified across main/copy/main transitions')


if __name__ == '__main__':
    check(sys.argv[1])
