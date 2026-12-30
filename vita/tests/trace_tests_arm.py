#!/usr/bin/env python3
"""Run the linked Vita test jobs. Substitute the disc, camera and world operations."""
import math
import struct
import sys

from unicorn.arm_const import UC_ARM_REG_S0
from render_direct_arm import Machine, hooks


def check(elf):
    m = Machine(elf)
    cpu, sym, hook = m.cpu, m.symbols, hooks(m)
    settings, player, scene = 0x10001000, 0x10002000, 0x10004000
    models, model, pool, flags, cars = (0x10010000 + i * 4096 for i in range(5))
    m.put(sym['_ZN4base10cSingletonI12CCutsceneMgrE11mspInstanceE'], 'I', scene)
    m.put(sym['_ZN10CModelInfo16ms_numModelInfosE'], 'I', 271)
    m.put(sym['_ZN10CModelInfo16ms_modelInfoPtrsE'], 'I', models)
    m.put(models + 270*4, 'I', model)
    m.put(model + 0x14, 'B', 6)  # MITYPE_VEHICLE, vehicle type CAR
    m.put(model + 0x18, 'I', model + 256)  # collision data
    m.put(sym['_ZN6CPools15ms_pVehiclePoolE'], 'I', pool)
    weather = sym['_ZN8CWeather17ForcedWeatherTypeE']
    game_frame = sym['_ZN6CTimer14m_FrameCounterE']
    game_ms = sym['_ZN6CTimer22m_snTimeInMillisecondsE']
    area = sym['_ZN5CGame8currAreaE']
    log, events, positions, blasts, hours = [], [], [], [], []
    marks, absolute_z = [], []
    ped = player
    fade = 0
    loaded = True

    def call(name, *args):
        return m.call('_ZN5revcs5trace' + name, *args)

    def status():
        return bytes(cpu.mem_read(call('10testStatusEv'), 8)).split(b'\0', 1)[0].strip()

    def advance(frame, ms):
        m.put(game_frame, 'I', frame)
        m.put(game_ms, 'I', ms & 0xffffffff)
        call('11processTestEv')

    def floats(n):
        return tuple(round(struct.unpack('<f', struct.pack('<I', cpu.reg_read(UC_ARM_REG_S0+i)))[0], 3)
                     for i in range(n))

    def camera_fade(cam, direction):
        nonlocal fade
        assert floats(1) == (0.0,)
        fade = 0 if direction else 2
        log.append('in' if direction else 'out')

    def ground():
        log.append('ground')
        cpu.reg_write(UC_ARM_REG_S0, 0x41180000)  # 9.5

    def construct(car, index, owner):
        assert index == 270 and owner == 2
        m.put(car, 'I', sym['_ZTV11CAutomobile'] + 8)
        m.put(car + 0x5a, 'H', index)
        m.put(car + 0x264, 'B', owner)
        return car

    def blast(car, cause, extra):
        assert cause == extra == 0 and m.read(car + 0x267, 'B') & 0x40
        blasts.append((car, m.read(game_ms)))

    def teleport(script, character, name, absolute):
        assert character == player and not script
        absolute_z.append(absolute)
        log.append(floats(3))

    hook('Game_printf', 0, lambda: 0)
    hook('puts', 0, lambda: 0)
    hook('sceClibMemset', 3, lambda d, v, n: cpu.mem_write(d, bytes([v & 255])*n) or d)
    hook('_Z13FindPlayerPedv', 0, lambda: ped)
    hook('_Z16FindPlayerEntityv', 0, lambda: ped)
    hook('_ZN5revcs5trace10queuePointEfffi', 1, lambda h: marks.append((*floats(3), h)))
    hook('_ZN4CPed9InVehicleEv', 0, lambda: 0)
    hook('_ZN7CCamera19GetScreenFadeStatusEv', 0, lambda: fade)
    hook('_ZN7CCamera4FadeEfs', 2, camera_fade)
    hook('_ZN6CTimer4StopEv', 0, lambda: log.append('stop'))
    hook('_ZN6CTimer6UpdateEv', 0, lambda: log.append('update'))
    hook('_ZN10CStreaming18LoadSceneCollisionERK7CVector', 1, lambda p: log.append('scene'))
    hook('_ZN9CColStore13LoadCollisionERK7CVector10eLevelName', 1, lambda p: log.append('collision'))
    hook('_ZN6CWorld19FindGroundZForCoordEff', 0, ground)
    hook('_Z18SetCharCoordinatesP14CRunningScriptP4CPedfffPKcb', 4, teleport)
    hook('_ZN10CPlaceable10SetHeadingEf', 0, lambda: log.append(round(math.degrees(floats(1)[0]))))
    hook('_ZN7CCamera48SetCameraDirectlyBehindForFollowPed_CamOnAStringEv', 0, lambda: log.append('behind'))
    hook('_ZN7CCamera18RestoreWithJumpCutEv', 0, lambda: log.append('jump'))
    hook('_ZN6CClock12SetGameClockEhh', 2, lambda h, minute: hours.append((h, minute)))
    hook('_ZN10CStreaming12RequestModelEiiPKc', 1, lambda n: log.append(('model', n)))
    hook('_ZN10CStreaming22LoadAllRequestedModelsEb', 0, lambda: log.append('load'))
    hook('_ZN10CStreaming14HasModelLoadedEi', 1, lambda n: n == 270 and loaded)
    hook('_ZN11CAutomobileC1Eihb', 3, construct)
    hook('_Z14PlaceScriptCarP14CRunningScriptP8CVehiclefff', 2, lambda s, car: positions.append((car, floats(3))))
    hook('_ZN11CAutomobile9BlowUpCarEP7CEntityb', 3, blast)
    hook('_ZN5revcs5trace9testEventENS0_9TestEventEjj', 3, lambda e, f, ms: events.append((e-0x80000000, f, ms)))

    def start(preset=0, place=0, heading=0, trigger=0, series=0):
        for items in (log, events, positions, blasts, hours):
            items.clear()
        m.put(settings, '5B', preset, place, heading, trigger, series)
        m.put(weather, 'h', -1)
        m.put(pool, 'IIIi', cars, flags, 4, -1)
        cpu.mem_write(flags, b'\x80'*4)
        call('13configureTestERKNS0_9TestSetupE', settings)

    def arrive(ms=10000):
        assert call('9testIntroEv')
        m.put(area, 'I', 2)
        advance(270, 8000)
        m.put(area, 'I', 0)
        for i in range(29):
            advance(271+i, 8100+i*30)
        assert not events and not log
        advance(300, 9200)
        assert log == ['out'] and not call('9testIntroEv')
        advance(301, ms)
        assert events == [(1, 301, ms)] and log[-3:] == ['behind', 'jump', 'in']

    start()
    advance(901, 30000)
    assert not log and not events and not status() and not call('9testIntroEv')
    assert not call('9testTouchEv')
    # Input requests a capture, never dereferences the player itself. Ignore
    # a missing player, interiors, scripted sequences, fades and restarts.
    pad = sym['Pads']
    ped = 0
    call('9savePointEv')
    advance(901, 30000)
    ped = player
    m.put(area, 'I', 2)
    call('9savePointEv')
    advance(902, 30030)
    m.put(area, 'I', 0)
    m.put(pad + 0x96, 'H', 0x20)
    call('9savePointEv')
    advance(903, 30060)
    m.put(pad + 0x96, 'H', 0)
    fade = 2
    call('9savePointEv')
    advance(904, 30090)
    fade = 0
    call('9savePointEv')
    call('10cancelTestEv')
    advance(905, 30120)
    m.put(player + 0x14, 'ff', 1., 0.)  # forward vector, -90 degrees
    m.put(player + 0x34, 'fff', -720.25, 22.5, 14.75)
    call('9savePointEv')
    assert not marks
    advance(906, 30150)
    advance(907, 30180)
    assert marks == [(-720.25, 22.5, 14.75, 270)]
    m.put(sym['_ZN5revcs5trace8lastMarkE'] + 8, 'fffi', *marks[0])
    start(place=18)
    arrive()
    assert log[-5:-3] == [marks[0][:3], 270] and absolute_z.pop() == 1
    start(1)
    # Ignore area 0 at startup, and a short window during a cutscene.
    for i in range(40):
        advance(i, 100*i)
    assert not log
    # The scripted truck ride can be in area 0 with no active cutscene.
    # Keep the pulse on a rising edge and never advance during this segment.
    m.put(pad + 0x96, 'H', 0x20)
    for ms in (1000, 1149, 1150, 1999, 2000):
        m.put(pad + 0x2a, 'H', 0)
        m.put(sym['_ZN6CTimer31m_snTimeInMillisecondsPauseModeE'], 'I', ms)
        call('9skipIntroEv')
        assert m.read(pad + 0x2a, 'H') == (255 if ms % 1000 < 150 else 0)
    for i in range(40):
        advance(600+i, 2000+i*30)
    assert not log and call('9testIntroEv')
    m.put(pad + 0x96, 'H', 0)
    m.put(pad + 0x2a, 'H', 0)
    call('9skipIntroEv')
    assert not m.read(pad + 0x2a, 'H')
    arrive()
    assert log == ['out', 'stop', 'scene', 'update', 'collision', (-782.37, -21.98, 10.94),
                   135, 'behind', 'jump', 'in'], log
    advance(899, 29967)
    assert m.read(weather, 'h') == -1 and status() == b'WAIT'
    assert not call('9testTouchEv')
    advance(900, 30000)
    assert m.read(weather, 'h') == 2 and status() == b'TEST'
    advance(901, 49999)
    assert events[-1] == (2, 900, 30000)
    advance(902, 50000)
    assert events[-1] == (6, 902, 50000) and status() == b'DONE'

    # A series takes nine times as long.
    start(9, place=2, heading=4, trigger=3, series=1)
    arrive()
    advance(1200, 40000)
    assert events[-1] == (2, 1200, 40000) and hours == [(12, 0)]
    advance(6599, 219999)
    assert events[-1][0] == 2 and status() == b'TEST'
    advance(6600, 220000)
    assert events[-1] == (6, 6600, 220000) and status() == b'DONE'

    # All PSP menu points and five additional outdoor test points.
    for i in range(1, 18):
        start(place=i, heading=7, trigger=4)
        assert not call('9testTouchEv')  # before arrival
        arrive()
        assert log[-4] == 270 and status() == b'READY'
        assert ('ground' in log) == (i in (8, 9, 10, 13, 15))
        if i == 8:
            assert log[-5] == (-1038.13, -288.0, 9.5)
        advance(901, 30000)
        assert len(events) == 1
        assert call('9testTouchEv') and not call('9testTouchEv')
        advance(902, 30100)
        assert events[-1] == (2, 902, 30100)
        call('10cancelTestEv')
        assert status() == b'STOP'

    for preset, kind, hour in [(3, 2, 22), (7, 3, None), (8, 5, None), (9, 0, 12), (10, 0, 22)]:
        start(preset, trigger=1)
        arrive(0xfffffff0)
        assert log[-4] == 135
        advance(480, 4983)
        assert m.read(weather, 'h') == -1
        advance(481, 4984)
        assert m.read(weather, 'h') == kind and hours == ([] if hour is None else [(hour, 0)])

    for preset in (2, 4, 5, 6):
        start(preset, place=4)
        arrive()
        assert log[-4] == (0 if preset == 5 else 135)
        advance(900, 30000)
        assert log[-4:] == [('model', 270), 'stop', 'load', 'update'], log
        expected = [(-1614.15, -125.8, -100.)] if preset == 5 else [(-786.9, -26.5, -100.)]
        if preset == 4:
            expected += [(-791.9, -24., -100.), (-786., -33., -100.)]
        assert [pos for car, pos in positions] == expected, positions
        for i, (car, pos) in enumerate(positions):
            when = 36000 + i*300
            advance(1079+i*9, when-1)
            assert len(blasts) == i
            advance(1080+i*9, when)
            assert blasts[-1] == (car, when) and events[-1][0] == 3+i
            assert m.read(car+0x264, 'B') == 1  # released after the explosion
        advance(1500, 50000)
        advance(1501, 51000)
        assert len(blasts) == len(expected) and events[-1] == (6, 1500, 50000)

    # Reused handles, failed loads, full pool and new-game/load cancellation.
    for failure in ('reuse', 'model', 'pool', 'cancel'):
        start(2)
        arrive()
        loaded = failure != 'model'
        if failure == 'pool':
            cpu.mem_write(flags, bytes(4))
        advance(900, 30000)
        if failure == 'reuse':
            m.put(flags, 'B', 2)
        if failure == 'cancel':
            call('10cancelTestEv')
        advance(1080, 36000)
        assert status() == b'STOP' and not blasts and events[-1][0] == 7
    assert not any(absolute_z)
    print('ARM presets: intro, 17 destinations, last mark, headings, frame 900, delays, series, touch, weather, cars and cancellation OK')


if __name__ == '__main__':
    check(sys.argv[1])
