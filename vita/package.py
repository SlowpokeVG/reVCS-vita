#!/usr/bin/env python3
"""Collect the verified build and its exact ELF. package.py: the diagnostic build, package.py release: the one for playing."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import zipfile

root = Path(__file__).resolve().parents[1]
release = sys.argv[1:] == ['release']
version = (root / ('vita/RELEASE_VERSION' if release else 'vita/VERSION')).read_text().strip()
build, dist = root / ('build-release' if release else 'build-vita'), root / ('dist/release' if release else 'dist/trace')
title, name = ('REVCS0001', 'reVCS') if release else ('REVCS0002', f'reVCS TRACE {version}')
dist.mkdir(parents=True, exist_ok=True)
vpk = build / f'reVCS-vita-{version}.vpk'
elf = build / f'reVCS-{version}.elf'
with zipfile.ZipFile(vpk) as package:
    assert package.testzip() is None
    assert package.read('eboot.bin') == (build / 'eboot.bin').read_bytes()
    sfo = package.read('sce_sys/param.sfo')
    assert name.encode() in sfo and title.encode() in sfo and (b'TRACE' in sfo) != release
assert f'reVCS for the Vita {version}'.encode() in elf.read_bytes()
names = [vpk.name, elf.name, f'reVCS-{version}.map']
for source, name in zip((vpk, elf, build / 'reVCS.map'), names):
    shutil.copy2(source, dist / name)
for name in () if release else ('trace_report.py', 'TRACE.md', 'FPS_FIXES.md', 'PIPELINE.md'):
    shutil.copy2(root / 'vita' / name, dist / name)
    names.append(name)
metadata = {
    'title_id': title,
    'version': version,
    'app_version': (root / ('vita/RELEASE_APP_VERSION' if release else 'vita/APP_VERSION')).read_text().strip(),
    'commit': subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=root, text=True).strip(),
    'source_dirty': bool(subprocess.check_output(['git', 'status', '--porcelain'], cwd=root)),
    'dependencies': json.loads((root / 'vita/toolchain/lock.json').read_text()),
    'validation': 'Host and ARM checks; no full Vita/GXM gameplay emulation.',
}
(dist / 'build-info.json').write_text(json.dumps(metadata, indent=2) + '\n')
names.append('build-info.json')
(dist / 'SHA256SUMS').write_text(''.join(
    hashlib.sha256((dist / name).read_bytes()).hexdigest() + '  ' + name + '\n'
    for name in names))
print('Files: ' + ', '.join(names + ['SHA256SUMS']))
