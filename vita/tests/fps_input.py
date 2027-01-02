#!/usr/bin/env python3
"""Exercise the C++98 camera helpers and the linked Vita cutscene/radio paths."""
from pathlib import Path
import subprocess
import sys
import tempfile

from render_direct_arm import Machine, hooks


def scripted_radio(elf):
    m = Machine(elf)
    hook = hooks(m)
    music, vehicle = 0x10010000, 0x10020000
    s = m.symbols
    station, length, offset, no_track = 8, 90000000, 57001234, 113
    set_radio = '_ZN13cMusicManager23SetRadioChannelByScriptEhi'
    update = '_ZN13cMusicManager12ServiceTrackEP8CVehicleP4CPed'
    ticks = s['_ZN6CTimer13ms_nTickCountE']
    playing = True
    events = []

    if 'Game_printf' in s:
        hook('Game_printf', 0, lambda: 0)
    hook('_ZN14cSampleManager23SetStreamedVolumeAndPanEhhhhh', 0, lambda: 0)
    hook('_ZN14cSampleManager15IsStreamPlayingEv', 0, lambda: playing)
    hook('_ZN14cSampleManager23GetStreamedFilePositionEv', 0, lambda: 68000000)
    hook('_ZN14cSampleManager16StopStreamedFileEv', 0, lambda: events.append(('stop',)))
    hook('_ZN14cSampleManager17StartStreamedFileEhj', 3,
         lambda _, track, pos: events.append(('start', track, pos)))

    def init(frontend, current):
        m.cpu.mem_write(music, bytes(0x61c))
        m.put(music, 'B', 1)
        m.put(music + 0x18 + 12 * station, '3I', length, 10000, 300)
        m.put(music + 0x575, '2B', frontend, current)
        m.put(s['_ZN13cAudioManager14ms_nAudioTicksE'], 'I', 0)
        m.put(ticks, 'I', 1)
        events.clear()

    # Same station, asynchronous stop, several counted loading ticks, and a
    # rejected start. The scripted cursor survives until the backend accepts it.
    init(station, station)
    m.call(set_radio, music, station, length + offset)
    m.put(ticks, 'I', 0)
    m.call(update, music, vehicle, 0)
    assert not events
    m.put(ticks, 'I', 2)
    m.call(update, music, vehicle, 0)
    assert events == [('stop',)]
    assert m.read(music + 0x576, 'B') == no_track
    for _ in range(12):
        m.call('_ZN13cMusicManager17UpdateTrackTimersEv', music)
    playing = False
    m.call(update, music, vehicle, 0)
    m.call(update, music, vehicle, 0)
    assert events == [('stop',), ('start', station, offset), ('start', station, offset)]
    playing = True
    m.call(update, music, vehicle, 0)
    assert len(events) == 3
    assert m.read(music + 0x570, 'i') == -1
    assert m.read(music + 0x576, 'B') == station
    assert m.read(music + 0x57a, 'B') == 0

    # Already stopped before the request, as on a cold load.
    init(station, no_track)
    playing = False
    m.call(set_radio, music, station, offset)
    m.call(update, music, vehicle, 0)
    assert events == [('start', station, offset)]
    playing = True
    m.call(update, music, vehicle, 0)
    assert m.read(music + 0x570, 'i') == -1

    # Leaving the vehicle while a seek is pending replaces it with ambience.
    init(station, station)
    m.call(set_radio, music, station, offset)
    m.call(update, music, vehicle, 0)
    m.put(music + 0x575, 'B', 10)
    m.call(update, music, 0, 0)
    assert events == [('stop',), ('stop',)]
    assert m.read(music + 0x57b, 'B') == 10
    assert m.read(music + 0x570, 'i') == -1

    # A new request is still queued when an older retune is cancelled on foot.
    init(10, 3)
    m.put(music + 0x57a, '2B', 1, station)
    m.call(set_radio, music, station, offset)
    m.call(update, music, 0, 0)
    assert events == [('stop',)]
    assert m.read(music + 0x57b, 'B') == 10
    assert m.read(music + 0x56c, 'B') == 1
    assert m.read(music + 0x570, 'i') == offset

    # Ambient slots use their saved cursor even if the zone later redirects playback.
    ambient = 21
    ambient_track = music + 0x18 + 12 * ambient
    init(ambient, no_track)
    m.put(ambient_track, '3I', length, 10000, 300)
    m.call(set_radio, music, ambient, offset)
    m.call('_ZN13cMusicManager23SetUpScriptedRadioTrackEP8CVehicle', music, vehicle)
    assert m.read(ambient_track + 4) == offset
    assert m.read(ambient_track + 8) == 0
    assert m.read(music + 0x570, 'i') == -1
    print('Script radio seek survived stop, retry and cold load. Exit and ambience preserved their transitions.')


def cutscene_preload(elf):
    m = Machine(elf)

    def copy(to, source, length):  # normally a firmware stub
        m.cpu.mem_write(to, bytes(m.cpu.mem_read(source, length)))
        return to

    hooks(m)('memcpy', 3, copy)
    music = m.symbols['_ZL6gMusic']
    arg, result = 0x10010000, 0x10010004

    def command(value):
        assert m.call('_Z8AudioRpcjjPKvPv', 0x65686578, value, arg, result) == 0
        return m.read(result, 'i')

    # Cancel a completed preload before the cutscene sent its Start RPC.
    m.put(music, '3I', 0x5000, 3, 53)  # MUSIC_PLAYING, THREAD_PRELOADED, INTRO
    m.put(music + 22, 'B', 1)           # preloading
    assert command(0x80e00) == 0x5000
    assert command(0x80700) == 0
    assert command(0x80e00) == 0
    assert command(0x90300) == 0
    assert m.read(music + 8, 'i') == -1
    print('Cancelled cutscene preload releases the stream without a playback interrupt')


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
    scripted_radio(elf)
    cutscene_preload(elf)


if __name__ == '__main__':
    check(sys.argv[1])
