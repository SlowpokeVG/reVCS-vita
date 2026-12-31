"""Compare the linked scalar argument decoder with the default interpreter."""
import random
import re
import sys
from pathlib import Path

from game_cpu_arm import Machine

m = Machine(sys.argv[1])
script, space, out, ip = 0x10010000, 0x10020000, 0x10030000, 0x10031000
enabled = m.symbols['_ZN5revcs5trace11experimentsE'] + 14
marks = (Path(__file__).resolve().parents[1] / 'platform/trace_marks.h').read_text()
names = re.findall(r'X\(\w+, (\w+)\)', re.search(r'#define REVCS_EXPERIMENTS\(X\)((?:.*\\\n)*.*\n)', marks).group(1))
assert names[14] == 'scriptArgs'
lean = enabled - 14 + names.index('leanTick')
hits = m.symbols['_ZN5revcs5trace4hitsE'] + 14 * 4
rng = random.Random(1984)
m.put(m.symbols['_ZN11CTheScripts11ScriptSpaceE'], 'I', space)
m.cpu.mem_write(space, rng.randbytes(0x10000))
m.cpu.mem_write(script + 0x54, rng.randbytes(106 * 4))
call = '_ZN14CRunningScript17CollectParametersEPjiPi'
peek = '_ZN14CRunningScript39CollectNextParameterWithoutIncreasingPCEj'
# Timers, locals, globals, signed literals, array fallbacks including
# invalid subscripts, and an early terminator. No mission assets involved.
# At once: a loop with the place in the script in a register (LEAN GAME TICK).
for i in range(768):
    base = i % 9
    m.put(script + 0x1fc, 'I', base)
    m.put(script + 0x54 + base * 4, 'i', i % 12 - 2)
    tag = 205 + i % 25
    args = [bytes([tag, rng.randrange(256)]), bytes([11]), bytes([12]),
            bytes([13 + i % 96]), bytes([7, 173]), bytes([8, 153, 212]),
            bytes([109, 0, 6]), bytes([230, 2, 0, 6]), bytes([6, 1, 2, 3, 4])]
    if i % 3:   # the kinds that only the plain way knew
        args += [bytes([1]), bytes([2]), bytes([3]) + rng.randbytes(1), bytes([4]) + rng.randbytes(2), bytes([5]) + rng.randbytes(3), bytes([7]) + rng.randbytes(1),
                 bytes([8]) + rng.randbytes(2), bytes([9]) + rng.randbytes(4), bytes([10]) + bytes(rng.randrange(1, 256) for _ in range(rng.randrange(20))) + b'\0', bytes([10, 0])]
    rng.shuffle(args)
    offset = 0x8000 + i % 4
    m.cpu.mem_write(space + offset, b''.join(args) + b'\0')
    want = len(args) + 3 if i % 5 else rng.randrange(len(args) + 1)
    def decode(fast, at_once):
        m.put(enabled, 'B', fast)
        m.put(lean, 'B', at_once)
        m.put(ip, 'I', offset)
        m.cpu.mem_write(out, b'\xcd' * 96)
        first = m.call(peek, script, offset)
        result = m.call(call, script, ip, want, out)
        return first, result, m.read(ip), bytes(m.cpu.mem_read(out, 96))
    a, b, c = decode(False, False), decode(True, False), decode(False, True)
    assert a == b == c and a[1] == (2 if i % 5 else 0) and (not want or args[0][0] == 10 or a[0] == m.read(out)), (i, a, b, c)   # it does not know texts
m.put(lean, 'B', 0)
assert m.read(hits) >= 4*256
print('Script arguments: 768 mixed ARM parameter lists and peeks matched on three ways, including array fallback and strings')
