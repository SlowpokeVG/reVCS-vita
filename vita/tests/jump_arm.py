#!/usr/bin/env python3
"""Replay launch contacts in the linked Vita ELF. No map or animation assets required."""
import math
import sys

from render_direct_arm import Machine, hooks


def check(path):
    m = Machine(path)
    sym, hook = m.symbols, hooks(m)
    remember = '_ZL21RememberLaunchContactP4CPed'
    restore = '_ZL20RestoreLaunchContactP4CPed'
    react = '_ZL18ApplySlopeReactionP4CPed7CVector'
    launch = '_ZN4CPed14FinishLaunchCBEP21CAnimBlendAssociationPv'
    ped, truck, anim, normal = 0x10010000, 0x10012000, 0x10014000, 0x10014100
    ped_pool, car_pool, models = 0x10015000, 0x10015100, 0x10016000
    for name, pool, base in (('11ms_pPedPool', ped_pool, ped), ('15ms_pVehiclePool', car_pool, truck)):
        m.put(sym['_ZN6CPools' + name + 'E'], 'I', pool)
        m.put(pool, 'III', base, pool + 32, 1)  # one-slot pools, real handle checks
    m.put(truck + 0x4c, 'B', 4)  # ENTITY_TYPE_VEHICLE
    m.put(sym['_ZN10CModelInfo16ms_modelInfoPtrsE'], 'I', models)
    m.put(sym['_ZN10CModelInfo16ms_numModelInfosE'], 'I', 1)
    m.put(models, 'I', models + 0x100)
    m.put(models + 0x118, 'I', models + 0x200)  # colModel
    m.put(models + 0x238, 'I', models + 0x300)  # spheres
    # Unobstructed jump. Let the game set takeoff speed, apply both
    # impulses and resolve the remembered vehicle through the actual CPools.
    hook('_ZN6CWorld22TestSphereAgainstWorldE7CVectorfP7CEntitybbbbbbbb', 0, lambda: 0)
    active = None
    hook('_ZN4CPed18GetAnimAssociationEPN2rw5ClumpEi', 3,
         lambda who, clump, index: anim + 128 if index == active else 0)
    hook('_ZN4CPed12AddAnimationEPN2rw5ClumpE12AssocGroupId11AnimationId', 0, lambda: anim)
    hook('_ZN4CCam22Using3rdPersonMouseCamEv', 0, lambda: 0)
    logs = []
    if 'Game_printf' in sym:
        hook('Game_printf', 1, lambda fmt: logs.append(bytes(m.cpu.mem_read(fmt, 12))))

    def prepare(rate, contacts, fix=True, slope=(0., -.77, .63)):
        ms = round(33 * (50 / rate) / 1.6683) if fix else int(1000 / rate)
        m.put(sym['_ZN6CTimer23ms_bFrameRateFixEnabledE'], 'B', fix)
        m.put(sym['_ZN6CTimer20ms_nTickMillisecondsE'], 'I', ms)
        for name in ('Tick', 'Time'):
            m.put(sym['_ZN6CTimer12ms_f' + name + 'StepE'], 'f', 50 / rate)
        m.cpu.mem_write(ped, bytes(0x1000))
        m.put(ped_pool + 32, 'B', 5)
        m.put(car_pool + 32, 'B', 7)
        m.put(ped + 0x4c, 'BB', 6, 2)   # ped, bUsesCollision
        m.put(ped + 0xd0, 'f', 70.)     # mass
        m.put(ped + 0x144, 'f', -.0193)  # observed Y velocity just before takeoff
        m.put(ped + 0x550, 'I', 4)      # non-player ped
        m.put(ped + 0x8b4, 'I', 43)     # PED_JUMP
        m.put(ped + 0x8d0, 'f', math.pi)
        m.put(normal, 'fff', *slope)
        # C = vehicle contact, . = no collision. FinishLaunchCB runs before
        # ProcessControl's reaction to the last sample in this sequence.
        for i, hit in enumerate(contacts):
            m.put(sym['_ZN6CTimer14m_FrameCounterE'], 'I', 100 + i)
            m.put(sym['_ZN6CTimer22m_snTimeInMillisecondsE'], 'I', 5000 + ms * i)
            m.put(ped + 0x10c, 'f', 1. if hit == 'C' else 0.)
            m.put(ped + 0x120, 'fff', *slope if hit == 'C' else (0., 0., 0.))
            m.put(ped + 0x150, 'I', truck if hit == 'C' else 0)
            if i < len(contacts) - 1 and (not i or hit == 'C'):
                m.call(remember, ped)
        return ms

    def verify(wait, braking=True):
        expected = (0., -.1 + (4. / 70 if braking else 0.), 4.5 / 70)
        actual = tuple(m.read(ped + 0x140 + i * 4, 'f') for i in range(3))
        assert all(abs(a - b) < 1e-6 for a, b in zip(actual, expected)), (actual, expected)
        assert m.read(ped + 0x8c0) == wait, (m.read(ped + 0x8c0), wait)

    # PSP 0892C300..0892C4C4: player and NPC, including partial blends.
    for kind, force in ((0, 8.5), (4, 4.5)):
        for active, weight, speed in ((None, 0., .1), (4, .5, .135), (4, 1., .17),
                                      (5, .5, .195), (5, 1., .22)):
            prepare(30, '...')
            m.put(ped + 0x550, 'I', kind)
            m.put(anim + 128 + 0x10, 'f', weight)
            m.call(launch, anim, ped)
            assert abs(m.read(ped + 0x144, 'f') + speed) < 1e-6
            assert abs(m.read(ped + 0x148, 'f') - force / 70) < 1e-6
    active = None

    for rate, contacts in ((15, 'CC.'), (20, 'CC.'), (30, 'C.C.C'), (60, 'C.C.C.C.C'), (30, 'CCC')):
        ms = prepare(rate, contacts)
        m.call(launch, anim, ped)
        if contacts[-1] == 'C':
            verify(0, False)  # the current collision owns the response
            m.call(react, ped, normal)
        verify(ms)
        assert m.read(ped + 0x150) == (truck if contacts[-1] == 'C' else 0)
        assert m.read(ped + 0x10c, 'f') == float(contacts[-1] == 'C')

    for contacts, fix, slope in (('...', True, -.77), ('C..', True, -.77),
                                 ('CC.', False, -.77), ('CC.', True, .77)):
        prepare(20, contacts, fix, (0., slope, .63))
        m.call(launch, anim, ped)
        verify(0, False)

    # A running start can bypass the horizontal SetMoveSpeed write.
    for vy in (-.1, -.12):
        for contacts in ('CCC', 'CC.'):
            ms = prepare(20, contacts)
            m.put(ped + 0x144, 'f', vy)
            m.call(launch, anim, ped)
            if contacts[-1] == 'C':
                m.call(react, ped, normal)
            assert abs(m.read(ped + 0x144, 'f') - (vy + 4 / 70)) < 1e-6
            assert m.read(ped + 0x8c0) == ms

    for pool in (ped_pool, car_pool):
        prepare(20, 'CC.')
        m.put(pool + 32, 'B', 8)  # generation changed before callback
        m.call(launch, anim, ped)
        verify(0, False)

    prepare(20, 'CC.')
    m.put(ped + 0x8b4, 'I', 5)  # cancelled jump, PED_WANDER_PATH
    previous = m.cpu.mem_read(ped + 0x140, 12)
    m.call(launch, anim, ped)
    assert m.cpu.mem_read(ped + 0x140, 12) == previous

    prepare(20, 'CC.')
    m.put(sym['_ZN6CTimer22m_snTimeInMillisecondsE'], 'I', 5000 + round(33 * 2.5 / 1.6683) + 68)  # one long stall
    m.call(launch, anim, ped)
    verify(0, False)

    for end in (299, 300):
        ms = prepare(20, 'CC.')
        m.put(ped + 0x8c0, 'I', end - ms)
        m.call(launch, anim, ped)
        # The 300 ms reaction would be a push, never replay it.
        verify(end if end < 300 else end - ms, end < 300)

    ms = prepare(20, 'CC.')
    m.put(ped + 0x140, 'fff', 0., -.1, 4.5 / 70)
    for _ in range(2):  # consume once, even without setting bIsInTheAir
        m.call(restore, ped)
        verify(ms)
    sample = '_ZN5revcs5trace11sampleJumpsEv'
    if sample in sym:
        # No logging while airborne, one summary after collision, no stale
        # reference when the same slot is assigned to a different ped.
        for stale in (False, True):
            prepare(30, '...')
            m.call(launch, anim, ped)
            logs.clear()
            m.call(sample)
            assert not logs
            m.put(ped + 0x1c8, 'B', 1)
            m.put(ped + 0x34, 'fff', 1., -2., -.3)
            if stale:
                m.put(ped_pool + 32, 'B', 7)
            m.call(sample)
            m.call(sample)
            assert logs == ([] if stale else [b'jump: ped=%d']), logs

    print('ARM jump: 15/20/30/60 FPS, current/missed contacts, stale handles and single impulse OK')


if __name__ == '__main__':
    check(sys.argv[1])
