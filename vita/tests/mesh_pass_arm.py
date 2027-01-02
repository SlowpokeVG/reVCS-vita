"""Compare Vita GS pass setup and texture metadata on the linked ARM code."""
from pathlib import Path
import re
import struct
import sys

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_FPSCR
from render_direct_arm import Machine, hooks


def renderer(elf, cache, reuse=False, city=None):
    m = Machine(elf)
    cpu, sym, hook = m.cpu, m.symbols, hooks(m)
    gfx, gl = '_ZN3gfxL', '_ZN2rw3gl3'
    state, c, mesh, part, target, tex, shader = (0x10020000 + 4096*i for i in range(7))
    m.put(sym[gfx + '7gSimpleE'], 'B', 1)
    m.put(sym[gfx + '5gHoldE'], 'B', 1)
    m.put(sym[gfx + '7gTargetE'], 'I', target)
    m.put(sym[gfx + '18gTextureInfoOffsetE'], 'I', 128)
    m.put(part, 'I', 24)
    m.put(target, '4I2f', 640, 448, 640, 448, 1, 1)
    m.put(target + 44, 'I', 1)  # Surface::alphaVersion
    m.put(target + 64, '2I2f', 640, 448, 1, 1)  # Surface::madeWidth to madeY
    m.put(c, '112f', *[i + 0.125 for i in range(112)])
    metrics = re.search(rb'lazyBones,animCache,[A-Za-z0-9,]+\x00', Path(elf).read_bytes())[0][:-1].split(b',')
    if b'meshPassCache' in metrics:
        option = metrics.index(b'meshPassCache')
        m.put(sym['_ZN5revcs5trace11experimentsE'] + option, 'B', cache)
        hits = sym['_ZN5revcs5trace4hitsE'] + option * 4
    else:
        assert not cache
    if reuse:
        option = metrics.index(b'staticUniforms')
        m.put(sym['_ZN5revcs5trace11experimentsE'] + option, 'B', 1)
        skipped = sym['_ZN5revcs5trace4hitsE'] + option * 4
    hook('sceClibMemcpy', 3, lambda d, s, n: cpu.mem_write(d, bytes(cpu.mem_read(s, n))) or d)
    hook('sceClibMemset', 3, lambda d, v, n: cpu.mem_write(d, bytes([v & 255])*n) or d)
    hook('sceClibMemcmp', 3, lambda a, b, n: cpu.mem_read(a, n) != cpu.mem_read(b, n))
    hook('getenv', 0, lambda: 0)
    values, uniforms, draws = {}, {}, []
    for name in ('_ZN2rw14SetRenderStateEij', '_ZN2rw17SetRenderStatePtrEiPv'):
        hook(name, 2, lambda k, v: values.update({k: v}))
    for name in ('12VitaSubtractEb', '13setAlphaBlendEi', '15setAlphaReplaceEi'):
        hook(gl + name, 1, lambda v, key=name: values.update({key: v}))
    hook(gl + '11VitaScissorEiiii', 4, lambda *rect: values.update(scissor=rect))
    # A prebuilt pass requests both plain and page shaders. Record the one bound.
    shaders = {}

    def get_shader(stages, how):
        handle = shader + len(shaders) * 4
        shaders[handle] = (stages, how)
        return handle

    def use_shader(handle):
        values['stages'], values['how'] = shaders[handle]

    hook(gfx + '13GetMeshShaderEji', 2, get_shader)
    hook(gl + '6Shader3useEv', 1, use_shader)
    sizes = {'target': 16, 'place': 16, 'simple': 64, 'vertex': 448, 'pixel': 192}
    for i, name in enumerate(sizes):
        m.put(sym[gfx + str(len(name)+2) + 'u_' + name + 'E'], 'I', i)

    def change(name, value):
        if reuse and uniforms.get(name) != value:
            # Match the Vita registry serial when a different value is set.
            serial = sym[gl + '15uniformRegistryE'] + 4 + list(sizes).index(name) * 20 + 8
            m.put(serial, 'I', m.read(serial) + 1)
        uniforms[name] = value

    def uniform(i, ptr):
        name = list(sizes)[i]
        change(name, bytes(cpu.mem_read(ptr, sizes[name])))

    def draw():
        block = 'pixel' if values['how'] == 0xffffffff else 'simple'
        draws.append((values.copy(), [uniforms[k] for k in ('target', 'place', 'vertex', block)],
                      m.read(target + 44)))

    hook(gl + '10setUniformEiPv', 2, uniform)
    hook(gl + '15drawInst_simpleEPNS0_18InstanceDataHeaderEPNS0_12InstanceDataE', 0, draw)
    submit = next(name for name in sym if name.startswith(gfx + '11DrawMeshNow'))
    waiting = 0x10020000 + 4096*7

    def render(test=0x50000, alpha=0x44, z=0, mask=0, clamp=0, blend=False, fog=0x121415,
               size=6, texture=0, filter_mode=0x120, mode=1, crop=0, known=0):
        raster = tex + texture*256
        m.put(raster + 20, '2I', 1 << size, 1 << size)
        m.put(raster + 128 + 3, 'B', 3)
        tex0 = (size << 26) | (size << 30) | (mode << 34)
        clip = crop | (639 << 16) | (447 << 48)
        m.put(state, '9Q4I', test, alpha, z << 32, mask << 32, clamp, tex0, filter_mode, clip, fog,
              0x30 | (blend << 6), raster, 0, target)
        m.put(c, 'f', len(draws) * 0.25)
        m.put(c + 38*4, 'f', 0.4 + texture)
        if city is None:
            m.put(waiting, '7I', state, c, c, 0, 1, mesh, known)  # gfx.cpp: struct MeshDraw, no number for the matrix. known 0: does not stay
            assert m.call(submit, waiting, part, 0) == 1
        else:
            m.call(draw_mesh, state, 1, c, mesh, 0)
            m.call(flush)

    if city is not None:
        # Linked ARM code, including MakeLook and the per-part command lookup.
        attr = mesh + 256
        m.put(mesh + 8, 'I', 1)
        m.put(mesh + 24, 'II', 4, attr)
        m.put(attr + 28, 'I', 0x1406)
        m.put(mesh + 52, 'I', part)
        m.put(part, '5I', 24, 1, 16, 0, 128)
        table = sym[gfx + '12gLookNumbersE']
        m.put(table, '4IfII', table + 24, 1, 0, 0, 1., 0, 0)
        pool = iter(range(0x10060000, 0x10160000, 4096))
        hook('_Znwj', 1, lambda n: next(pool) if n <= 4096 else 0)
        looks = 0x12000000  # one block of them, see GetLook
        cpu.mem_map(looks, 0x10000)
        hook('_Znaj', 1, lambda n: looks if n <= 0x10000 else 0)
        hook('_ZdlPv', 1, lambda *_: 0)
        opt = metrics.index(b'prebuiltCommands')
        m.put(sym['_ZN5revcs5trace11experimentsE'] + opt, 'B', city)
        hit = sym['_ZN5revcs5trace4hitsE'] + opt * 4
        miss = sym['_ZN5revcs5trace4hitsE'] + metrics.index(b'cityLookMiss') * 4
        draw_mesh = next(n for n in sym if n.startswith('_ZN3gfx8DrawMeshE'))
        flush = next(n for n in sym if n.startswith(gfx + '15DrawWaitingMeshEv'))
        for i, fog in enumerate((0x121415, 0x332211, 0x263443, 0x121415)):
            render(fog=fog, texture=i//2)
        assert (m.read(hit), m.read(miss)) == ((2, 2) if city else (0, 0))
        assert len(draws) == 4
        for _, blocks, _ in draws:
            # Plain vertices have baked UVs and do not use the lighting/skin tail.
            blocks[2] = blocks[2][:96] + blocks[2][144:224]
        return draws

    # Include two-pass alpha, changing clip, streamed texture addresses, wrap,
    # depth, fixed alpha, scaled surfaces, complete shader and cache evictions.
    picture = sym[gfx + '8gPictureE']
    for scale in (1.0, 0.75, 1.0):
        m.put(target, '4I2f', 640, 448, int(640*scale), int(448*scale), scale, scale)
        m.put(picture, 'I', m.read(picture) + 1)  # a surface keeps its size for a picture, at least
        for test in (0x50000, 0x50c0b, 0x5180d, 0x50000):
            for mask in (0, 0xff000000):
                for clamp in (0, 1, 4, 5):
                    for i in range(3):
                        render(test, mask=mask, clamp=clamp, texture=i, size=6+i, crop=i)
        for alpha in (0x44, 0x48, 0x4000000064):
            for i in range(3):
                render(alpha=alpha, blend=True, z=1, texture=i, mode=2, fog=0x313b65)
        render(filter_mode=0)
        render(clamp=2)
        render(mode=3)
        for fpscr in (0, 0x01c00000, 0x01c00000, 0):
            cpu.reg_write(UC_ARM_REG_FPSCR, fpscr)
            render(fog=0x313b65)
    # The mirror of the cars: for a part of the picture the surface has the size of the small one, and
    # the draws that stay are the same ones. Each must get the half pixel of what it is drawn into.
    kept = 0x10020000 + 4096*9
    full, small = (960, 544), (128, 128)
    for tick in range(3):
        cpu.mem_write(kept, bytes(12*8))
        m.put(picture, 'I', m.read(picture) + 1)
        for width, height in (small, full, full, small, full):
            m.put(target, '4I2f', 640, 448, width, height, width/640, height/448)
            for i in range(8):
                render((0x50000, 0x50c0b)[i % 2], texture=i//4, known=0 if i % 4 == 3 else kept + 12*i)
                place = struct.unpack('<4f', draws[-1][1][0])
                assert abs(place[2] - 320/width) < 1e-4 and abs(place[3] - 224/height) < 1e-4, (width, height, i, place)
    m.put(target, '4I2f', 640, 448, 640, 448, 1, 1)
    # A weather transition must update both alpha passes without evicting
    # the draw template. Other draws may overwrite u_place and u_simple.
    for test in (0x5180d, 0x50000):
        render(test)
        previous = m.read(hits) if cache else 0
        for fog in (0, 0x313b65, 0xffffff, 0x121415):
            render(test, fog=fog)
        if cache:
            assert m.read(hits) - previous == (4 if reuse else 0)
    for name in ('place', 'simple'):
        change(name, bytes([0xcd]) * sizes[name])
    if gfx + '9gLastLookE' in sym:
        m.put(sym[gfx + '9gLastLookE'], 'i', -1)  # whoever writes them says so, too
    render()
    previous = m.read(skipped) if reuse else 0
    count = 0

    def count_instruction(*_):
        nonlocal count
        count += 1

    cpu.hook_add(UC_HOOK_CODE, count_instruction)
    cpu.ctl_flush_tb()
    render(texture=1)
    if cache:
        assert m.read(hits) >= 180, m.read(hits)
    if reuse:  # the pass of the draw before: u_place is not even looked at
        assert m.read(skipped) == previous + 1, m.read(skipped) - previous
    return draws, count


def texture(elf):
    m = Machine(elf)
    hook, sym, cpu = hooks(m), m.symbols, m.cpu
    tex, ptrs, pixels, uploaded = (0x10050000 + 4096*i for i in range(4))
    locks = []
    m.put(sym['_ZN3gfxL18gTextureInfoOffsetE'], 'I', 128)
    hook('_ZN2rw6Raster6createEiiiii', 0, lambda: tex)
    hook('_ZN2rw6Raster12getNumLevelsEv', 0, lambda: 4)
    hook('_ZN2rw6Raster4lockEii', 2, lambda _, level: locks.append(level) or uploaded)
    hook('_ZN2rw6Raster6unlockEi', 0, lambda: 0)
    hook('sceClibMemcpy', 3, lambda d, s, n: cpu.mem_write(d, bytes(cpu.mem_read(s, n))) or d)
    m.put(ptrs, '2I', pixels, pixels + 256)
    base = struct.pack('<64I', *([0x60408051, 0x80515151]*32))
    cpu.mem_write(pixels, base + bytes([0x37])*64)
    m.call('_ZN3gfx13CreateTextureEjjjPKPKj', 8, 8, 2, ptrs)
    assert locks == [0] and cpu.mem_read(uploaded, 256) == base
    assert cpu.mem_read(tex + 128, 8) == bytes([3, 3, 0, 2, 0, 0, 0x37, 50])
    print('Texture upload: base level only, lower-level min alpha and base softness preserved')


if __name__ == '__main__':
    original, before = renderer(sys.argv[1], False)
    cached, after = renderer(sys.argv[1], True)
    dynamic, _ = renderer(sys.argv[1], True, True)
    assert original == cached == dynamic and after < before, (before, after)
    if len(sys.argv) > 2:
        assert original == renderer(sys.argv[2], False)[0]
    print(f'Mesh pass cache: {len(cached)} ARM draws matched, warm draw {before} -> {after} instructions')
    print('Static uniforms: changing fog, both passes, registry overwrite and a skipped uniform update OK')
    assert renderer(sys.argv[1], True, True, False) == renderer(sys.argv[1], True, True, True)
    print('Prebuilt commands: four ARM draws matched with moving camera, fog and texture switches')
    texture(sys.argv[1])
