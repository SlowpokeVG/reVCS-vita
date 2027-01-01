"""Exercise menu input, GPU experiments and city fallback without a GPU."""
import os
from pathlib import Path
import subprocess
import tempfile

here = Path(__file__).resolve().parent
root = here.parents[1]
src = root / 'src'
with tempfile.TemporaryDirectory() as tmp:
    for target in ('trace_menu', 'trace_series', 'trace_hud', 'trace_sprites', 'trace_city_pages', 'trace_city', 'render_threads', 'pass_timers', 'program_log', 'soft_glow', 'start_pictures', 'leaf_cores', 'late_camera', 'aim_assist', 'cheat_presses', 'auto_save'):
        exe = Path(tmp) / target
        flags = ['g++', '-std=gnu++17', '-O2', '-DREVCS_TRACE', '-Ivita/platform', '-iquote', src / 'skel', '-iquote', src / 'rw']
        if target in ('trace_city', 'trace_city_pages'):
            flags.extend([
                '-fpermissive', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                '-DLCS_PC', '-DLCS_LIBRW', '-DLIBRW_SDL2', '-DRW_GL3', '-DRW_VULKAN',
                '-Ivendor/librw', '-DLCS_64', '-DGTA_VCS', '-DGAME_ENV="VCS_"',
                '-iquote', src / 'rsl', '-iquote', src / 'fakersl',
                *[f'-iquote{d}' for d in sorted(src.iterdir()) if d.is_dir()], '-iquote', root / 'pc'])
        if target == 'auto_save':  # the whole CardFiles.cpp, as the PC build has it
            flags = ['g++', '-std=gnu++17', '-O2', '-w', '-fpermissive', '-fno-exceptions',
                     '-DLCS_LIBRW', '-DLIBRW_SDL2', '-DRW_GL3', '-DRW_VULKAN', '-DLCS_64', '-DGTA_VCS', '-DGAME_ENV="VCS_"', '-Ivendor/librw',
                     *[f'-iquote{d}' for d in (src / 'rsl', src / 'fakersl', *sorted(d for d in src.iterdir() if d.is_dir()), src / 'skel' / 'ps2', root / 'pc')]]
        if target in ('render_threads', 'program_log', 'auto_save'):
            flags.append('-pthread')
        sources = [here / (target + '.cpp')]
        if target == 'trace_city_pages':
            flags.extend(['-include', 'cstdio', '-include', 'cmath'])
            sources.append(src / 'rsl' / 'VuMath.cpp')
        subprocess.run([*flags, *sources, '-o', exe], cwd=root, check=True)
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
