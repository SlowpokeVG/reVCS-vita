#!/usr/bin/env python3
"""Check the trace scale against the framebuffer requested by the linked Vita game."""
import sys

from render_direct_arm import Machine, hooks


def check(path):
    m = Machine(path)
    s, hook = m.symbols, hooks(m)
    size_option = None
    full, half = 2, 0
    scale_setting = full
    ps2_res = False
    rasters, outputs, messages = [], [], []

    def setting_size(width, height):
        if size_option is None:
            return 0
        m.put(width, 'I', size_option[0])
        m.put(height, 'I', size_option[1])
        return 1

    def make_surface(width, height, indexed, raster_width, raster_height):
        assert (width, height) == (640, 448)
        rasters.append((raster_width, raster_height))
        surface = 0x10050000
        m.put(surface, '4I', width, height, raster_width, raster_height)
        m.put(surface + 64, '2I', raster_width, raster_height)  # Surface::madeWidth, madeHeight
        return surface

    def print_message(fmt, width, height):
        if bytes(m.cpu.mem_read(fmt, 19)) == b'trace: scene raster':
            messages.append((width, height))
        return 0

    # Keep the real Vita GetWindowSize (no SDL window), frame setup, size
    # calculation, raster cache invalidation and framebuffer allocation path.
    # Supply game preferences, record graphics allocations, skip actual draws.
    m.put(s['gRealTime'], 'B', 1)
    m.put(s['_ZL7gScreen'] + 12, 'II', 640, 448)
    m.put(s['_ZN4base10cSingletonI12cPreferencesE11mspInstanceE'], 'I', 0x10060000)
    hook('_ZN12cPreferences13GetWidescreenEv', 0, lambda: 1)
    hook('_Z11SettingSizePjS_', 2, setting_size)
    hook('_Z10GetSetting8eSetting', 1, lambda i: {4: 1, 7: scale_setting, 11: ps2_res}.get(i, 0))
    hook('_ZN3gfx13CreateSurfaceEjjbjj', 5, make_surface)
    hook('_ZN3gfx9SetOutputERKNS_6OutputE', 1, lambda address: outputs.append(address))
    for name in ('Game_printf', 'printf'):
        if name in s:
            hook(name, 3, print_message)
    for name in ('_Z19LaterDestroySurfacePN3gfx7SurfaceE', '_Z15ResetGsContextsjj',
                 '_Z14BeginRecordingv', '_Z11SubmitClearPN3gfx7SurfaceEbb',
                 '_Z19PlatformShowPicturev', '_ZN3gfx10SetEffectsEj'):
        if name in s:
            hook(name, 0, lambda: 0)

    def verify(enabled, expected, window):
        # Scale75 is the ninth entry of REVCS_EXPERIMENTS.
        m.put(s['_ZN5revcs5trace11experimentsE'] + 8, 'B', enabled)
        menu = 0x10010000
        m.call('_Z14GetPictureSizeiPjS_', scale_setting, menu, menu+4)
        menu_size = (m.read(menu), m.read(menu+4))
        assert menu_size == expected, (enabled, menu_size, expected)
        outputs.clear()
        m.call('_Z11NextPicturev')
        assert rasters and rasters[-1] == expected, (enabled, rasters, expected)
        assert bool(outputs) == window, (enabled, size_option, outputs)
        if messages:
            assert messages[-1] == expected
        counts = (len(rasters), len(messages))
        m.call('_Z11NextPicturev')
        assert (len(rasters), len(messages)) == counts, 'stable target reallocated or logged again'

    verify(False, (640, 448), False)
    verify(True, (480, 336), False)
    verify(False, (640, 448), False)
    size_option = (960, 544)
    verify(False, (960, 544), True)
    verify(True, (720, 408), True)
    scale_setting = half
    verify(True, (360, 204), True)
    ps2_res = True
    verify(True, (480, 336), True)
    assert messages == [(640, 448), (480, 336), (640, 448), (960, 544),
                        (720, 408), (360, 204), (480, 336)]
    print('ARM trace scale: menu and framebuffer match for Vita, explicit size, half and PS2 size')


if __name__ == '__main__':
    check(sys.argv[1])
