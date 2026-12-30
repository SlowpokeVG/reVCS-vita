#!/usr/bin/env python3
"""Compare actual strip setup and draw inputs with and without the replay preflight."""
from pathlib import Path
import re
import sys

from unicorn import UC_HOOK_CODE
from render_direct_arm import Machine, hooks


def check(elf):
    m = Machine(elf)
    cpu, symbols = m.cpu, m.symbols
    hook = hooks(m)
    counters = re.search(rb'lazyBones,animCache,[A-Za-z0-9,]+\x00', Path(elf).read_bytes())
    metrics = counters.group(0)[:-1].split(b',')
    index = metrics.index(b'skipReplaySetup')
    option = symbols['_ZN5revcs5trace11experimentsE'] + index
    hits = symbols['_ZN5revcs5trace4hitsE'] + 4 * index
    merge = symbols['_ZN5revcs5trace11experimentsE'] + metrics.index(b'cityMerge')

    strips, mesh, strip, resource, shader, material = (0x10018000 + 4096 * i for i in range(6))
    m.put(symbols['_ZL7gShader'], 'I', shader)
    m.put(shader + 0x10, 'I', 1)
    m.put(shader + 0x20, 'II', 1, material)  # STAGE_COLOUR
    m.put(material, '24f', *[float(i+1) for i in range(24)])
    # Static matrix caches have already been constructed by the game at this point.
    for name, address in symbols.items():
        if name.startswith('_ZGVZ13FillConstants'):
            m.put(address, 'B', 1)
    hook('sceClibMemcpy', 3, lambda d, s, n: cpu.mem_write(d, bytes(cpu.mem_read(s, n))) or d)

    calls = []
    for label, name in [('constants', '_Z13FillConstantsPN3gfx9ConstantsERK13sShaderStages'),
                        ('state', '_Z12MakeGfxStateij'),
                        ('start', '_Z9StartCityP10sCityStartRKN3gfx5StateEjRKNS1_9ConstantsE')]:
        pc = symbols[name] & ~1
        cpu.hook_add(UC_HOOK_CODE, lambda *_, key=label: calls.append(key), begin=pc, end=pc)

    # Capture the native mesh submission instead of executing GPU commands.
    draws = []
    native = '_ZN3gfx8DrawMeshERKNS_5StateEjRKNS_9ConstantsEPN2rw3gl318InstanceDataHeaderEj'
    hook(native, 5, lambda st, bits, c, model, part: draws.append(
        (bytes(cpu.mem_read(st, 88)), bits, bytes(cpu.mem_read(c, 456)), model, part)))
    init = '_ZN12sWorldStripsC1EPN2rw3gl318InstanceDataHeaderE'
    start = '_ZN12sWorldStrips5StartEPK11sModelStripjP9sResource'
    draw = '_ZN12sWorldStrips4DrawEjb'

    def run_setup(part=0):
        calls.clear()
        m.call(start, strips, strip, part, resource)
        return calls[:]

    prepared = ['constants', 'state', 'start']
    for city_merge in (False, True):
        m.put(merge, 'B', city_merge)
        m.put(symbols['gDirectCityModel'], 'B', city_merge)
        result = []
        for fast in (False, True):
            m.put(option, 'B', fast)
            m.put(hits, 'I', 0)
            m.call(init, strips, mesh)
            draws.clear()
            assert run_setup() == ([] if fast else prepared)
            m.call(draw, strips, 0, 1)
            assert not run_setup(1)  # The model already attempted setup.
            m.call(draw, strips, 1, 1)
            assert m.read(hits) == int(fast)
            assert [(d[-2], d[-1]) for d in draws] == [(mesh, 0), (mesh, 1)]
            result.append(draws[:])
        assert result[0] == result[1]  # Identical GS state, constants, stages and triangles.

    m.put(symbols['_ZL10gRecording'], 'B', 1)
    m.put(hits, 'I', 0)
    for replay in (False, True):
        m.put(symbols['gReplaying'], 'B', replay)
        m.call(init, strips, mesh)
        assert run_setup() == prepared  # Single-picture recordings need this path too.
        assert m.read(hits) == 0
    m.put(symbols['_ZL10gRecording'], 'B', 0)
    m.call(init, strips, 0)
    assert not run_setup() and m.read(hits) == 0
    m.call(init, strips, mesh)
    m.put(strip, 'I', 1)  # Decal doesn't consume the model's setup attempt.
    assert not run_setup() and m.read(hits) == 0
    m.put(strip, 'I', 0)
    assert not run_setup(1) and m.read(hits) == 1
    m.call(init, strips, mesh)
    m.put(shader + 0x20, 'II', 4, material)  # Reflection already bypasses replay setup.
    assert not run_setup() and m.read(hits) == 1

    # Only recording needs a retained world instance. A single-picture
    # recording still needs it when gReplaying is false.
    instance, retained, obj, kept = (0x10024000 + 4096 * i for i in range(4))
    m.put(instance, 'I', 60)  # Static, owned transform.
    m.put(instance + 16, '16f', *range(16))
    m.put(resource + 4, 'I', obj)
    m.put(obj, 'I', kept)
    m.put(kept + 12, 'I', mesh)
    m.put(symbols['gReplaying'], 'B', 0)
    for recording in (False, True):
        m.put(symbols['_ZL10gRecording'], 'B', recording)
        m.call('_ZN14sWorldInstanceC1EP9sInstanceP9sResource', retained, instance, resource)
        assert m.read(retained) == (instance if recording else 0)
        if recording:
            assert m.read(retained + 4) == mesh
            assert cpu.mem_read(retained + 16, 64) == cpu.mem_read(instance + 16, 64)
        m.call('_ZN14sWorldInstanceD1Ev', retained)
    print('Replay setup: immediate skip, equal draw inputs with either merge setting, recording and exceptions OK')


if __name__ == '__main__':
    check(sys.argv[1])
