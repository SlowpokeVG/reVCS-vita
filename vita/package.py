#!/usr/bin/env python3
"""Collect the verified build and its exact ELF."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import zipfile

root = Path(__file__).resolve().parents[1]
version = (root / 'vita/RELEASE_VERSION').read_text().strip()
build, dist = root / 'build-release', root / 'dist/release'
title, name = 'REVCS0001', 'reVCS'
dist.mkdir(parents=True, exist_ok=True)
vpk = build / f'reVCS-vita-{version}.vpk'
elf = build / f'reVCS-{version}.elf'
with zipfile.ZipFile(vpk) as package:
    assert package.testzip() is None
    assert package.read('eboot.bin') == (build / 'eboot.bin').read_bytes()
    sfo = package.read('sce_sys/param.sfo')
    assert name.encode() in sfo and title.encode() in sfo
assert f'reVCS for the Vita {version}'.encode() in elf.read_bytes()
names = [vpk.name, elf.name, f'reVCS-{version}.map']
for source, name in zip((vpk, elf, build / 'reVCS.map'), names):
    shutil.copy2(source, dist / name)
metadata = {
    'title_id': title,
    'version': version,
    'app_version': (root / 'vita/RELEASE_APP_VERSION').read_text().strip(),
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
