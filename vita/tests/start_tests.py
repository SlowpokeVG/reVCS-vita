#!/usr/bin/env python3
"""The short programs are tried at the start with sheets at depths that are written in numbers. Those numbers are checked by the compiler (InView in gl3_vita.cpp),
with the same two constants that the vertex programs have: here that nobody changes them in one place only. And that the tests leave nothing behind for the game."""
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
# A program keeps one layout of vertices for the short way (vglDirectLayout), the first one that it is drawn with. In 0.31 and 0.32 a test at the start was the first, with
# a layout of its own: on the console nine of ten draws of the game went the long way after that. So a test must not be seen by it
tests = re.findall(r'\n(Test[A-Z]\w*)\([^;]*?\)\s*?(?://[^\n]*)?\n\{(.*?)\n\}\n', text, re.S)
drawing = [name for name, body in tests if 'glDraw' in body or 'im2DRender' in body]
assert {'TestSheets', 'TestWorld'} <= set(drawing), f'not found any more: {drawing}'
for name, body in tests:
    assert name not in drawing or 'const sTesting testing;' in body, f'{name} draws, and takes the layout of a program from the game'
# The card has 48 render targets for a program, and vitaGL gives that of a deleted picture back only some swaps later. There is no swap between the tests. Those of 0.37 had a
# picture of their own each, and none was left for the game: it died at its first one
for name, body in tests:
    own = 'Raster::CAMERATEXTURE' in body
    assert not own or name == 'TestTarget', f'{name} makes a picture of its own to draw into, see TestTarget'
    assert name not in drawing or 'TestTarget(' in body, f'{name} does not draw into the pictures of the tests'
targets = [name for name, body in tests if 'TestTarget(' in body]
assert {'TestLean', 'TestPicture', 'TestSheets', 'TestWorld', 'TestSoft'} <= set(targets), f'not found any more: {targets}'
assert 'const sEndOfTests afterAll;' in text[text.index('\nVitaOpenPictures('):], 'the pictures of the tests stay'
body = text[text.index('\nDrawStreamed('):]
assert re.search(r'if\(gTesting\b[^\n]*return false;', body[:body.index('\n}\n')]), 'DrawStreamed does not ask whether a test draws'
print(f'start tests: ok ({", ".join(drawing)} keep to themselves)')
