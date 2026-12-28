"""Exercise menu input, GPU experiments and city fallback without a GPU."""
import os
from pathlib import Path
import subprocess
import tempfile

here = Path(__file__).resolve().parent
root = here.parents[1]
src = root / 'src'
with tempfile.TemporaryDirectory() as tmp:
    for target in ('trace_menu', 'trace_hud', 'trace_sprites', 'trace_city'):
        exe = Path(tmp) / target
        flags = ['g++', '-std=gnu++17', '-O2', '-DREVCS_TRACE', '-Ivita/platform', '-iquote', src / 'skel', '-iquote', src / 'rw']
        if target == 'trace_city':
            flags.extend([
                '-fpermissive', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                '-DLCS_PC', '-DLCS_LIBRW', '-DLIBRW_SDL2', '-DRW_GL3', '-DRW_VULKAN',
                '-Ivendor/librw', '-DLCS_64', '-DGTA_VCS', '-DGAME_ENV="VCS_"',
                '-iquote', src / 'rsl', '-iquote', src / 'fakersl',
                *[f'-iquote{d}' for d in sorted(src.iterdir()) if d.is_dir()], '-iquote', root / 'pc'])
        subprocess.run([*flags, here / (target + '.cpp'), '-o', exe], cwd=root, check=True)
        if target != 'trace_city':
            subprocess.run([exe], check=True)
            continue
        for state in (None, '0', '1'):
            env = os.environ.copy()
            env.pop('VCS_TRACE_CITY', None)
            if state is not None:
                env['VCS_TRACE_CITY'] = state
            subprocess.run([exe, state or '1'], env=env, check=True)
        print('Trace city: default and explicit settings, page bypass, draw order, phase restore OK')
