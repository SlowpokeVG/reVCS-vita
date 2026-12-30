#!/usr/bin/env python3
"""Collect the verified build and its exact ELF for a diagnostic build."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import zipfile

root = Path(__file__).resolve().parents[1]
version = (root / 'vita/VERSION').read_text().strip()
build, dist = root / 'build-vita', root / 'dist/trace'
dist.mkdir(parents=True, exist_ok=True)
vpk = build / f'reVCS-vita-{version}.vpk'
elf = build / f'reVCS-{version}.elf'
with zipfile.ZipFile(vpk) as package:
    assert package.testzip() is None
    assert package.read('eboot.bin') == (build / 'eboot.bin').read_bytes()
    sfo = package.read('sce_sys/param.sfo')
    assert f'reVCS TRACE {version}'.encode() in sfo and b'REVCS0002' in sfo
assert f'reVCS for the Vita {version}'.encode() in elf.read_bytes()
names = [vpk.name, elf.name, f'reVCS-{version}.map']
for source, name in zip((vpk, elf, build / 'reVCS.map'), names):
    shutil.copy2(source, dist / name)
for name in ('trace_report.py', 'TRACE.md', 'FPS_FIXES.md', 'PIPELINE.md'):
    shutil.copy2(root / 'vita' / name, dist / name)
    names.append(name)
metadata = {
    'title_id': 'REVCS0002',
    'version': version,
    'app_version': (root / 'vita/APP_VERSION').read_text().strip(),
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
print('Trace files: ' + ', '.join(names + ['SHA256SUMS']))
