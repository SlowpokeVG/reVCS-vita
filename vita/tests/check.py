#!/usr/bin/env python3
"""Run on Linux against this repository. No disc data required."""
import random
import re
import subprocess
import sys
import tempfile
from pathlib import Path

here = Path(__file__).resolve().parent
src = Path(sys.argv[1]).resolve() / 'src'
audio = src / 'skel/audio'

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    subprocess.run([
        'g++', '-std=c++17', '-O2', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
        '-D__vita__', '-DLCS_PC', '-DLCS_64', '-DLCS_LIBRW', '-DGTA_VCS', '-DGAME_ENV="VCS_"',
        '-I', here.parent / 'platform', '-I', src / 'skel', '-I', audio, '-I', src / 'core',
        '-I', src.parent / 'pc', '-I', src / 'leeds', here / 'check.cpp', *audio.glob('*.cpp'),
        '-o', root / 'check',
    ], check=True)

    # Use the same names (including duplicates) as the audio module.
    table = (audio / 'iop.cpp').read_text().split('static const char *const gMusicNames')[1].split('};')[0]
    noise = random.Random(4)  # ADPCM blocks: shift and filter, flags, 28 samples
    music = b''.join(bytes([noise.randrange(4, 12) | noise.randrange(5) << 4, 0]) + noise.randbytes(14) for _ in range(0x90000 // 16))
    names = re.findall(r'"([^"]+)"', table)
    assert len(names) == 112
    for name in names:
        path = root / 'disc/AUDIO' / (name.replace('\\\\', '/') + '.VB')
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b'\0' * 2048 if not name.endswith('ESPANT') else music)
    for i in range(68):
        bank = root / f'disc/AUDIO/SET{i // 10}/SFX{i}_PS'
        bank.parent.mkdir(parents=True, exist_ok=True)
        with bank.with_suffix('.SDT').open('wb') as f:
            f.truncate(1024 * 1024)
        bank.with_suffix('.RAW').write_bytes(bytes([0, i]))
    (root / 'disc/SPLASH').mkdir()
    (root / 'disc/SPLASH/LOADSC8.XTX').write_bytes(b'splash')
    subprocess.run([root / 'check'], cwd=root, check=True)
