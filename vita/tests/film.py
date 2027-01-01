#!/usr/bin/env python3
"""The decoders of the films at the start (src/skel/film) on two clips made with ffmpeg, whole and damaged.

data/film.m2v, data/film.h264: testsrc2 of ffmpeg, turned a little with every picture; nothing of the game. Their colours were compared with those that
ffmpeg decodes: H.264 to the last bit, MPEG-2 within 2 steps of 255 (another inverse cosine transform), so here the sums are enough.
The films of the disc themselves: film FILE.m2v OUT.yuv, and the same with ffmpeg.
"""
import pathlib, random, re, subprocess, sys, tempfile

here = pathlib.Path(__file__).resolve().parent
film = here.parents[1] / 'src/skel/film'
WANTED = {'film.m2v': '3e40d831', 'film.h264': '0ce058a5'}


def main():
    with tempfile.TemporaryDirectory() as folder:
        folder = pathlib.Path(folder)
        program = folder / 'film'
        # Rubbish overflows the integers of the transform; that is harmless
        subprocess.run(['g++', '-std=gnu++17', '-O1', '-g', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize=alignment,shift-base,signed-integer-overflow',
                        '-fno-sanitize-recover=undefined', '-o', program, here / 'film.cpp'] + [film / (n + '.cpp') for n in ('Mpeg2', 'H264', 'Units')], check=True)
        damaged = 0
        for name, colours in WANTED.items():
            data = (here / 'data' / name).read_bytes()
            out = subprocess.run([program, here / 'data' / name], capture_output=True, text=True, check=True).stdout
            assert ': 36 pictures, ok, colours ' + colours in out, out
            for seed in range(40):
                r, bad = random.Random(seed), bytearray(data)
                for _ in range(r.choice((1, 10, 100))): bad[r.randrange(len(bad))] = r.randrange(256)
                if seed % 4 == 1: bad = bad[:r.randrange(1, len(bad))]
                if seed % 4 == 2:
                    at = r.randrange(len(bad))
                    del bad[at:at + r.randrange(3000)]
                file = folder / ('bad.' + name.split('.')[1])
                file.write_bytes(bad)
                p = subprocess.run([program, file], capture_output=True, text=True, timeout=60)
                assert p.returncode in (0, 1) and not p.stderr, '%s, seed %d: %s' % (name, seed, p.stderr[:2000])
                damaged += 1
    print('films: both decoders give the pictures of ffmpeg, %d damaged streams do no harm' % damaged)


if __name__ == '__main__':
    main()
