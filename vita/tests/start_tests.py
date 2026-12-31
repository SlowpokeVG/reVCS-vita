#!/usr/bin/env python3
"""The short programs are tried at the start with sheets at depths that are written in numbers. Those numbers are checked by the compiler (InView in gl3_vita.cpp),
with the same two constants that the vertex programs have: here that nobody changes them in one place only."""
import re
from pathlib import Path

tree = Path(__file__).resolve().parents[2]
pair = re.compile(r'1\.0\d{4,}f? - [\w.]+ \* (\d\.\d+e-\d+)f?')
found = {}
for name in ('src/rw/shaders.cpp', 'vita/platform/lean_shaders.h', 'vita/platform/shaders_vita.cpp', 'vita/platform/gl3_vita.cpp'):
    text = (tree / name).read_text()
    plane = set(re.findall(r'(1\.0\d{4,})f? - ', text))
    steps = set(pair.findall(text))
    assert len(plane) == 1 and len(steps) == 1, f'{name}: the depth has several constants: {plane} {steps}'
    found[name] = (*plane, *steps)
assert len(set(found.values())) == 1, f'the near plane is not the same everywhere: {found}'
text = (tree / 'vita/platform/gl3_vita.cpp').read_text()
for test in ('TestSheets', 'TestWorld'):
    body = text[text.index(f'\n{test}('):]
    body = body[:body.index('\n}\n')]
    assert 'static_assert(InView(' in body, f'{test}: the depths of its corners are not checked'
print('start tests: ok')
