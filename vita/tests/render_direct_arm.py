#!/usr/bin/env python3
"""Run vitaGL's linked ARM direct path. GXM calls are captured, no GPU required."""
import struct
import sys

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP, UC_ARM_REG_R0,
                               UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)

from game_cpu_arm import Machine


def hooks(m):
    cpu, sym = m.cpu, m.symbols

    def hook(name, argc, callback):
        def invoke(uc, address, size, data):
            args = [uc.reg_read(reg) for reg in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)]
            sp = uc.reg_read(UC_ARM_REG_SP)
            args.extend(m.read(sp + i * 4) for i in range(argc - 4))
            result = callback(*args[:argc])
            uc.reg_write(UC_ARM_REG_R0, result or 0)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
        pc = sym[name] & ~1
        cpu.hook_add(UC_HOOK_CODE, invoke, begin=pc, end=pc)

    return hook


def record_queue(m, hook):
    commands = []

    def reserve(execute, size):
        address = 0x10090000 + len(commands) * 8192
        assert 0 < size <= 8192
        commands.append((execute, address))
        return address

    hook('_ZN5revcs3gpu7reserveEPFvPKvEj', 2, reserve)
    m.put(m.symbols['_ZN5revcs3gpu7runningE'], 'B', 1)

    def play():
        count = len(commands)
        for execute, address in commands:
            m.symbols['queuedCommand'] = execute
            m.call('queuedCommand', address)
        commands.clear()
        return count

    return play


def check(path):
    m = Machine(path)
    cpu, sym = m.cpu, m.symbols
    events = []
    hook = hooks(m)
    hook('sceClibMemset', 3, lambda dst, val, n: cpu.mem_write(dst, bytes([val & 255]) * n) or dst)
    hook('sceClibMemcpy', 3, lambda dst, src, n: cpu.mem_write(dst, bytes(cpu.mem_read(src, n))) or dst)
    for name in ('glViewport', 'sceGxmSetViewport', 'update_scissor_test', 'change_cull_mode'):
        if name in sym:
            hook(name, 0, lambda: 0)
    for name, argc in [('BeginScene', 1), ('EndScene', 1), ('SetVertexProgram', 2),
                       ('SetFragmentProgram', 2), ('SetVertexStream', 3), ('SetFragmentTexture', 3),
                       ('SetVertexDefaultUniformBuffer', 2), ('SetFragmentDefaultUniformBuffer', 2),
                       ('Draw', 5)]:
        hook('sceGxm' + name, argc, lambda ctx, *args, key=name: events.append((key, *args)))

    # Pinned vitaGL ABI in custom_shaders.c and shared.h. Program 1 has a
    # textured fragment shader and non-contiguous active attribute locations.
    p = sym['progs']
    vs, fs, attrs, vertex, index, texunit, vu, fu, pool = [0x10010000 + 4096 * i for i in range(9)]
    m.put(p, 'IIBBB', vs, fs, 2, 1, 0)
    m.put(p + 76, 'I', texunit)
    m.put(p + 332, '4B', 6, 1, 7, 3)
    m.put(p + 352, 'III', 0xf001, 0, 4)  # fprog, blend_info, attr_num
    m.put(p + 372, 'II', vu, fu)
    m.put(p + 412, 'II', fu, vu)
    m.put(vs + 792, 'I8xI', 0xcafe, 80)
    m.put(fs + 804, 'I', 32)
    for loc, reg in ((1, 2), (3, 8), (6, 12), (7, 4)):
        m.put(p + 140 + 8 * loc + 6, 'H', reg)
    # Location, components, GL type, normalization, byte offset. Different
    # input order from the shader. GXM regIndex is not the GL location.
    for i, a in enumerate(((1, 3, 0x1402, 0, 0), (3, 4, 0x1401, 1, 12),
                           (6, 3, 0x1400, 1, 8), (7, 2, 0x1406, 0, 16))):
        m.put(attrs + i * 20, '5I', *a)

    def patcher(handle, ident, data, count, stream, streams, out):
        assert (ident, count, streams) == (0xcafe, 4, 1)
        actual = list(struct.iter_unpack('<HHBBH', cpu.mem_read(data, count * 8)))
        assert actual == [(0, 8, 5, 3, 12), (0, 0, 3, 3, 2),
                          (0, 16, 9, 2, 4), (0, 12, 4, 4, 8)], actual
        assert struct.unpack('<HH', cpu.mem_read(stream, 4)) == (24, 0)
        m.put(out, 'I', 0xb001)
        return patch_failure

    hook('sceGxmShaderPatcherCreateVertexProgram', 7, patcher)
    layout = 'vglDirectLayout'
    patch_failure = 0
    assert not m.call(layout, 1, attrs, 3, 24)  # missing attribute
    m.put(attrs + 8, 'I', 0x1405)
    assert not m.call(layout, 1, attrs, 4, 24)  # GL_UNSIGNED_INT
    m.put(attrs + 8, 'I', 0x1402)
    for off, fmt, val in ((9, 'B', 2), (10, 'B', 1), (388, 'I', vu), (392, 'I', fu)):
        old = m.read(p + off, fmt)
        m.put(p + off, fmt, val)
        assert not m.call(layout, 1, attrs, 4, 24)
        m.put(p + off, fmt, old)
    patch_failure = 1
    assert not m.call(layout, 1, attrs, 4, 24) and not m.read(p + 400)
    patch_failure = 0
    assert m.call(layout, 1, attrs, 4, 24)
    assert not m.call(layout, 1, attrs, 4, 24)  # already bound
    print('direct layout: packed S16/S8N/U8N/F32, shader register mapping and fallback OK')

    m.put(sym['cur_program'], 'I', 1)
    m.put(sym['legacy_pool_size'], 'I', 0)
    m.put(sym['unif_pool'], 'I', pool)
    m.put(texunit + 12, 'BB', 1, 2)
    m.put(sym['texture_units'] + 2 * 172 + 160, 'I', 3)
    tex = sym['texture_slots'] + 3 * 56
    m.put(tex + 12, '4I', 101, 102, 103, 104)
    cpu.mem_write(vu, bytes(range(80)))
    cpu.mem_write(fu, bytes(range(32, 64)))
    m.put(vertex, 'I', vertex + 64)
    m.put(index, 'I', index + 64)

    def draw(frame, first, count):
        events.clear()
        m.put(sym['vgl_framecount'], 'I', frame)
        m.call('vglDirectDrawU16', vertex, index, first, count)
        assert events.pop() == ('Draw', 0, 0, m.read(index) + first * 2, count)
        assert all(m.read(a) == frame for a in (vertex + 12, index + 12, tex))
        assert m.read(sym['vgl_direct_known'], 'B')
        return events

    programs = [('SetFragmentProgram', 0xf001), ('SetFragmentTexture', 0, tex + 12),
                ('SetVertexProgram', 0xb001), ('SetVertexStream', 0, vertex + 64)]
    assert draw(17, 3, 12) == [('BeginScene',)] + programs + [
        ('SetVertexDefaultUniformBuffer', pool), ('SetFragmentDefaultUniformBuffer', pool + 80)], events
    assert cpu.mem_read(pool, 112) == cpu.mem_read(vu, 80) + cpu.mem_read(fu, 32)
    assert not draw(18, 9, 6)
    # Same GL objects, replacement storage and altered GXM texture descriptor.
    m.put(vertex, 'I', vertex + 256)
    m.put(index, 'I', index + 256)
    m.put(tex + 24, 'I', 105)
    programs[-1] = ('SetVertexStream', 0, vertex + 256)
    assert draw(19, 4, 3) == [programs[1], programs[-1]]
    m.put(sym['dirty_shader_frag_unifs'], 'B', 1)
    m.put(fu, 'I', 0x12345678)
    assert draw(20, 0, 6) == [('SetFragmentDefaultUniformBuffer', pool + 112)]
    assert m.read(pool + 112) == 0x12345678
    m.put(sym['needs_scene_reset'], 'B', 1)
    assert draw(21, 5, 9) == [('EndScene',), ('BeginScene',)] + programs, events
    print('direct draw: uniforms, U16 offsets, usage tracking, storage and scene changes OK')

    # A linked program has its own bank of eight optional GXM variants.
    bank, stats = 0x10020000, 0x10020100
    patches = []

    def fragment(handle, ident, fmt, msaa, blend, linked, out):
        patches.append((m.read(blend), fmt, msaa))
        m.put(out, 'I', 0xf100 + len(patches))
        return 1 if m.read(blend) == 99 else 0

    hook('sceGxmShaderPatcherCreateFragmentProgram', 7, fragment)

    def variant(blend, floating=0):
        m.put(sym['blend_info'], 'I', blend)
        m.put(sym['is_fbo_float'], 'B', floating)
        return draw(22, 0, 6)

    def counters():
        m.call('vglTakeFragmentStats', stats, stats + 4)
        return m.read(stats), m.read(stats + 4)

    m.call('vglSetFragmentVariants', 0)
    for blend in (1, 2, 1):
        variant(blend)
    assert counters() == (0, 3)
    m.put(p + 420, 'I', bank)
    m.call('vglSetFragmentVariants', 1)
    patches.clear()
    for blend, floating, target in [(2, 0, 1), (1, 0, 2), (2, 0, 1), (2, 1, 3), (2, 0, 1)]:
        assert variant(blend, floating) == [('SetFragmentProgram', 0xf100 + target)]
    assert not variant(2)
    assert patches == [(2, 1, 0), (1, 1, 0), (2, 5, 0)]
    assert counters() == (2, 3) and counters() == (0, 0)
    # A failed patch neither draws with the last program nor poisons the key.
    m.put(sym['blend_info'], 'I', 99)
    events.clear()
    m.call('vglDirectDrawU16', vertex, index, 0, 6)
    assert not events and not variant(2) and counters() == (0, 1)
    for blend in range(3, 9):
        variant(blend)
    assert variant(2) == [('SetFragmentProgram', 0xf101)]
    variant(8)
    assert counters() == (1, 7) and m.read(bank + 8 * 12) == 0

    releases = []
    hook('sceGxmFinish', 0, lambda: releases.append('finish'))
    hook('sceGxmShaderPatcherReleaseVertexProgram', 2, lambda *_: 0)
    hook('sceGxmShaderPatcherReleaseFragmentProgram', 2, lambda _, prog: releases.append(prog))
    hook('vgl_free', 1, lambda _: 0)
    m.call('glDeleteProgram', 1)
    assert releases == ['finish'] + [0xf100 + i for i in (1, 2, 3, 5, 6, 7, 8, 9)]
    assert not m.read(p + 420)
    print('GXM fragment variants: blend, target, hits, failed patch, capacity and retirement OK')


def packets(path):
    """Run the game's two actual mesh submitters, with GL calls captured."""
    m = Machine(path)
    hook = hooks(m)
    gl = '_ZN2rw3gl3'
    simple = gl + '15drawInst_simpleEPNS0_18InstanceDataHeaderEPNS0_12InstanceDataE'
    page = gl + '17drawInstIndexedByEPNS0_18InstanceDataHeaderES2_jj'
    shader, data, mesh, index, part, layout = [0x10030000 + i * 4096 for i in range(6)]
    m.put(m.symbols[gl + '13currentShaderE'], 'I', shader)
    m.put(shader, 'I12xI', 7, data)
    # VkShaderData starts with 64 places of 24 bytes. No active uniforms,
    # no flip uniform, no textures. Keep real Ready and ApplyStates.
    m.put(data + 64 * 24 + 8, 'i', -1)
    m.put(mesh + 16, 'I', 4)  # triangles
    m.put(mesh + 40, 'III', 41, 42, layout)
    m.put(index + 40, 'I', 43)
    m.put(part, 'I20xI', 12, 18)  # index count and byte offset
    m.put(layout, 'I16xI', 3, 24)
    calls, states = [], []
    for name in ('glEnable', 'glDisable', 'glDepthMask', 'glDepthFunc'):
        hook(name, 1, lambda arg, key=name: states.append((key, arg)))
    hook('vglDirectLayout', 4, lambda prog, fmt, n, stride:
         calls.append(('layout', prog, n, stride)) or 1)
    hook('vglDirectDrawU16', 4, lambda *args: calls.append(('direct', *args)))
    hook('glBindBuffer', 2, lambda *args: None)
    hook('glDrawElements', 4, lambda *args: calls.append(('GL', *args)))
    m.call(simple, mesh, part)
    assert states and calls == [('layout', 7, 3, 24), ('direct', 42, 41, 9, 12)], calls
    states.clear()
    m.call(page, mesh, index, 13, 60)
    assert not states and calls[-1] == ('direct', 42, 43, 13, 60), calls
    notes = []
    hook('fprintf', 4, lambda *args: notes.append(args))
    m.put(mesh + 48, 'I', layout + 256)  # changed layout must fall back, and say so once
    m.put(layout + 256, 'I16xI', 3, 32)
    for _ in range(3):
        m.call(simple, mesh, part)
    assert len(notes) == 1 and notes[0][2:] == (7, 32), notes
    del calls[4:]
    m.put(mesh + 48, 'I', layout)
    m.put(data + 64 * 24 + 28, 'B', 1)  # tex1
    m.call(page, mesh, index, 13, 60)
    assert calls[3:] == [('GL', 4, 12, 0x1403, 18), ('GL', 4, 60, 0x1403, 26)], calls
    m.put(data + 64 * 24 + 28, 'B', 0)
    m.call(simple, mesh, part)
    assert calls[5:] == [('direct', 42, 41, 9, 12)], calls
    print('mesh submission: VBO, alternate IBO, layout reuse, GL fallback and return OK')

    play = record_queue(m, hook)
    cpu = m.cpu
    hook('sceClibMemcpy', 3, lambda dst, src, size: cpu.mem_write(dst, bytes(cpu.mem_read(src, size))) or dst)
    hook('glUniform4fv', 3, lambda loc, rows, src:
         calls.append(('uniform', loc, struct.unpack('<%df' % (rows * 4), cpu.mem_read(src, rows * 16)))))
    values = 0x10080000
    registry = m.symbols[gl + '15uniformRegistryE']
    m.put(registry, '6I', 1, 0, 1, 1, 2, values)
    m.put(data, '5iI', 55, 56, 1, 2, 0, 0)
    m.put(data + 64 * 24, '2I', 1, 1)

    changes = m.symbols[gl + 'L15gUniformChangesE']

    def set_uniform(value):  # as setUniform
        m.put(registry + 12, 'I', m.read(registry + 12) + 1)
        m.put(changes, 'I', m.read(changes) + 1)
        m.put(values, '8f', *value)

    first, second = tuple(range(8)), tuple(range(8, 16))
    calls.clear()
    set_uniform(first)
    m.call(simple, mesh, part)
    set_uniform(second)
    m.put(data + 64 * 24 + 28, 'B', 1)  # use the fallback array route next
    m.call(page, mesh, index, 13, 60)
    assert not calls, calls

    # Consume after the producer has reused all source data and returned.
    m.put(values, '8f', *([-1.0] * 8))
    for addr in (mesh + 40, mesh + 44, index + 40, part, part + 24):
        m.put(addr, 'I', 0)
    assert play() == 4  # one for the direct draw; uniforms, index binding and draw for the other
    assert calls == [('uniform', 55, first[:4]), ('uniform', 56, first), ('direct', 42, 41, 9, 12),
                     ('uniform', 55, second[:4]), ('uniform', 56, second), ('GL', 4, 60, 0x1403, 26)], calls
    print('queued mesh submission: batched uniform bytes, handles and draw order survive producer reuse')

    # A draw for which everything is new, and one after it for which nothing is: a command each, with the calls of the ordinary way
    states = calls
    for name, argc in (('glUseProgram', 1), ('glBindTexture', 2), ('glBlendEquationSeparate', 2), ('glBlendFuncSeparate', 4)):
        hook(name, argc, lambda *args, key=name: calls.append((key, *args)))
    other, other_data, raster = [0x10036000 + i * 4096 for i in range(3)]
    m.put(data + 64 * 24 + 28, 'B', 0)
    cpu.mem_write(other_data, bytes(cpu.mem_read(data, 2048)))
    m.put(other, 'I12xI', 8, other_data)
    m.put(mesh + 40, 'II', 41, 42)
    m.put(part, 'I20xI', 12, 18)
    m.put(m.symbols[gl + '18nativeRasterOffsetE'], 'I', 64)
    m.put(raster + 64 + 16, 'I', 77)  # Gl3Raster::texid
    m.put(m.symbols[gl + 'L8gCurrentE'], 'I', raster)
    m.put(m.symbols[gl + 'L14gActiveTextureE'], 'I', 0)
    m.put(m.symbols[gl + 'L6gBlendE'], 'B', 1)
    m.put(m.symbols[gl + 'L6gStateE'] + 6 * 4, '4I', 5, 6, 1, 0)  # source, inverse source alpha; depth is tested, not written

    def twice(value):
        calls.clear()
        m.put(m.symbols[gl + '13currentShaderE'], 'I', other)
        m.put(m.symbols[gl + 'L8gProgramE'], 'I', 7)
        m.put(m.symbols[gl + 'L6gBoundE'], 'I', 0)
        m.put(m.symbols[gl + 'L6gDirtyE'], 'I', 3)
        set_uniform(value)
        m.call(simple, mesh, part)
        m.call(simple, mesh, part)

    twice(first)
    assert not calls and play() == 2
    queued = calls[:]
    assert queued == [('glUseProgram', 8), ('glEnable', 0x0be2), ('glBlendEquationSeparate', 0x8006, 0x8006),
                      ('glBlendFuncSeparate', 0x0302, 0x0303, 0x0302, 0x0303), ('glEnable', 0x0b71), ('glDepthFunc', 0x0203),
                      ('glDepthMask', 0), ('glBindTexture', 0x0de1, 77), ('uniform', 55, first[:4]), ('uniform', 56, first)] + \
        [('direct', 42, 41, 9, 12)] * 2, queued
    m.put(m.symbols['_ZN5revcs3gpu7runningE'], 'B', 0)
    twice(first)
    assert calls == queued, calls
    print('one command for each mesh: program, blending, depth, texture and uniforms in the order of the ordinary way')


def bone_uploads(path):
    """Switch shader programs and poses, then replay after the source is gone."""
    m = Machine(path)
    cpu, sym, hook = m.cpu, m.symbols, hooks(m)
    gl = '_ZN2rw3gl3'
    mesh, part, values, pose, a, b = [0x10040000 + 8192 * i for i in range(6)]
    m.put(mesh + 16, 'I', 4)
    m.put(part, 'I', 3)
    registry = sym[gl + '15uniformRegistryE']
    m.put(registry, '6I', 1, 0, 3, 1, 64, values)
    for loc, shader in enumerate((a, b)):
        data = shader + 128
        m.put(shader, 'I12xI', 7 + loc, data)
        m.put(data, '5iI', 55 + loc, -1, 256, 0, 0, 0)
        m.put(data + 64 * 24, '2Ii', 1, 1, -1)
    for name in ('glEnable', 'glDisable', 'glDepthMask', 'glDepthFunc', 'glBindBuffer', 'glDrawElements'):
        hook(name, 0, lambda: 0)
    hook('sceClibMemcpy', 3, lambda d, s, n: cpu.mem_write(d, bytes(cpu.mem_read(s, n))) or d)
    hook('sceClibMemcmp', 3, lambda a, b, n: cpu.mem_read(a, n) != cpu.mem_read(b, n))
    uploads = []
    hook('glUniform4fv', 3, lambda loc, rows, src: uploads.append((loc, bytes(cpu.mem_read(src, rows*16)))))
    play = record_queue(m, hook)
    set_bones = next(name for name in sym if name.startswith('_ZN') and 'VitaSetBones' in name)
    reference = bytearray(4096)
    expected = []

    def draw(shader, value, matrices, expected_matrices):
        data = bytes([value]) * (64 * matrices)
        cpu.mem_write(pose, data)
        reference[:min(4096, len(data))] = data[:4096]
        m.call(set_bones, 0, pose, matrices, 0)  # no number
        assert cpu.mem_read(values, 4096) == reference
        m.put(sym[gl + '13currentShaderE'], 'I', shader)
        m.call(gl + '15drawInst_simpleEPNS0_18InstanceDataHeaderEPNS0_12InstanceDataE', mesh, part)
        if expected_matrices:
            expected.append((55 + (shader == b), bytes(reference[:64*expected_matrices])))

    draw(a, 1, 64, 64)
    draw(a, 2, 12, 12)
    draw(a, 2, 12, 0)
    draw(b, 3, 5, 64)   # new program
    draw(a, 4, 6, 64)   # missed a pose
    draw(a, 5, 30, 30)
    draw(a, 6, 65, 64)  # bounded by uniform capacity
    draw(a, 0, 0, 0)
    assert not uploads
    cpu.mem_write(values, bytes(4096))
    play()
    assert uploads == expected
    print('Bone uploads: 12/64 and 30/64 poses, full refresh on shader changes, tail and queued data OK')


def texture_units(path):
    m = Machine(path)
    hook, sym = hooks(m), m.symbols
    gl = '_ZN2rw3gl3'
    shader, data, mesh, part = [0x10020000 + 4096 * i for i in range(4)]
    m.put(sym[gl + '13currentShaderE'], 'I', shader)
    m.put(shader, 'I12xI', 7, data)
    m.put(data + 64 * 24 + 8, 'i', -1)
    m.put(mesh + 16, 'I', 4)
    m.put(part, 'I', 3)
    m.put(sym[gl + '18nativeRasterOffsetE'], 'I', 64)
    current = sym[gl + 'L8gCurrentE']
    rasters = [0x10060000 + 256 * i for i in range(5)]
    for i, raster in enumerate(rasters):
        m.put(raster + 64 + 16, 'I', 21 + i)

    calls = []
    hook('glActiveTexture', 1, lambda unit: calls.append(('active', unit)))
    hook('glBindTexture', 2, lambda target, texid: calls.append(('bind', texid)))
    for name in ('glEnable', 'glDisable', 'glDepthMask', 'glDepthFunc', 'glBindBuffer', 'glDrawElements'):
        hook(name, 0, lambda: 0)
    simple = gl + '15drawInst_simpleEPNS0_18InstanceDataHeaderEPNS0_12InstanceDataE'
    for raster in rasters[:2]:
        m.put(current, 'I', raster)
        m.call(simple, mesh, part)
    m.put(current + 4, 'I', rasters[2])
    m.put(data + 64 * 24 + 28, 'B', 1)
    m.call(simple, mesh, part)
    assert calls == [('active', 0x84c0), ('bind', 21), ('bind', 22), ('active', 0x84c1), ('bind', 23)], calls

    calls.clear()
    play = record_queue(m, hook)
    for raster in rasters[3:]:
        m.put(current, 'I', raster)
        m.call(simple, mesh, part)
    assert not calls
    play()
    assert calls == [('active', 0x84c0), ('bind', 24), ('bind', 25)], calls
    print('texture units: redundant selections skipped on both draw paths, unit switches preserved')


def immediate(path):
    m = Machine(path)
    hook, sym, cpu = hooks(m), m.symbols, m.cpu
    gl = '_ZN2rw3gl3'
    shader, data, attr, vertices, indices = [0x10020000 + 4096 * i for i in range(5)]
    m.put(sym[gl + '13currentShaderE'], 'I', shader)
    m.put(sym[gl + '18im2dOverrideShaderE'], 'I', shader)
    m.put(shader, 'I12xI', 7, data)
    m.put(data + 64 * 24 + 8, 'i4xI', -1, 3)
    m.put(attr, '12I', 0, 0x1406, 0, 2, 16, 0, 1, 0x1406, 0, 2, 16, 8)
    source = struct.pack('<12f', *range(12))
    faces = struct.pack('<3H', 0, 2, 1)
    cpu.mem_write(vertices, source)
    cpu.mem_write(indices, faces)

    commands, arrays, waits = [], {}, []

    def draw(mode, count, kind, elements):
        assert (mode, count, kind) == (4, 3, 0x1403)
        assert arrays[1] == arrays[0] + 8
        commands.append(('draw', bytes(cpu.mem_read(arrays[0], len(source))), bytes(cpu.mem_read(elements, len(faces)))))

    for name in ('glEnable', 'glDisable', 'glDepthMask', 'glDepthFunc'):
        hook(name, 0, lambda: 0)
    hook('sceClibMemset', 3, lambda dst, v, size: cpu.mem_write(dst, bytes([v & 255]) * size) or dst)
    hook('sceClibMemcpy', 3, lambda dst, src, size: cpu.mem_write(dst, bytes(cpu.mem_read(src, size))) or dst)
    hook('glBindBuffer', 2, lambda target, value: commands.append(('bind', target, value)))
    hook('glVertexAttribPointer', 6, lambda at, n, typ, norm, stride, ptr: arrays.update({at: ptr}))
    hook('glEnableVertexAttribArray', 1, lambda at: commands.append(('enable', at)))
    hook('glDrawElements', 4, draw)
    hook('_ZN5revcs3gpu4waitEv', 0, lambda: waits.append(True))

    submit = gl + '32im2DRenderIndexedPrimitiveCustomENS_13PrimitiveTypeEPNS0_10AttribDescEiPviS4_i'
    args = (3, attr, 2, vertices, 3, indices, 3)
    m.call(submit, *args)
    assert commands == [('bind', 0x8892, 0), ('bind', 0x8893, 0), ('enable', 0), ('enable', 1),
                        ('draw', source, faces)], commands

    play = record_queue(m, hook)
    commands.clear()
    m.call(submit, *args)
    assert not waits and not commands, 'small client draw must not wait for the worker'
    cpu.mem_write(attr, bytes(48))
    cpu.mem_write(vertices, bytes(len(source)))
    cpu.mem_write(indices, bytes(len(faces)))
    play()
    assert commands == [('bind', 0x8892, 0), ('bind', 0x8893, 0), ('draw', source, faces)], commands

    # Unsupported layout must take the original blocking path.
    m.put(attr, '12I', 0, 0x1406, 0, 2, 16, 0, 1, 0x1406, 0, 2, 20, 8)
    m.call(submit, *args)
    assert len(waits) == 1
    print('queued immediate draw: copied attributes, vertices and indices; packed fallback waits')


if __name__ == '__main__':
    check(sys.argv[1])
    packets(sys.argv[1])
    bone_uploads(sys.argv[1])
    texture_units(sys.argv[1])
    if '_ZN5revcs5trace11experimentsE' in Machine(sys.argv[1]).symbols:
        immediate(sys.argv[1])  # the way without streamDraws: the build for playing has no switch to turn that off
