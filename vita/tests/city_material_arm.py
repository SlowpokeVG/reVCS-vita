"""Compare a four-strip city model on the three Vita submission paths."""
from pathlib import Path
import re
import sys

from unicorn import UC_HOOK_CODE
from render_direct_arm import Machine, hooks


def check(path):
    m = Machine(path)
    cpu, sym, hook = m.cpu, m.symbols, hooks(m)
    stream, level, resources, model, textures, rasters, mesh, prepared, shader, material = (
        0x10020000 + 4096*i for i in range(10))
    metrics = re.search(rb'lazyBones,animCache,[A-Za-z0-9,]+\x00', Path(path).read_bytes())[0][:-1].split(b',')

    def option(name, enabled):
        index = metrics.index(name)
        m.put(sym['_ZN5revcs5trace11experimentsE'] + index, 'B', enabled)
        return sym['_ZN5revcs5trace4hitsE'] + 4*index

    option(b'skipReplaySetup', True)
    option(b'meshPassCache', True)
    option(b'uniformMatrixCache', True)
    m.put(stream + 0x1c, 'I', level)
    m.put(level, 'I', resources)
    m.put(model, 'HH', 4, 4*24)
    m.put(sym['_ZL10gWorldMesh'], 'I', mesh)
    m.put(sym['_ZL7gShader'], 'I', shader)
    m.put(shader + 0x10, 'I', 1)
    m.put(shader + 0x20, 'II', 1, material)
    m.put(material, '24f', *[float(i+1) for i in range(24)])
    m.put(sym['gMipmapBias'], 'f', 0.001)
    m.put(sym['_ZN3gfxL18gTextureInfoOffsetE'], 'I', 128)
    for name, address in sym.items():
        if name.startswith(('_ZGVZ13FillConstants', '_ZGVZ15SetTextureScale')):
            m.put(address, 'B', 1)
    hook('sceClibMemcpy', 3, lambda d, s, n: cpu.mem_write(d, bytes(cpu.mem_read(s, n))) or d)
    hook('sceClibMemset', 3, lambda d, v, n: cpu.mem_write(d, bytes([v & 255])*n) or d)
    hook('sceClibMemcmp', 3, lambda a, b, n: cpu.mem_read(a, n) != cpu.mem_read(b, n))
    hook('_ZN12sDisplayList7GetUsedEv', 0, lambda: 0)
    hook('_Z15GetWorldTextureP9sResource', 1, lambda resource: rasters + (resource-resources)//12*256)
    for i in range(4):
        w, h, depth = 6+i, 7, (4 if i & 1 else 8)
        flags = w | h << 6 | depth << 12 | i << 18 | (i+1) << 20
        m.put(resources+12*i, 'I', textures+16*i)
        m.put(textures+16*i+12, 'I', flags)
        m.put(rasters+256*i+128, '4B', w, h, depth, i+1)
        m.put(model+4+24*i, 'IHHHh', 0, i, 0x4000, 0x3c00, -20+i)
        tex0 = (1 << 14) | h << 10 | w << 6 | (0x13 if depth == 8 else 0x14)
        m.put(prepared+24*i, '4fIHBB', 4., 2., 0. if i & 1 else -2., 0. if i & 2 else -1.,
              flags, tex0, i << 2, (i & 1) | (i & 2) << 1)

    draws = []
    def draw(st, bits, c, model, part):
        # PlainVertex carries scaled UVs. The shader ignores the UV matrix.
        draws.append((bytes(cpu.mem_read(st, 88)), bits, bytes(cpu.mem_read(c, 96)),
                      bytes(cpu.mem_read(c+144, 312)), model, part))

    hook('_ZN3gfx8DrawMeshERKNS_5StateEjRKNS_9ConstantsEPN2rw3gl318InstanceDataHeaderEj', 5, draw)
    count = 0
    def step(*args):
        nonlocal count
        count += 1
    cpu.hook_add(UC_HOOK_CODE, step)

    def run(precompile, native):
        nonlocal count
        draws.clear()
        hits = option(b'precompiledMaterials', precompile)
        fast = option(b'nativeCity', native)
        m.put(sym['_ZL15gWorldMaterials'], 'I', prepared if precompile else 0)
        m.put(hits, 'I', 0)
        m.put(fast, 'I', 0)
        m.call('_ZN9cGSDevice5FlushEv', sym['gGSDevice'])
        count = 0
        assert m.call('_ZN12cWorldStream11RenderModelEP10sModelDatab', stream, model, 0) == 0
        assert len(draws) == 4 and m.read(fast) == native and m.read(hits) == precompile
        return draws[:], bytes(cpu.mem_read(sym['_ZL14gTextureMatrix'], 48)), count

    run(0, 0)
    regular, cached, direct = run(0, 0), run(4, 0), run(4, 4)
    assert regular[:2] == cached[:2] == direct[:2]
    # Same geometry, different sector texture flags. Only this strip must fall back.
    m.put(prepared+24+16, 'I', 0)
    assert run(3, 3)[:2] == regular[:2]
    print('City ARM: matching state, constants, order and changed texture fallback. '
          f'Four strips, setup only: {regular[2]} / {cached[2]} / {direct[2]} instructions')


if __name__ == '__main__':
    check(sys.argv[1])
