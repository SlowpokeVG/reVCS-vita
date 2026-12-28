"""Compare the linked scalar argument decoder with the default interpreter."""
import random
import sys

from game_cpu_arm import Machine

m = Machine(sys.argv[1])
script, space, out, ip = 0x10010000, 0x10020000, 0x10030000, 0x10031000
enabled = m.symbols['_ZN5revcs5trace11experimentsE'] + 14
hits = m.symbols['_ZN5revcs5trace4hitsE'] + 14 * 4
rng = random.Random(1984)
m.put(m.symbols['_ZN11CTheScripts11ScriptSpaceE'], 'I', space)
m.cpu.mem_write(space, rng.randbytes(0x10000))
m.cpu.mem_write(script + 0x54, rng.randbytes(106 * 4))
call = '_ZN14CRunningScript17CollectParametersEPjiPi'
peek = '_ZN14CRunningScript39CollectNextParameterWithoutIncreasingPCEj'
# Timers, locals, globals, signed literals, array fallbacks including
# invalid subscripts, and an early terminator. No mission assets involved.
for i in range(256):
    base = i % 9
    m.put(script + 0x1fc, 'I', base)
    m.put(script + 0x54 + base * 4, 'i', i % 12 - 2)
    tag = 205 + i % 25
    args = [bytes([tag, rng.randrange(256)]), bytes([11]), bytes([12]),
            bytes([13 + i % 96]), bytes([7, 173]), bytes([8, 153, 212]),
            bytes([109, 0, 6]), bytes([230, 2, 0, 6]), bytes([6, 1, 2, 3, 4])]
    rng.shuffle(args)
    offset = 0x8000 + i % 4
    m.cpu.mem_write(space + offset, b''.join(args) + b'\0')
    def decode(fast):
        m.put(enabled, 'B', fast)
        m.put(ip, 'I', offset)
        m.cpu.mem_write(out, b'\xcd' * 48)
        first = m.call(peek, script, offset)
        result = m.call(call, script, ip, 12, out)
        return first, result, m.read(ip), bytes(m.cpu.mem_read(out, 48))
    a, b = decode(False), decode(True)
    assert a == b and a[1] == 2 and a[0] == m.read(out), (i, a, b)
assert m.read(hits) >= 4*256
print('Script arguments: 256 mixed ARM parameter lists and peeks matched, including array fallback')
