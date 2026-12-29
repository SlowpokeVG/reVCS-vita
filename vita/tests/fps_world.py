"""Run the native HUD and tick helpers with both short and long updates."""
from pathlib import Path
import subprocess
import tempfile

test = Path(__file__).resolve()
root = test.parents[2]
src = root / 'src'
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'fps_world'
    subprocess.run([
        'g++', '-std=gnu++98', '-O2', '-fpermissive', '-ffunction-sections',
        '-fdata-sections', '-Wl,--gc-sections', '-D__vita__', '-DLCS_64',
        '-DGTA_VCS', '-iquote', src / 'rsl',
        *[f'-iquote{d}' for d in sorted(src.iterdir()) if d.is_dir()],
        '-iquote', root / 'pc', test.with_suffix('.cpp'),
        src / 'core/Preferences.cpp', '-o', exe,
    ], check=True)
    subprocess.run([exe], check=True)
