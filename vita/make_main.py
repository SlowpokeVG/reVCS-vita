#!/usr/bin/env python3
"""The tree of the branch main out of this one: make_main.py EMPTY_FOLDER
main has the build for playing alone. What the diagnostic build needs is left out, and its conditions in the sources are resolved.
Takes what is committed (HEAD), not the files as they lie here."""
import pathlib, re, subprocess, sys

root, out = pathlib.Path(__file__).resolve().parents[1], pathlib.Path(sys.argv[1]).resolve()
if out.exists() and any(out.iterdir()): sys.exit('%s is not empty' % out)
out.mkdir(parents=True, exist_ok=True)
subprocess.run(['bash', '-c', 'set -o pipefail; git archive HEAD -- . ":!artifacts" | tar -x -C "$0"', str(out)], check=True, cwd=root)
vita = out / 'vita'

def edit(name, *pairs):
    file = out / name
    text = file.read_text()
    for old, new in pairs:
        if text.count(old) != 1: sys.exit('%s: %d times %r' % (name, text.count(old), old))
        text = text.replace(old, new)
    file.write_text(text)

# ----- conditions
TRUE, FALSE = r'#\s*ifdef REVCS_RELEASE\b', r'#\s*(ifndef REVCS_RELEASE\b|if defined\(REVCS_TRACE\) && !defined\(REVCS_RELEASE\))'
def resolve(text):
    lines, stack = [], []  # of each open condition: None as it is, else: is this part wanted
    for line in text.splitlines(True):
        if re.match(r'#\s*if', line):
            stack.append(True if re.match(TRUE, line) else False if re.match(FALSE, line) else None)
            if stack[-1] is not None: continue
        elif re.match(r'#\s*(else|elif)\b', line) and stack[-1] is not None:
            if 'elif' in line and not stack[-1]: sys.exit('cannot resolve: ' + line)
            stack[-1] = False if stack[-1] or 'elif' in line else True
            continue
        elif re.match(r'#\s*endif', line):
            if stack.pop() is not None: continue
        if False not in stack: lines.append(line)
    return ''.join(lines)

HOOKS = re.compile(r'trace_game\.h|trace::(testIntro|skipIntro|processTest|beginJump|sampleJumps|cancelTest|testStick|traceScriptSize)\b')
def unhook(text):  # the calls of the tests, and the launcher's list of rows
    def part(m):
        if not HOOKS.search(m.group(1)): return m.group(0)
        return m.group(2) or ''
    text = re.sub(r'#ifdef REVCS_TRACE\n((?:(?!#(?:if|el|endif)).*\n)*)(?:#else\n((?:(?!#(?:if|el|endif)).*\n)*))?#endif[^\n]*\n', part, text)
    text = re.sub(r'#ifndef TRACE_LAUNCHER[^\n]*\n([^#]*)#endif\n', r'\1', text)
    if HOOKS.search(text) or 'TRACE_LAUNCHER' in text: sys.exit('a hook of the tests is left: ' + repr([l for l in text.split('\n') if HOOKS.search(l) or 'TRACE_LAUNCHER' in l][:5]))
    return text

# ----- what only the diagnostic build has
for name in ('trace_menu.cpp', 'trace_series.cpp', 'trace_vita.cpp'): (vita / 'platform' / name).unlink()
(out / 'src/skel/TraceTests.cpp').unlink()
for name in ('TRACE.md', 'PIPELINE.md', 'RELEASE_NOTES.md', 'RENDERER_DEBUG.md', 'OPTIMIZATION.md', 'FPS_FIXES.md', 'trace_report.py', 'VERSION', 'APP_VERSION', 'make_main.py'): (vita / name).unlink()
sources = [f for d in ('src', 'vita', 'pc', 'vendor/librw/src') for f in (out / d).rglob('*') if f.suffix in ('.cpp', '.h', '.hpp')]
for file in sources:
    text = file.read_text(errors='surrogateescape')
    part = resolve(text) if 'REVCS_RELEASE' in text else text
    if file.parts[len(out.parts)] == 'src': part = unhook(part)
    new = re.sub(r'\bREVCS_TRACE\b', 'REVCS_VITA', part)
    if new != text: file.write_text(new, errors='surrogateescape')

# ----- tests: those of the release list with what they use
check = (vita / 'check.sh').read_text()
listed = re.search(r'for name in (.*?); do', check, re.S).group(1).replace('\\\n', ' ').split()
tests = {f.name: f for f in (vita / 'tests').iterdir() if f.is_file()}
wanted = {n if (n := name + '_arm.py') in tests else name + '.py' for name in listed} | {'disc_layout.cpp', 'requirements.txt'}
wanted |= {n[:-3] + '.cpp' for n in wanted if n.endswith('.py')} & set(tests)
while True:
    text = ''.join(tests[n].read_text() for n in wanted)
    more = {n for n in tests if n not in wanted and (n in text or n.endswith('.py') and re.search(r'^\s*(from|import) %s\b' % n[:-3], text, re.M))}
    if not more: break
    wanted |= more
for name, file in tests.items():
    if name not in wanted: file.unlink()
# the launcher's options and the places of the tests
for name in ('trace_menu.h', 'trace_tests.h', 'trace_game.h'): (vita / 'platform' / name).unlink()
file = vita / 'platform/release_vita.cpp'
text = re.sub(r'// trace_marks\.h has the switches as constants.*?static_assert[^\n]*\n\n', '', file.read_text(), flags=re.S)
text = re.sub(r'\A// The build for playing, in the place of[^\n]*\n// What is left is a', '// What runs beside the game: a', text)
file.write_text(text)
edit('vita/platform/release_vita.cpp', ('#include "trace_menu.h"\n', ''), ('void start(const Options &)', 'void start()'))
edit('vita/platform/trace_vita.h', ('struct Options;\n', ''), ('void start(const Options &options);', 'void start();'), ('void tap();\nvoid toggleHud();\nvoid mark();\n', ''))
edit('vita/platform/skel_vita.cpp', ('#include "trace_menu.h"\n', ''), ('\trevcs::trace::Options options;\n', ''), ('trace::start(options)', 'trace::start()'))
# headers that nobody takes any more
while True:
    text = '\n'.join(f.read_text(errors='ignore') for d in ('src', 'vita') for f in (out / d).rglob('*') if f.suffix in ('.cpp', '.h', '.hpp', '.py'))
    gone = [h for h in (vita / 'platform').glob('*.h*') if h.name != 'SDL.h' and h.name not in text]
    if not gone: break
    for h in gone: h.unlink()

# ----- scripts
script = (vita / 'build.sh').read_text()
script = re.sub(r'if \[ "\$\{1:-trace\}" = release \]; then\n(.*?)fi\n.*', lambda m: m.group(1).replace('\n\t', '\n').lstrip('\t'), script, flags=re.S).replace(' build.sh: the trace build. build.sh release: the one for playing.', '')
(vita / 'build.sh').write_text(script)
check = re.sub(r'if \[ "\$\{1:-trace\}" = release \]; then\n\t# The build[^\n]*\n(.*?)\texit\nfi\n.*', lambda m: m.group(1).replace('\n\t', '\n').lstrip('\t'), check, flags=re.S)
(vita / 'check.sh').write_text(check)
edit('vita/build.py', ("\nA version that ends in -trace has the launcher, the recorder and the tests in it, any other one is the build for playing.", ''),
     ("TRACE = VERSION.endswith('-trace')\n", ''), ("['-DREVCS_TRACE'] + ([] if TRACE else ['-DREVCS_RELEASE'])", "['-DREVCS_VITA']"),
     ("('skel_vita', 'program_log') + (('trace_menu', 'trace_series', 'trace_vita') if TRACE else ('release_vita',))", "('skel_vita', 'program_log', 'release_vita')"),
     ("('/APP_VERSION' if TRACE else '/RELEASE_APP_VERSION')", "'/RELEASE_APP_VERSION'"), ("('REVCS0002', 'reVCS TRACE ' + VERSION) if TRACE else ('REVCS0001', 'reVCS')", "'REVCS0001', 'reVCS'"))
edit('vita/package.py', (' package.py: the diagnostic build, package.py release: the one for playing.', ''), ("release = sys.argv[1:] == ['release']\n", ''),
     ("('vita/RELEASE_VERSION' if release else 'vita/VERSION')", "'vita/RELEASE_VERSION'"), ("('build-release' if release else 'build-vita')", "'build-release'"),
     ("('dist/release' if release else 'dist/trace')", "'dist/release'"), ("('REVCS0001', 'reVCS') if release else ('REVCS0002', f'reVCS TRACE {version}')", "'REVCS0001', 'reVCS'"),
     (" and (b'TRACE' in sfo) != release", ''), ("for name in () if release else ('trace_report.py', 'TRACE.md', 'FPS_FIXES.md', 'PIPELINE.md'):\n    shutil.copy2(root / 'vita' / name, dist / name)\n    names.append(name)\n", ''),
     ("('vita/RELEASE_APP_VERSION' if release else 'vita/APP_VERSION')", "'vita/RELEASE_APP_VERSION'"), ("import sys\n", ''))
edit('.github/workflows/vita.yml', ('branches: [trace]', 'branches: [main]'),
     ('''          version=$(cat vita/VERSION)
          [[ "$version" =~ ^[0-9]+\\.[0-9]+(\\.[0-9]+)?-trace$ ]]
          echo "version=$version" >> "$GITHUB_OUTPUT"
''', ''), ('          bash vita/build.sh\n          bash vita/build.sh release\n', '          bash vita/build.sh\n'),
     ('          bash vita/check.sh\n          bash vita/check.sh release\n', '          bash vita/check.sh\n'), ('Package trace and symbols', 'Package and symbols'),
     ('          python3 vita/package.py\n          python3 vita/package.py release\n', '          python3 vita/package.py\n'),
     ('''      - name: Upload build
        uses: actions/upload-artifact@ea165f8d65b6e75b540449e92b4886f43607fa02 # v4
        with:
          name: reVCS-vita-${{ steps.version.outputs.version }}
          path: dist/trace/*
          if-no-files-found: error
          retention-days: 30
''', ''), ('Upload the build for playing', 'Upload build'))

# ----- texts
(vita / 'README.md').write_text((vita / 'main/README.md').read_text())
(vita / 'main/README.md').unlink(); (vita / 'main').rmdir()
text = (out / 'README.md').read_text()
first, rest = text.split('For those who build or measure:\n', 1)
rest = rest[rest.index('The original description of reVCS'):]
(out / 'README.md').write_text(first + 'For those who build: [the Vita half and its tools](vita/README.md). The diagnostic build and all measurements are in the branch [`trace`](https://github.com/SlowpokeVG/reVCS-vita/tree/trace).\n\n' + rest)
for name in ('NOTES.md', 'NOTES.ru.md'):
    file = vita / 'release' / name
    file.write_text(file.read_text().replace('/reVCS-vita/trace/vita/release/', '/reVCS-vita/main/vita/release/').replace('/blob/trace/vita/release/', '/blob/main/vita/release/'))
