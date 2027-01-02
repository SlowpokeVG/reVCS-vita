#!/usr/bin/env python3
"""Synthetic native trace v1 captures, including unequal write order and a torn tail."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

report = Path(__file__).resolve().parents[1] / 'trace_report.py'
header = (b'REVCS_TRACE 1\nversion=0.10-trace\noptions=direct:1 timing:1 city:1 overlay:1 sample:1 lazyBones:1 drawTimers:1\n'
          b'phases=Other,Game,ReplayDraw\nmetrics=lazyBones,drawTimers,glIssueUs\nrun=A\n\n')
na = 0xffffffff


def frame(us, picture, tick, duration, vblank=None):
    return struct.pack('<IQ22I', 1, us, picture, tick, duration, 9000, 2000, 3000, 99, 81, 5432, 2, 1, 8, 400, 90, 50, 30, 1,
                       vblank or picture + 19, 5000, 4500, 700, 350)


def capture(interval, test_result=None, extra=()):
    marks = [(10000, 1, 1), (130000, 2, 5), *extra]
    if test_result:
        for i, us in [(1, 9000), (2, 10000), (3, 70000), (test_result, 130000)]:
            marks.append((us, 0x80000000 + i, 1))
    # 4 pictures in 2 simulation ticks between two marks, no tick delta
    # recoverable for the interval immediately after the missing picture.
    return b''.join([
        header,
        struct.pack('<IQI', 2, 5000, 0),
        struct.pack('<IQI', 2, 20000, 1),
        struct.pack('<IQI', 2, 22000, 2),
        struct.pack('<IQI', 2, 24000, 2),
        struct.pack('<IQI', 2, 130000, 42),
        struct.pack('<IQ12I', 3, 50000, 50000, 25000, na, 8000, 2000,
                    10000, 12000, 20000, 2, 0, 0, 50000),
        struct.pack('<IQ12I', 3, 200000, 150000, 135000, 3000, 32000, 8000,
                    20000, 38000, na, 7, 1, 1, na),
        struct.pack('<IQIII', 5, 22000, 2, 55, 1500),
        struct.pack('<IQIII', 5, 200000, 4, 42, 1000),
        frame(0, 1, 0, 0),
        *(frame(n*interval, n+1, n//2, interval) for n in range(1, 5)),
        frame(200000, 7, 4, 70000),
        *(struct.pack('<IQII', 4, *mark) for mark in sorted(marks)),
    ])


def invoke(*args, ok=True):
    result = subprocess.run([sys.executable, report, *args], capture_output=True, text=True)
    assert result.returncode == (0 if ok else 2), result
    assert 'Traceback' not in result.stderr, result.stderr
    return result.stdout if ok else result.stderr


with tempfile.TemporaryDirectory() as tmp:
    folder = Path(tmp)
    a = folder / 'trace.bin'
    b = folder / 'other.bin'
    a.write_bytes(capture(25000))
    b.write_bytes(capture(20000))
    text = invoke(folder)
    for line in ('6 presents, 5 samples', 'missing pictures between records 1', 'dropped frames at last system record 1',
                 'FPS 29.41   TPS 20.00', 'game 5.00  scene 4.50  effects 0.70  link 0.35', 'p95 70.00  p99 70.00', '>50 ms 1',
                 'main 80.00  reader 2.00', 'idle2 40.00', 'audio late/blocks 1/9',
                 'peak heap KiB 50000', 'unknown #42', 'lazyBones 6  drawTimers 97', 'glIssue 2.50', 'mark 2 at 0.130 s'):
        assert line in text, text

    # HUD counters are not experiment hits or mesh timers. Keep wall time
    # raw, normalize only the phase ranking, including the all-HUD case.
    hud = folder / 'hud.bin'
    hud.write_bytes(capture(25000).replace(
        b'ReplayDraw\n', b'ReplayDraw,TraceHUD\n').replace(
        b'glIssueUs\n', b'glIssueUs,hudUs,hudPage\n').replace(
        struct.pack('<IQIII', 5, 22000, 2, 55, 1500),
        struct.pack('<IQ5I', 5, 22000, 2, 55, 1500, 87, 2)).replace(
        struct.pack('<IQIII', 5, 200000, 4, 42, 1000),
        struct.pack('<IQ5I', 5, 200000, 4, 42, 1000, 121, 2)).replace(
        struct.pack('<IQI', 2, 130000, 42), struct.pack('<IQI', 2, 130000, 3)))
    out = invoke(hud)
    assert 'TraceHUD graph: 2 draws, CPU wall us/draw avg 104.0  peak 121' in out
    assert 'excluded from ranking: 1 samples (20.00% of all)' in out
    assert '50.00%        2  ReplayDraw' in out and 'hudPage' not in out, out
    assert 'excluded from ranking: 1 samples (100.00% of all)' in invoke(hud, '--from', '0.12')

    text = invoke(a, '--between', '1', '2', '--compare', b, '--frames')
    for line in ('FPS 40.00   TPS 20.00', 'FPS 50.00   TPS 25.00',
                 'FPS +10.00  TPS +5.00', 'lazyBones 2  drawTimers 55', 'glIssue 1.50', 'p95 -5.00', 'draws/present +0.00', '66.67%', '500.00 Hz, longest gap 2.00 ms', 'ReplayDraw', 'all presents'):
        assert line in text, text
    assert 'unknown #42' not in text
    merged = folder / 'merged.bin'
    merged.write_bytes(capture(25000).replace(
        b'glIssueUs\n', b'glIssueUs,cityMerge\n').replace(
        struct.pack('<IQIII', 5, 22000, 2, 55, 1500),
        struct.pack('<IQ4I', 5, 22000, 2, 55, 1500, 12)).replace(
        struct.pack('<IQIII', 5, 200000, 4, 42, 1000),
        struct.pack('<IQ4I', 5, 200000, 4, 42, 1000, 20)))
    assert 'city draws folded per present   3.00' in invoke(merged, '--between', '1', '2')
    pipeline = folder / 'pipeline.bin'
    pipeline.write_bytes(capture(25000).replace(
        b'glIssueUs\n', b'glIssueUs,prebuiltCommands,gxmVariantHits,gxmRebuilds,cityFallbacks,cityPrepared,cityLookMiss\n').replace(
        struct.pack('<IQIII', 5, 22000, 2, 55, 1500),
        struct.pack('<IQ9I', 5, 22000, 2, 55, 1500, 120, 40, 12, 6, 97, 10)).replace(
        struct.pack('<IQIII', 5, 200000, 4, 42, 1000),
        struct.pack('<IQ9I', 5, 200000, 4, 42, 1000, *([0]*6))))
    out = invoke(pipeline, '--between', '1', '2', '--compare', a)
    assert 'strips prepared 97   setup fallbacks/present 1.50' in out, out
    assert 'City commands per present   reused 30.00   misses 2.50' in out, out
    assert 'GXM per present   variant hits 10.00   patcher requests 3.00' in out and 'cityLookMiss' not in out, out
    workers = folder / 'workers.bin'
    workers.write_bytes(capture(25000).replace(
        b'glIssueUs\n', b'glIssueUs,parallelWater,parallelCity,renderWorker,'
        b'waterJobs,waterLate,cityJobs,cityLate,waterPrepUs,cityPrepUs,renderWorkUs,renderWaitUs\n').replace(
        struct.pack('<IQIII', 5, 22000, 2, 55, 1500),
        struct.pack('<IQ14I', 5, 22000, 2, 55, 1500, 1, 2, 4, 2, 1, 2, 0, 4000, 2000, 24000, 8000)).replace(
        struct.pack('<IQIII', 5, 200000, 4, 42, 1000),
        struct.pack('<IQ14I', 5, 200000, 4, 42, 1000, *([0]*11))))
    out = invoke(workers, '--between', '1', '2')
    assert 'water visibility   jobs 2  used 1  fallback 1' in out, out
    assert 'city visibility   jobs 2  used 2  fallback 0' in out, out
    assert 'threaded presents 4   worker 6.00 ms/present   game wait 2.00 ms/present' in out, out
    assert 'renderWork 24.00' not in out and 'glIssue 1.50' in out, out
    workers.write_bytes(workers.read_bytes().replace(
        b'renderWaitUs\n', b'renderWaitUs,renderBarrierUs,renderBarriers,renderImmediateQueued,renderImmediateSync,renderPackets,renderCapacityWaits\n').replace(
        struct.pack('<IQ14I', 5, 22000, 2, 55, 1500, 1, 2, 4, 2, 1, 2, 0, 4000, 2000, 24000, 8000),
        struct.pack('<IQ20I', 5, 22000, 2, 55, 1500, 1, 2, 4, 2, 1, 2, 0, 4000, 2000, 24000, 8000, 5000, 7, 28, 3, 100, 12)).replace(
        struct.pack('<IQ14I', 5, 200000, 4, 42, 1000, *([0]*11)),
        struct.pack('<IQ20I', 5, 200000, 4, 42, 1000, *([0]*17))))
    out = invoke(workers, '--between', '1', '2')
    assert 'barrier 1.25 ms/present (7 waits)   full queue 0.75 ms/present' in out, out
    assert 'packets 25.00   full waits 3.00   barriers 1.75' in out, out
    assert 'Immediate draws   queued 28   synchronous 3' in out and 'renderImmediateQueued' not in out, out
    # The camera: a picture for each refresh, a tenth of a unit from one to the next, and once three tenths
    looks, x = b'', 0.0
    for n in range(1, 41):
        us = 90000 + n * 16683
        x += 0.3 if n == 20 else 0.1
        looks += struct.pack('<IQI10f', 8, us - 9000, n // 2, 0.5 + n % 2 / 2, x, 0, 10, 0, 1, 0, x, 5, 10)
        looks += frame(us, n, n // 2, 16683, n + 100) + struct.pack('<IQ3I', 5, us, n * 16683, us - 30000, n + 98)
    camera = folder / 'camera.bin'
    camera.write_bytes(header.replace(b'lazyBones,drawTimers,glIssueUs', b'shownUs,padUs,flip') + struct.pack('<IQI', 2, 5000, 0) + looks)
    out = invoke(camera)
    assert 'camera: 36 steps' in out and 'median / p99 / most:   way 0.0000 / 0.200 / 0.200 units   turn 0.000' in out, out
    assert any(line.split()[1:6] == ['20', '10', '0.50', '1', '0.3000'] for line in out.splitlines()), out
    assert sum(line.count('0.1000 (') for line in invoke(camera, '--camera').splitlines()) == 34

    # A series: ten ticks a window, the change costs 3 ms a tick (two pictures
    # a tick for the unlock), on a street that gets 0.1 ms slower every window.
    # The first two ticks of a window and the ones with a disc read don't count.
    names = 'base,-renderWorker,+unlock'
    series, shown, us, picture, tick = [], [], 1000, 0, 0
    for window in range(25):
        turn = 1 if window % 2 == 0 else 2 + window // 2 % 2
        for i in range(10):
            tick += 1
            wall = 40000 + 100*window + (3000 if turn == 2 else 1000 if turn == 3 else 0)
            if i < 2:
                wall += 7000
            if window in (4, 7) and i == 5:
                wall += 200000
            game, gl = (wall - 5000, 0) if turn == 2 else (wall - 10000, 12000)
            for part in range(2 if turn == 3 else 1):
                share = 2 if turn == 3 else 1
                us += wall // share
                picture += 1
                shown.append((us, picture, turn))
                series += [frame(us, picture, tick, wall // share),
                           struct.pack('<IQ7I', 5, us, 1, 0, 0, turn, game // share, gl // share, 0)]
    run = folder / 'series.bin'
    run.write_bytes(header.replace(b'glIssueUs\n', b'glIssueUs,series,gameCpuUs,renderCpuUs,renderWorker\n').replace(
        b'run=A\n', b'series=' + names.encode() + b'\n') + b''.join(series))
    out = invoke(run)
    assert '(13 windows, 2 stalled ticks left out)' in out, out
    rows = {line.split()[0]: line.split()[1:] for line in out.splitlines() if line.startswith(('    -', '    +'))}
    assert rows == {'-renderWorker': ['6', '+3.00', '+-0.00', '+8.00', '+-0.00', '-12.00', '+-0.00'],
                    '+unlock': ['6', '+1.00', '+-0.00', '+1.00', '+-0.00', '+0.00', '+-0.00']}, out
    assert out.index('-renderWorker  ') < out.index('+unlock  '), out
    assert 'CPU time per present   game thread' in out and 'series ' not in out.split('experiment hits')[1].splitlines()[0], out
    run.write_bytes(run.read_bytes().replace(b'renderCpuUs,renderWorker', b'renderCpuUs,drawCpuUs'))  # with a thread for the pictures
    out = invoke(run)
    assert 'game thread CPU       drawing CPU     GL thread CPU' in out, out
    rows = {line.split()[0]: line.split()[1:] for line in out.splitlines() if line.startswith(('    -', '    +'))}
    assert rows['-renderWorker'] == ['6', '+3.00', '+-0.00', '+8.00', '+-0.00', '+0.00', '+-0.00', '-12.00', '+-0.00'], out
    assert 'Series' not in invoke(a) and 'Card' not in out

    # The card in the same series: 8 ms of pixels a picture, 1.5 more without
    # the worker. A pass begins when the one before it ends and its vertices
    # are done. Those of the large one take 0.4 ms from its submission on, the
    # other two 0.1 and 0.7 behind them, during its pixels. The way to the
    # screen counts for itself. Every 13th picture was looked at too late, and
    # one pass found no room.
    def scene(at, kind, picture, size, draws, number, submitted, vertices, gap):
        return struct.pack('<IQ10I', 7, at, kind, picture, size, draws, number, submitted + 200, submitted, vertices, 1000, gap)

    card, number = [], 0
    for at, n, turn in shown:
        pixels, gap = 9500 if turn == 2 else 8000, 1000 if n % 13 else 5000
        card += [scene(at + 3000, 0, n, 640 << 16 | 448, 500 * n, number + 1, pixels + 900, pixels, gap),
                 scene(at + 3300, 1, n, 256 << 16 | 256, 500 * n + 480, number + 2, pixels + 1100, pixels + 200, gap),
                 scene(at + 4300, 2, n, 960 << 16 | 544, 500 * n + 481, number + 3, pixels + 2000, pixels + 500, gap)]
        number += 3 + (n == 40)
    run.write_bytes(run.read_bytes().replace(b'phases=', b'passes=World,Blur,Screen\nphases=', 1) + b''.join(card))
    out = invoke(run)
    rows = {line.split()[0]: line.split()[1:] for line in out.splitlines() if line.startswith(('    -', '    +', '    World', '    Blur', '    Screen'))}
    assert 'game thread CPU       drawing CPU     GL thread CPU              card' in out, out
    assert rows['-renderWorker'][-2:] == ['+1.50', '+-0.00'] and rows['+unlock'][-2:] == ['+8.30', '+-0.00'], out
    assert rows['World'][-2] == '0.40' and rows['Blur'] == ['1.00', '256x256', '1.0', '0.10', '0.30'] and rows['Screen'][-2:] == ['0.70', '1.00'], out
    known = [turn for at, n, turn in shown if n % 13 and n not in (1, 41)]  # no pass before them to begin after
    assert f'({len(known)} pictures)   passes {8.3 + 1.5 * known.count(2) / len(known):.2f}   to the screen, waits for it included 1.00' in out, out

    # That thread says which moment of the game each of its pictures shows: one
    # picture 12.683 ms on from the last, the next one 20.683, and the screen
    # always one blank. After three pictures drawn directly it begins anew. The
    # picture after the next three tells which blank it was: the second one
    # after its swap, which is 1 ms after a blank or 5 ms. (For the reader a
    # blank begins with the first of them: 33.4 ms and 29.4 to the screen.)
    def smooth_run(blank_of):
        smooth, moment = [], 0xffff0000
        for i in range(47):
            us = 100000 + (blank_of(i) - 2) * 50050 // 3 + (5000 if i % 5 else 1000)
            moment += (blank_of(i) - blank_of(i - 1)) * 16683 + (4000 if i % 2 else -4000)
            drawn = 20 <= i < 23
            smooth += [struct.pack('<IQI', 6, us, 2 if i % 4 else 1), frame(us, i + 1, i // 2, 16683, blank_of(i) - 2),
                       struct.pack('<IQ7I', 5, us, 1, 3000, 2000, 9000, 0 if drawn else moment & na, 0 if drawn else 47000,
                                   blank_of(i - 3) if i >= 3 else 0)]
        run.write_bytes(header.replace(b'metrics=lazyBones,drawTimers,glIssueUs\n', b'metrics=series,gameCpuUs,renderCpuUs,drawCpuUs,shownUs,padUs,flip\n')
                        + b''.join(smooth))
        return invoke(run)

    out = smooth_run(lambda i: 300 + i)
    assert ('replayed pictures 41   blanks on the screen 1: 100%   the step of the game differs from that by 4.00 ms on average, p95 4.' in out and
            'pad to swap 47.0 ms, to screen 77.1 ms' in out), out
    assert 'drawn for a refresh' not in out
    # Since 0.25 it also says for which blank a picture is drawn and how early it begins. Every tenth one is seen a blank later than that
    aimed = []
    for i in range(47):
        us = 100000 + (298 + i) * 50050 // 3 + 1000
        aimed += [struct.pack('<IQI', 6, us, 1), frame(us, i + 1, i // 2, 16683, 298 + i),
                  struct.pack('<IQ9I', 5, us, 1, 3000, 2000, 9000, 16683 * i + 1, 47000, 297 + i if i >= 3 else 0,
                              297 + i - (i % 10 == 3) if i >= 3 else 0, 27000 if i % 2 else 25000)]
    seen = header.replace(b'metrics=lazyBones,drawTimers,glIssueUs\n', b'metrics=series,gameCpuUs,renderCpuUs,drawCpuUs,shownUs,padUs,flip,meant,leadUs\n')
    run.write_bytes(seen + b''.join(aimed))
    aims = invoke(run)
    assert 'drawn for a refresh 44   begun 26.0 ms before it on average, at most 27.0   seen with another one 5 (11.36%): +1 5x' in aims, aims
    # A series that changes what is seen: half of the pictures, their steps off by 4 ms, 10 ms later
    changing, blank, moment, blanks = [], 300, 0, []
    for i in range(24 * 9):
        slow = i // 24 % 2
        blank += 1 + slow
        moment += (1 + slow) * 16683 + slow * (4000 if i % 2 else -4000)
        blanks.append(blank)
        us = 100000 + (blank - 2) * 50050 // 3 + 1000
        changing += [struct.pack('<IQI', 6, us, 1), frame(us, i + 1, i // 2, 16683, blank - 2),
                     struct.pack('<IQ9I', 5, us, 1 + slow, 3000, 2000, 9000, moment, 47000 + 10000 * slow, blanks[i - 3] if i >= 3 else 0, 0, 0)]
    run.write_bytes(seen.replace(b'run=A\n', b'series=base,-renderWorker\n') + b''.join(changing))
    both = invoke(run)
    assert 'on the screen: 59.9 pictures a second, the step of the game is off by 0.0' in both and 'from the pad to the screen 80.4 ms' in both, both
    row = [line.split() for line in both.splitlines() if line.endswith('ms to the screen')][0]
    assert row[:2] == ['-renderWorker', '4'] and row[2] == '-29.97' and row[5] in ('+3.99', '+4.00') and row[9] == '+10.00', both
    held = smooth_run(lambda i: 300 + i * 3 // 2)
    assert ('blanks on the screen 1: 51% 2: 49%   the step of the game differs from that by 4.0' in held), held
    assert 'game thread 3.00 ms   GL thread 2.00 ms   drawing thread 9.00 ms' in out, out
    assert 'sampled drawing-thread wall time' in out and '25.53%       12  Game' in out and 'main-thread' not in out, out
    assert 'replayed pictures' not in invoke(a)
    text = invoke(a, '--from', '0.05', '--to', '0.1', '--window', '0.025')
    assert text.count('presents 1, timed 1') == 2 and 'TPS 0.00' in text and 'TPS 40.00' in text
    assert 'FPS n/a   TPS n/a' in invoke(a, '--to', '0.001')
    assert 'missing manual mark' in invoke(a, '--between', '1', '9', ok=False)
    assert '--window must' in invoke(a, '--window', '0', ok=False)
    assert 'empty or reversed' in invoke(a, '--from', '2', '--to', '1', ok=False)

    assert 'incomplete test' in invoke(a, '--test', ok=False)
    a.write_bytes(capture(25000, 6))
    b.write_bytes(capture(20000, 6))
    text = invoke(a, '--test', '--compare', b)
    for line in ('test arrival at 0.009', 'test begin at 0.010', 'test blast 1 at 0.070',
                 'test end at 0.130', 'mark 2 at 0.130', 'FPS +10.00  TPS +5.00'):
        assert line in text, text
    assert 'FPS +10.00' in invoke(a, '--between', '1', '2', '--compare', b)
    assert '--test cannot' in invoke(a, '--test', '--between', '1', '2', ok=False)
    b.write_bytes(capture(25000, 7))
    assert 'test cancelled' in invoke(b, '--test', ok=False)

    for tail in [b'\x01', struct.pack('<IQ', 1, 300000) + b'\x00'*15]:
        b.write_bytes(capture(25000) + tail)
        result = subprocess.run([sys.executable, report, b], capture_output=True, text=True, check=True)
        assert 'truncated final record' in result.stderr and '6 presents' in result.stdout
    # Two cutscenes and a place of the stress test. One without an end is left out.
    begin, end, blast = 0x80000100, 0x80000200, 0x80000300
    marks = [(1000, begin, 1), (30000, end, 1), (31000, begin + 2, 2), (80000, blast, 3), (90000, blast + 1, 3),
             (130000, end + 2, 5), (150000, begin + 1, 6)]
    b.write_bytes(capture(25000, extra=marks).replace(b'run=A\n', b'scenes=INTRO,JERA1,haiti\n'))
    text = invoke(b)
    rows = [line.split() for line in text.splitlines()]
    intro = next(r for r in rows if r[:1] == ['INTRO'])
    haiti = next(r for r in rows if r[:1] == ['haiti'])
    assert intro[:4] == ['INTRO', '0.0', '0.0', '40.0'] and intro[7] == '25.0', text
    assert haiti[3] == '40.0' and haiti[-2:] == ['99', '99'], text
    assert 'JERA1' not in text and 'Cutscenes and places (2)' in text
    assert 'JERA1' in invoke(b, '--scene', 'JERA1', ok=False)
    assert 'presents 3,' in invoke(b, '--scene', 'haiti')
    b.write_bytes(header + struct.pack('<IQ', 17, 1))
    assert 'unknown trace record' in invoke(b, ok=False)
    b.write_bytes(b'REVCS_TRACE 2\n')
    assert 'version 1' in invoke(b, ok=False)

print('Trace report: frame/tick rates, gaps, phase shares, CPU counters, manual marks, test windows, A/B and truncated files OK')
