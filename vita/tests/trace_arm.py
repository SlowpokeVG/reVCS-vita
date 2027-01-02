#!/usr/bin/env python3
"""Round-trip a capture from the linked ARM recorder through the desktop reader."""
from pathlib import Path
import re
import sys
import tempfile

from unicorn.arm_const import UC_ARM_REG_R1
from render_direct_arm import Machine, hooks

vita = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(vita))  # Import the actual reader, not tests/trace_report.py.
from trace_report import Capture, COUNTERS, SAMPLE, DRAW_SAMPLE, BEGIN, END, card_pictures

TRACE = '_ZN5revcs5trace'
# The switches of the launcher are bytes in the order of the header, then the test.
SWITCHES = re.findall(r'(\w+) = (?:true|false)', (vita / 'platform/trace_menu.h').read_text()
                      .split('struct Options {', 1)[1].split('TestSetup test;', 1)[0])


def check(elf):
    m = Machine(elf)
    cpu, sym = m.cpu, m.symbols
    hook = hooks(m)
    version = (vita / 'VERSION').read_text().strip()
    folder = f'ux0:data/reVCS/logs/0008_1130-141918_{version}'
    files, data, closed = [], bytearray(), []
    epoch = 0xffff8000  # Cross the low clock word on the second frame.
    now = epoch

    def call(name, *args):
        return m.call(TRACE + name, *args)

    def clock():
        cpu.reg_write(UC_ARM_REG_R1, now >> 32)
        return now & 0xffffffff

    # Keep real newlib snprintf, strtoul, directory numbering and option formatting.
    hook('__getreent', 0, lambda: sym['_impure_data'])
    hook('sceClibMemset', 3, lambda d, v, n: cpu.mem_write(d, bytes([v & 255]) * n) or d)
    for name in ('sceClibMemcpy', 'sceClibMemmove'):
        hook(name, 3, lambda d, s, n: cpu.mem_write(d, bytes(cpu.mem_read(s, n))) or d)
    for name in ('setvbuf', 'fprintf', 'printf', 'fflush', 'fwrite', 'sceIoMkdir', 'sceIoDclose'):
        hook(name, 0, lambda: 0)
    for name, mhz in (('Arm', 444), ('Bus', 222), ('Gpu', 222), ('GpuXbar', 166)):
        hook(f'scePowerGet{name}ClockFrequency', 0, lambda mhz=mhz: mhz)
    hook('sceKernelGetThreadId', 0, lambda: 42)
    hook('sceKernelGetProcessTimeWide', 0, clock)
    hook('sceRtcGetCurrentClockLocalTime', 1, lambda p: m.put(p, '6HI', 2026, 11, 30, 14, 19, 18, 0))
    hook('sceIoDopen', 0, lambda: 17)
    children = iter([b'0007_previous', b'8ignore', b'0002_old'])

    def read_entry(fd, p):
        name = next(children, None)
        if name is None:
            return 0
        cpu.mem_write(p + 0x58, name + b'\0')  # SceIoDirent.d_name
        return 1

    def open_file(p):
        files.append(bytes(cpu.mem_read(p, 176)).split(b'\0', 1)[0].decode())
        return 9

    def write(fd, src, n):
        assert fd == 9 and not closed
        n = min(n, 113)  # Force writeAll to retry both the header and binary records.
        data.extend(cpu.mem_read(src, n))
        return n

    def all_runs(p, mode):
        assert bytes(cpu.mem_read(mode, 2)) == b'a\0'  # behind what the runs before have left
        open_file(p)
        return 0x10018000  # a FILE of zeros

    hook('sceIoDread', 2, read_entry)
    hook('fopen', 2, all_runs)
    hook('freopen', 1, open_file)
    hook('sceIoOpen', 1, open_file)
    hook('sceIoWrite', 3, write)

    def create(name, entry, priority, stack, attr, mask):
        assert mask == 0x60000 and priority == 146  # traceFlex on cores 1 + 2, before the drawing thread (150)
        sym['trace worker'] = entry
        return 22

    hook('sceKernelCreateThread', 6, create)
    hook('sceKernelStartThread', 0, lambda: 0)
    for name in ('sceKernelWaitThreadEnd', 'sceKernelDeleteThread', 'sceIoClose'):
        hook(name, 1, lambda ident: closed.append(ident))

    # Processor time by thread: the game thread is busy during its pictures, all
    # of them during the periods of the writer.
    busy = {}
    iteration = 0

    def thread_info(tid, out):
        assert m.read(out) == 0x80
        m.put(out + 96, 'Q', busy.get(tid, 0) + tid * iteration * 100)  # SceKernelThreadInfo.runClocks

    hook('sceKernelGetThreadInfo', 2, thread_info)

    args = 0x10010000
    # Enable the core switches, drawTimers, traceFlex and the draw/cache experiments.
    off = {'unlock', 'lazyBones', 'animCache', 'randomRate', 'particleRate', 'pedPush', 'aiTicks', 'softAlpha',
           'trimSprites', 'scale75', 'audioFlex', 'syncDisc', 'audioOne', 'scriptArgs'}
    assert off < set(SWITCHES) and SWITCHES[-1] == 'films'
    cpu.mem_write(args, bytes([key not in off for key in SWITCHES] + [2, 0, 0, 0, 1]))
    call('8openLogsEv')
    call('5startERKNS0_7OptionsE', args)
    assert files == ['ux0:data/reVCS/errors.txt'] + [folder + '/' + name for name in ('log.txt', 'errors.txt', 'trace.bin')], files
    assert data.endswith(b'\n\n')
    header_size = len(data)
    metrics = data.decode().split('metrics=', 1)[1].splitlines()[0].split(',')
    # The game thread and the drawing thread count for themselves
    pipeline = dict(gxmVariantHits=12, gxmRebuilds=2, cityFallbacks=3, cityPrepared=88, cityLookMiss=14)
    sides = [sym[TRACE + '4hitsE'] + 4 * side * metrics.index('directSetupUs') for side in range(2)]
    for key, n in [('cityMerge', 7), ('uniformMatrixCache', 34), ('waveNoiseCache', 1), *pipeline.items()]:
        for hits, part in zip(sides, (n // 3, n - n // 3)):
            m.put(hits + 4 * metrics.index(key), 'I', part)
    drawing = False
    hook('_ZN5revcs4draw6activeEv', 0, lambda: drawing)
    hook('_ZN5revcs4draw2idEv', 0, lambda: 43 if drawing else -1)

    def present(picture):
        gl = sym['_ZN2rw3gl35gVitaE']
        m.put(gl, '5I', 100*picture, 600*picture, 3*picture, picture, 1)
        m.put(gl + 44, 'I', 72*picture)  # sVitaCounters.direct
        busy[42] = 5000 + 1700 * picture
        busy[43] = 9000 + 600 * picture
        if drawing:
            look = args + 0x3000
            m.put(look, 'I10f', picture, 0.5, 1, 2, 3, 0, 1, 0, 4, 5, 6)
            call('5looksERKNS0_4LookE', look)
        call('9presentedEyjjjj', now & 0xffffffff, now >> 32, 2500, 32 + picture, *((31 + picture, 30 + picture) if drawing else (0, 0)))

    now += 20000
    call('4tickEv')
    call('8drawCostEjjb', 16, 25, 1)
    m.put(sym['gStops'], '4QI', 100, 200, 300, 400, 1)
    present(1)
    call('3tapEv')  # Compact to graph, never a mark.
    assert call('10hudVisibleEv')
    call('4markEv')
    call('7overlayEy', now & 0xffffffff, now >> 32)  # Whoever shows the pictures turns the page.
    call('7hudCostEj', 83)
    call('8nextTickEv')
    call('9testEventENS0_9TestEventEjj', BEGIN, 900, 30000)
    call('8nextTickEv')  # The series starts here. The test itself is no switch.
    m.put(sym['gStops'], '4QI', 310, 520, 730, 940, 6)  # These only grow, too.
    for i in range(5):
        call('10StageTimerC1ENS0_5StageE', args + 128, i)
        now += (i + 1) * 1000
        call('10StageTimerD1Ev', args + 128)
    call('5sleptEj', 501)
    call('8drawCostEjjb', 35, 77, 0)
    now += 5000
    present(2)  # interpolation, no tick
    now += 20000
    call('4tickEv')
    drawing = True
    present(3)
    call('5showsEjjj', 123456, (now - 11000) & 0xffffffff, 27000)  # Which moment of the game is shown, when the pad was read, how early the picture begins
    now += 20000
    present(4)
    call('9testEventENS0_9TestEventEjj', END, 1500, 50000)
    call('4markEv')

    # Three passes of the card, as vitaGL reports them. The card writes the
    # words below, between two looks of the writer.
    region, words, told = args + 0x1000, args + 0x2000, []
    hook('sceGxmGetNotificationRegion', 0, lambda: region)
    hook('vglSetSceneCallbacks', 2, lambda begins, ends: told.extend((begins, ends)))
    m.put(region, 'I', 77)
    m.call('_ZN5revcs6passes5startEv')
    sym['pass begins'], sym['pass ends'] = told
    timers = sym['_ZN5revcs6passes6timersE']
    scenes = []
    for i in range(3):
        now += 1000
        # Whoever draws describes the next pass: Timers::next lies behind the slots and three words
        m.put(timers + 128 * 64 + 12, '4I', (0, 5, 6)[i], 4, 640 << 16 | 448, 400 + 10 * i)
        m.call('pass begins', i)
        now += 200
        m.put(words, '4I', 0, 0, 0, 0)
        m.call('pass ends', words, words + 8)
        scenes += [(m.read(words), m.read(words + 4)), (m.read(words + 8), m.read(words + 12))]
    assert scenes == [(region + 4 + 4 * i, 1 + i // 2) for i in range(6)], scenes
    assert m.read(region) == 77 and not any(m.read(place) for place, _ in scenes)
    m.put(scenes[0][0], 'I', scenes[0][1])
    assert len(data) == header_size  # The game thread only queued records.

    # Schedule the actual writer twice. Advance virtual time at its sleep,
    # exercising mark-triggered flush, sampling and the 1 s system snapshot.
    call('12readerThreadEi', 17)
    call('11audioThreadEi', 18)
    m.put(sym[TRACE + '7currentE'], '2I', 1, 2)

    def system_info(out):
        assert m.read(out) == 0x48
        m.put(out + 4, 'I', 0x70000)
        for i in range(3):
            m.put(out + 8 + i * 16, 'Q', 1000 * (i + 1) * iteration)

    def delay(us):
        nonlocal iteration, now
        assert len(data) > header_size
        iteration += 1
        now += 1000000
        for place, value in scenes[1:]:
            m.put(place, 'I', value)
        if iteration == 2:
            m.put(sym[TRACE + '12_GLOBAL__N_1L4quitE'], 'B', 1)

    hook('sceKernelGetSystemInfo', 1, system_info)
    hook('mallinfo', 1, lambda dst: m.put(dst + 28, 'I', 1024 * 8152) or dst)
    hook('sceKernelDelayThread', 1, delay)
    m.call('trace worker', 0, 0)
    # Graph -> CPU -> GPU -> Memory -> Hot -> World -> hidden.
    for _ in range(6):
        call('3tapEv')
    assert not call('10hudVisibleEv')
    call('3tapEv')
    assert call('10hudVisibleEv')
    batch = call('7overlayEy', now & 0xffffffff, now >> 32)
    assert 10 < m.read(batch + 512 * (4*16 + 6*2)) < 100
    call('4stopEv')
    call('4stopEv')
    assert closed == [22, 22, 9] and iteration == 2

    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / 'trace.bin'
        path.write_bytes(data)
        run = Capture(path)
    assert run.header['version'] == version and run.header['commit']
    assert run.header['clocks'] == 'ARM 444, bus 222, GPU 222, GPU bus 166 MHz'
    assert len(run.header['functions'].split('|')) == len(run.phases) == 85
    assert run.header['functions'].split('|')[-6:] == [
        'PrepareDirectCity', 'FlushDirectCity', 'CalcWaves', 'Far water traversal', 'GPU submission wait', 'Wait for the next tick']
    assert run.header['functions'].split('|')[run.phases.index('Scripts')] == 'CTheScripts::Process'
    options = dict(field.split(':') for field in run.header['options'].split())
    assert options['drawTimers'] == options['traceFlex'] == options['cityMerge'] == options['skipReplaySetup'] == '1' and options['syncDisc'] == '0'
    assert options['uniformMatrixCache'] == options['waveNoiseCache'] == '1'
    assert options['parallelWater'] == options['parallelCity'] == options['renderWorker'] == '1'
    assert options['asyncSwap'] == options['asyncUploads'] == options['pacing'] == options['series'] == '1' and options['unlock'] == '0'
    assert all(options[key] == '1' for key in ('meshPassCache', 'deepQueue', 'fastBoxCull', 'waterMeshes', 'boneUploads'))
    assert all(options[key] == '1' for key in ('precompiledMaterials', 'nativeCity', 'staticUniforms',
                                               'gxmVariants', 'prebuiltCommands', 'sectorPrewarm'))
    assert not (options.keys() & pipeline.keys())
    names = run.header['series'].split(',')
    assert names[0] == 'base' and names[1:5] == ['-drawThread', '-pacing', '-steadyThirty', '-renderWorker'] and names[-3:] == ['-cityMerge', '+unlock', '-all'], names
    assert {name[1:] for name in names[1:-2]} < set(options) and 'animCache' not in run.header['series']
    assert run.header['passes'].split(',') == ['World', 'Copy', 'Mirror', 'Shrink', 'Blur', 'Effects', 'Screen', 'Rain', 'Final']
    assert [tuple(p) for p in run.passes] == [
        (1083600, 0, 4, 640 << 16 | 448, 400, 1, 1002600, 1002400, 1000000, 0, 1000000),
        (1083600, 5, 4, 640 << 16 | 448, 410, 2, 1001400, 1001200, 0, 1000000, 1000000),
        (1083600, 6, 4, 640 << 16 | 448, 420, 3, 1000200, 1000000, 0, 1000000, 1000000)], run.passes
    assert not card_pictures(run)  # a second between two looks tells nothing
    assert run.metrics[-23:] == ['waterJobs', 'waterLate', 'cityJobs', 'cityLate',
                                'waterPrepUs', 'cityPrepUs', 'renderWorkUs', 'renderWaitUs',
                                'renderBarrierUs', 'renderBarriers', 'renderImmediateQueued', 'renderImmediateSync',
                                'renderPackets', 'renderCapacityWaits', 'series', 'gameCpuUs', 'renderCpuUs',
                                'drawCpuUs', 'shownUs', 'padUs', 'flip', 'meant', 'leadUs']
    assert (options['place'], options['heading'], options['preset'], options['trigger']) == (
        'haiti', '135', 'explosion', 'frame900')
    assert [run.phases[i] for i in run.samples] == ['Game', 'Game']
    assert [run.phases[i] for i in run.draw_samples] == ['Input', 'Input']
    assert list(run.times[SAMPLE]) == list(run.times[DRAW_SAMPLE]) == [83600, 1083600]
    assert run.marks == [(20000, 1, 1), (20000, BEGIN, 1), (80000, END, 4), (80000, 2, 4)]
    first, middle, last, shown = run.frames
    assert first.picture == first.tick == first.shaders == 1 and first.frame == 0
    assert middle == (40000, 2, 1, 20000, 5000, 2500, 501, 100, 72, 600, 3, 0,
                      5, 210, 320, 430, 540, 1, 34, 1000, 2000, 3000, 4000), middle
    assert (last.tick, last.sleep, last.reads, last.disc, last.game, last.replay) == (2, 0, 0, 0, 0, 0)
    assert (shown.tick, shown.frame, shown.game, shown.replay) == (2, 20000, 0, 0)
    assert list(run.times[COUNTERS]) == [20000, 40000, 60000, 80000]
    assert [{k: v for k, v in zip(run.metrics, row) if v} for row in run.counters] == [
        dict(drawTimers=1, traceFlex=1, cityMerge=7, uniformMatrixCache=34, waveNoiseCache=1,
             directSetupUs=16, directIssueUs=25, **pipeline),
        dict(drawTimers=1, glSetupUs=35, glIssueUs=77, hudUs=83, hudPage=2, series=1, gameCpuUs=1700),
        dict(series=1, gameCpuUs=1700, flip=34, meant=33),
        dict(series=1, gameCpuUs=1700, drawCpuUs=600, shownUs=123456, padUs=31000, flip=35, meant=34, leadUs=27000)]
    assert [tuple(v)[1:] for v in run.views] == [(n, 0.5, 1, 2, 3, 0, 1, 0, 4, 5, 6) for n in (3, 4)], run.views
    assert run.system == [(1083600, 1000000, 4200, 1700, 1800, 2200, 1000, 2000, 3000, 0, 0, 0, 8152)]
    print('ARM trace to desktop reader: 4 presents, both threads, 2 ticks, button and test marks, stages, metrics, a series, overlay and CPU snapshot OK')


if __name__ == '__main__':
    check(sys.argv[1])
