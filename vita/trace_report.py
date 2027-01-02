#!/usr/bin/env python3
"""Read native reVCS Vita trace.bin captures. No SDK or game data required.

    python3 vita/trace_report.py logs/run --test --compare logs/run_b
    python3 vita/trace_report.py logs/run --from 30 --to 90 --window 10
    python3 vita/trace_report.py logs/run --between 1 2 --compare logs/run_b

A run with a series (launcher: RUN / STREET SERIES) also gets a table of what
each switch is worth. Every turned window is compared with the two around it.

Times are seconds since launch. Intervals belong to the window in which they
end. Sampled main-thread phases include waits. Kernel CPU times are independent.
"""
import argparse
from array import array
from bisect import bisect_left
from collections import Counter, namedtuple
import math
from pathlib import Path
import struct
import sys

SECOND = 1_000_000
NA = 0xffffffff
PREFIX = struct.Struct('<IQ')
BLANK = 1001 / 60  # ms between two pictures of the screen
FRAME, SAMPLE, SYSTEM, MARK, COUNTERS, DRAW_SAMPLE, PASS, VIEW = 1, 2, 3, 4, 5, 6, 7, 8
PAYLOAD = {FRAME: struct.Struct('<22I'), SAMPLE: struct.Struct('<I'),
           SYSTEM: struct.Struct('<12I'), MARK: struct.Struct('<II'),
           DRAW_SAMPLE: struct.Struct('<I'), PASS: struct.Struct('<10I'), VIEW: struct.Struct('<I10f')}
Frame = namedtuple('Frame', 'us picture tick frame replay swap sleep draws direct indices '
                            'targets shaders reads disc sound models textures mark vblank game scene effects link')
System = namedtuple('System', 'us period main reader audio trace idle0 idle1 idle2 '
                              'blocks late drops heap')
Mark = namedtuple('Mark', 'us number picture')
# One GXM scene. us: its pixels were done. began, submitted (both by the thread
# that owns GL) and vertices: so many microseconds before that.
Pass = namedtuple('Pass', 'us kind picture size draws number began submitted vertices verticesGap pixelsGap')
# Since 0.52: from where the picture of the next Frame is drawn. part: of the way from the tick before
View = namedtuple('View', 'us tick part x y z ax ay az px py pz')
# Same Mark payload as v1 touch records. The high bit reserves an independent
# sequence, so M1/M2 remain comparable to runs without a test preset.
ARRIVAL, BEGIN, BLAST1, BLAST2, BLAST3, END, CANCEL = range(0x80000001, 0x80000008)
TEST_EVENTS = {ARRIVAL: 'arrival', BEGIN: 'begin', BLAST1: 'blast 1', BLAST2: 'blast 2',
               BLAST3: 'blast 3', END: 'end', CANCEL: 'cancelled'}
SCENE_BEGIN, SCENE_END, BLASTS = 0x80000100, 0x80000200, 0x80000300  # since 0.28, plus a number


def read_header(f):
    if f.readline(64) != b'REVCS_TRACE 1\n':
        raise ValueError('expected a reVCS Vita trace, version 1')
    fields = {}
    for _ in range(64):
        line = f.readline(8192)
        if line == b'\n':
            if 'phases' not in fields:
                raise ValueError('missing phase dictionary')
            return fields
        if b'=' not in line or not line.endswith(b'\n'):
            break
        key, value = line[:-1].decode('ascii').split('=', 1)
        fields[key] = value
    raise ValueError('invalid or incomplete trace header')


class Capture:
    def __init__(self, path):
        self.path = path / 'trace.bin' if path.is_dir() else path
        # The writer drains each stream separately. Only timestamps of the
        # same kind are ordered. Keep the high-rate sample stream compact.
        self.times = {k: array('Q') for k in (*PAYLOAD, COUNTERS)}
        self.counters = []
        self.frames, self.samples, self.system, self.marks = [], array('I'), [], []
        self.draw_samples = array('I')  # the thread that draws the ticks, since 0.23
        self.passes = []  # what the card worked on, since 0.24
        self.views = []
        with self.path.open('rb') as f:
            self.header = read_header(f)
            self.phases = self.header['phases'].split(',')
            self.metrics = self.header.get('metrics', '').split(',')
            records = dict(PAYLOAD)
            if self.metrics[0]:
                records[COUNTERS] = struct.Struct(f'<{len(self.metrics)}I')
            while True:
                raw = f.read(PREFIX.size)
                if not raw:
                    return
                if len(raw) != PREFIX.size:
                    break
                kind, us = PREFIX.unpack(raw)
                if kind not in records:
                    raise ValueError(f'unknown trace record {kind} at byte {f.tell() - PREFIX.size}')
                payload = records[kind]
                raw = f.read(payload.size)
                if len(raw) != payload.size:
                    break
                times = self.times[kind]
                if times and us < times[-1]:
                    raise ValueError(f'out-of-order timestamps in stream {kind}')
                times.append(us)
                fields = payload.unpack(raw)
                if kind == FRAME:
                    self.frames.append(Frame(us, *fields))
                elif kind == SAMPLE:
                    self.samples.append(fields[0])
                elif kind == DRAW_SAMPLE:
                    self.draw_samples.append(fields[0])
                elif kind == PASS:
                    self.passes.append(Pass(us, *fields))
                elif kind == VIEW:
                    self.views.append(View(us, *fields))
                elif kind == SYSTEM:
                    self.system.append(System(us, *fields))
                elif kind == COUNTERS:
                    self.counters.append(fields)
                else:
                    self.marks.append(Mark(us, *fields))
        print(f'warning: {self.path}: ignored truncated final record', file=sys.stderr)

    def describe(self, label):
        print(f'{label}  {self.path}')
        for key, value in self.header.items():
            if key not in ('phases', 'passes', 'metrics', 'functions', 'series', 'scenes'):
                print(f'  {key}  {value}')
        drops = self.system[-1].drops if self.system else 'n/a'
        gaps = sum((b.picture - a.picture - 1) & NA for a, b in zip(self.frames, self.frames[1:]))
        print(f'  {len(self.frames)} presents, {len(self.samples)} samples, '
              f'{len(self.system)} system periods, missing pictures between records {gaps}, '
              f'dropped frames at last system record {drops}')
        for mark in self.marks:
            if mark.number >= SCENE_BEGIN:
                continue
            label = 'test ' + TEST_EVENTS[mark.number] if mark.number in TEST_EVENTS else f'mark {mark.number}'
            print(f'  {label} at {mark.us/SECOND:.3f} s, last picture {mark.picture}')
        for line in refused_programs(self.path):
            print(f'  AT THE START: {line}')

    def windows(self, args):
        start, stop = args.start, args.stop
        if args.test:
            events = {m.number: m.us for m in self.marks}
            if CANCEL in events:
                raise ValueError(f'{self.path}: test cancelled, see log.txt')
            if not (BEGIN in events and END in events):
                raise ValueError(f'{self.path}: incomplete test, expected begin and end events')
            start, stop = events[BEGIN], events[END]
        elif args.between:
            marks = {m.number: m.us for m in self.marks}
            for n in args.between:
                if n not in marks:
                    raise ValueError(f'{self.path}: missing manual mark {n}')
            start, stop = (marks[n] for n in args.between)
        elif args.scene:
            found = [(a, b) for name, a, b in scenes(self, 0, math.inf) if name.upper() == args.scene.upper()]
            if not found:
                raise ValueError(f'{self.path}: no cutscene or place {args.scene} in this run')
            start, stop = found[0]
        end = max((t[-1] + 1 for t in self.times.values() if t), default=0)
        if start >= end or (stop is not None and stop <= start):
            raise ValueError(f'{self.path}: empty or reversed time range')
        stop = min(stop, end) if stop is not None else end
        # Skip empty windows, even across a long suspension of the console.
        width = args.window or stop - start
        indexes = {(us - start) // width for times in self.times.values()
                   for us in times if start <= us < stop}
        if not indexes:
            raise ValueError(f'{self.path}: no records in this range')
        return {i: (start + i*width, min(start + (i+1)*width, stop)) for i in indexes}

    def bounds(self, kind, start, stop):
        times = self.times[kind]
        return bisect_left(times, start), bisect_left(times, stop)


def ratio(a, b, scale=1):
    return scale * a / b if b else None


def value(number):
    return 'n/a' if number is None else f'{number:.2f}'


def system_report(rows):
    if not rows:
        return
    # A missing counter must also remove its period from the denominator.
    def usage(name):
        valid = [(getattr(s, name), s.period) for s in rows
                 if getattr(s, name) != NA and s.period]
        return value(ratio(sum(v for v, _ in valid), sum(p for _, p in valid), 100))
    print('  CPU % of one core   ' + '  '.join(f'{k} {usage(k)}' for k in System._fields[2:9]))
    peak = max((s.heap for s in rows if s.heap != NA), default=None)
    print(f'  audio late/blocks {sum(s.late for s in rows)}/{sum(s.blocks for s in rows)}'
          f'   peak heap KiB {peak if peak is not None else "n/a"}')


def frame_report(run, first, last, verbose):
    rows = run.frames[first:last]
    # A present can be interpolated. Only consecutive picture IDs provide
    # an unambiguous simulation-tick delta for one measured interval.
    measured = [f for f in rows if f.frame]
    durations = sorted(f.frame for f in measured)
    ticks = elapsed = 0
    for i in range(max(first, 1), last):
        prev, cur = run.frames[i-1], run.frames[i]
        if cur.frame and ((cur.picture - prev.picture) & NA) == 1:
            ticks += (cur.tick - prev.tick) & NA
            elapsed += cur.frame
    stats = {'FPS': ratio(len(durations), sum(durations), SECOND),
             'TPS': ratio(ticks, elapsed, SECOND)}
    print(f'  presents {len(rows)}, timed {len(durations)}   '
          f'FPS {value(stats["FPS"])}   TPS {value(stats["TPS"])}')
    if durations:
        # Nearest-rank percentiles, including stalls.
        for p in (50, 95, 99, 100):
            stats[f'p{p}'] = durations[(len(durations)*p - 1)//100] / 1000
        print('  frame ms   ' + '  '.join(f'{k} {v:.2f}' for k, v in stats.items() if k.startswith('p'))
              + f'   >50 ms {sum(t > 50000 for t in durations)}')
        print('  mean ms per present   ' + '  '.join(
            f'{key} {sum(getattr(f, key) for f in measured)/len(measured)/1000:.2f}'
            for key in ('game', 'scene', 'effects', 'link', 'replay', 'swap', 'sleep', 'disc', 'sound', 'models', 'textures')))
        means = {key: sum(getattr(f, key) for f in measured) / len(measured)
                 for key in ('draws', 'direct', 'indices', 'targets', 'reads')}
        print('  mean per present   ' + '  '.join(f'{key} {avg:.1f}' for key, avg in means.items())
              + f'   new shaders (total) {sum(f.shaders for f in measured)}')
        if means['draws'] > 100 and means['direct'] < 0.7 * means['draws'] and 'direct:1' in run.header.get('options', '').split():
            print(f'  WARNING   {means["direct"] / means["draws"]:.0%} of the draws go the short way, nine of ten should: who has taken the vertex layout of the programs? '
                  '(DirectLayout in gl3_vita.cpp, and errors.txt)')
        stats['draws/present'] = means['draws']
    if rows and (durations or verbose):
        print('  ' + ('all' if verbose else 'slowest') + ' presents (times in ms)')
        print('  sec pic tick mark vblank frame game scene effects link replay swap sleep draws direct indices targets '
              'shaders reads disc sound models textures')
        for f in rows if verbose else sorted(measured, key=lambda r: -r.frame)[:5]:
            print(f'  {f.us/SECOND:.3f}', f.picture, f.tick, f.mark, f.vblank,
                  *(f'{v/1000:.2f}' for v in (f.frame, f.game, f.scene, f.effects, f.link, f.replay, f.swap, f.sleep)),
                  f.draws, f.direct, f.indices, f.targets, f.shaders, f.reads,
                  *(f'{v/1000:.2f}' for v in (f.disc, f.sound, f.models, f.textures)))
    return stats


FLIP_BACK = 3   # a record tells which blank showed the picture that many before it


Seen = namedtuple('Seen', 'picture moment blank swap screen lead late')


def seen_pictures(run, first, last):
    """The replayed pictures: which moment of the game each of them shows (ms), the refresh of the screen that it was seen from, how old the pad was
    when it was ready and when it was seen (ms). Since 0.25 also: how long before its refresh it began (ms), and how many refreshes late it was"""
    if 'flip' not in run.metrics:
        return []
    shown, pad, flip = (run.metrics.index(key) for key in ('shownUs', 'padUs', 'flip'))
    meant, lead = (run.metrics.index(key) if key in run.metrics else None for key in ('meant', 'leadUs'))
    a, b = run.bounds(COUNTERS, run.frames[first].us, math.inf)
    counters = dict(zip(run.times[COUNTERS][a:b], run.counters[a:b]))
    later = {(f.picture - FLIP_BACK) & NA: counters[f.us] for f in run.frames[first:last + FLIP_BACK] if f.us in counters}
    frames = run.frames[first:last]
    # No record is written before the blank that it names begins, and many are right after it
    zeros = [f.us - f.vblank * BLANK * 1000 for f in frames]
    pictures = []
    for at, f in enumerate(frames):
        row, then = counters.get(f.us), later.get(f.picture)
        if row is None or not row[pad] or then is None or not then[flip]:
            continue
        begins = min(zeros[max(at - 100, 0):at + 100])
        aimed = meant is not None and then[meant]
        pictures.append(Seen(f.picture, row[shown] / 1000, then[flip], row[pad] / 1000,
                             (begins + then[flip] * BLANK * 1000 - f.us + row[pad]) / 1000,
                             row[lead] / 1000 if aimed else None, then[flip] - then[meant] if aimed else None))
    return pictures


def even_steps(pictures):
    """Between two pictures: for how many refreshes was the first one seen, and by how many ms is the step of the game off from that"""
    steps = []
    for one, two in zip(pictures, pictures[1:]):
        if ((two.picture - one.picture) & NA) == 1:
            moved = (two.moment - one.moment + (1 << 31) / 1000) % ((1 << 32) / 1000) - (1 << 31) / 1000
            steps.append((moved, two.blank - one.blank))
    if not steps or not sum(n for _, n in steps):
        return []
    speed = sum(m for m, _ in steps) / sum(n * BLANK for _, n in steps)
    return [(n, abs(m - n * BLANK * speed)) for m, n in steps]


def camera_moves(run, first, last):
    """For each picture that follows another one: for how many refreshes that was seen, and how far the camera went from it to this one in one refresh:
    along the way, in degrees, and how much farther from the player. None of them: a cut"""
    seen = {p.picture: p.blank for p in seen_pictures(run, first, last)}
    drawn, v = [], 0
    for frame in run.frames[first:last]:
        while v < len(run.views) and run.views[v].us <= frame.us:
            v += 1
        if v and frame.picture in seen and (not drawn or drawn[-1][1] is not run.views[v - 1]):
            drawn.append((frame, run.views[v - 1], seen[frame.picture]))
    moves = []
    for (f, a, shown), (g, b, then) in zip(drawn, drawn[1:]):
        if (g.picture - f.picture) & NA != 1 or then <= shown:
            continue
        way = math.dist((a.x, a.y, a.z), (b.x, b.y, b.z))
        turn = math.degrees(math.acos(max(-1.0, min(1.0, a.ax * b.ax + a.ay * b.ay + a.az * b.az))))
        off = math.dist((b.x, b.y, b.z), (b.px, b.py, b.pz)) - math.dist((a.x, a.y, a.z), (a.px, a.py, a.pz))
        if way < 5 and turn < 20:
            n = then - shown
            moves.append((g, b, n, way / n, turn / n, off / n))
    return moves


def camera_report(run, first, last, full):
    """Where the camera does not move as it did in the refreshes before: a jerk that the times of the pictures do not show"""
    moves = camera_moves(run, first, last)
    if len(moves) < 3:
        return
    jerks = []
    for (_, _, _, way, turn, off), (g, b, n, way2, turn2, off2) in zip(moves, moves[1:]):
        jerks.append((abs(way2 - way), abs(turn2 - turn), abs(off2 - off), g, b, n, way2, turn2))
    half = sorted(j[0] for j in jerks), sorted(j[1] for j in jerks), sorted(j[2] for j in jerks)
    at = lambda values, part: values[min(len(values) - 1, int(len(values) * part))]
    print(f'  camera: {len(moves)} steps   change from one refresh to the next, median / p99 / most:   way {at(half[0], .5):.4f} / {at(half[0], .99):.3f} / {half[0][-1]:.3f} units   '
          f'turn {at(half[1], .5):.3f} / {at(half[1], .99):.2f} / {half[1][-1]:.2f} degrees   distance to the player {at(half[2], .5):.4f} / {at(half[2], .99):.3f} / {half[2][-1]:.3f}')
    worst = jerks if full else sorted(sorted(jerks, key=lambda j: -(j[0] / max(at(half[0], .99), .01) + j[1] / max(at(half[1], .99), .05)))[:12], key=lambda j: j[3].us)
    print('    sec      picture  tick  part  refreshes    way  (change)   turn  (change)  distance (change)')
    for way, turn, off, g, b, n, now, turned in worst:
        print(f'    {g.us / SECOND:8.3f} {g.picture:8d} {b.tick:5d}  {b.part:.2f}  {n:5d}   {now:8.4f} ({way:.4f})  {turned:6.3f} ({turn:.3f})  ({off:.4f})')


def smooth_report(run, first, last, stats):
    """With more pictures than ticks: does the game move on by as much as the screen does, and how old is what it shows?"""
    pictures = seen_pictures(run, first, last)
    steps = even_steps(pictures)
    if not steps:
        return
    off = sorted(ms for _, ms in steps)
    held = Counter(min(n, 4) for n, _ in steps)
    stats['uneven ms'] = sum(off) / len(off)
    stats['pad ms'] = sum(p.screen for p in pictures) / len(pictures)
    print(f'  replayed pictures {len(pictures)}   blanks on the screen '
          + ' '.join(f'{n}{"+" if n == 4 else ""}: {100 * held[n] / len(steps):.0f}%' for n in sorted(held))
          + f'   the step of the game differs from that by {stats["uneven ms"]:.2f} ms on average, p95 {off[(len(off)*95 - 1)//100]:.2f}'
          f'   pad to swap {sum(p.swap for p in pictures) / len(pictures):.1f} ms, to screen {stats["pad ms"]:.1f} ms')
    aimed = [p for p in pictures if p.lead is not None]
    if aimed:
        missed = Counter(p.late for p in aimed if p.late)
        stats['late %'] = 100 * sum(missed.values()) / len(aimed)
        print(f'  drawn for a refresh {len(aimed)}   begun {sum(p.lead for p in aimed) / len(aimed):.1f} ms before it on average, '
              f'at most {max(p.lead for p in aimed):.1f}   seen with another one {sum(missed.values())} ({stats["late %"]:.2f}%)'
              + (f': {", ".join(f"{n:+d} {k}x" for n, k in sorted(missed.items()))}' if missed else ''))


SCREEN = 'Screen', 'Final'   # the copy of the finished picture, and since 0.31 the pass of the effects where it goes to the screen itself
INEXACT = 4000  # the writer looks at the card about every 1000 us. A picture with a longer pause in it is left out
Work = namedtuple('Work', 'name size draws pixels idle vertices')


def card_pictures(run):
    """Of each picture: when the card was done with it, and the time that each pass took.

    The card draws the pixels of one pass after the other, and those of a pass
    not before all its vertices are done. So its pixels began when both were:
    the pixels of the pass before, its own vertices. The vertices of a pass can
    be worked on during the pixels of the one before it."""
    if not hasattr(run, 'card'):
        names = run.header.get('passes', '').split(',')
        run.card, rows, before = {}, [], None
        for at, now in enumerate(run.passes):
            after = run.passes[at + 1] if at + 1 < len(run.passes) else None
            if before and now.number == before.number + 1 and rows is not None:
                ready = now.us - now.vertices
                begin = max(before.us, ready)
                # Seen at a look: on average half a pause after it happened. That matters only beside a time that is exact
                vertices = ready - now.verticesGap / 2 - max(before.us - before.vertices - before.verticesGap / 2, now.us - now.submitted)
                draws = after.draws - now.draws if after and after.number == now.number + 1 else None
                name = names[now.kind] if now.kind < len(names) else f'#{now.kind}'
                if max(now.pixelsGap, now.verticesGap) > INEXACT:
                    rows = None
                else:
                    rows.append(Work(name, now.size, draws, (now.us - begin) / 1000, (begin - before.us) / 1000, vertices / 1000))
            else:
                rows = None
            if after is None or after.picture != now.picture:
                if rows:
                    run.card[now.picture] = now.us, rows
                rows = []
            before = now
    return run.card


def card_report(run, start, stop, stats):
    pictures = {n: rows for n, (us, rows) in card_pictures(run).items() if start <= us < stop}
    if not pictures:
        return
    # What the pass to the screen waits for is the display: it cannot be told from its work
    screen = lambda row: row.name in SCREEN
    count = len(pictures)
    work = sum(r.pixels for rows in pictures.values() for r in rows if not screen(r)) / count
    idle = sum(r.idle for rows in pictures.values() for r in rows) / count
    last = sum(r.pixels for rows in pictures.values() for r in rows if screen(r)) / count
    stats['card/present'] = work
    print(f'  Card, ms per picture ({count} pictures)   passes {work:.2f}   to the screen, waits for it included {last:.2f}'
          f'   nothing to draw yet {idle:.2f}')
    # The last pass is work too, and only its wait for the display is not. A picture over a refresh all the same is one that the card alone makes late
    whole = sorted(sum(r.pixels for r in rows) for rows in pictures.values())
    print('    all passes   ' + '   '.join(f'p{p} {whole[min(count - 1, count * p // 100)]:.1f}' for p in (50, 90, 99))
          + f'   longer than a refresh {sum(w > 1000 / 59.94 for w in whole) / count:.0%}')
    kinds = {}
    for rows in pictures.values():
        for r in rows:
            kinds.setdefault(r.name, []).append(r)
    print(f'    {"pass":<10}{"passes":>7}{"size":>10}{"draws":>8}{"vertices":>10}{"pixels":>8}')
    for name, rows in sorted(kinds.items(), key=lambda item: -sum(r.pixels for r in item[1])):
        size = Counter(r.size for r in rows).most_common(1)[0][0]
        print(f'    {name:<10}{len(rows)/count:7.2f}{f"{size >> 16}x{size & 0xffff}":>10}{sum(r.draws or 0 for r in rows)/count:8.1f}'
              f'{sum(r.vertices for r in rows)/count:10.2f}{sum(r.pixels for r in rows)/count:8.2f}')


def scenes(run, start, stop):
    """The cutscenes in this range: name, begin, end"""
    names, begun, found = run.header.get('scenes', '').split(','), None, []
    for mark in run.marks:
        if SCENE_BEGIN <= mark.number < SCENE_END:
            begun = mark
        elif SCENE_END <= mark.number < BLASTS and begun and mark.number - SCENE_END == begun.number - SCENE_BEGIN:
            if start <= begun.us and mark.us <= stop:
                number = begun.number - SCENE_BEGIN
                found.append((names[number] if number < len(names) else f'#{number}', begun.us, mark.us))
            begun = None
    return found


def scene_report(run, start, stop):
    rows = scenes(run, start, stop)
    if not rows:
        return
    card = card_pictures(run)
    print(f'  Cutscenes and places ({len(rows)})   ms: length of a picture, card: its work for a picture, game and drawing: CPU per picture')
    print(f'    {"scene":<10}{"at s":>8}{"seconds":>9}{"FPS":>7}{"p50":>7}{"p95":>7}{"p99":>7}{"longest":>9}{">50 ms":>8}{"card":>7}{"game":>7}{"drawing":>9}{"draws":>7}{"most":>6}')
    clocks = [run.metrics.index(key) if key in run.metrics else None for key in ('gameCpuUs', 'drawCpuUs')]
    for name, begin, end in rows:
        frames = run.frames[slice(*run.bounds(FRAME, begin, end))]
        times = sorted(f.frame / 1000 for f in frames if f.frame)
        if not times:
            continue
        work = [sum(r.pixels for r in card[f.picture][1] if r.name not in SCREEN) for f in frames if f.picture in card]
        counters = run.counters[slice(*run.bounds(COUNTERS, begin, end))]
        cpu = [sum(row[c] for row in counters) / len(frames) / 1000 if c is not None else None for c in clocks]
        rank = lambda p: times[(len(times) * p - 1) // 100]
        print(f'    {name:<10}{begin/SECOND:8.1f}{(end-begin)/SECOND:9.1f}{1000*len(times)/sum(times):7.1f}{rank(50):7.1f}{rank(95):7.1f}{rank(99):7.1f}'
              f'{times[-1]:9.1f}{sum(t > 50 for t in times):8}{value(sum(work)/len(work) if work else None):>7}{value(cpu[0]):>7}{value(cpu[1]):>9}'
              f'{sum(f.draws for f in frames)/len(frames):7.0f}{max(f.draws for f in frames):6}')


SETTLE = 2      # ticks at the start of a window that still carry the one before
STALL = 2.5     # a tick that took this many medians was a disc read or the like


def series_report(run, start, stop):
    names = run.header.get('series', '').split(',')
    if not names[0] or 'series' not in run.metrics:
        return
    threads = [(key, name) for key, name in (('gameCpuUs', 'game thread'), ('drawCpuUs', 'drawing'), ('renderCpuUs', 'GL thread'))
               if key in run.metrics]
    which, *clocks = (run.metrics.index(key) for key in ('series', *(key for key, _ in threads)))
    card = {n: sum(r.pixels for r in rows if r.name not in SCREEN) for n, (us, rows) in card_pictures(run).items()}
    first, last = run.bounds(FRAME, start, stop)
    a, b = run.bounds(COUNTERS, start, stop)
    counters = dict(zip(run.times[COUNTERS][a:b], run.counters[a:b]))
    # A tick has one picture when drawn directly and any number when replayed.
    # So everything is per tick, whatever the window does with the frame rate.
    windows, pictures = [], {}
    for f in run.frames[first:last]:
        row = counters.get(f.us)
        pictures.setdefault(f.tick, []).append(f)
        turn = row[which] if row else 0
        if not windows or windows[-1][0] != turn:
            windows.append((turn, {}))
        tick = windows[-1][1].setdefault(f.tick, [0] * (1 + len(clocks) + bool(card)))
        for i, us in enumerate((f.frame, *(row[c] if row else 0 for c in clocks))):
            tick[i] += us / 1000
        if card:
            tick[-1] += card.get(f.picture, math.nan)
    settled = [(turn, list(ticks.values())[SETTLE:]) for turn, ticks in windows]
    times = sorted(t[0] for turn, ticks in settled if turn for t in ticks)
    if not times:
        return
    limit = STALL * times[len(times) // 2]
    stalls = sum(t > limit for t in times)
    means = []
    for turn, ticks in settled:
        good = [t for t in ticks if t[0] <= limit]
        # The time of the card is not known for every picture
        known = [[v for v in column if v == v] for column in zip(*good)]
        means.append((turn, [sum(column) / len(column) if column else math.nan for column in known] if len(good) >= 3 else None))
    changes = {}
    for before, (turn, mean), after in zip(means, means[1:], means[2:]):
        if turn > 1 and before[0] == after[0] == 1 and mean and before[1] and after[1]:
            changes.setdefault(turn, []).append([m - (p + n) / 2 for m, p, n in zip(mean, before[1], after[1])])
    base = [mean for turn, mean in means if turn == 1 and mean]

    def average(values):
        known = [v for v in values if v == v]
        return sum(known) / len(known) if known else math.nan
    columns = [name for _, name in threads] + ['card'] * bool(card)
    print('  Series   as chosen in the menu: ' + '   '.join(
        f'{name} {average([m[i] for m in base]):.2f} ms' for i, name in
        enumerate(('tick', *columns))) + f'   ({len(base)} windows, {stalls} stalled ticks left out)')
    print('    ms per tick more (+) or less (-) with this change, +- standard error')
    print(f'    {"change":<24}{"windows":>7}{"tick":>16}' + ''.join(
        f'{name if name == "card" else name + " CPU":>18}' for name in columns))

    def cell(values):
        values = [v for v in values if v == v]
        if not values:
            return 'n/a'
        mean = sum(values) / len(values)
        if len(values) < 2:
            return f'{mean:+.2f}        '
        error = math.sqrt(sum((v - mean) ** 2 for v in values) / (len(values) - 1) / len(values))
        return f'{mean:+.2f} +-{error:.2f}'
    for turn, rows in sorted(changes.items(), key=lambda item: -sum(r[0] for r in item[1]) / len(item[1])):
        name = names[turn - 1] if turn <= len(names) else f'unknown #{turn}'
        tick, *others = (cell(column) for column in zip(*rows))
        print(f'    {name:<24}{len(rows):>7}{tick:>16}' + ''.join(f'{text:>18}' for text in others))
    # What is seen of that: only the changes that can be told from chance
    seen = {p.picture: p for p in seen_pictures(run, first, last)}
    views = []
    for turn, ticks in windows:
        frames = [f for tick in list(ticks)[SETTLE:] for f in pictures[tick]]
        replayed = [seen[f.picture] for f in frames if f.picture in seen]
        steps = even_steps(replayed)
        views.append((turn, [len(steps) * 1000 / (sum(n for n, _ in steps) * BLANK), sum(ms for _, ms in steps) / len(steps),
                             sum(p.screen for p in replayed) / len(replayed)] if len(steps) >= 6 else None))
    changes = {}
    for before, (turn, view), after in zip(views, views[1:], views[2:]):
        if turn > 1 and before[0] == after[0] == 1 and view and before[1] and after[1]:
            changes.setdefault(turn, []).append([m - (p + n) / 2 for m, p, n in zip(view, before[1], after[1])])
    base = [view for turn, view in views if turn == 1 and view]
    if not base or not changes:
        return

    def sure(column):
        mean = sum(column) / len(column)
        return len(column) > 1 and abs(mean) > 3 * math.sqrt(sum((v - mean) ** 2 for v in column) / (len(column) - 1) / len(column))
    print('    on the screen: {:.1f} pictures a second, the step of the game is off by {:.2f} ms, from the pad to the screen {:.1f} ms'.format(
        *(sum(column) / len(column) for column in zip(*base))))
    for turn, rows in sorted(changes.items(), key=lambda item: sum(r[0] for r in item[1]) / len(item[1])):
        if any(sure(column) for column in zip(*rows)):
            name = names[turn - 1] if turn <= len(names) else f'unknown #{turn}'
            rate, step, pad = (cell(column) for column in zip(*rows))
            print(f'    {name:<24}{len(rows):>7}{rate:>16} pictures{step:>16} ms off{pad:>16} ms to the screen')


def phase_report(run, kind, samples, start, stop, title):
    i, j = run.bounds(kind, start, stop)
    if i == j:
        return
    times = run.times[kind]
    rate = ratio(j-i-1, times[j-1] - times[i], SECOND)
    gap = max((times[k] - times[k-1] for k in range(i+1, j)), default=0)
    print(f'  sampled {title} wall time including waits ({j-i} samples, '
          f'{value(rate)} Hz, longest gap {gap/1000:.2f} ms)')
    counts = Counter(samples[i:j])
    overhead = counts.pop(run.phases.index('TraceHUD'), 0) if 'TraceHUD' in run.phases else 0
    if overhead:
        print(f'    TraceHUD excluded from ranking: {overhead} samples ({100*overhead/(j-i):.2f}% of all)')
    functions = run.header.get('functions', '').split('|')
    for phase, count in counts.most_common():
        name = run.phases[phase] if phase < len(run.phases) else f'unknown #{phase}'
        if phase < len(functions) and functions[phase] and functions[phase] != name:
            name += '  /  ' + functions[phase]
        print(f'    {100*count/(j-i-overhead):6.2f}%  {count:7d}  {name}')


def report(run, label, start, stop, verbose, camera=False):
    print(f'\n{label}  [{start/SECOND:.6f}, {stop/SECOND:.6f}) s')
    first, last = run.bounds(FRAME, start, stop)
    stats = frame_report(run, first, last, verbose)
    smooth_report(run, first, last, stats)
    camera_report(run, first, last, camera)
    card_report(run, start, stop, stats)
    series_report(run, start, stop)
    scene_report(run, start, stop)
    system_report(run.system[slice(*run.bounds(SYSTEM, start, stop))])
    if run.metrics[0]:
        a, b = run.bounds(COUNTERS, start, stop)
        enabled = set(run.header.get('options', '').split())
        totals = dict.fromkeys(run.metrics, 0)
        for row in run.counters[a:b]:
            for name, n in zip(run.metrics, row):
                totals[name] += n
        worker_counts = ('waterJobs', 'waterLate', 'cityJobs', 'cityLate',
                         'renderBarriers', 'renderImmediateQueued', 'renderImmediateSync',
                         'renderPackets', 'renderCapacityWaits')
        pipeline_counts = ('backgroundPrep', 'sectorWaits', 'cityPrepared', 'cityFallbacks', 'cityLookMiss', 'gxmVariantHits', 'gxmRebuilds')
        counts = [f'{k} {v}' for k, v in totals.items()
                  if k not in ('hudPage', 'series', *worker_counts, *pipeline_counts) and not k.endswith('Us')
                  and (v or k + ':1' in enabled)]
        if counts:
            print('  experiment hits   ' + '  '.join(counts))
        if 'gameCpuUs' in totals and first < last:
            for key, name in (('gameCpuUs', 'gameCpu'), ('renderCpuUs', 'glCpu'), ('drawCpuUs', 'drawCpu')):
                if key in totals:
                    stats[name + '/present'] = totals[key] / (last - first) / 1000
            print(f'  CPU time per present   game thread {stats["gameCpu/present"]:.2f} ms'
                  f'   GL thread {stats["glCpu/present"]:.2f} ms'
                  + (f'   drawing thread {stats["drawCpu/present"]:.2f} ms' if totals.get('drawCpuUs') else ''))
        if 'cityMerge' in totals and first < last:
            stats['cityMerge/present'] = totals['cityMerge'] / (last - first)
            print(f'  city draws folded per present   {stats["cityMerge/present"]:.2f}')
        if totals.get('backgroundPrep') or totals.get('sectorWaits'):
            print(f'  Sectors in background   models and textures made {totals["backgroundPrep"]}'
                  f'   ticks a change waited {totals["sectorWaits"]}')
        if 'cityPrepared' in totals and first < last:
            # Preparation runs at model load, often before the marked test.
            # Ratios for actual draw work use presents in this window.
            frames = last - first
            for key in ('cityFallbacks', 'prebuiltCommands', 'cityLookMiss', 'gxmVariantHits', 'gxmRebuilds'):
                stats[key + '/present'] = totals[key] / frames
            print(f'  City materials   strips prepared {totals["cityPrepared"]}'
                  f'   setup fallbacks/present {stats["cityFallbacks/present"]:.2f}')
            print(f'  City commands per present   reused {stats["prebuiltCommands/present"]:.2f}'
                  f'   misses {stats["cityLookMiss/present"]:.2f}')
            print(f'  GXM per present   variant hits {stats["gxmVariantHits/present"]:.2f}'
                  f'   patcher requests {stats["gxmRebuilds/present"]:.2f}')
        if totals.get('drawTimers'):
            print('  mesh submission totals (ms)   ' + '  '.join(
                f'{k[:-2]} {totals.get(k, 0)/1000:.2f}' for k in
                ('directSetupUs', 'directIssueUs', 'glSetupUs', 'glIssueUs')))
        if 'waterJobs' in totals and first < last:
            for prefix, option in [('water', 'parallelWater'), ('city', 'parallelCity')]:
                jobs, late = (totals[prefix + key] for key in ('Jobs', 'Late'))
                if jobs or late or option + ':1' in enabled:
                    print(f'  {prefix} visibility   jobs {jobs}  used {totals[option]}  fallback {late}'
                          f'   worker {totals[prefix + "PrepUs"]/(last-first)/1000:.2f} ms/present')
            for key in ('renderWorkUs', 'renderWaitUs'):
                stats[key[:-2] + '/present'] = totals[key] / (last - first) / 1000
            if totals['renderWorker'] or 'renderWorker:1' in enabled:
                print(f'  GPU submission   threaded presents {totals["renderWorker"]}'
                      f'   worker {stats["renderWork/present"]:.2f} ms/present'
                      f'   game wait {stats["renderWait/present"]:.2f} ms/present')
                if 'renderBarrierUs' in totals:
                    duration = (last - first) * 1000
                    barriers = totals['renderBarrierUs']
                    full = max(0, totals['renderWaitUs'] - barriers)
                    print(f'  GPU queue   barrier {barriers/duration:.2f} ms/present ({totals["renderBarriers"]} waits)'
                          f'   full queue {full/duration:.2f} ms/present')
                    if 'renderPackets' in totals:
                        frames = last - first
                        print(f'  Queue per present   packets {totals["renderPackets"]/frames:.2f}'
                              f'   full waits {totals["renderCapacityWaits"]/frames:.2f}'
                              f'   barriers {totals["renderBarriers"]/frames:.2f}')
                    print(f'  Immediate draws   queued {totals["renderImmediateQueued"]}'
                          f'   synchronous {totals["renderImmediateSync"]}')
        if 'hudPage' in totals and 'hudUs' in totals:
            page, cost = run.metrics.index('hudPage'), run.metrics.index('hudUs')
            pages = ('hidden', 'compact', 'graph', 'cpu', 'gpu', 'memory', 'hot', 'world')
            groups = {}
            for row in run.counters[a:b]:
                if row[page]:
                    groups.setdefault(row[page], []).append(row[cost])
            for key, costs in sorted(groups.items()):
                name = pages[key] if key < len(pages) else str(key)
                print(f'  TraceHUD {name}: {len(costs)} draws, CPU wall us/draw '
                      f'avg {sum(costs)/len(costs):.1f}  peak {max(costs)}')
    phase_report(run, SAMPLE, run.samples, start, stop, 'main-thread')
    phase_report(run, DRAW_SAMPLE, run.draw_samples, start, stop, 'drawing-thread')
    return stats


def seconds(text):
    n = float(text)
    if not math.isfinite(n * SECOND) or n < 0:
        raise argparse.ArgumentTypeError('expected finite, nonnegative seconds')
    return round(n * SECOND)


def refused_programs(trace):
    """The lines of log.txt about short programs that the console did not take: then the long way is drawn, with the same picture and a slower card"""
    log = (trace if trace.is_dir() else trace.parent) / 'log.txt'
    try:
        lines = log.read_text(errors='replace').splitlines()
    except OSError:
        return []
    found = [line for line in lines if line.startswith('short shader') and line.endswith(('WRONG', 'does not compile', 'do not compile'))]
    untested = [line for line in lines if line.startswith('short shader') and line.endswith('not tested')]
    return found + ([f'{len(untested)} short programs were not tested, the first: {untested[0]}'] if untested else [])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('run', type=Path, help='run folder or trace.bin')
    parser.add_argument('--compare', type=Path, help='second capture, show absolute differences B minus A')
    parser.add_argument('--from', dest='start', type=seconds, metavar='S', help='include times from S seconds')
    parser.add_argument('--to', dest='stop', type=seconds, metavar='S', help='exclude times at or after S seconds')
    parser.add_argument('--between', nargs=2, type=int, metavar=('M', 'N'),
                        help='use manual marks [M,N) in each capture instead of --from/--to')
    parser.add_argument('--test', action='store_true', help='select the automatic test interval in each run')
    parser.add_argument('--scene', metavar='NAME', help='only this cutscene or place of the stress test, by the name in the table of them')
    parser.add_argument('--window', type=seconds, metavar='S', help='report every S seconds')
    parser.add_argument('--camera', action='store_true', help='print how the camera went to every picture, not only the worst jerks')
    parser.add_argument('--frames', action='store_true', help='print every present instead of the slowest five')
    args = parser.parse_args()
    if args.scene and (args.test or args.between or args.start is not None or args.stop is not None):
        parser.error('--scene cannot be used with --test, --between, --from or --to')
    if args.test and (args.between or args.start is not None or args.stop is not None):
        parser.error('--test cannot be used with --between, --from or --to')
    if args.between and (args.start is not None or args.stop is not None):
        parser.error('--between cannot be used with --from or --to')
    if args.window == 0:
        parser.error('--window must be at least one microsecond')
    args.start = args.start or 0
    try:
        runs = {'A': Capture(args.run)}
        if args.compare:
            runs['B'] = Capture(args.compare)
        windows = {k: run.windows(args) for k, run in runs.items()}
        for label, run in runs.items():
            run.describe(label)
        for index in sorted(set().union(*windows.values())):
            results = [report(run, label, *windows[label][index], args.frames, args.camera)
                       for label, run in runs.items() if index in windows[label]]
            if len(results) == 2:
                a, b = results
                print('  B - A (percentiles in ms)   ' + '  '.join(
                    f'{k} {b[k]-v:+.2f}' for k, v in a.items() if v is not None and b.get(k) is not None))
    except (OSError, ValueError) as exc:
        parser.error(str(exc))


if __name__ == '__main__':
    main()
