#!/usr/bin/env python3
"""Exercise the C++98 camera helpers and the linked Vita cutscene/radio paths."""
from pathlib import Path
import subprocess
import sys
import tempfile

from render_direct_arm import Machine, hooks


def check(elf):
    test = Path(__file__).resolve()
    root = test.parents[2]
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "fps_input"
        subprocess.run(["g++", "-std=gnu++98", "-O2", "-D__vita__", "-DLCS_64",
                        "-iquote", root / "src/core", "-iquote", root / "pc",
                        test.with_suffix(".cpp"), "-o", exe], check=True)
        subprocess.run([exe], check=True)

    m = Machine(elf)
    hook = hooks(m)
    s = m.symbols
    ticks = s['_ZN6CTimer13ms_nTickCountE']
    enabled = s['_ZN6CTimer23ms_bFrameRateFixEnabledE']
    m.put(enabled, 'B', 1)
    scene, menu, camera = 0x10010000, 0x10020000, 0x10030000
    events = []
    hook('_ZN12CCutsceneMgr20SetupCutsceneToStartEv', 0, lambda: events.append('setup'))
    hook('_ZN12CCutsceneMgr20HideRequestedObjectsEv', 0, lambda: events.append('hide'))
    hook('_ZN8cDMAudio26PlayPreloadedCutSceneMusicEv', 0, lambda: events.append('start'))
    for name, steps in [(b'intro', [1, 1, 1]), (b'intro', [1, 2]), (b'intro', [2, 0, 2]),
                        (b'intro', [0, 1, 0, 1, 0, 1]), (b'FINALE', [2, 1])]:
        events.clear()
        m.put(scene + 12, '8s', name)
        m.put(scene + 28, 'II', 1, 2)  # Play status, load status
        update = '_ZN12CCutsceneMgr14Update_overlayEv'
        m.put(ticks, 'I', 2)
        m.call(update, scene)
        assert events == ['setup', 'hide'] and m.read(scene + 28) == 2
        elapsed = 0
        for step in steps + [2]:
            m.put(ticks, 'I', step)
            m.call(update, scene)
            elapsed += step
            assert m.read(scene + 28) == (2 + elapsed if elapsed < 3 else 0)
            assert events.count('start') == (elapsed >= 3 and name != b'FINALE')

    m.put(s['_ZN4base10cSingletonI12cPreferencesE11mspInstanceE'], 'I', menu + 1024)
    hook('_ZN12cPreferences15GetRadioStationEv', 0, lambda: 4)
    hook('_ZN8cDMAudio17StopFrontEndTrackEv', 0, lambda: 0)
    hook('_ZN8cDMAudio17PlayFrontEndTrackEhhh', 4, lambda _, station, loop, arg: events.append((station, loop, arg)))
    events.clear()
    m.call('_ZN15cTracksMenuItem9StopRadioEv', menu)
    for step in [0, 1] + [2]*10:  # 1 remaining, then 2 ticks: saturate at zero
        m.put(ticks, 'I', step)
        m.call('_ZN15cTracksMenuItem12RestartRadioEv', menu)
        assert not events
    assert m.read(menu + 0x104) == 0
    m.call('_ZN15cTracksMenuItem12RestartRadioEv', menu)
    assert events == [(4, 1, 0)]

    # Crossing tick 12 on a two-tick update must both re-probe and use
    # phase one of the new blend. No duplicate probe on a tickless update.
    probes = []
    hook('sceClibMemset', 3, lambda d, v, n: m.cpu.mem_write(d, bytes([v & 255])*n) or d)
    hook(next(sym for sym in s if sym.startswith('_ZN6CWorld19ProcessVerticalLineE')),
         0, lambda: probes.append(True))
    m.put(camera + 2200, 'ff', 8, 8)
    for elapsed, step, expected in [(11, 1, 8), (13, 2, 10), (13, 0, 10), (23, 1, 20)]:
        m.put(ticks, 'I', step)
        m.put(s['_ZN6CTimer14m_FrameCounterE'], 'I', 5)
        m.put(s['_ZN6CTimer14ms_nTickOffsetE'], 'I', elapsed-5)
        m.call('_ZN7CCamera20UpdateSoundDistancesEv', camera)
        assert abs(m.read(camera + 2024, 'f') - expected) < 0.00001
    assert len(probes) == 1
    m.put(enabled, 'B', 0)
    m.call('_ZN7CCamera20UpdateSoundDistancesEv', camera)
    assert abs(m.read(camera + 2024, 'f') - 32) < 0.00001
    print("Camera ticks at 15–60 Hz, ARM ceiling probe and blend, intro/finale music and radio preview OK")


if __name__ == '__main__':
    check(sys.argv[1])
